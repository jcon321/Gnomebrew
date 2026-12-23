#pragma once

// Textures for the 3D view, decoded from .s3d archives (BMP or DDS) and turned
// into power-of-two mip chains, plus the mapping from WLD render methods to
// rasterizer materials.

#include "bitmap.h"
#include "pfs.h"
#include "renderer.h"
#include "load_stats.h"
#include "wld.h"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace render
{
	class TextureCache
	{
	public:
		// Archives are searched in the order added; the cache doesn't own them.
		void AddArchive(const PfsArchive *archive) { m_archives.push_back(archive); }
		// The alpha a masked texture's texel needs to be drawn (the rasterizer's is 128). eqgfx's alpha
		// test is 192, but 16 for the textures of a file whose name has "_chr" or "equip" in it
		// (t3dLoadWorldFile's flag 0x80, flushSpecialEffects): the Luclin models' DXT5 skirts and
		// robes are mostly alpha 96..127. Those files' models are drawn blended by that alpha as well
		// (renderPrimitive's list 8, flushSpecialEffects @10065180): their masked textures keep it, 0
		// up to the reference, and are marked Texture::soft_mask when any of it is in between.
		void SetMaskReference(uint8_t alpha) { m_mask_reference = alpha; }

		// masked: 8-bit BMPs treat palette index 0 as transparent.
		// `from`: out of that archive alone (it must outlive the cache's use of it).
		const Texture *Get(const std::string &name, bool masked, const PfsArchive *from = nullptr);
		// A Luclin material's two textures as one (WldMaterial::layer): `layer` over `name` by the
		// layer's alpha, as eqgfx draws the skin and then the layer blended over it with the same
		// vertex light (setRenderEffectState's mode 2). Just `name` when the layer is missing.
		const Texture *GetLayered(const std::string &name, const std::string &layer, bool masked);
		const Texture *Solid(uint32_t rgb); // one texel of that color: an untextured material's pen
		bool Exists(const std::string &name) const;
		const std::vector<std::string> &Missing() const { return m_missing; }
		// Every texture loaded so far (the renderer's Prepare, ahead of drawing them).
		void ForEach(const std::function<void(const Texture &)> &fn) const;

	private:
		// Into the cache under `key` (null: missing), counted (load_stats) from `start`.
		const Texture *Keep(const std::string &key, std::unique_ptr<Texture> texture,
			std::chrono::steady_clock::time_point start);
		bool Load(const std::string &name, bool masked, Image &image, const PfsArchive *from = nullptr) const; // as drawn: v = 0 the bottom row
		std::unique_ptr<Texture> Make(const Image &image, bool masked) const; // built, soft_mask and all
		std::vector<const PfsArchive *> m_archives;
		std::map<std::string, std::unique_ptr<Texture>> m_cache; // lowercase name + mask flag
		std::vector<std::string> m_missing;
		uint8_t m_mask_reference = 0x80;
	};

	// A texture of a decoded picture (rows top first, as v = 0); `soft` as Build's.
	std::unique_ptr<Texture> MakeTexture(const Image &image, bool soft = false);
	// A GPU renderer draws the textures (the host's, before any is loaded): those that came as DXT
	// are kept block compressed rather than decoded (Texture::blocks), for the renderer to upload
	// as they are. Off, every texture keeps its decoded levels for the software Rasterizer.
	void SetGpuTextures(bool on);

	// A mesh's material is drawn only when `visible` and it names a bitmap, and then always
	// textured: eqgfx's TnL path (renderStaticMesh @10051cf0, renderDynamicMeshSprite @10052320,
	// renderMeshElement @1006c7f0, the one eqclient.ini's UseTnL default takes) skips a material
	// with no bitmap and never looks at the method's texture bits.
	struct MaterialInfo
	{
		bool visible = true;
		bool textured = true; // bits 8..15: without, a skeleton's meshes are drawn in the material's pen
		bool masked = false;
		Blend blend = Blend::Opaque;
		uint8_t opacity = 255;
		bool unlit = false; // full bright: no vertex light, no ambient (fire, the sky, a cigar's tip)
	};

	MaterialInfo DescribeRenderMethod(uint32_t render_method);
}
