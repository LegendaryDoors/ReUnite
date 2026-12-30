// SPDX-License-Identifier: GPL-3.0+
// Added by ReUnite (2026-11-05): generated replacements. The port names a texture by its
// PCSX2 replacement name and rectangles of it that it draws itself (pcsx2gs_add_generated_replacement, include/
// pcsx2gs_api.h); the first time the game uses the texture, the GS composes it once on a worker thread (the rectangles
// over the texture as a replacement pack has it, or else as the game uploaded it) and swaps it in like a replacement
// that finished loading (GSTextureCache::InjectHashCacheTexture). Kept apart from the replacement packs
// (GSTextureReplacements): without a pack nothing of theirs turns on (no hashing of every texture, no level-0 or mip-hash
// rules), and a pack's loads and reloads never touch these.
#pragma once

#include "GS/Renderers/HW/GSTextureCache.h"
#include "pcsx2gs_api.h"

#include <utility>

namespace GSGeneratedReplacements
{
	/// Registers a texture by replacement name with the rectangles the port draws, in `variants` compositions. GS thread,
	/// before the textures are used (the port registers before GSopen). False for a name that does not parse, no
	/// rectangles or no function.
	bool Add(const char* name, const Pcsx2GsRect* rects, u32 count, u32 variants, Pcsx2GsDrawRectFn draw, void* user);

	/// The composition the GS draws the named texture with from the next vsync (variant 0 until then). Any thread.
	void SetVariant(const char* name, u32 variant);

	/// The texture with this name is composed and the GS draws with the composition (from then on, also after a
	/// renderer reopen: a lookup that misses creates it again at once). Any thread.
	bool IsLive(const char* name);

	/// The variant the GS draws the named texture with (or creates at its next use), -1 before it is composed. Any
	/// thread.
	int VariantInUse(const char* name);

	/// GS thread, GSTextureCache::LookupHashCache: a texture with this format and size may be a registered one (cheap;
	/// decides whether its hash is computed when nothing else needs it).
	bool MayMatch(const GIFRegTEX0& TEX0);

	/// GS thread: whether the key (as LookupHashCache computed it) is a registered texture; logs once a texture with a
	/// registered texture's data hash but another palette or region (its rectangles would stay as the game has them).
	bool Has(const GSTextureCache::HashCacheKey& key);

	/// GS thread, a hash cache miss of a registered texture: the composed texture when the composition is ready (the
	/// caller puts it in the hash cache as a replacement); else nullptr, and the composition is started (the base is read
	/// from GS memory now, so the caller must be in the draw that uses the texture) and the caller caches the original
	/// for the swap.
	GSTexture* Lookup(const GSTextureCache::HashCacheKey& key, const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA,
		GSTextureCache::SourceRegion region, bool mipmap, std::pair<u8, u8>* alpha_minmax);

	/// GS thread, each vsync: swaps in the compositions finished since the last call.
	void ProcessComposed();

	/// GS thread, the renderer closing: waits for the compositions in flight. The registrations and the finished
	/// compositions stay for the next renderer.
	void Shutdown();
} // namespace GSGeneratedReplacements
