// SPDX-License-Identifier: GPL-3.0+
// Added by ReUnite (2026-11-05): generated replacements; see GSGeneratedReplacements.h.
// Modified by ReUnite (2026-11-14): a pack's DDS is decoded by GSTextureReplacements::DecompressToRGBA8, moved there.
// The original texture is read as PCSX2's DumpTexture reads it (GSTextureReplacements.cpp), and the composition goes
// into the texture cache the way an asynchronously loaded replacement does (ProcessAsyncLoadedTextures).
#include "GSGeneratedReplacements.h"

#include "GS/GSExtra.h"
#include "GS/GSLocalMemory.h"
#include "GS/Renderers/HW/GSRendererHW.h"
#include "GS/Renderers/HW/GSTextureReplacements.h"
#include "common/AlignedMalloc.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace
{
	using ReplacementTexture = GSTextureReplacements::ReplacementTexture;
	using HashCacheKey = GSTextureCache::HashCacheKey;

	enum class State
	{
		Idle,     // not used yet
		Pending,  // composing on its worker
		Composed, // composed, not in the texture cache yet
		Live      // the texture cache draws with it
	};

	struct Entry
	{
		std::string name;
		// As replacement names compare (GSTextureReplacements::ReplacementNameKey). Read from the name at the first lookup
		// (KeyOf): which formats have a palette (and so a palette hash in the key) comes from GSLocalMemory's format
		// table, which is filled when the renderer's memory is made, after the registration.
		HashCacheKey key;
		bool keyResolved = false;
		std::vector<Pcsx2GsRect> rects;
		u32 variants = 1;
		Pcsx2GsDrawRectFn draw = nullptr;
		void* user = nullptr;
		std::atomic<bool> live{false};
		std::atomic<u32> selected{0}; // the variant asked for (SetVariant, any thread)
		// Under s_mutex:
		State state = State::Idle;
		HashCacheKey requestKey; // the hash cache key the texture is in the hash cache under, for the swaps
		bool mipmap = false;
		bool loggedOther = false;
		u32 current = 0; // the variant in the texture cache (Live)
		std::thread worker;
		std::vector<ReplacementTexture> composites; // one per variant, from Composed on
	};

	std::mutex s_mutex;
	std::vector<std::unique_ptr<Entry>> s_entries;

	// MayMatch without the lock: each registered texture's PSM | TW << 6 | TH << 10.
	constexpr u32 kMaxEntries = 16;
	std::array<std::atomic<u32>, kMaxEntries> s_formats{};
	std::atomic<u32> s_formatCount{0};

	u32 FormatOf(const GIFRegTEX0& TEX0)
	{
		return static_cast<u32>(TEX0.PSM) | (static_cast<u32>(TEX0.TW) << 6) | (static_cast<u32>(TEX0.TH) << 10);
	}

	// GS thread, s_mutex held, the renderer open.
	const HashCacheKey& KeyOf(Entry& entry)
	{
		if (!entry.keyResolved)
		{
			if (const std::optional<HashCacheKey> key = GSTextureReplacements::KeyFromReplacementName(entry.name.c_str()))
				entry.key = *key;
			entry.keyResolved = true;
		}
		return entry.key;
	}

	Entry* FindLocked(const HashCacheKey& key)
	{
		const HashCacheKey nameKey = GSTextureReplacements::ReplacementNameKey(key);
		for (const std::unique_ptr<Entry>& entry : s_entries)
			if (KeyOf(*entry) == nameKey)
				return entry.get();
		return nullptr;
	}

	// The texture as the game uploaded it, as PCSX2's DumpTexture reads it (RGBA8, the GS's 0..0x80 alpha).
	struct Image
	{
		u32 width = 0;
		u32 height = 0;
		std::vector<u8> rgba;
	};

	Image ReadOriginal(const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA, GSTextureCache::SourceRegion region)
	{
		const GSLocalMemory::psm_t& psm = GSLocalMemory::m_psm[TEX0.PSM];
		const int tw = region.HasX() ? region.GetWidth() : (1 << TEX0.TW);
		const int th = region.HasY() ? region.GetHeight() : (1 << TEX0.TH);
		const GSVector4i rect(region.GetRect(tw, th));
		const GSVector4i block_rect(rect.ralign<Align_Outside>(psm.bs));
		const u32 pitch = static_cast<u32>(block_rect.width()) * sizeof(u32);
		u8* buffer = static_cast<u8*>(_aligned_malloc(pitch * static_cast<u32>(block_rect.height()), 32));
		GSLocalMemory& mem = g_gs_renderer->m_mem;
		psm.rtx(mem, mem.GetOffset(TEX0.TBP0, TEX0.TBW, TEX0.PSM), block_rect, buffer, pitch, TEXA);
		Image image;
		image.width = static_cast<u32>(tw);
		image.height = static_cast<u32>(th);
		image.rgba.resize(static_cast<size_t>(tw) * th * 4u);
		const u8* src = buffer + (rect.top - block_rect.top) * pitch + (rect.left - block_rect.left) * sizeof(u32);
		for (int y = 0; y < th; y++)
			std::memcpy(image.rgba.data() + static_cast<size_t>(y) * tw * 4u, src + static_cast<size_t>(y) * pitch, static_cast<size_t>(tw) * 4u);
		_aligned_free(buffer);
		return image;
	}

	// The filter the draw samples the texture with (GSVertexTrace's choice from TEX1 and the Texture Filtering setting),
	// so the upscaled original looks as the original does.
	bool DrawIsLinear()
	{
		const GIFRegTEX1& TEX1 = g_gs_renderer->m_context->TEX1;
		const bool linear = TEX1.MXL == 0 ? TEX1.IsMagLinear() : (TEX1.IsMagLinear() || TEX1.IsMinLinear());
		switch (GSConfig.TextureFiltering)
		{
			case BiFiltering::Nearest:
				return false;
			case BiFiltering::Forced:
				return true;
			case BiFiltering::Forced_But_Sprite:
				return (g_gs_renderer->PRIM && g_gs_renderer->PRIM->PRIM == GS_SPRITE) ? linear : true;
			case BiFiltering::PS2:
			default:
				return linear;
		}
	}

	// The original at `scale` times its size: nearest or bilinear (texel centres, edges clamped) as the draw samples it.
	ReplacementTexture Upscale(const Image& image, u32 scale, bool linear)
	{
		ReplacementTexture rtex = {};
		rtex.width = image.width * scale;
		rtex.height = image.height * scale;
		rtex.pitch = rtex.width * 4u;
		rtex.format = GSTexture::Format::Color;
		rtex.data.resize(static_cast<size_t>(rtex.pitch) * rtex.height);
		const auto texel = [&](int x, int y) {
			x = std::clamp(x, 0, static_cast<int>(image.width) - 1);
			y = std::clamp(y, 0, static_cast<int>(image.height) - 1);
			return image.rgba.data() + (static_cast<size_t>(y) * image.width + x) * 4u;
		};
		for (u32 y = 0; y < rtex.height; y++)
		{
			u8* dst = rtex.data.data() + static_cast<size_t>(y) * rtex.pitch;
			const float v = (static_cast<float>(y) + 0.5f) / scale - 0.5f;
			const int y0 = static_cast<int>(std::floor(v));
			const float fy = v - y0;
			for (u32 x = 0; x < rtex.width; x++, dst += 4)
			{
				if (!linear || scale == 1)
				{
					std::memcpy(dst, texel(static_cast<int>(x / scale), static_cast<int>(y / scale)), 4);
					continue;
				}
				const float u = (static_cast<float>(x) + 0.5f) / scale - 0.5f;
				const int x0 = static_cast<int>(std::floor(u));
				const float fx = u - x0;
				const u8* a = texel(x0, y0);
				const u8* b = texel(x0 + 1, y0);
				const u8* c = texel(x0, y0 + 1);
				const u8* d = texel(x0 + 1, y0 + 1);
				for (int i = 0; i < 4; i++)
				{
					const float top = a[i] + (b[i] - a[i]) * fx;
					const float bottom = c[i] + (d[i] - c[i]) * fx;
					dst[i] = static_cast<u8>(std::clamp(top + (bottom - top) * fy + 0.5f, 0.0f, 255.0f));
				}
			}
		}
		return rtex;
	}

	// A pack's image as RGBA8 (PNG already is; DDS may be block compressed). False for a format this cannot read.
	// ReUnite: the decoder is GSTextureReplacements::DecompressToRGBA8, shared with the palette-independent match.
	bool ToRGBA8(ReplacementTexture& rtex)
	{
		return GSTextureReplacements::DecompressToRGBA8(rtex);
	}

	// Worker thread: the base (the pack's image, else the original at `scale`), then for each variant each rectangle as
	// the port draws it (or the base's texels where it draws nothing), its alpha mapped to the GS's 0..0x80.
	void Compose(Entry* entry, Image original, std::function<std::optional<ReplacementTexture>()> packLoader, bool linear, u32 scale)
	{
		ReplacementTexture base = {};
		const char* baseName = "the game's texture";
		bool fromPack = false;
		if (packLoader)
		{
			std::optional<ReplacementTexture> pack = packLoader();
			if (pack.has_value() && pack->width >= original.width && pack->height >= original.height && ToRGBA8(*pack))
			{
				base = std::move(*pack);
				fromPack = true;
				baseName = "the texture pack's image";
			}
			else
				std::fprintf(stderr, "[pcsx2-gs] generated texture %s: the texture pack's image cannot be used (format or size); "
									 "composing over the game's own\n", entry->name.c_str());
		}
		if (!fromPack)
			base = Upscale(original, scale, linear);
		const double sx = static_cast<double>(base.width) / original.width;
		const double sy = static_cast<double>(base.height) / original.height;
		const u32 flags = (fromPack ? PCSX2GS_GENERATED_PACK_BASE : 0u) | (linear ? PCSX2GS_GENERATED_LINEAR : 0u);
		std::vector<ReplacementTexture> composites;
		std::vector<u8> cell;
		for (u32 variant = 0; variant < entry->variants; variant++)
		{
			ReplacementTexture rtex = base;
			for (u32 i = 0; i < static_cast<u32>(entry->rects.size()); i++)
			{
				const Pcsx2GsRect& r = entry->rects[i];
				const u32 x0 = std::min(static_cast<u32>(std::lround(r.x * sx)), rtex.width);
				const u32 y0 = std::min(static_cast<u32>(std::lround(r.y * sy)), rtex.height);
				const u32 x1 = std::min(static_cast<u32>(std::lround((r.x + r.width) * sx)), rtex.width);
				const u32 y1 = std::min(static_cast<u32>(std::lround((r.y + r.height) * sy)), rtex.height);
				if (x1 <= x0 || y1 <= y0)
					continue;
				const u32 w = x1 - x0;
				const u32 h = y1 - y0;
				cell.assign(static_cast<size_t>(w) * h * 4u, 0u);
				// The base as it is before any rectangle is drawn: the port may build its art from its pixels.
				const Pcsx2GsComposeBase view = {base.data.data(), base.width, base.height, base.pitch, sx, sy, x0, y0};
				if (!entry->draw(entry->user, i, variant, cell.data(), w, h, w * 4u, flags, &view))
					continue; // this variant keeps the texture's own texels there
				for (u32 y = 0; y < h; y++)
				{
					const u8* src = cell.data() + static_cast<size_t>(y) * w * 4u;
					u8* dst = rtex.data.data() + static_cast<size_t>(y0 + y) * rtex.pitch + x0 * 4u;
					for (u32 x = 0; x < w; x++, src += 4, dst += 4)
					{
						dst[0] = src[0];
						dst[1] = src[1];
						dst[2] = src[2];
						dst[3] = static_cast<u8>((src[3] * 128u + 127u) / 255u);
					}
				}
			}
			rtex.alpha_minmax = GSGetRGBA8AlphaMinMax(rtex.data.data(), rtex.width, rtex.height, rtex.pitch);
			composites.push_back(std::move(rtex));
		}
		std::fprintf(stderr, "[pcsx2-gs] generated texture %s composed: %ux%u over %s, %zu rectangles, %u variant(s)\n",
			entry->name.c_str(), base.width, base.height, baseName, entry->rects.size(), entry->variants);
		std::lock_guard<std::mutex> lock(s_mutex);
		entry->composites = std::move(composites);
		entry->state = State::Composed;
	}

	// GS thread, s_mutex held: the selected variant's composition as a texture.
	GSTexture* CreateSelected(Entry& entry, std::pair<u8, u8>* alpha_minmax)
	{
		const u32 variant = std::min(entry.selected.load(std::memory_order_relaxed), entry.variants - 1u);
		if (variant >= entry.composites.size())
			return nullptr;
		GSTexture* tex = GSTextureReplacements::CreateReplacementTexture(entry.composites[variant], entry.mipmap);
		if (tex)
		{
			*alpha_minmax = entry.composites[variant].alpha_minmax;
			entry.current = variant;
		}
		return tex;
	}
} // namespace

bool GSGeneratedReplacements::Add(const char* name, const Pcsx2GsRect* rects, u32 count, u32 variants, Pcsx2GsDrawRectFn draw,
	void* user)
{
	const std::optional<HashCacheKey> key = name ? GSTextureReplacements::KeyFromReplacementName(name) : std::nullopt;
	if (!key.has_value() || !rects || count == 0 || !draw)
	{
		std::fprintf(stderr, "[pcsx2-gs] generated texture %s: not a replacement name, or nothing to draw\n", name ? name : "(null)");
		return false;
	}
	std::lock_guard<std::mutex> lock(s_mutex);
	for (const std::unique_ptr<Entry>& entry : s_entries)
		if (entry->name == name)
			return true; // registered already
	const u32 index = s_formatCount.load(std::memory_order_relaxed);
	if (index >= kMaxEntries)
	{
		std::fprintf(stderr, "[pcsx2-gs] generated texture %s: more than %u generated textures\n", name, kMaxEntries);
		return false;
	}
	std::unique_ptr<Entry> entry = std::make_unique<Entry>();
	entry->name = name;
	entry->rects.assign(rects, rects + count);
	entry->variants = std::max(1u, variants);
	entry->draw = draw;
	entry->user = user;
	s_formats[index].store(FormatOf(key->TEX0), std::memory_order_relaxed);
	s_formatCount.store(index + 1, std::memory_order_release);
	s_entries.push_back(std::move(entry));
	std::fprintf(stderr, "[pcsx2-gs] generated texture %s: %u rectangles, %u variant(s)\n", name, count, std::max(1u, variants));
	return true;
}

void GSGeneratedReplacements::SetVariant(const char* name, u32 variant)
{
	if (!name)
		return;
	std::lock_guard<std::mutex> lock(s_mutex);
	for (const std::unique_ptr<Entry>& entry : s_entries)
		if (entry->name == name)
			entry->selected.store(std::min(variant, entry->variants - 1u), std::memory_order_relaxed);
}

bool GSGeneratedReplacements::IsLive(const char* name)
{
	if (!name)
		return false;
	std::lock_guard<std::mutex> lock(s_mutex);
	for (const std::unique_ptr<Entry>& entry : s_entries)
		if (entry->name == name)
			return entry->live.load(std::memory_order_relaxed);
	return false;
}

int GSGeneratedReplacements::VariantInUse(const char* name)
{
	if (!name)
		return -1;
	std::lock_guard<std::mutex> lock(s_mutex);
	for (const std::unique_ptr<Entry>& entry : s_entries)
		if (entry->name == name)
			return entry->state == State::Live ? static_cast<int>(entry->current) : -1;
	return -1;
}

bool GSGeneratedReplacements::MayMatch(const GIFRegTEX0& TEX0)
{
	const u32 count = s_formatCount.load(std::memory_order_acquire);
	if (count == 0)
		return false;
	const u32 format = FormatOf(TEX0);
	for (u32 i = 0; i < count; i++)
		if (s_formats[i].load(std::memory_order_relaxed) == format)
			return true;
	return false;
}

bool GSGeneratedReplacements::Has(const HashCacheKey& key)
{
	std::lock_guard<std::mutex> lock(s_mutex);
	const HashCacheKey nameKey = GSTextureReplacements::ReplacementNameKey(key);
	for (const std::unique_ptr<Entry>& entry : s_entries)
		if (KeyOf(*entry) == nameKey)
			return true;
	for (const std::unique_ptr<Entry>& entry : s_entries)
	{
		if (!entry->loggedOther && entry->key.TEX0Hash == nameKey.TEX0Hash)
		{
			entry->loggedOther = true;
			const auto describe = [](const HashCacheKey& k) {
				char text[160];
				std::snprintf(text, sizeof(text), "%016llx-%016llx TEX0 %016llx TEXA %016llx region %ux%u",
					static_cast<unsigned long long>(k.TEX0Hash), static_cast<unsigned long long>(k.CLUTHash),
					static_cast<unsigned long long>(k.TEX0.U64), static_cast<unsigned long long>(k.TEXA.U64), k.region_width,
					k.region_height);
				return std::string(text);
			};
			std::fprintf(stderr, "[pcsx2-gs] generated texture %s: the game also draws its data with another palette, region or "
								 "format (%s; registered %s); that one keeps the game's own texels\n",
				entry->name.c_str(), describe(nameKey).c_str(), describe(entry->key).c_str());
		}
	}
	return false;
}

GSTexture* GSGeneratedReplacements::Lookup(const HashCacheKey& key, const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA,
	GSTextureCache::SourceRegion region, bool mipmap, std::pair<u8, u8>* alpha_minmax)
{
	std::lock_guard<std::mutex> lock(s_mutex);
	Entry* entry = FindLocked(key);
	if (!entry)
		return nullptr;
	if (entry->state == State::Composed || entry->state == State::Live)
	{
		// A miss after the composition: the first use, an evicted entry, or a new renderer. Created again at once, as the
		// selected variant.
		if (entry->worker.joinable())
			entry->worker.join(); // finished: it set Composed as its last step
		entry->requestKey = key;
		entry->mipmap = mipmap;
		GSTexture* tex = CreateSelected(*entry, alpha_minmax);
		if (!tex)
			return nullptr;
		entry->state = State::Live;
		entry->live.store(true, std::memory_order_relaxed);
		return tex;
	}
	if (entry->state == State::Pending)
		return nullptr;

	// First use: read the original now (this draw's GS memory and palette), compose on a worker.
	Image original = ReadOriginal(TEX0, TEXA, region);
	std::function<std::optional<ReplacementTexture>()> packLoader = GSTextureReplacements::GetReplacementLoader(key);
	const bool linear = DrawIsLinear();
	const u32 scale = std::clamp(static_cast<u32>(std::ceil(GSConfig.UpscaleMultiplier)), 1u, 4u);
	std::fprintf(stderr, "[pcsx2-gs] generated texture %s: composing over %s (%s, x%u)\n", entry->name.c_str(),
		packLoader ? "the texture pack's image" : "the game's texture", linear ? "bilinear" : "nearest", scale);
	if (entry->worker.joinable())
		entry->worker.join();
	entry->requestKey = key;
	entry->mipmap = mipmap;
	entry->state = State::Pending;
	entry->worker = std::thread(Compose, entry, std::move(original), std::move(packLoader), linear, scale);
	return nullptr;
}

void GSGeneratedReplacements::ProcessComposed()
{
	if (s_formatCount.load(std::memory_order_acquire) == 0 || !g_texture_cache)
		return;
	std::lock_guard<std::mutex> lock(s_mutex);
	for (const std::unique_ptr<Entry>& entry : s_entries)
	{
		if (entry->state == State::Composed)
		{
			if (entry->worker.joinable())
				entry->worker.join(); // finished: it set Composed as its last step
			// Into the slot the original waits in (a texture that has left the hash cache is created as composed at its next
			// use, Lookup).
			std::pair<u8, u8> alpha_minmax;
			if (g_texture_cache->HasHashCacheTexture(entry->requestKey))
				if (GSTexture* tex = CreateSelected(*entry, &alpha_minmax))
					g_texture_cache->InjectHashCacheTexture(entry->requestKey, tex, alpha_minmax);
			entry->state = State::Live;
			entry->live.store(true, std::memory_order_relaxed);
			std::fprintf(stderr, "[pcsx2-gs] generated texture %s in use\n", entry->name.c_str());
		}
		else if (entry->state == State::Live && entry->selected.load(std::memory_order_relaxed) != entry->current)
		{
			// Another variant asked for: swapped in like a replacement that finished loading (the old texture is recycled).
			std::pair<u8, u8> alpha_minmax;
			if (!g_texture_cache->HasHashCacheTexture(entry->requestKey))
				entry->current = entry->selected.load(std::memory_order_relaxed); // created as selected at its next use
			else if (GSTexture* tex = CreateSelected(*entry, &alpha_minmax))
				g_texture_cache->InjectHashCacheTexture(entry->requestKey, tex, alpha_minmax);
		}
	}
}

void GSGeneratedReplacements::Shutdown()
{
	std::vector<std::thread*> workers;
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		for (const std::unique_ptr<Entry>& entry : s_entries)
			if (entry->worker.joinable())
				workers.push_back(&entry->worker);
	}
	// Outside the lock: a worker takes it to finish.
	for (std::thread* worker : workers)
		worker->join();
}
