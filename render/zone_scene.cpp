#include "zone_scene.h"

#include "skeleton.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <mutex>

namespace render
{
	namespace
	{
		Vec3 ToVec(const WldVec3 &v) { return {v.x, v.y, v.z}; }

		// strnicmp(name, prefix, strlen(prefix)) == 0
		bool StartsWithNoCase(const std::string &name, const char *prefix)
		{
			for (size_t i = 0; prefix[i]; ++i)
				if (i >= name.size() || std::toupper(static_cast<unsigned char>(name[i])) != std::toupper(static_cast<unsigned char>(prefix[i])))
					return false;
			return true;
		}

		uint32_t PackLight(float r, float g, float b)
		{
			auto channel = [](float c) { return static_cast<uint32_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f); };
			return (channel(r) << 16) | (channel(g) << 8) | channel(b);
		}

		// Where a triangle's top-down projection is under (x, y), the triangle's height there.
		bool HeightAt(const Vec3 &a, const Vec3 &b, const Vec3 &c, float x, float y, float &z)
		{
			// Barycentric coordinates of (x, y) in the triangle's top-down projection.
			float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
			if (std::fabs(d) < 1e-6f)
				return false;
			float l1 = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / d;
			float l2 = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / d;
			float l3 = 1 - l1 - l2;
			if (l1 < 0 || l2 < 0 || l3 < 0)
				return false;
			z = l1 * a.z + l2 * b.z + l3 * c.z;
			return true;
		}

		// Moller-Trumbore, both sides: how far along `d` from `from` the triangle is (t >= 0).
		bool RayHit(const Vec3 &from, const Vec3 &d, const Vec3 &a, const Vec3 &b, const Vec3 &c, float &t)
		{
			Vec3 e1 = b - a, e2 = c - a;
			Vec3 p = Cross(d, e2);
			float det = Dot(e1, p);
			if (std::fabs(det) < 1e-8f)
				return false;
			float inv = 1 / det;
			Vec3 s = from - a;
			float u = Dot(s, p) * inv;
			if (u < 0 || u > 1)
				return false;
			Vec3 q = Cross(s, e1);
			float v = Dot(d, q) * inv;
			if (v < 0 || u + v > 1)
				return false;
			t = Dot(e2, q) * inv;
			return t >= 0;
		}

		// A sphere of radius `r` swept from `p` along `d` (0..1) against a triangle, as
		// checkRayTriangleCollision @10004760 does: the first touch of the face, an edge or a corner,
		// and the unit normal from what it touches to the sphere's center. Only from the side it's
		// drawn from (the back face culling's plane): one whose plane the center is behind, or that
		// the move doesn't go against, isn't there at all. Already touching counts only when the
		// move goes further in, so a sphere can always slide or back away.
		bool SweepSphere(const Vec3 &p, const Vec3 &d, float r, const Vec3 &a, const Vec3 &b, const Vec3 &c, float &t_out,
			Vec3 &n_out)
		{
			Vec3 n = Cross(b - a, c - a);
			float n_length = Length(n);
			if (n_length < 1e-8f)
				return false;
			n = n * (1 / n_length);
			const Vec3 wound = n; // the winding's side, for the inside test
			n = n * -1.0f;        // the front's
			float dist = Dot(p - a, n);
			if (dist <= 0 || Dot(d, n) >= 0)
				return false;
			if (dist >= r + Length(d))
				return false; // never comes near the plane
			auto inside = [&](const Vec3 &q) {
				return Dot(Cross(b - a, q - a), wound) >= 0 && Dot(Cross(c - b, q - b), wound) >= 0 &&
				       Dot(Cross(a - c, q - c), wound) >= 0;
			};
			float dn = Dot(d, n);
			if (dist < r) {
				if (inside(p - n * dist)) {
					if (dn >= -1e-6f)
						return false;
					t_out = 0;
					n_out = n;
					return true;
				}
			}
			else if (dn < 0) {
				float t = (dist - r) / -dn;
				if (t <= 1 && inside(p + d * t - n * r)) {
					t_out = t;
					n_out = n;
					return true; // the face comes before its edges
				}
			}
			bool found = false;
			float best = 1;
			Vec3 best_n;
			auto keep = [&](float t, const Vec3 &touch) {
				Vec3 away = p + d * t - touch;
				float length = Length(away);
				if (length < 1e-6f)
					return;
				away = away * (1 / length);
				if (t == 0 && Dot(d, away) >= -1e-6f)
					return; // touching, but moving off it
				if (!found || t < best) {
					best = t;
					best_n = away;
					found = true;
				}
			};
			float dd = Dot(d, d);
			const Vec3 *corners[3] = {&a, &b, &c};
			for (int i = 0; i < 3; ++i) {
				// The edge: a cylinder about it, where the touch falls between its ends.
				const Vec3 &e0 = *corners[i], &e1 = *corners[(i + 1) % 3];
				Vec3 edge = e1 - e0, m = p - e0;
				float ee = Dot(edge, edge), ed = Dot(edge, d), em = Dot(edge, m);
				if (ee < 1e-8f)
					continue;
				float qa = ee * dd - ed * ed, qb = ee * Dot(m, d) - em * ed, qc = ee * (Dot(m, m) - r * r) - em * em;
				if (qc < 0) {
					float s = em / ee;
					if (s >= 0 && s <= 1)
						keep(0, e0 + edge * s);
				}
				else if (qa > 1e-8f) {
					float disc = qb * qb - qa * qc;
					if (disc >= 0) {
						float t = (-qb - std::sqrt(disc)) / qa;
						float s = (em + t * ed) / ee;
						if (t >= 0 && t <= 1 && s >= 0 && s <= 1)
							keep(t, e0 + edge * s);
					}
				}
				// The corner.
				float vb = Dot(m, d), vc = Dot(m, m) - r * r;
				if (vc < 0)
					keep(0, e0);
				else if (dd > 1e-8f) {
					float disc = vb * vb - dd * vc;
					if (disc >= 0) {
						float t = (-vb - std::sqrt(disc)) / dd;
						if (t >= 0 && t <= 1)
							keep(t, e0);
					}
				}
			}
			if (found) {
				t_out = best;
				n_out = best_n;
			}
			return found;
		}

		bool BoxesMeet(const Vec3 &low1, const Vec3 &high1, const Vec3 &low2, const Vec3 &high2)
		{
			return low1.x <= high2.x && low2.x <= high1.x && low1.y <= high2.y && low2.y <= high1.y && low1.z <= high2.z &&
			       low2.z <= high1.z;
		}

		// Placement rotations are in 512ths of a turn: [0] about z (heading), then y, then x. eqgfx turns
		// the second the other way (updateObjectTransformationMatrix @10047820: x goes to +sin of it in z).
		Quat PlacementRotation(const WldVec3 &rotation)
		{
			Quat z = AxisAngle({0, 0, 1}, HeadingToRadians(rotation.x));
			Quat y = AxisAngle({0, 1, 0}, -HeadingToRadians(rotation.y));
			Quat x = AxisAngle({1, 0, 0}, HeadingToRadians(rotation.z));
			return z * y * x;
		}
	}

	void DrawStaticMesh(Renderer &renderer, const StaticMesh &mesh, uint64_t now_ms, const StaticVertices *pool)
	{
		if (!renderer.SphereVisible(mesh.center, mesh.radius))
			return;
		bool first = true;
		for (const auto &batch : mesh.batches) {
			Material material = batch.material;
			if (!batch.frames.empty()) {
				size_t frame = batch.frames.size() > 1 && batch.frame_ms ? (now_ms / batch.frame_ms) % batch.frames.size() : 0;
				material.texture = batch.frames[frame];
			}
			if (pool)
				renderer.DrawStatic(*pool, mesh.first_vertex, mesh.vertex_count, batch.indices.data(), batch.indices.size(),
					material, !first);
			else
				renderer.Draw(mesh.vertices.data(), mesh.vertices.size(), batch.indices.data(), batch.indices.size(), material, !first);
			first = false;
		}
	}

	namespace
	{
		std::string UpperCase(std::string s)
		{
			for (char &c : s)
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			return s;
		}
	}

	const EquipmentMaterials::Entry *EquipmentMaterials::Find(const std::string &name) const
	{
		auto it = materials.find(UpperCase(name));
		return it == materials.end() ? nullptr : &it->second;
	}

	std::shared_ptr<const EquipmentMaterials> EquipmentMaterials::Of(const std::string &eq_dir)
	{
		static std::mutex mutex;
		static std::map<std::string, std::shared_ptr<const EquipmentMaterials>> known;
		std::lock_guard<std::mutex> lock(mutex);
		auto &result = known[eq_dir];
		if (result)
			return result;
		auto made = std::make_shared<EquipmentMaterials>();
		for (const char *name : {"gequip", "gequip8", "gequip2", "gequip5", "gequip4", "gequip3"}) { // InitWorld's order
			auto archive = std::make_unique<PfsArchive>();
			std::vector<uint8_t> data;
			WldFile wld;
			if (!archive->Open(eq_dir + "/" + name + ".s3d", true) || !archive->Read(std::string(name) + ".wld", data) ||
				!wld.Load(std::move(data)))
				continue;
			for (const auto &fragment : wld.Fragments()) {
				// The nameless "_MDF" ones are left to each file.
				if (fragment.type != 0x30 || fragment.name.empty() || fragment.name == "_MDF")
					continue;
				Entry entry;
				entry.archive = archive.get();
				if (wld.FindMaterial(fragment.name, entry.material))
					made->materials.emplace(UpperCase(fragment.name), std::move(entry));
			}
			made->archives.push_back(std::move(archive));
		}
		result = std::move(made);
		return result;
	}

	bool ZoneScene::Load(const std::string &eq_dir, const std::string &zone, std::string &error, const ZoneLighting &lighting)
	{
		m_equipment = EquipmentMaterials::Of(eq_dir);
		m_meshes.clear();
		m_vertices = {};
		m_regions = {};
		m_collision.clear();
		m_collision_exposure.clear();
		m_collision_clicked.clear();
		m_passable_clicked.clear();
		m_cell_start.clear();
		m_cell_triangles.clear();
		m_grid_w = m_grid_h = 0;
		m_warnings.clear();
		m_object_count = 0;
		m_objects.clear();
		m_animated.clear();
		m_animated_models.clear();
		m_animated_index.clear();
		m_emitters.clear();
		m_doors.clear();
		m_palettes.clear();
		m_lighting = lighting;
		auto progress = [this](float fraction) {
			if (m_load_progress)
				m_load_progress(fraction);
		};

		std::string base = eq_dir + "/" + zone;
		if (!m_zone_archive.Open(base + ".s3d", true)) {
			error = "Couldn't open " + base + ".s3d";
			return false;
		}
		std::vector<uint8_t> data;
		WldFile zone_wld, objects_wld, lights_wld;
		m_textures = TextureCache();
		m_object_sources.clear();
		if (!m_zone_archive.Read(zone + ".wld", data) || !zone_wld.Load(std::move(data))) {
			error = "Couldn't read " + zone + ".wld";
			return false;
		}
		m_lights.clear();
		if (m_zone_archive.Read("lights.wld", data) && lights_wld.Load(std::move(data)))
			m_lights = lights_wld.Lights();
		const std::vector<WldLight> &lights = m_lights;
		for (const std::string &name : {std::string("global_obj"), zone + "_obj2", zone + "_obj", zone + "_2_obj"}) {
			auto source = std::make_unique<ObjectSource>();
			if (!source->archive.Open(eq_dir + "/" + name + ".s3d", true))
				continue;
			if (!source->archive.Read(name + ".wld", data) || !source->wld.Load(std::move(data))) {
				m_warnings.push_back("couldn't read " + name + ".wld");
				continue;
			}
			m_textures.AddArchive(&source->archive);
			m_object_sources.push_back(std::move(source));
		}
		// eqgfx shares textures by name, the first loaded kept (T3D_LoadTextureResource), and the zone's
		// file comes last: qeytoqrg.s3d's tree70.bmp has none of qeytoqrg_obj's transparency.
		m_textures.AddArchive(&m_zone_archive);
		const bool have_objects = !m_object_sources.empty();

		WldMesh mesh;
		WldRegionMap region_map;
		if (zone_wld.ReadRegionMap(region_map))
			m_regions.Load(region_map);
		m_static_lights.clear();
		m_static_light_regions.clear();
		for (const auto &light : lights) {
			m_static_lights.push_back({ToVec(light.position), {light.r, light.g, light.b}, light.radius});
			m_static_light_regions.push_back(m_regions.RegionsTouched(ToVec(light.position), light.radius));
		}
		uint32_t constant = 0;
		zone_wld.ConstantAmbient(constant);
		m_constant_ambient = {((constant >> 16) & 0xff) / 256.0f, ((constant >> 8) & 0xff) / 256.0f, (constant & 0xff) / 256.0f};
		progress(0.1f);
		int fragments = static_cast<int>(zone_wld.Fragments().size()), meshes = 0, mesh_index = 0;
		for (int i = 0; i < fragments; ++i)
			meshes += zone_wld.Fragments()[i].type == 0x36 ? 1 : 0;
		for (int i = 0; i < fragments; ++i) {
			if (zone_wld.Fragments()[i].type != 0x36)
				continue;
			if (zone_wld.ReadMesh(i, mesh))
				AddMesh(mesh, Transform{}, true, lights, lighting, m_meshes, m_collision, m_collision_exposure, false, false);
			if (++mesh_index % 16 == 0)
				progress(0.1f + 0.5f * mesh_index / meshes);
		}
		progress(0.6f);

		if (have_objects && m_zone_archive.Read("objects.wld", data) && objects_wld.Load(std::move(data))) {
			std::map<std::string, int> unknown;
			std::map<std::string, float> radii; // each actor definition's bounding radius
			size_t placed = 0, placements = objects_wld.Placements().size();
			for (const auto &placement : objects_wld.Placements()) {
				if (placed++ % 64 == 0)
					progress(0.6f + 0.35f * placed / placements);
				int actor;
				const WldFile *models = FindObject(placement.actor, actor);
				if (!models) {
					++unknown[placement.actor];
					continue;
				}
				Transform transform;
				transform.rotation = PlacementRotation(placement.rotation);
				transform.translation = ToVec(placement.position);
				transform.scale = placement.scale;

				std::vector<ObjectMesh> meshes = ObjectMeshes(*models, actor);
				// The placement's vertex colors run through the meshes in turn.
				size_t vertices = 0;
				for (const auto &[m, on_bone] : meshes)
					vertices += m.positions.size();
				if (!placement.colors.empty() && placement.colors.size() == vertices) {
					size_t next = 0;
					for (auto &[m, on_bone] : meshes) {
						m.colors.assign(placement.colors.begin() + next, placement.colors.begin() + next + m.positions.size());
						next += m.positions.size();
					}
				}
				size_t first_mesh = m_meshes.size();
				// One that moves is drawn as it goes (DrawAnimated); it's solid where it rests.
				int skeleton_index = models->ActorSkeleton(actor);
				WldSkeleton skeleton;
				const bool skeletal = skeleton_index >= 0 && models->ReadSkeleton(skeleton_index, skeleton);
				const bool moves = Moves(*models, actor, meshes);
				std::vector<StaticMesh> rest;
				for (const auto &[m, on_bone] : meshes)
					AddMesh(m, transform, !skeletal || models->ActorCollides(actor), lights, lighting, moves ? rest : m_meshes,
						m_collision, m_collision_exposure, skeletal);
				++m_object_count;

				// SpriteCallBack's type for it: SetActorBoundingRadius(actor, 1, 0) is the definition's
				// bounding radius, each sprite's offset out plus its radius at the most (a mesh's
				// center and radius, a skeleton's bounding radius).
				auto known = radii.find(placement.actor);
				if (known == radii.end()) {
					float radius = 0;
					for (const auto &[m, on_bone] : meshes)
						if (!on_bone)
							radius = std::max(radius, Length(ToVec(m.center)) + m.radius);
					if (skeletal)
						radius = std::max(radius, skeleton.bounding_radius);
					known = radii.emplace(placement.actor, radius).first;
				}
				if (moves)
					AddAnimated(*models, actor, transform, known->second * transform.scale, rest,
						!placement.colors.empty() && placement.colors.size() == vertices, -1);
				// Its particle clouds, where its bones are: each frame, as the bones go, for one that moves
				// (poeartha's wandering dirt mounds, POEDMND500, carry their dust).
				if (skeletal)
					AddEmitters(*models, actor, transform, -1, moves ? static_cast<int>(m_animated.size()) - 1 : -1);
				for (size_t m = first_mesh; m < m_meshes.size(); ++m) {
					m_meshes[m].actor_position = transform.translation;
					m_meshes[m].actor_radius = known->second * transform.scale;
				}
				ZoneObject object;
				object.actor = placement.actor;
				object.position = transform.translation;
				object.scale = placement.scale;
				object.radius = known->second;
				object.heading = placement.rotation.x;
				if (StartsWithNoCase(placement.actor, "LADDER")) {
					object.type = 6;
					for (const auto &[m, on_bone] : meshes)
						for (const auto &t : m.triangles)
							for (int k = 0; k < 3; ++k)
								object.triangles.push_back(transform.Apply(ToVec(m.positions[t.v[k]])));
				}
				else if (StartsWithNoCase(placement.actor, "ISLANDPALM"))
					object.type = 8;
				else
					object.type = object.radius <= 80 ? 7 : 4;
				// calculateBoundingBox: the actor's first sprite's mesh, its vertices' least and most
				// (about its center), the 8 corners through the actor's transform.
				if ((placement.flags & 0x200) && (object.type == 7 || object.type == 8) &&
				    !skeletal && !meshes.empty() && !meshes[0].mesh.positions.empty()) {
					Vec3 low = ToVec(meshes[0].mesh.positions[0]), high = low;
					for (const auto &position : meshes[0].mesh.positions) {
						Vec3 v = ToVec(position);
						low = {std::min(low.x, v.x), std::min(low.y, v.y), std::min(low.z, v.z)};
						high = {std::max(high.x, v.x), std::max(high.y, v.y), std::max(high.z, v.z)};
					}
					for (int i = 0; i < 8; ++i)
						object.corners[i] = transform.Apply({i & 1 ? high.x : low.x, i & 2 ? high.y : low.y,
							i & 4 ? high.z : low.z});
					object.box = true;
				}
				m_objects.push_back(std::move(object));
			}
			for (const auto &[name, count] : unknown)
				m_warnings.push_back("object " + name + " not in " + zone + "'s object files (" + std::to_string(count) + "x)");
		}
		for (const auto &name : m_textures.Missing())
			m_warnings.push_back("missing texture " + name);

		// Every mesh's vertices in one array, which a GPU renderer keeps.
		for (auto &mesh : m_meshes) {
			mesh.first_vertex = m_vertices.vertices.size();
			mesh.vertex_count = mesh.vertices.size();
			m_vertices.vertices.insert(m_vertices.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
			mesh.vertices = {};
		}
		progress(0.95f);
		BuildGrid();
		progress(1.0f);
		return true;
	}

	void ZoneScene::BuildGrid()
	{
		if (m_collision.empty())
			return;
		float x0 = m_collision[0].x, y0 = m_collision[0].y, x1 = x0, y1 = y0;
		for (const Vec3 &v : m_collision) {
			x0 = std::min(x0, v.x);
			y0 = std::min(y0, v.y);
			x1 = std::max(x1, v.x);
			y1 = std::max(y1, v.y);
		}
		// 16-unit cells, coarser for zones that would need more than 1024 a side.
		m_cell_size = std::max({16.0f, (x1 - x0) / 1024, (y1 - y0) / 1024});
		m_grid_x = x0;
		m_grid_y = y0;
		m_grid_w = static_cast<int>((x1 - x0) / m_cell_size) + 1;
		m_grid_h = static_cast<int>((y1 - y0) / m_cell_size) + 1;

		// Count each cell's triangles, then fill the lists in triangle order.
		auto cells = [&](size_t t, int &cx0, int &cy0, int &cx1, int &cy1) {
			const Vec3 &a = m_collision[t * 3], &b = m_collision[t * 3 + 1], &c = m_collision[t * 3 + 2];
			cx0 = static_cast<int>((std::min({a.x, b.x, c.x}) - m_grid_x) / m_cell_size);
			cy0 = static_cast<int>((std::min({a.y, b.y, c.y}) - m_grid_y) / m_cell_size);
			cx1 = std::min(m_grid_w - 1, static_cast<int>((std::max({a.x, b.x, c.x}) - m_grid_x) / m_cell_size));
			cy1 = std::min(m_grid_h - 1, static_cast<int>((std::max({a.y, b.y, c.y}) - m_grid_y) / m_cell_size));
		};
		size_t triangles = m_collision.size() / 3;
		m_cell_start.assign(static_cast<size_t>(m_grid_w) * m_grid_h + 1, 0);
		for (size_t t = 0; t < triangles; ++t) {
			int cx0, cy0, cx1, cy1;
			cells(t, cx0, cy0, cx1, cy1);
			for (int cy = cy0; cy <= cy1; ++cy)
				for (int cx = cx0; cx <= cx1; ++cx)
					++m_cell_start[static_cast<size_t>(cy) * m_grid_w + cx + 1];
		}
		for (size_t i = 1; i < m_cell_start.size(); ++i)
			m_cell_start[i] += m_cell_start[i - 1];
		m_cell_triangles.resize(m_cell_start.back());
		std::vector<uint32_t> fill(m_cell_start.begin(), m_cell_start.end() - 1);
		for (size_t t = 0; t < triangles; ++t) {
			int cx0, cy0, cx1, cy1;
			cells(t, cx0, cy0, cx1, cy1);
			for (int cy = cy0; cy <= cy1; ++cy)
				for (int cx = cx0; cx <= cx1; ++cx)
					m_cell_triangles[fill[static_cast<size_t>(cy) * m_grid_w + cx]++] = static_cast<uint32_t>(t);
		}
	}

	void ZoneScene::Candidates(float x0, float y0, float x1, float y1, std::vector<uint32_t> &out) const
	{
		out.clear();
		if (m_grid_w == 0)
			return;
		int cx0 = std::max(0, static_cast<int>(std::floor((x0 - m_grid_x) / m_cell_size)));
		int cy0 = std::max(0, static_cast<int>(std::floor((y0 - m_grid_y) / m_cell_size)));
		int cx1 = std::min(m_grid_w - 1, static_cast<int>(std::floor((x1 - m_grid_x) / m_cell_size)));
		int cy1 = std::min(m_grid_h - 1, static_cast<int>(std::floor((y1 - m_grid_y) / m_cell_size)));
		if (cx0 > cx1 || cy0 > cy1)
			return;
		for (int cy = cy0; cy <= cy1; ++cy) {
			const uint32_t *begin = m_cell_triangles.data() + m_cell_start[static_cast<size_t>(cy) * m_grid_w + cx0];
			const uint32_t *end = m_cell_triangles.data() + m_cell_start[static_cast<size_t>(cy) * m_grid_w + cx1 + 1];
			out.insert(out.end(), begin, end);
		}
		// Cells share big triangles; test each once, in the zone's order (ties come out as before).
		if (cx0 != cx1 || cy0 != cy1) {
			std::sort(out.begin(), out.end());
			out.erase(std::unique(out.begin(), out.end()), out.end());
		}
	}

	const WldFile *ZoneScene::FindObject(const std::string &name, int &actor) const
	{
		for (const auto &source : m_object_sources) {
			actor = source->wld.Find(name);
			if (actor >= 0 && source->wld.Fragments()[actor].type == 0x14)
				return &source->wld;
		}
		actor = -1;
		return nullptr;
	}

	std::vector<ZoneScene::ObjectMesh> ZoneScene::ObjectMeshes(const WldFile &wld, int actor, bool posed) const
	{
		std::vector<ObjectMesh> meshes;
		WldMesh mesh;
		for (int index : wld.ActorMeshes(actor)) {
			if (wld.ReadMesh(index, mesh))
				meshes.push_back({mesh, false});
		}
		int skeleton_index = wld.ActorSkeleton(actor);
		WldSkeleton skeleton;
		if (skeleton_index >= 0 && wld.ReadSkeleton(skeleton_index, skeleton)) {
			auto bones = PoseSkeleton(skeleton, nullptr, 0);
			auto add = [&](bool on_bone) {
				if (posed)
					SkinMesh(mesh, bones);
				meshes.push_back({mesh, on_bone});
			};
			for (int index : skeleton.meshes)
				if (wld.ReadMesh(index, mesh))
					add(false);
			// What a bone carries itself, whole on that bone (checkRayCollisionWithHierarchicalObject's
			// second part, over the DAGs' own sprites): every part of the Kunark and Velious trees.
			for (size_t b = 0; b < skeleton.bones.size(); ++b) {
				if (skeleton.bones[b].mesh < 0 || !wld.ReadMesh(skeleton.bones[b].mesh, mesh))
					continue;
				mesh.pieces = {{static_cast<uint16_t>(mesh.positions.size()), static_cast<uint16_t>(b)}};
				add(true);
			}
		}
		return meshes;
	}

	std::vector<Transform> ZoneScene::AnimatedModel::Pose(uint64_t now_ms) const
	{
		// t3dUpdateAnimationCycle: each track by its own count and frame time. PoseSkeleton of the
		// tracks where they are now, as the bones' base pose.
		WldSkeleton at = skeleton;
		for (size_t b = 0; b < tracks.size(); ++b) {
			const Track &track = tracks[b];
			if (track.frames.size() < 2)
				continue;
			SkeletonAnimation cycle;
			cycle.frames = {track.frames};
			cycle.frame_ms = track.frame_ms;
			cycle.length = track.frames.size();
			at.bones[b].pose = PoseTrack(cycle, 0, now_ms);
		}
		return PoseSkeleton(at, nullptr, 0);
	}

	bool ZoneScene::Moves(const WldFile &wld, int actor, const std::vector<ObjectMesh> &meshes)
	{
		for (const auto &[mesh, on_bone] : meshes)
			if (!mesh.frames.empty())
				return true;
		int index = wld.ActorSkeleton(actor);
		WldSkeleton skeleton;
		if (index < 0 || !wld.ReadSkeleton(index, skeleton))
			return false;
		for (const auto &bone : skeleton.bones) {
			std::vector<WldBoneTransform> frames;
			uint32_t frame_ms;
			if (wld.ReadTrack(bone.track, frames, frame_ms) && frames.size() > 1)
				return true;
		}
		return false;
	}

	void ZoneScene::AddAnimated(const WldFile &wld, int actor, const Transform &transform, float radius,
		const std::vector<StaticMesh> &rest, bool colored, int door)
	{
		auto [found, added] = m_animated_index.try_emplace({&wld.Fragments()[actor], colored}, m_animated_models.size());
		if (added) {
			AnimatedModel model;
			int index = wld.ActorSkeleton(actor);
			if (index >= 0)
				wld.ReadSkeleton(index, model.skeleton);
			model.tracks.resize(model.skeleton.bones.size());
			for (size_t b = 0; b < model.tracks.size(); ++b)
				wld.ReadTrack(model.skeleton.bones[b].track, model.tracks[b].frames, model.tracks[b].frame_ms);
			uint64_t longest = 0;
			for (const auto &track : model.tracks)
				longest = std::max<uint64_t>(longest, track.frames.size() * std::max(track.frame_ms, 1u));
			size_t next = 0;
			for (auto &[mesh, on_bone] : ObjectMeshes(wld, actor, false)) {
				std::vector<uint16_t> bones;
				for (const auto &piece : mesh.pieces)
					bones.insert(bones.end(), piece.count, piece.bone);
				bones.resize(mesh.positions.size(), 0xffff); // on none: where the model is
				if (colored) // what decides AddMesh's parts, as it did for `rest`
					mesh.colors.assign(mesh.positions.size(), 0);
				std::vector<StaticMesh> parts;
				std::vector<Vec3> collision;
				std::vector<float> exposures;
				AddMesh(mesh, Transform{}, false, {}, m_lighting, parts, collision, exposures, !model.skeleton.bones.empty());
				for (StaticMesh &part : parts) {
					AnimatedModel::Part out;
					auto source = [&](size_t v) { return part.unlit ? part.sources[v] : v; };
					for (size_t v = 0; v < part.vertices.size(); ++v)
						out.bones.push_back(bones[source(v)]);
					for (const auto &frame : mesh.frames) {
						out.frames.emplace_back();
						for (size_t v = 0; v < part.vertices.size(); ++v)
							out.frames.back().push_back(ToVec(frame[source(v)]));
					}
					out.frame_ms = mesh.frame_ms;
					longest = std::max<uint64_t>(longest, mesh.frames.size() * std::max(mesh.frame_ms, 1u));
					out.first_color = next;
					next += part.vertices.size();
					part.details.clear();
					part.occluders.clear();
					out.mesh = std::move(part);
					model.parts.push_back(std::move(out));
				}
			}
			// How far it reaches over its longest track, a few looks along it.
			for (int look = 0; look < 16; ++look) {
				const uint64_t at = longest * look / 16;
				std::vector<Transform> pose = model.Pose(at);
				for (const auto &part : model.parts) {
					const std::vector<Vec3> *frame = part.Frame(at);
					for (size_t v = 0; v < part.bones.size(); ++v) {
						const Vec3 &p = frame ? (*frame)[v] : part.mesh.vertices[v].position;
						model.reach = std::max(model.reach, Length(part.bones[v] < pose.size() ? pose[part.bones[v]].Apply(p) : p));
					}
				}
			}
			m_animated_models.push_back(std::move(model));
		}
		AnimatedObject object;
		object.model = found->second;
		object.transform = transform;
		object.radius = radius;
		object.door = door;
		for (const StaticMesh &mesh : rest)
			for (const Vertex &vertex : mesh.vertices)
				object.colors.push_back(vertex.color);
		m_animated.push_back(std::move(object));
	}

	void ZoneScene::DrawAnimated(Renderer &renderer, uint64_t now_ms, const std::vector<PointLight> &lights, bool sun)
	{
		m_animated_drawn = 0;
		m_animated_visible.resize(m_animated_models.size());
		for (auto &list : m_animated_visible)
			list.clear();
		for (size_t i = 0; i < m_animated.size(); ++i) {
			AnimatedObject &object = m_animated[i];
			if (object.door >= 0) {
				if (m_doors[object.door].hidden)
					continue;
				object.transform = m_doors[object.door].placement;
			}
			const Vec3 &at = object.transform.translation;
			const float reach = m_animated_models[object.model].reach * object.transform.scale;
			if (!renderer.SphereVisible(at, reach) || !InView(at, reach) ||
				(m_dynamic_lod && OutsideLodDistance(renderer.CurrentCamera(), at,
				                      object.door >= 0 ? object.radius * object.transform.scale : object.radius)))
				continue;
			uint32_t mask = 0;
			for (size_t l = 0; l < lights.size() && l < Renderer::SceneLightLimit; ++l)
				if (Length(lights[l].position - at) < lights[l].radius + reach)
					mask |= 1u << l;
			m_animated_visible[object.model].push_back({mask, static_cast<uint32_t>(i)});
			++m_animated_drawn;
		}
		for (size_t m = 0; m < m_animated_models.size(); ++m) {
			auto &visible = m_animated_visible[m];
			if (visible.empty())
				continue;
			AnimatedModel &model = m_animated_models[m];
			std::vector<Transform> pose = model.Pose(now_ms);
			// Those the same lights reach go in one draw a material.
			std::sort(visible.begin(), visible.end());
			for (AnimatedModel::Part &part : model.parts) {
				const std::vector<Vertex> &from = part.mesh.vertices;
				const std::vector<Vec3> *frame = part.Frame(now_ms);
				part.positions.resize(from.size());
				part.normals.resize(from.size());
				for (size_t v = 0; v < from.size(); ++v) {
					const Transform bone = part.bones[v] < pose.size() ? pose[part.bones[v]] : Transform{};
					part.positions[v] = bone.Apply(frame ? (*frame)[v] : from[v].position);
					part.normals[v] = bone.ApplyDirection(from[v].normal);
				}
				for (size_t begin = 0, end; begin < visible.size(); begin = end) {
					end = begin + 1;
					while (end < visible.size() && (part.mesh.unlit || visible[end].first == visible[begin].first))
						++end;
					m_animated_vertices.clear();
					for (size_t i = begin; i < end; ++i) {
						const AnimatedObject &object = m_animated[visible[i].second];
						for (size_t v = 0; v < from.size(); ++v) {
							Vertex vertex = from[v];
							vertex.position = object.transform.Apply(part.positions[v]);
							vertex.normal = object.transform.ApplyDirection(part.normals[v]);
							vertex.color = object.colors[part.first_color + v];
							m_animated_vertices.push_back(vertex);
						}
					}
					renderer.SetDynamicLights(sun && !part.mesh.unlit, part.mesh.unlit ? 0 : visible[begin].first);
					bool first = true;
					for (const auto &batch : part.mesh.batches) {
						m_animated_indices.clear();
						for (size_t i = begin; i < end; ++i)
							for (uint32_t index : batch.indices)
								m_animated_indices.push_back(index + static_cast<uint32_t>((i - begin) * from.size()));
						Material material = batch.material;
						if (!batch.frames.empty())
							material.texture = batch.frames[batch.frame_ms ? (now_ms / batch.frame_ms) % batch.frames.size() : 0];
						renderer.Draw(m_animated_vertices.data(), m_animated_vertices.size(), m_animated_indices.data(),
							m_animated_indices.size(), material, !first);
						first = false;
					}
				}
			}
		}
	}

	void ZoneScene::AddEmitters(const WldFile &wld, int actor, const Transform &transform, int door, int animated)
	{
		int index = wld.ActorSkeleton(actor);
		WldSkeleton skeleton;
		if (index < 0 || !wld.ReadSkeleton(index, skeleton))
			return;
		std::vector<Transform> pose;
		for (size_t b = 0; b < skeleton.bones.size(); ++b) {
			Emitter emitter;
			if (skeleton.bones[b].particle_cloud < 0 ||
				!ReadCloudDef(wld, m_textures, skeleton.bones[b].particle_cloud, emitter.def))
				continue;
			if (pose.empty())
				pose = PoseSkeleton(skeleton, nullptr, 0);
			emitter.place = transform * pose[b];
			if (int parent = skeleton.bones[b].parent; (emitter.def.flags & ParticleCloudDef::ParentLocal) && parent >= 0) {
				emitter.place = transform * pose[parent];
				emitter.made = pose[parent].Within(pose[b]);
			}
			emitter.door = door;
			emitter.animated = animated;
			emitter.bone = static_cast<uint16_t>(b);
			emitter.parent = (emitter.def.flags & ParticleCloudDef::ParentLocal) ? skeleton.bones[b].parent : -1;
			emitter.base = transform;
			m_emitters.push_back(std::move(emitter));
		}
	}

	void ZoneScene::FollowBones(Emitter &emitter, uint64_t now_ms, std::map<size_t, std::vector<Transform>> &poses) const
	{
		if (emitter.animated < 0 || static_cast<size_t>(emitter.animated) >= m_animated.size())
			return;
		const size_t model = m_animated[emitter.animated].model;
		auto found = poses.find(model);
		if (found == poses.end())
			found = poses.emplace(model, m_animated_models[model].Pose(now_ms)).first;
		const std::vector<Transform> &pose = found->second;
		if (emitter.bone >= pose.size())
			return;
		if (emitter.parent >= 0 && static_cast<size_t>(emitter.parent) < pose.size()) {
			emitter.place = emitter.base * pose[emitter.parent];
			emitter.made = pose[emitter.parent].Within(pose[emitter.bone]);
		}
		else
			emitter.place = emitter.base * pose[emitter.bone];
	}

	bool ZoneScene::EmitterAt(size_t index, uint64_t now_ms, Vec3 &at)
	{
		if (index >= m_emitters.size())
			return false;
		Emitter &emitter = m_emitters[index];
		std::map<size_t, std::vector<Transform>> poses;
		FollowBones(emitter, now_ms, poses);
		const Transform place = emitter.door >= 0 ? m_doors[emitter.door].placement * emitter.place : emitter.place;
		at = place.Apply(emitter.made.translation);
		return true;
	}

	void ZoneScene::DrawParticles(Renderer &renderer, uint64_t now_ms, const Vec3 &ambient)
	{
		m_clouds_drawn = 0;
		static const ParticleCloud::Collide no_collision;
		constexpr uint64_t Forget = 5000; // out of view this long, it starts afresh
		const Vec3 camera = renderer.CurrentCamera().position;
		// The bones of the models that move, where they are now (DrawAnimated's pose), once a model.
		std::map<size_t, std::vector<Transform>> poses;
		for (Emitter &emitter : m_emitters) {
			if (emitter.door >= 0 && m_doors[emitter.door].hidden)
				continue;
			FollowBones(emitter, now_ms, poses);
			const Transform place = emitter.door >= 0 ? m_doors[emitter.door].placement * emitter.place : emitter.place;
			// How far its particles get: where they're made, and their speed and fall over their life.
			const float life = emitter.def.lifespan_ms / 1000.0f;
			const float reach = std::min(200.0f, (emitter.def.radius + emitter.def.size +
				std::fabs(emitter.def.speed) * Length(emitter.def.normal) * life +
				std::fabs(emitter.def.gravity) * life * life / 2) * std::max(place.scale, 1.0f) +
				Length(emitter.def.low) + Length(emitter.def.high));
			const Vec3 center = place.Apply(emitter.made.translation);
			if (!renderer.SphereVisible(center, reach) || !InView(center, reach)) {
				if (emitter.cloud && now_ms > emitter.drawn_ms + Forget)
					emitter.cloud.reset();
				continue;
			}
			if (!emitter.cloud)
				emitter.cloud = std::make_unique<ParticleCloud>(emitter.def, PCloudDensity(), nullptr, nullptr);
			emitter.drawn_ms = now_ms;
			emitter.cloud->SetEmitter(place, emitter.made);
			emitter.cloud->Update(now_ms, camera, no_collision);
			emitter.cloud->Draw(renderer, now_ms, 0, ambient);
			++m_clouds_drawn;
		}
	}

	bool ZoneObject::RayHit(const Vec3 &from, const Vec3 &direction, float max, float &distance) const
	{
		bool hit = false;
		distance = max;
		for (size_t i = 0; i + 2 < triangles.size(); i += 3) {
			// Moller-Trumbore.
			Vec3 e1 = triangles[i + 1] - triangles[i], e2 = triangles[i + 2] - triangles[i];
			Vec3 p = Cross(direction, e2);
			float det = Dot(e1, p);
			if (std::fabs(det) < 1e-8f)
				continue;
			float inv = 1 / det;
			Vec3 s = from - triangles[i];
			float u = Dot(s, p) * inv;
			if (u < 0 || u > 1)
				continue;
			Vec3 q = Cross(s, e1);
			float v = Dot(direction, q) * inv;
			if (v < 0 || u + v > 1)
				continue;
			float t = Dot(e2, q) * inv;
			if (t >= 0 && t < distance) {
				distance = t;
				hit = true;
			}
		}
		return hit;
	}

	void ZoneScene::AddMesh(const WldMesh &mesh, const Transform &transform, bool solid, const std::vector<WldLight> &lights,
		const ZoneLighting &lighting, std::vector<StaticMesh> &meshes, std::vector<Vec3> &collision, std::vector<float> &exposures,
		bool skeletal, bool object)
	{
		StaticMesh out;
		out.vertices.resize(mesh.positions.size());
		Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
		for (size_t i = 0; i < mesh.positions.size(); ++i) {
			Vertex &v = out.vertices[i];
			v.position = transform.Apply(ToVec(mesh.positions[i]));
			if (i < mesh.normals.size())
				v.normal = Normalize(transform.ApplyDirection(ToVec(mesh.normals[i])));
			v.u = mesh.uvs[i * 2];
			v.v = mesh.uvs[i * 2 + 1];
			low = {std::min(low.x, v.position.x), std::min(low.y, v.position.y), std::min(low.z, v.position.z)};
			high = {std::max(high.x, v.position.x), std::max(high.y, v.position.y), std::max(high.z, v.position.z)};

			// Flat ambient, the mesh's own (small, additive) vertex colors, and the point lights.
			// The colors' alpha is how much of the zone's ambient light reaches the vertex; it rides
			// along in the top byte for Renderer::SetVertexLight.
			// applyLightingToMesh adds the world's constant ambient to meshes without colors only.
			float r = lighting.ambient, g = lighting.ambient, b = lighting.ambient;
			uint32_t exposure = 0xff;
			if (mesh.colors.empty()) {
				r += m_constant_ambient.x;
				g += m_constant_ambient.y;
				b += m_constant_ambient.z;
			}
			else {
				uint32_t c = mesh.colors[i];
				r += ((c >> 16) & 0xff) / 255.0f;
				g += ((c >> 8) & 0xff) / 255.0f;
				b += (c & 0xff) / 255.0f;
				exposure = c >> 24;
			}
			for (const auto &light : lighting.point_lights ? lights : std::vector<WldLight>{}) {
				Vec3 d = ToVec(light.position) - v.position;
				float distance = Length(d);
				if (distance >= light.radius)
					continue;
				float attenuation = 1 - distance / light.radius;
				r += light.r * attenuation;
				g += light.g * attenuation;
				b += light.b * attenuation;
			}
			v.color = PackLight(r, g, b) | exposure << 24;
		}
		if (out.vertices.empty())
			return;
		out.center = (low + high) * 0.5f;
		out.low = low;
		out.high = high;
		for (const auto &v : out.vertices)
			out.radius = std::max(out.radius, Length(v.position - out.center));

		// Full bright materials (a constant intensity: fire, Justice's water) get copies of the
		// vertices, white and out of the ambient light's reach, as eqgfx's software path
		// (renderStaticMesh @10050e20) draws them. Not on a mesh with vertex colors: that path draws
		// one in its colors (0x40000000) whatever its material's lighting. (Its TnL path,
		// renderMeshElement, lights every material alike; ours keeps what the files ask for.)
		StaticMesh unlit;
		unlit.center = out.center;
		unlit.radius = out.radius;
		unlit.low = low;
		unlit.high = high;
		std::map<uint16_t, uint32_t> unlit_vertex;
		std::map<uint16_t, size_t> batch_of;
		// Which materials stop a click (@100084e0): the zone's when drawn and not blended, an object's
		// when drawn and not masked.
		std::vector<uint8_t> clicked;
		if (&collision == &m_collision)
			for (const WldMaterial &material : mesh.materials) {
				MaterialInfo info = DescribeRenderMethod(material.render_method);
				clicked.push_back(info.visible && (object ? info.blend != Blend::Masked
				                                          : info.blend == Blend::Opaque || info.blend == Blend::Masked));
			}
		for (const auto &t : mesh.triangles) {
			const bool stops_click = t.material < clicked.size() && clicked[t.material];
			if (stops_click && !object && (t.flags & 0x10))
				for (int k = 0; k < 3; ++k)
					m_passable_clicked.push_back(out.vertices[t.v[k]].position);
			if (solid && !(t.flags & 0x10)) {
				if (&collision == &m_collision)
					m_collision_clicked.push_back(stops_click);
				for (int k = 0; k < 3; ++k)
					collision.push_back(out.vertices[t.v[k]].position);
				// s3dGetActorScaledAmbient: the third of its vertices' alphas / 256, 1 without colors.
				float exposure = 1;
				if (!mesh.colors.empty()) {
					exposure = 0;
					for (int k = 0; k < 3; ++k)
						exposure += (out.vertices[t.v[k]].color >> 24) * (1.0f / 256) / 3;
				}
				exposures.push_back(exposure);
			}

			if (t.material >= mesh.materials.size())
				continue;
			const EquipmentMaterials::Entry *shared = m_equipment ? m_equipment->Find(mesh.materials[t.material].name) : nullptr;
			const WldMaterial &source = shared ? shared->material : mesh.materials[t.material];
			MaterialInfo info = DescribeRenderMethod(source.render_method);
			const bool pen = skeletal && source.textures.empty() && !info.textured;
			if (!info.visible || (source.textures.empty() && !pen))
				continue;
			bool full_bright = info.unlit && mesh.colors.empty();
			if (solid && !(t.flags & 0x10) && info.blend == Blend::Opaque && !info.masked)
				for (int k = 0; k < 3; ++k)
					out.occluders.push_back(out.vertices[t.v[k]].position);
			StaticMesh &target = full_bright ? unlit : out;
			auto found = batch_of.find(t.material);
			if (found == batch_of.end()) {
				StaticMesh::Batch batch;
				batch.material.blend = info.blend;
				batch.material.fog = info.blend != Blend::Additive; // flushSpecialEffects @1006d820
				batch.material.opacity = info.opacity;
				// Both sides only when the material says so (its 0x30 flags' bit 1), blended or not, as
				// eqgfx's back face culling goes: the water and railings that should show from both
				// sides come as two faces back to back.
				batch.material.two_sided = source.two_sided;
				batch.frame_ms = source.frame_ms;
				for (const auto &name : source.textures)
					if (const Texture *texture = m_textures.Get(name, info.masked, shared ? shared->archive : nullptr))
						batch.frames.push_back(texture);
				if (pen)
					batch.frames.push_back(m_textures.Solid(source.pen));
				found = batch_of.emplace(t.material, target.batches.size()).first;
				target.batches.push_back(std::move(batch));
			}
			if (!full_bright && (!source.detail.empty() || !source.palette.empty()))
				AddDetails(source, t.v, out);
			auto &indices = target.batches[found->second].indices;
			for (int k = 0; k < 3; ++k) {
				if (!full_bright) {
					indices.push_back(t.v[k]);
					continue;
				}
				auto copy = unlit_vertex.find(t.v[k]);
				if (copy == unlit_vertex.end()) {
					copy = unlit_vertex.emplace(t.v[k], static_cast<uint32_t>(unlit.vertices.size())).first;
					Vertex v = out.vertices[t.v[k]];
					v.color = 0x00ffffff;
					unlit.vertices.push_back(v);
					unlit.sources.push_back(t.v[k]);
				}
				indices.push_back(copy->second);
			}
		}
		if (!out.batches.empty())
			meshes.push_back(std::move(out));
		else
			unlit.occluders = std::move(out.occluders);
		if (!unlit.batches.empty()) {
			unlit.unlit = true;
			meshes.push_back(std::move(unlit));
		}
	}

	void ZoneScene::Draw(Renderer &renderer, uint64_t now_ms, const std::vector<PointLight> &lights, bool sun)
	{
		// Umbra's resolveVisibility: the meshes in view nearest first, each hidden when the
		// occluders written before it cover it, or else writing its own. They're drawn after, in
		// their usual order.
		m_hidden.assign(m_meshes.size(), 0);
		m_order.clear();
		m_meshes_in_view = m_meshes_hidden = 0;
		m_occlusion_ready = m_occlusion_culling;
		if (m_occlusion_culling) {
			const Vec3 &eye = renderer.CurrentCamera().position;
			float aspect = renderer.Height() > 0 ? static_cast<float>(renderer.Width()) / renderer.Height() : 1;
			m_occlusion.Begin(renderer.CurrentCamera(), aspect);
			for (size_t i = 0; i < m_meshes.size(); ++i) {
				const StaticMesh &mesh = m_meshes[i];
				if (!renderer.SphereVisible(mesh.center, mesh.radius))
					continue;
				Vec3 nearest{std::clamp(eye.x, mesh.low.x, mesh.high.x), std::clamp(eye.y, mesh.low.y, mesh.high.y),
					std::clamp(eye.z, mesh.low.z, mesh.high.z)};
				m_order.push_back({Length(nearest - eye), static_cast<uint32_t>(i)});
			}
			std::sort(m_order.begin(), m_order.end());
			for (const auto &[distance, i] : m_order) {
				const StaticMesh &mesh = m_meshes[i];
				if (!m_occlusion.BoxVisible(mesh.low, mesh.high)) {
					m_hidden[i] = 1;
					++m_meshes_hidden;
					continue;
				}
				m_occlusion.Write(mesh.occluders.data(), mesh.occluders.size() / 3);
			}
			m_meshes_in_view = m_order.size();
		}

		// renderSprite's isSpriteOutsideViewingDistance with Level of Detail on: a placed object
		// small for how far along the view it is isn't drawn.
		if (m_dynamic_lod)
			for (size_t m = 0; m < m_meshes.size(); ++m)
				if (!m_hidden[m] && m_meshes[m].actor_radius >= 0 &&
				    OutsideLodDistance(renderer.CurrentCamera(), m_meshes[m].actor_position, m_meshes[m].actor_radius))
					m_hidden[m] = 2;

		// A light reaches a mesh when their spheres meet (the client: when its sphere reaches
		// the mesh's region).
		uint32_t set = ~0u;
		for (size_t m = 0; m < m_meshes.size(); ++m) {
			if (m_hidden[m])
				continue;
			const StaticMesh &mesh = m_meshes[m];
			uint32_t mask = 0;
			if (!mesh.unlit)
				for (size_t i = 0; i < lights.size() && i < Renderer::SceneLightLimit; ++i)
					if (Length(lights[i].position - mesh.center) < lights[i].radius + mesh.radius)
						mask |= 1u << i;
			uint32_t state = mask | (sun && !mesh.unlit ? 1u << 31 : 0);
			if (state != set) {
				renderer.SetDynamicLights(sun && !mesh.unlit, mask);
				set = state;
			}
			DrawStaticMesh(renderer, mesh, now_ms, &m_vertices);
		}
		DrawAnimated(renderer, now_ms, lights, sun);
		DrawDoors(renderer, now_ms, lights, sun);
		DrawDetails(renderer, lights, sun);
		renderer.SetDynamicLights(false, 0);
	}

	void ZoneScene::AddDetails(const WldMaterial &material, const uint16_t (&v)[3], StaticMesh &mesh)
	{
		constexpr float DetailFade = 600, PaletteFade = 400; // renderMeshElement's
		auto add = [&](const std::string &name, float scale, float fade, uint8_t at) {
			const Texture *texture = name.empty() ? nullptr : m_textures.Get(name, false);
			if (texture && scale > 0)
				mesh.details.push_back({{v[0], v[1], v[2]}, texture, scale, fade, at});
		};
		if (!material.detail.empty()) {
			add(material.detail, static_cast<float>(material.detail_tile), DetailFade, 7);
			return;
		}
		auto [it, added] = m_palettes.try_emplace(material.palette);
		DetailPalette &palette = it->second;
		std::vector<uint8_t> file;
		if (added && m_zone_archive.Read(material.palette, file))
			ReadBmpIndices(file, palette.width, palette.height, palette.indices);
		if (palette.indices.empty())
			return;
		// The palette's entry at each vertex, its texture coordinates around (the same u and v as the
		// base texture's); then a triangle for each entry, whole where it's at all three.
		uint8_t entry[3];
		for (int k = 0; k < 3; ++k) {
			const Vertex &vertex = mesh.vertices[v[k]];
			uint32_t y = static_cast<uint32_t>(static_cast<int64_t>(vertex.v * palette.height)) % palette.height;
			uint32_t x = static_cast<uint32_t>(static_cast<int64_t>(vertex.u * palette.width)) % palette.width;
			entry[k] = palette.indices[static_cast<size_t>(y) * palette.width + x];
		}
		auto add_entry = [&](uint8_t e, uint8_t at) {
			if (e < material.palette_entries.size())
				add(material.palette_entries[e].texture, (material.palette_entries[e].tile & 0xff) * 18.0f, PaletteFade, at);
		};
		add_entry(entry[0], static_cast<uint8_t>(1 | (entry[1] == entry[0] ? 2 : 0) | (entry[2] == entry[0] ? 4 : 0)));
		if (entry[1] != entry[0])
			add_entry(entry[1], static_cast<uint8_t>(2 | (entry[2] == entry[1] ? 4 : 0)));
		if (entry[2] != entry[0] && entry[2] != entry[1])
			add_entry(entry[2], 4);
	}

	void ZoneScene::DrawDetails(Renderer &renderer, const std::vector<PointLight> &lights, bool sun) const
	{
		m_details_drawn = 0;
		if (!m_details)
			return;
		const Camera &camera = renderer.CurrentCamera();
		const Vec3 &eye = camera.position;
		const float fog = camera.fog ? camera.fog_end - 10 : 1e9f;
		constexpr float Farthest = 600;
		for (auto &[texture, vertices] : m_detail_vertices)
			vertices.clear();
		for (size_t m = 0; m < m_meshes.size(); ++m) {
			const StaticMesh &mesh = m_meshes[m];
			if (mesh.details.empty() || m_hidden[m])
				continue;
			float out_x = std::max({mesh.low.x - eye.x, eye.x - mesh.high.x, 0.0f});
			float out_y = std::max({mesh.low.y - eye.y, eye.y - mesh.high.y, 0.0f});
			if (out_x + out_y >= std::min(Farthest, fog) || !renderer.SphereVisible(mesh.center, mesh.radius))
				continue;
			// Lit as the mesh itself is.
			uint32_t mask = 0;
			for (size_t i = 0; i < lights.size() && i < Renderer::SceneLightLimit; ++i)
				if (Length(lights[i].position - mesh.center) < lights[i].radius + mesh.radius)
					mask |= 1u << i;
			renderer.SetDynamicLights(sun, mask);
			const Vertex *vertices = m_vertices.vertices.data() + mesh.first_vertex;
			constexpr uint32_t Unlit = 0xff000000;
			m_detail_lit.assign(mesh.vertex_count, Unlit);
			for (const StaticMesh::Detail &detail : mesh.details) {
				// renderMeshElement: 1 less the distance along x and y together over the fade (or the fog's
				// end less 10), of 255, 160 at most.
				float fade = std::min(detail.fade, fog);
				uint32_t alpha[3];
				for (int k = 0; k < 3; ++k) {
					const Vec3 &at = vertices[detail.v[k]].position;
					float distance = std::fabs(at.x - eye.x) + std::fabs(at.y - eye.y);
					alpha[k] = (detail.at & (1 << k)) && distance < fade
					               ? std::min(static_cast<uint32_t>((1 - distance / fade) * 255), 160u) : 0;
				}
				if ((alpha[0] | alpha[1] | alpha[2]) == 0)
					continue;
				std::vector<Vertex> &to = m_detail_vertices[detail.texture];
				float u0 = 1e30f, v0 = 1e30f;
				for (uint32_t index : detail.v) {
					u0 = std::min(u0, vertices[index].u * detail.scale);
					v0 = std::min(v0, vertices[index].v * detail.scale);
				}
				for (int k = 0; k < 3; ++k) {
					Vertex vertex = vertices[detail.v[k]];
					uint32_t &lit = m_detail_lit[detail.v[k]];
					if (lit == Unlit)
						lit = renderer.LitColor(vertex);
					vertex.u = vertex.u * detail.scale - std::floor(u0);
					vertex.v = vertex.v * detail.scale - std::floor(v0);
					vertex.color = lit | alpha[k] << 24;
					to.push_back(vertex);
				}
				++m_details_drawn;
			}
		}
		for (const auto &[texture, vertices] : m_detail_vertices) {
			if (vertices.empty())
				continue;
			while (m_detail_indices.size() < vertices.size())
				m_detail_indices.push_back(static_cast<uint32_t>(m_detail_indices.size()));
			Material material;
			material.texture = texture;
			material.blend = Blend::Detail;
			renderer.Draw(vertices.data(), vertices.size(), m_detail_indices.data(), vertices.size(), material);
		}
	}

	bool ZoneScene::InView(const Vec3 &center, float radius) const
	{
		Vec3 r{radius, radius, radius};
		return !m_occlusion_ready || m_occlusion.BoxVisible(center - r, center + r);
	}

	bool ZoneScene::FloorBelow(const Vec3 &from, float depth, float &floor_z, float *exposure, uint16_t *actor,
		bool actors, Vec3 *normal) const
	{
		thread_local std::vector<uint32_t> nearby;
		Candidates(from.x, from.y, from.x, from.y, nearby);
		bool found = false;
		uint16_t on = 0, testing = 0;
		auto test = [&](const Vec3 *triangle, float triangle_exposure) {
			float z;
			if (Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]).z >= 0)
				return; // its back: SweepSphere
			if (HeightAt(triangle[0], triangle[1], triangle[2], from.x, from.y, z) && z <= from.z + 0.01f &&
				z >= from.z - depth && (!found || z > floor_z)) {
				floor_z = z;
				found = true;
				on = testing;
				if (exposure)
					*exposure = triangle_exposure;
				if (normal) {
					Vec3 n = Cross(triangle[1] - triangle[0], triangle[2] - triangle[0]);
					float length = Length(n);
					n = length > 0 ? n * (1 / length) : Vec3{0, 0, 1};
					*normal = n.z < 0 ? n * -1.0f : n;
				}
			}
		};
		for (uint32_t t : nearby)
			test(&m_collision[t * 3], t < m_collision_exposure.size() ? m_collision_exposure[t] : 1);
		Vec3 low{from.x, from.y, from.z - depth}, high{from.x, from.y, from.z + 0.01f};
		for (const Door &door : m_doors) {
			if (!door.floor || !BoxesMeet(low, high, door.low, door.high))
				continue;
			for (size_t t = 0; t * 3 < door.placed_collision.size(); ++t)
				test(&door.placed_collision[t * 3], t < door.exposure.size() ? door.exposure[t] : 1);
		}
		if (!exposure)
			for (const auto &[id, shape] : m_item_shapes)
				if (BoxesMeet(low, high, shape.low, shape.high))
					for (size_t t = 0; t * 3 + 2 < shape.triangles.size(); ++t)
						test(&shape.triangles[t * 3], 1);
		for (const auto &[id, shape] : m_actor_shapes) {
			if (!actors || !BoxesMeet(low, high, shape.low, shape.high))
				continue;
			testing = id;
			for (size_t t = 0; t * 3 + 2 < shape.triangles.size(); ++t)
				test(&shape.triangles[t * 3], 1);
		}
		if (actor)
			*actor = found ? on : 0;
		return found;
	}

	void ZoneScene::SetActor(uint16_t id, std::vector<Vec3> triangles)
	{
		m_actor_shapes[id] = Shape(std::move(triangles));
	}

	void ZoneScene::SetGroundItem(uint32_t id, std::vector<Vec3> triangles)
	{
		m_item_shapes[id] = Shape(std::move(triangles));
	}

	ZoneScene::ActorShape ZoneScene::Shape(std::vector<Vec3> triangles)
	{
		ActorShape shape;
		shape.low = {1e30f, 1e30f, 1e30f};
		shape.high = {-1e30f, -1e30f, -1e30f};
		for (const Vec3 &p : triangles) {
			shape.low = {std::min(shape.low.x, p.x), std::min(shape.low.y, p.y), std::min(shape.low.z, p.z)};
			shape.high = {std::max(shape.high.x, p.x), std::max(shape.high.y, p.y), std::max(shape.high.z, p.z)};
		}
		shape.triangles = std::move(triangles);
		return shape;
	}

	bool ZoneScene::SegmentHit(const Vec3 &from, const Vec3 &to, float &fraction, Vec3 *normal, bool doors) const
	{
		// Moller-Trumbore against the solid triangles near the segment, both sides.
		Vec3 d = to - from;
		Vec3 low{std::min(from.x, to.x), std::min(from.y, to.y), std::min(from.z, to.z)};
		Vec3 high{std::max(from.x, to.x), std::max(from.y, to.y), std::max(from.z, to.z)};
		thread_local std::vector<uint32_t> nearby;
		Candidates(low.x, low.y, high.x, high.y, nearby);
		bool found = false;
		fraction = 1;
		auto test = [&](const Vec3 *triangle) {
			const Vec3 &a = triangle[0], &b = triangle[1], &c = triangle[2];
			if (std::max({a.x, b.x, c.x}) < low.x || std::min({a.x, b.x, c.x}) > high.x || std::max({a.y, b.y, c.y}) < low.y ||
				std::min({a.y, b.y, c.y}) > high.y || std::max({a.z, b.z, c.z}) < low.z || std::min({a.z, b.z, c.z}) > high.z)
				return;
			float t;
			if (RayHit(from, d, a, b, c, t) && t < fraction) {
				fraction = t;
				found = true;
				if (normal) {
					*normal = Normalize(Cross(b - a, c - a));
					if (Dot(*normal, d) > 0)
						*normal = *normal * -1.0f;
				}
			}
		};
		for (uint32_t triangle : nearby)
			test(&m_collision[triangle * 3]);
		if (doors) {
			for (const Door &door : m_doors) {
				if (door.hidden || !BoxesMeet(low, high, door.low, door.high))
					continue;
				for (size_t t = 0; t * 3 < door.placed_collision.size(); ++t)
					test(&door.placed_collision[t * 3]);
			}
			for (const auto &[id, shape] : m_item_shapes)
				if (BoxesMeet(low, high, shape.low, shape.high))
					for (size_t t = 0; t * 3 + 2 < shape.triangles.size(); ++t)
						test(&shape.triangles[t * 3]);
		}
		return found;
	}

	bool ZoneScene::ClickStopped(const Vec3 &from, const Vec3 &to, float &fraction) const
	{
		Vec3 d = to - from;
		thread_local std::vector<uint32_t> nearby;
		Candidates(std::min(from.x, to.x), std::min(from.y, to.y), std::max(from.x, to.x), std::max(from.y, to.y), nearby);
		bool found = false;
		fraction = 1;
		auto test = [&](const Vec3 *triangle) {
			float t;
			if (RayHit(from, d, triangle[0], triangle[1], triangle[2], t) && t < fraction) {
				fraction = t;
				found = true;
			}
		};
		for (uint32_t triangle : nearby)
			if (m_collision_clicked[triangle])
				test(&m_collision[triangle * 3]);
		for (size_t i = 0; i + 2 < m_passable_clicked.size(); i += 3)
			test(&m_passable_clicked[i]);
		return found;
	}

	bool ZoneScene::SphereHit(const Vec3 &from, const Vec3 &to, float radius, float &fraction, Vec3 *normal, bool doors,
		uint16_t *actor, bool player_floor) const
	{
		uint16_t touched = 0, testing = 0;
		Vec3 d = to - from;
		Vec3 r{radius, radius, radius};
		Vec3 low = Vec3{std::min(from.x, to.x), std::min(from.y, to.y), std::min(from.z, to.z)} - r;
		Vec3 high = Vec3{std::max(from.x, to.x), std::max(from.y, to.y), std::max(from.z, to.z)} + r;
		thread_local std::vector<uint32_t> nearby;
		Candidates(low.x, low.y, high.x, high.y, nearby);
		bool found = false;
		fraction = 1;
		auto test = [&](const Vec3 *triangle) {
			const Vec3 &a = triangle[0], &b = triangle[1], &c = triangle[2];
			if (std::max({a.x, b.x, c.x}) < low.x || std::min({a.x, b.x, c.x}) > high.x || std::max({a.y, b.y, c.y}) < low.y ||
				std::min({a.y, b.y, c.y}) > high.y || std::max({a.z, b.z, c.z}) < low.z || std::min({a.z, b.z, c.z}) > high.z)
				return;
			float t;
			Vec3 n;
			if (SweepSphere(from, d, radius, a, b, c, t, n) && (!found || t < fraction)) {
				fraction = t;
				found = true;
				touched = testing;
				if (normal)
					*normal = n;
			}
		};
		for (uint32_t triangle : nearby)
			test(&m_collision[triangle * 3]);
		if (doors) {
			for (const Door &door : m_doors) {
				if (door.hidden || (player_floor && !door.player_floor) || !BoxesMeet(low, high, door.low, door.high))
					continue;
				for (size_t t = 0; t * 3 < door.placed_collision.size(); ++t)
					test(&door.placed_collision[t * 3]);
			}
			for (const auto &[id, shape] : m_item_shapes)
				if (BoxesMeet(low, high, shape.low, shape.high))
					for (size_t t = 0; t * 3 + 2 < shape.triangles.size(); ++t)
						test(&shape.triangles[t * 3]);
			for (const auto &[id, shape] : m_actor_shapes) {
				if (!BoxesMeet(low, high, shape.low, shape.high))
					continue;
				testing = id;
				for (size_t t = 0; t * 3 + 2 < shape.triangles.size(); ++t)
					test(&shape.triangles[t * 3]);
			}
		}
		if (actor)
			*actor = found ? touched : 0;
		return found;
	}

	int ZoneScene::AddDoor(const std::string &name, const Transform &placement, bool hidden)
	{
		int actor;
		const WldFile *models = FindObject(name + "_ACTORDEF", actor);
		if (!models)
			return -1;
		// Lit like an object where it stands now, then taken back into its own space to move.
		Door door;
		const std::vector<ObjectMesh> meshes = ObjectMeshes(*models, actor);
		door.moves = Moves(*models, actor, meshes);
		for (const auto &[mesh, on_bone] : meshes) {
			AddMesh(mesh, placement, true, m_lights, m_lighting, door.meshes, door.collision, door.exposure,
				models->ActorSkeleton(actor) >= 0);
			door.radius = std::max(door.radius, mesh.radius);
		}
		if (door.meshes.empty())
			return -1;
		Quat inverse{placement.rotation.w, -placement.rotation.x, -placement.rotation.y, -placement.rotation.z};
		float shrink = placement.scale != 0 ? 1 / placement.scale : 1;
		auto local = [&](const Vec3 &p) { return inverse.Rotate(p - placement.translation) * shrink; };
		for (auto &mesh : door.meshes) {
			for (auto &v : mesh.vertices) {
				v.position = local(v.position);
				v.normal = inverse.Rotate(v.normal);
			}
			for (const auto &batch : mesh.batches)
				for (uint32_t index : batch.indices)
					door.triangles.push_back(mesh.vertices[index].position);
			mesh.occluders.clear();
		}
		for (auto &p : door.collision)
			p = local(p);
		door.placed = door.meshes;
		door.hidden = hidden;
		door.floor = !hidden;
		m_doors.push_back(std::move(door));
		int index = static_cast<int>(m_doors.size()) - 1;
		if (m_doors[index].moves)
			AddAnimated(*models, actor, placement, m_doors[index].radius, m_doors[index].meshes, false, index);
		AddEmitters(*models, actor, Transform{}, index, m_doors[index].moves ? static_cast<int>(m_animated.size()) - 1 : -1);
		PlaceDoor(index, placement);
		return index;
	}

	void ZoneScene::PlaceDoor(int index, const Transform &placement)
	{
		if (index < 0 || index >= static_cast<int>(m_doors.size()))
			return;
		Door &door = m_doors[index];
		door.placement = placement;
		auto grow = [](Vec3 &low, Vec3 &high, const Vec3 &p) {
			low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
			high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
		};
		Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};
		for (size_t m = 0; m < door.meshes.size(); ++m) {
			const StaticMesh &from = door.meshes[m];
			StaticMesh &to = door.placed[m];
			to.low = {1e30f, 1e30f, 1e30f};
			to.high = {-1e30f, -1e30f, -1e30f};
			for (size_t i = 0; i < from.vertices.size(); ++i) {
				to.vertices[i].position = placement.Apply(from.vertices[i].position);
				to.vertices[i].normal = placement.ApplyDirection(from.vertices[i].normal);
				grow(to.low, to.high, to.vertices[i].position);
			}
			to.center = (to.low + to.high) * 0.5f;
			to.radius = Length(to.high - to.low) * 0.5f;
			grow(low, high, to.low);
			grow(low, high, to.high);
		}
		door.placed_collision.resize(door.collision.size());
		for (size_t i = 0; i < door.collision.size(); ++i) {
			door.placed_collision[i] = placement.Apply(door.collision[i]);
			grow(low, high, door.placed_collision[i]);
		}
		door.placed_triangles.resize(door.triangles.size());
		for (size_t i = 0; i < door.triangles.size(); ++i)
			door.placed_triangles[i] = placement.Apply(door.triangles[i]);
		door.low = low;
		door.high = high;
		door.center = (low + high) * 0.5f;
		door.placed_radius = Length(high - low) * 0.5f;
	}

	float ZoneScene::DoorRadius(int index) const
	{
		if (index < 0 || index >= static_cast<int>(m_doors.size()))
			return 0;
		return m_doors[index].radius * m_doors[index].placement.scale;
	}

	void ZoneScene::SetDoorFloor(int index, bool floor)
	{
		if (index >= 0 && index < static_cast<int>(m_doors.size()))
			m_doors[index].floor = floor;
	}

	void ZoneScene::SetDoorPlayerFloor(int index, bool floor)
	{
		if (index >= 0 && index < static_cast<int>(m_doors.size()))
			m_doors[index].player_floor = floor;
	}

	void ZoneScene::DoorsUnder(const Vec3 &from, float depth, std::vector<std::pair<int, float>> &out) const
	{
		out.clear();
		Vec3 low{from.x, from.y, from.z - depth}, high{from.x, from.y, from.z + 0.01f};
		for (size_t i = 0; i < m_doors.size(); ++i) {
			const Door &door = m_doors[i];
			if (!BoxesMeet(low, high, door.low, door.high))
				continue;
			bool found = false;
			float best = 0;
			for (const auto *list : {&door.placed_collision, &door.placed_triangles})
				for (size_t t = 0; t + 2 < list->size(); t += 3) {
					float z;
					if (HeightAt((*list)[t], (*list)[t + 1], (*list)[t + 2], from.x, from.y, z) && z <= from.z + 0.01f &&
						z >= from.z - depth && (!found || z > best)) {
						best = z;
						found = true;
					}
				}
			if (found)
				out.emplace_back(static_cast<int>(i), best);
		}
	}

	int ZoneScene::DoorHit(const Vec3 &from, const Vec3 &direction, float range, float &distance) const
	{
		int best = -1;
		distance = range;
		for (size_t i = 0; i < m_doors.size(); ++i) {
			const Door &door = m_doors[i];
			if (door.hidden)
				continue;
			// Past the sphere around it, or behind us: missed.
			Vec3 to_center = door.center - from;
			float along = Dot(to_center, direction);
			if (along < -door.placed_radius || Length(to_center - direction * along) > door.placed_radius)
				continue;
			const auto &triangles = door.placed_triangles;
			for (size_t t = 0; t + 2 < triangles.size(); t += 3) {
				float hit;
				if (RayHit(from, direction, triangles[t], triangles[t + 1], triangles[t + 2], hit) && hit < distance) {
					distance = hit;
					best = static_cast<int>(i);
				}
			}
		}
		return best;
	}

	int ZoneScene::DoorSphereHit(const Vec3 &from, const Vec3 &direction, float range, float &distance) const
	{
		int best = -1;
		distance = range;
		for (size_t i = 0; i < m_doors.size(); ++i) {
			const Door &door = m_doors[i];
			float hit;
			if (!door.hidden && RaySphereEntry(from, direction, door.placement.translation, door.radius * door.placement.scale, hit) &&
				hit < distance) {
				distance = hit;
				best = static_cast<int>(i);
			}
		}
		return best;
	}

	void ZoneScene::DrawDoors(Renderer &renderer, uint64_t now_ms, const std::vector<PointLight> &lights, bool sun) const
	{
		uint32_t set = ~0u;
		for (const Door &door : m_doors) {
			if (door.hidden || door.moves || !renderer.SphereVisible(door.center, door.placed_radius) || !InView(door.center, door.placed_radius))
				continue;
			if (m_dynamic_lod && OutsideLodDistance(renderer.CurrentCamera(), door.placement.translation,
			                         door.radius * door.placement.scale))
				continue;
			for (const StaticMesh &mesh : door.placed) {
				uint32_t mask = 0;
				if (!mesh.unlit)
					for (size_t i = 0; i < lights.size() && i < Renderer::SceneLightLimit; ++i)
						if (Length(lights[i].position - mesh.center) < lights[i].radius + mesh.radius)
							mask |= 1u << i;
				uint32_t state = mask | (sun && !mesh.unlit ? 1u << 31 : 0);
				if (state != set) {
					renderer.SetDynamicLights(sun && !mesh.unlit, mask);
					set = state;
				}
				DrawStaticMesh(renderer, mesh, now_ms);
			}
		}
	}

	size_t ZoneScene::TriangleCount() const
	{
		size_t count = 0;
		for (const auto &mesh : m_meshes)
			for (const auto &batch : mesh.batches)
				count += batch.indices.size() / 3;
		return count;
	}
}
