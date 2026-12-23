#include "textures.h"

#include "bitmap.h"
#include "block_compress.h"
#include "dds.h"
#include "tga.h"

#include <algorithm>
#include <atomic>
#include <iterator>

namespace render
{
	namespace
	{
		int CeilShift(int size)
		{
			int shift = 0;
			while ((1 << shift) < size && shift < 13)
				++shift;
			return shift;
		}

		std::atomic<bool> g_gpu_textures{false}; // SetGpuTextures

		// Nearest-neighbour resample to a power of two, then box-filtered mips down to 1x1: the color
		// averaged over the opaque texels (masked edges don't darken), or with `soft` weighted by
		// alpha (blended sprites, whose edges are mostly under half).
		std::unique_ptr<Texture> Build(const Image &image, bool soft = false)
		{
			auto texture = std::make_unique<Texture>();
			texture->width_shift = CeilShift(image.width);
			texture->height_shift = CeilShift(image.height);
			texture->width = 1 << texture->width_shift;
			texture->height = 1 << texture->height_shift;
			texture->has_alpha = image.has_alpha;

			std::vector<uint32_t> level(static_cast<size_t>(texture->width) * texture->height);
			for (int y = 0; y < texture->height; ++y) {
				int sy = y * image.height / texture->height;
				for (int x = 0; x < texture->width; ++x)
					level[static_cast<size_t>(y) * texture->width + x] = image.At(x * image.width / texture->width, sy);
			}
			// A texture with no opaque texel at all (vequip's DXT5 plate, alpha 0 throughout) is only
			// drawn by materials that ignore its alpha: its mips average every texel.
			bool any_opaque = false;
			for (uint32_t p : level)
				if ((p >> 24) >= 0x80) {
					any_opaque = true;
					break;
				}
			texture->levels.push_back(std::move(level));

			int w = texture->width, h = texture->height;
			while (w > 1 || h > 1) {
				int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
				const auto &src = texture->levels.back();
				std::vector<uint32_t> next(static_cast<size_t>(nw) * nh);
				for (int y = 0; y < nh; ++y) {
					for (int x = 0; x < nw; ++x) {
						uint32_t sum[4] = {0, 0, 0, 0};
						int samples = 0, opaque = 0;
						for (int dy = 0; dy < (h > 1 ? 2 : 1); ++dy) {
							for (int dx = 0; dx < (w > 1 ? 2 : 1); ++dx) {
								uint32_t p = src[static_cast<size_t>(y * (h > 1 ? 2 : 1) + dy) * w + x * (w > 1 ? 2 : 1) + dx];
								++samples;
								sum[3] += p >> 24;
								if (soft) {
									uint32_t a = p >> 24;
									opaque += a;
									sum[0] += ((p >> 16) & 0xff) * a;
									sum[1] += ((p >> 8) & 0xff) * a;
									sum[2] += (p & 0xff) * a;
								}
								else if ((p >> 24) >= 0x80) {
									// Average color over the opaque texels so masked edges don't darken.
									++opaque;
									sum[0] += (p >> 16) & 0xff;
									sum[1] += (p >> 8) & 0xff;
									sum[2] += p & 0xff;
								}
							}
						}
						uint32_t a = sum[3] / samples;
						if (!soft && !any_opaque) {
							for (int dy = 0; dy < (h > 1 ? 2 : 1); ++dy)
								for (int dx = 0; dx < (w > 1 ? 2 : 1); ++dx) {
									uint32_t p = src[static_cast<size_t>(y * (h > 1 ? 2 : 1) + dy) * w + x * (w > 1 ? 2 : 1) + dx];
									sum[0] += (p >> 16) & 0xff;
									sum[1] += (p >> 8) & 0xff;
									sum[2] += p & 0xff;
								}
							opaque = samples;
						}
						uint32_t r = opaque ? sum[0] / opaque : 0, g = opaque ? sum[1] / opaque : 0, b = opaque ? sum[2] / opaque : 0;
						next[static_cast<size_t>(y) * nw + x] = (a << 24) | (r << 16) | (g << 8) | b;
					}
				}
				texture->levels.push_back(std::move(next));
				w = nw;
				h = nh;
			}
			texture->average = texture->levels.back()[0];
			// T3D_LoadTextureResource: none for one of 32x32 or less, so its fine lines stay sharp
			// however small it's drawn (IT42's handle).
			if (image.width <= 32 && image.height <= 32)
				texture->levels.resize(1);
			// Under a GPU renderer, what came as DXT stays block compressed: BC1 when it's opaque,
			// else BC3 (a DXT1's one-bit alpha too, so its mips keep their soft edges).
			int64_t bytes = 0;
			if (g_gpu_textures && image.dxt && texture->width >= 4 && texture->height >= 4) {
				auto format = image.dxt == 1 && !image.has_alpha ? block_compress::Format::BC1 : block_compress::Format::BC3;
				texture->block_format = static_cast<uint8_t>(format);
				w = texture->width;
				h = texture->height;
				for (const auto &level : texture->levels) {
					texture->blocks.push_back(block_compress::Compress(level.data(), w, h, format));
					bytes += static_cast<int64_t>(texture->blocks.back().size());
					w = std::max(1, w / 2);
					h = std::max(1, h / 2);
				}
				texture->levels = {};
			}
			else
				for (const auto &level : texture->levels)
					bytes += static_cast<int64_t>(level.size() * sizeof(uint32_t));
			texture->bytes.Set(bytes);
			return texture;
		}
	}

	void SetGpuTextures(bool on)
	{
		g_gpu_textures = on;
	}

	std::unique_ptr<Texture> MakeTexture(const Image &image, bool soft)
	{
		return Build(image, soft);
	}

	bool TextureCache::Load(const std::string &name, bool masked, Image &image, const PfsArchive *from) const
	{
		std::vector<uint8_t> file;
		for (const PfsArchive *archive : from ? std::vector<const PfsArchive *>{from} : m_archives) {
			if (!archive->Read(name, file))
				continue;
			bool dds = file.size() >= 4 && file[0] == 'D' && file[1] == 'D' && file[2] == 'S';
			bool bmp = file.size() >= 2 && file[0] == 'B' && file[1] == 'M';
			// Neither: a TGA, as the Planes of Power's skies are (sky.s3d's postormsky2.tga, type 12's).
			bool ok = dds ? DecodeDds(file, image) : bmp ? DecodeBmp(file, image, masked) : DecodeTga(file, image);
			if (!ok || image.width <= 0 || image.height <= 0)
				return false;
			// The engine uses BMP (and TGA) rows in file order (bottom-up), so v = 0 is the bottom of
			// the picture; DDS rows are already stored that way round.
			if (!dds)
				for (int y = 0; y < image.height / 2; ++y)
					std::swap_ranges(image.pixels.begin() + static_cast<size_t>(y) * image.width,
						image.pixels.begin() + static_cast<size_t>(y + 1) * image.width,
						image.pixels.begin() + static_cast<size_t>(image.height - 1 - y) * image.width);
			if (masked && m_mask_reference != 0x80)
				for (uint32_t &p : image.pixels)
					if ((p >> 24) <= m_mask_reference) // D3DCMP_GREATER
						p &= 0xffffff;
			return true;
		}
		return false;
	}

	std::unique_ptr<Texture> TextureCache::Make(const Image &image, bool masked) const
	{
		bool soft = masked && m_mask_reference != 0x80 &&
		            std::any_of(image.pixels.begin(), image.pixels.end(), [](uint32_t p) { return (p >> 24) != 0 && (p >> 24) != 0xff; });
		std::unique_ptr<Texture> texture = Build(image, soft);
		if (texture)
			texture->soft_mask = soft;
		return texture;
	}

	const Texture *TextureCache::Get(const std::string &name, bool masked, const PfsArchive *from)
	{
		std::string key = ToLower(name) + (masked ? "|m" : "");
		if (from)
			key = from->Path() + "|" + key;
		auto it = m_cache.find(key);
		if (it != m_cache.end())
			return it->second.get();

		auto start = std::chrono::steady_clock::now();
		std::unique_ptr<Texture> texture;
		Image image;
		if (Load(name, masked, image, from))
			texture = Make(image, masked);
		else
			m_missing.push_back(name);
		return Keep(key, std::move(texture), start);
	}

	const Texture *TextureCache::Solid(uint32_t rgb)
	{
		std::string key = "#" + std::to_string(rgb & 0xffffff);
		auto it = m_cache.find(key);
		if (it != m_cache.end())
			return it->second.get();
		auto start = std::chrono::steady_clock::now();
		Image image;
		image.width = image.height = 1;
		image.pixels = {0xff000000 | (rgb & 0xffffff)};
		return Keep(key, Build(image), start);
	}

	const Texture *TextureCache::GetLayered(const std::string &name, const std::string &layer, bool masked)
	{
		if (layer.empty())
			return Get(name, masked);
		std::string key = ToLower(name) + "+" + ToLower(layer) + (masked ? "|m" : "");
		auto it = m_cache.find(key);
		if (it != m_cache.end())
			return it->second.get();

		auto start = std::chrono::steady_clock::now();
		std::unique_ptr<Texture> texture;
		Image base, over;
		if (!Load(name, masked, base)) {
			m_missing.push_back(name);
		}
		else if (!Load(layer, false, over)) {
			m_missing.push_back(layer);
			texture = Make(base, masked);
		}
		else {
			// Both at the larger size (they share the UVs): the layer's color over the skin's by
			// the layer's alpha, keeping the skin's alpha.
			Image out;
			out.width = std::max(base.width, over.width);
			out.height = std::max(base.height, over.height);
			out.has_alpha = base.has_alpha;
			out.dxt = base.dxt && over.dxt ? 5 : 0; // both came as DXT: kept so (Build)
			out.pixels.resize(static_cast<size_t>(out.width) * out.height);
			for (int y = 0; y < out.height; ++y) {
				for (int x = 0; x < out.width; ++x) {
					uint32_t b = base.At(x * base.width / out.width, y * base.height / out.height);
					uint32_t l = over.At(x * over.width / out.width, y * over.height / out.height);
					uint32_t a = l >> 24;
					auto mix = [&](int shift) {
						uint32_t cb = (b >> shift) & 0xff, cl = (l >> shift) & 0xff;
						return ((cl * a + cb * (255 - a) + 127) / 255) << shift;
					};
					out.pixels[static_cast<size_t>(y) * out.width + x] = (b & 0xff000000) | mix(16) | mix(8) | mix(0);
				}
			}
			texture = Make(out, masked);
		}
		return Keep(key, std::move(texture), start);
	}

	const Texture *TextureCache::Keep(const std::string &key, std::unique_ptr<Texture> texture,
		std::chrono::steady_clock::time_point start)
	{
		const Texture *result = texture.get();
		if (texture)
			load_stats::textures_decoded.Add(load_stats::MicrosSince(start));
		m_cache.emplace(key, std::move(texture));
		return result;
	}

	void TextureCache::ForEach(const std::function<void(const Texture &)> &fn) const
	{
		for (const auto &[key, texture] : m_cache)
			if (texture)
				fn(*texture);
	}

	bool TextureCache::Exists(const std::string &name) const
	{
		for (const PfsArchive *archive : m_archives)
			if (archive->Contains(name))
				return true;
		return false;
	}

	namespace
	{
		// CDisplay::SetUserRender(0) (@004afb6e), from InitDDraw and StartWorldDisplay: what each
		// user-defined render method (0x80000000 | n) stands for, given to
		// t3dSetRenderContextUserDefinedRenderMethod for the render context's 0x2a of them. 0x1b..0x1d
		// aren't set (0). SetUserRender's 1 and 2 (everything flat or untextured) nothing calls.
		constexpr uint32_t UserRenderMethods[0x2a] = {
			0,          0x200557,   0x20054b,   0x57,       0x4b,       0x1280557,  0x124054b,
			0x2005d7,   0x5cb,      0x1240557,  0x12c0557,  0x13b0557,  0x507,      0x40000407,
			0x40000473, 0x41080407, 0x411b0407, 0x507,      0x507,      0x5d7,      0x200473,
			0x200473,   0x2004f3,   0x11b0507,  0x1080507,  0x587,      0,          0,
			0,          0,          0,          0x40000557, 0x4000054b, 0x40000057, 0x4000004b,
			0x41080557, 0x4104054b, 0x400005d7, 0x400005cb, 0x41040557, 0x410c0557, 0x411b0557,
		};
	}

	// A material's render method as eqgfx reads it (renderStaticMesh @10051cf0, renderPrimitive): a
	// user-defined one (bit 31) through SetUserRender's table first, the rest as they are. 0 is
	// never drawn; the low byte's 0x80 is masked; 0x1000000 blends at the 16ths in bits 16..19
	// (renderPrimitive's (n * 255) >> 4), with 0x100000 additive (one to one, so the alpha doesn't
	// count); the lighting in 0x1c, 4 a constant full intensity. A method that names a
	// user-defined one past the table's 0x2a (gequip's PIPE-MOUTH, 0x80000031) eqgfx reads from
	// past the table's end; it's drawn as a plain lit textured one here.
	// Bits 8..15 (no texture when 0) only count in eqgfx's software path, not the TnL one we follow:
	// what has a bitmap is drawn with it (MaterialInfo), as `powar`'s 0x53 tunnel walls and
	// `poinnovation`'s 0x80000004 POITMMCHN05 are, and what has none isn't. A skeleton's meshes do
	// go through the software one (renderSceneHierarchy @10044510, renderMeshTriangles @1004f0e0):
	// untextured, they're drawn in the material's pen, lit (Yelinak's teeth).
	MaterialInfo DescribeRenderMethod(uint32_t method)
	{
		MaterialInfo info;
		uint32_t bits = method;
		if (method & 0x80000000) {
			uint32_t index = method & 0x7fffffff;
			if (index >= std::size(UserRenderMethods))
				return info;
			bits = UserRenderMethods[index];
		}
		if (bits == 0) {
			info.visible = false; // collision boundaries
			return info;
		}
		info.textured = (bits & 0xff00) != 0;
		info.masked = (bits & 0x80) != 0;
		info.unlit = (bits & 0x1c) == 4;
		if (bits & 0x1000000) {
			if (bits & 0x100000) {
				// Black adds nothing, so its key color is left out as a masked texture's is.
				info.blend = Blend::Additive;
				info.masked = true;
			} else {
				info.blend = Blend::Translucent;
				info.opacity = static_cast<uint8_t>(((bits >> 16) & 0xf) * 255 >> 4);
			}
		} else if (info.masked)
			info.blend = Blend::Masked;
		return info;
	}
}
