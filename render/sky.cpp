#include "sky.h"

#include "sky_colors.h"

#include <algorithm>
#include <cmath>

namespace render
{
	bool SkyFiles::Open(const std::string &eq_dir, std::string &error)
	{
		std::vector<uint8_t> data;
		if (!archive.Open(eq_dir + "/sky.s3d", true) || !archive.Read("sky.wld", data) || !wld.Load(std::move(data))) {
			error = "Couldn't read sky.s3d";
			return false;
		}
		textures.AddArchive(&archive);
		opened = true;
		return true;
	}

	bool Sky::Load(const std::string &eq_dir, int type, std::string &error)
	{
		m_layers.clear();
		if (!m_files->opened && !m_files->Open(eq_dir, error))
			return false;
		const WldFile &wld = m_files->wld;
		TextureCache &textures = m_files->textures;

		std::vector<std::string> dome_materials;
		for (int number : {1, 3}) {
			WldMesh mesh;
			std::string name = "LAYER" + std::to_string(type) + std::to_string(number) + "_DMSPRITEDEF";
			if (!wld.ReadMesh(wld.Find(name), mesh))
				continue;
			// t3dInitSky (@10060990): each vertex's row in the colors by its height, 16 at the horizon
			// and under it, 0 from an eighth up.
			StaticMesh all;
			std::vector<int> heights;
			for (size_t i = 0; i < mesh.positions.size(); ++i) {
				Vertex v;
				// Scaled up so the dome sits well past the near plane.
				v.position = Vec3{mesh.positions[i].x, mesh.positions[i].y, mesh.positions[i].z} * 100.0f;
				v.u = mesh.uvs[i * 2];
				v.v = mesh.uvs[i * 2 + 1];
				all.vertices.push_back(v);
				heights.push_back(16 - std::clamp(static_cast<int>(std::lrint(mesh.positions[i].z * 128)), 0, 16));
			}
			all.radius = 100;
			// A mesh for each material: each drifts by itself.
			for (uint16_t m = 0; m < mesh.materials.size(); ++m) {
				const WldMaterial &source = mesh.materials[m];
				MaterialInfo info = DescribeRenderMethod(source.render_method);
				StaticMesh::Batch batch;
				batch.material.blend = info.blend;
				batch.material.opacity = info.opacity;
				batch.material.two_sided = true;
				for (const auto &texture : source.textures)
					if (const Texture *t = textures.Get(texture, info.masked))
						batch.frames.push_back(t);
				for (const auto &t : mesh.triangles)
					if (t.material == m)
						batch.indices.insert(batch.indices.end(), {t.v[0], t.v[1], t.v[2]});
				if (batch.indices.empty())
					continue;
				if (number == 1 && !batch.frames.empty() && info.blend == Blend::Opaque && m_layers.empty())
					m_horizon = batch.frames[0]->average & 0xffffff; // the dome's average color
				Layer layer;
				layer.number = number;
				layer.mesh = all;
				layer.heights = heights;
				for (const Vertex &v : all.vertices)
					layer.base_u.push_back(v.u);
				layer.mesh.batches.push_back(std::move(batch));
				// t3dInitSky's s3dSetMaterialDefUVShiftPerMs. A material both layers have keeps the
				// clouds' (set last), and moves on with each layer drawn (updateMeshAnimations).
				const double dome = type == 3 ? -0.000025 : -0.0000125, clouds = type == 1 || type == 3 ? -0.00005 : -0.000025;
				layer.drift = number == 1 ? dome : clouds;
				if (number == 1)
					dome_materials.push_back(source.name);
				else if (std::find(dome_materials.begin(), dome_materials.end(), source.name) != dome_materials.end()) {
					layer.shared = true;
					for (Layer &other : m_layers)
						if (other.number == 1 && other.material == source.name) {
							other.drift = clouds;
							other.shared = true;
						}
				}
				layer.material = source.name;
				m_layers.push_back(std::move(layer));
			}
		}
		if (m_layers.empty()) {
			error = "sky type " + std::to_string(type) + " not in sky.s3d";
			return false;
		}
		return true;
	}

	uint32_t Sky::Color(float period, int height)
	{
		// interpolateVertexColors (@10064460): between the period's color and the next one's.
		int p = static_cast<int>(period);
		float f = period - p;
		uint32_t from = SkyColors[p % 60][height], to = SkyColors[(p + 1) % 60][height], color = 0;
		for (int shift : {16, 8, 0}) {
			float a = static_cast<float>(from >> shift & 0xff), b = static_cast<float>(to >> shift & 0xff);
			color |= static_cast<uint32_t>(std::lrint(a + (b - a) * f)) << shift;
		}
		return color;
	}

	uint32_t Sky::HorizonColor(float period) const
	{
		uint32_t light = Color(period, 16), color = 0;
		for (int shift : {16, 8, 0})
			color |= (m_horizon >> shift & 0xff) * (light >> shift & 0xff) / 255 << shift;
		return color;
	}

	void Sky::Draw(Renderer &renderer, uint64_t now_ms, float period, bool dual)
	{
		uint32_t colors[17];
		for (int i = 0; i < 17; ++i)
			colors[i] = 0xff000000 | Color(period, i);
		for (Layer &layer : m_layers) {
			if (layer.number == 3 && !dual)
				continue;
			double rate = layer.drift * (layer.shared && dual ? 2 : 1);
			float drift = static_cast<float>(std::fmod(static_cast<double>(now_ms) * rate, 1.0));
			for (size_t v = 0; v < layer.mesh.vertices.size(); ++v) {
				layer.mesh.vertices[v].color = colors[layer.heights[v]];
				layer.mesh.vertices[v].u = layer.base_u[v] + drift;
			}
			DrawStaticMesh(renderer, layer.mesh, now_ms);
		}
	}
}
