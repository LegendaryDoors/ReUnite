// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
// Modified by ReUnite (2026-11-05): KeyFromReplacementName, ReplacementNameKey and GetReplacementLoader for the port's
// generated replacements.
// Modified by ReUnite (2026-11-14): a paletted texture's replacement found by its colours under a new palette.

#pragma once

#include "GS/Renderers/HW/GSTextureCache.h"

#include <functional>
#include <optional>
#include <utility>

namespace GSTextureReplacements
{
	struct ReplacementTexture
	{
		u32 width;
		u32 height;
		GSTexture::Format format;
		std::pair<u8, u8> alpha_minmax;

		u32 pitch;
		std::vector<u8> data;

		struct MipData
		{
			u32 width;
			u32 height;
			u32 pitch;
			std::vector<u8> data;
		};
		std::vector<MipData> mips;
	};

	void Initialize();
	void GameChanged();
	void ReloadReplacementMap();
	void UpdateConfig(Pcsx2Config::GSOptions& old_config);
	void Shutdown();

	u32 CalcMipmapLevelsForReplacement(u32 width, u32 height);

	bool HasAnyReplacementTextures();
	bool HasReplacementTexture(const GSTextureCache::HashCacheKey& hash);
	bool HasReplacementTextureWithOtherPalette(const GSTextureCache::HashCacheKey& hash);
	GSTexture* LookupReplacementTexture(const GSTextureCache::HashCacheKey& hash, bool mipmap, bool* pending, std::pair<u8, u8>* alpha_minmax);
	GSTexture* CreateReplacementTexture(const ReplacementTexture& rtex, bool mipmap);
	void ProcessAsyncLoadedTextures();

	void DumpTexture(const GSTextureCache::HashCacheKey& hash, const GIFRegTEX0& TEX0, const GIFRegTEXA& TEXA,
		GSTextureCache::SourceRegion region, GSLocalMemory& mem, u32 level);
	void ClearDumpedTextureList();

	/// Get the number of textures that have been dumped.
	u32 GetDumpedTextureCount();

	/// Get the number of replacement textures that have been loaded/cached.
	u32 GetLoadedTextureCount();

	class File
	{
	public:
		virtual bool Read(void* data, size_t amt) = 0;
		virtual bool Seek(size_t offset) = 0;
		virtual s64 Size() = 0;

		template <typename T>
		bool ReadRawStruct(T* out) { return Read(out, sizeof(*out)); }
	};

	class CFile : public File
	{
		FILE* file;
	public:
		CFile(FILE* file_): file(file_) {};
		bool Read(void* data, size_t amt) override;
		bool Seek(size_t offset) override;
		s64 Size() override;
	};

	class MemoryFile : public File
	{
		const u8* buffer;
		size_t len;
		size_t pos;
	public:
		MemoryFile(const void* buffer_, size_t len_): buffer(static_cast<const u8*>(buffer_)), len(len_), pos(0) {};
		bool Read(void* data, size_t amt) override;
		bool Seek(size_t offset) override;
		s64 Size() override;
	};

	/// Loader will take a filename and interpret the format (e.g. DDS, PNG, etc).
	using ReplacementTextureLoader = bool (*)(File& file, const char* filename, GSTextureReplacements::ReplacementTexture* tex, bool only_base_image);
	ReplacementTextureLoader GetLoader(const std::string_view filename);

	/// Saves an image buffer to a PNG file (for dumping).
	bool SavePNGImage(const std::string& filename, u32 width, u32 height, const u8* buffer, u32 pitch);

	/// ReUnite (the port's generated replacements, compat/GSGeneratedReplacements.h):
	/// the key a replacement file name stands for ("<hash>-<clut hash>-<bits>", with or without its extension), and a
	/// texture's key as replacement names compare it (what the lookup above matches), so the two compare equal. Both
	/// read GSLocalMemory's format table (whether the format has a palette): only once the renderer exists.
	std::optional<GSTextureCache::HashCacheKey> KeyFromReplacementName(const char* filename);
	GSTextureCache::HashCacheKey ReplacementNameKey(const GSTextureCache::HashCacheKey& hash);
	/// ReUnite: a function that loads the replacement pack's image for this texture (its base level) on whatever
	/// thread calls it; empty when no pack is loaded or the pack does not replace the texture. GS thread.
	std::function<std::optional<ReplacementTexture>()> GetReplacementLoader(const GSTextureCache::HashCacheKey& hash);

	/// ReUnite: a replacement's base level as 32-bit RGBA (DDS BC1/2/3/7 decoded; the mips dropped). False, and the
	/// image unchanged, for any other format or truncated data. Any thread.
	bool DecompressToRGBA8(ReplacementTexture& rtex);

	/// ReUnite: a paletted texture whose palette has no replacement, matched by its colours. When the pack's
	/// palette_rgb.txt lists the texture, it is expanded with the current palette as DumpTexture reads it, its RGB hashed,
	/// and for a listed hash the replacement named there gives the RGB and the texture its own alpha (nearest, at the
	/// replacement's size): a new GPU texture (with mipmaps when `mipmap`), else nullptr. GS thread.
	GSTexture* LookupPaletteMatchedReplacement(const GSTextureCache::HashCacheKey& hash, const GIFRegTEX0& TEX0,
		const GIFRegTEXA& TEXA, GSTextureCache::SourceRegion region, GSLocalMemory& mem, bool mipmap,
		std::pair<u8, u8>* alpha_minmax);
} // namespace GSTextureReplacements
