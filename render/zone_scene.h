#pragma once

// A zone ready to draw: the region meshes of <zone>.s3d plus the objects that
// objects.wld places from <zone>_obj.s3d, all transformed into world space and
// lit once at load (lights.wld point lights over a flat ambient).

#include "occlusion.h"
#include "particles.h"
#include "renderer.h"
#include "textures.h"
#include "zone_regions.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace render
{
	// A static mesh in world space, split into one batch per material.
	struct StaticMesh
	{
		struct Batch
		{
			std::vector<const Texture *> frames; // animated when more than one
			uint32_t frame_ms = 0;
			Material material;
			std::vector<uint32_t> indices;
		};
		Vec3 center;
		float radius = 0;
		Vec3 low, high; // bounds
		// A placed object's: its actor's location and scaled bounding radius, for the dynamic LOD
		// (OutsideLodDistance). A radius under 0: part of the zone's own meshes, always drawn.
		Vec3 actor_position;
		float actor_radius = -1;
		// Umbra's write model: the solid triangles with an opaque, unmasked material, 3 vertices each.
		std::vector<Vec3> occluders;
		std::vector<Vertex> vertices; // empty once a ZoneScene has moved them into its StaticVertices
		size_t first_vertex = 0, vertex_count = 0; // where they went
		std::vector<Batch> batches;
		// A triangle drawn again near the camera with a detail texture (renderMeshElement's kinds 3 and
		// 4): its texture coordinates times `scale`, its vertices (indices into the mesh's) faded by
		// their distance out to `fade`, those not in `at` (bits 1, 2 and 4) all the way.
		struct Detail
		{
			uint32_t v[3];
			const Texture *texture;
			float scale, fade;
			uint8_t at;
		};
		std::vector<Detail> details;
		bool unlit = false; // full bright (fire): no dynamic lights
		std::vector<uint32_t> sources; // an unlit mesh's: the vertex each of its is a copy of
	};

	struct ZoneLighting
	{
		float ambient = 0.6f; // added to every vertex, 0..1
		bool point_lights = true; // add the lights.wld lights to the vertex colors
	};

	// A placed zone object as CDisplay's SpriteCallBack types its actor (t3dSetActorUserData, what
	// GetNearestActorTag looks for): 6 a LADDER*, 8 an ISLANDPALM*, 7 another whose actor
	// definition's bounding radius is 80 or less, 4 the rest.
	struct ZoneObject
	{
		std::string actor; // "ISLANDPALM_ACTORDEF"
		Vec3 position;
		float scale = 1;
		float radius = 0;  // the definition's bounding radius (t3dComputeActorDefinitionBoundingRadius), unscaled
		float heading = 0; // the placement's rotation about z, 0..512 (t3dGetActorLocation's heading)
		int type = 4;
		// t3dUpdateTouchedRegions (eqgfx @10001000): a placement with 0x200 whose sprite is a mesh
		// (0x48, its definition's box from calculateBoundingBox, flag 0x400000) is in the regions its
		// box reaches (`corners`, in place); the rest, a skeleton's too, by the scaled sphere. Kept
		// only for types 7 and 8, the ones GetNearestActorTag looks for.
		bool box = false;
		std::array<Vec3, 8> corners{};
		// A ladder's (type 6) triangles where it stands, 3 vertices each, for a click on it
		// (t3dGetClickedActor's ray against the actor's mesh); empty for the rest.
		std::vector<Vec3> triangles;
		// The nearest of `triangles` the ray (a unit direction) meets within `max`, both sides.
		bool RayHit(const Vec3 &from, const Vec3 &direction, float max, float &distance) const;
	};

	// The materials (0x30) of the equipment files, by name. eqgfx keeps the first of a name in its
	// world (createMaterialDefinitionFromFileContext @1002fc90), and InitWorld loads these before any
	// zone: The Overthere's braziers burn in gequip's additive FIRE1_MDF, not their own opaque one.
	struct EquipmentMaterials
	{
		struct Entry
		{
			WldMaterial material;
			const PfsArchive *archive = nullptr;
		};
		std::vector<std::unique_ptr<PfsArchive>> archives;
		std::map<std::string, Entry> materials; // by upper case name
		const Entry *Find(const std::string &name) const;
		// Read once, then shared (from any thread).
		static std::shared_ptr<const EquipmentMaterials> Of(const std::string &eq_dir);
	};

	class ZoneScene
	{
	public:
		bool Load(const std::string &eq_dir, const std::string &zone, std::string &error, const ZoneLighting &lighting = ZoneLighting());
		// Told how far Load has got, 0..1 (the loading screen's bar), from the thread that loads.
		void SetLoadProgress(std::function<void(float fraction)> progress) { m_load_progress = std::move(progress); }
		// `lights`: the scene lights given to the renderer (SetSceneLights), which light the meshes
		// they reach, as the sun does when `sun`.
		// With occlusion culling on, only what the zone's meshes don't hide (OcclusionBuffer).
		void Draw(Renderer &renderer, uint64_t now_ms, const std::vector<PointLight> &lights = {}, bool sun = false);
		// The placed objects' and doors' particle clouds (the flames of Luclin's and the Planes of
		// Power's torches), after Draw: those in view. `ambient` as ParticleCloud::Draw's.
		void DrawParticles(Renderer &renderer, uint64_t now_ms, const Vec3 &ambient);
		size_t AnimatedDrawn() const { return m_animated_drawn; } // the last Draw's moving objects
		size_t CloudsDrawn() const { return m_clouds_drawn; }     // the last DrawParticles'
		// The zone's particle emitters (objects' and doors'), and where one is at `now_ms` (on an object
		// that moves, where its bone has gone then). False past the last.
		size_t EmitterCount() const { return m_emitters.size(); }
		bool EmitterAt(size_t index, uint64_t now_ms, Vec3 &at);
		void SetOcclusionCulling(bool on) { m_occlusion_culling = on; }
		// The options' Level of Detail (s3dSetDynamicLOD): placed objects and doors past
		// OutsideLodDistance aren't drawn.
		void SetDynamicLod(bool on) { m_dynamic_lod = on; }
		// After Draw: whether a sphere could be seen past the zone (spawns); always, with culling off.
		bool InView(const Vec3 &center, float radius) const;
		// The last Draw's meshes in the view and those of them the occlusion culling hid.
		size_t MeshesInView() const { return m_meshes_in_view; }
		size_t MeshesHidden() const { return m_meshes_hidden; }
		size_t DetailsDrawn() const { return m_details_drawn; } // the last Draw's detail triangles
		void SetDetails(bool on) { m_details = on; }            // the preview's
		// Highest solid surface at or below `from` (searching down to `from.z - depth`), and how
		// exposed it is to the ambient light (its vertices' alpha, 1 without colors).
		// `actor`: the solid spawn (SetActor) that floor is, 0 the zone's; without `actors`, those
		// spawns aren't looked at (a boat's own floor).
		// `normal`: that surface's unit normal, facing up.
		bool FloorBelow(const Vec3 &from, float depth, float &floor_z, float *exposure = nullptr, uint16_t *actor = nullptr,
			bool actors = true, Vec3 *normal = nullptr) const;
		// The first solid surface on the segment from `from` to `to`, as a fraction of its length,
		// and that surface's unit normal (facing `from`). `doors`: the doors count too.
		bool SegmentHit(const Vec3 &from, const Vec3 &to, float &fraction, Vec3 *normal = nullptr, bool doors = true) const;
		// The first surface a click on the screen stops at (s3dPickObjectOnScreen's filter @100084e0), a
		// fraction of the way from `from` to `to`: what's drawn solid, walked through or not. An
		// invisible wall (COLLIDE_MDF) or a see-through one lets the click by. Not the doors.
		bool ClickStopped(const Vec3 &from, const Vec3 &to, float &fraction) const;
		// A sphere swept from `from` to `to` (s3dCollideSphereWithWorld): the fraction of the way it
		// gets before it touches a solid surface, and the unit normal from the touch to its center.
		// Touching already stops it only going further in. With `doors`, the doors and the solid spawns
		// count too; `actor` gets the spawn touched (0 none).
		// `player_floor`: the player's floor drop (GetPlayerFloorHeight), where only the doors
		// SetDoorPlayerFloor allows count.
		bool SphereHit(const Vec3 &from, const Vec3 &to, float radius, float &fraction, Vec3 *normal = nullptr,
			bool doors = true, uint16_t *actor = nullptr, bool player_floor = false) const;

		// Spawns that are solid (CDisplay_IsCollisionValid's boats: races 72, 73, 114 and 141): their
		// model's solid triangles where they are now (3 vertices each), by spawn id, set each frame.
		void SetActor(uint16_t id, std::vector<Vec3> triangles);
		void RemoveActor(uint16_t id) { m_actor_shapes.erase(id); }
		bool HasActor(uint16_t id) const { return m_actor_shapes.count(id) != 0; }
		// Things on the ground that are solid (CDisplay_IsCollisionValid takes an actor with no user
		// data), by drop id, where they lie: in the way wherever the doors are, and a floor, though not
		// the one a light's exposure is asked of. Nobody's on board one, as on a spawn.
		void SetGroundItem(uint32_t id, std::vector<Vec3> triangles);
		void RemoveGroundItem(uint32_t id) { m_item_shapes.erase(id); }
		size_t SolidGroundItems() const { return m_item_shapes.size(); }

		// Doors and other switches (CDisplay::CreateActor's "<name>_ACTORDEF" from the zone's
		// _obj.s3d), drawn and solid where they are, lit like the zone's objects where they're
		// added. AddDoor returns the door's number, or -1 when the zone has no such model.
		// `hidden` (EQSwitch_DoorLoadingCode's invisible switches: 50, 54, 57 with an incline of 1):
		// not drawn, not clicked, nothing to walk into; a floor only with SetDoorFloor.
		int AddDoor(const std::string &name, const Transform &placement, bool hidden = false);
		void PlaceDoor(int door, const Transform &placement);
		// Whether a door is a floor for FloorBelow (CDisplay_IsCollisionValid's: on by default).
		void SetDoorFloor(int door, bool floor);
		// Whether a door is a floor for the player's own floor drop (CDisplay_IsCollisionValid with
		// the player: not the swinging doors, for one). On by default.
		void SetDoorPlayerFloor(int door, bool floor);
		// The doors (drawn or hidden) with a surface right under `from` within `depth`: each one's
		// number and the surface's height there, the highest per door.
		void DoorsUnder(const Vec3 &from, float depth, std::vector<std::pair<int, float>> &out) const;
		// t3dGetScaledActorBoundingRadius.
		float DoorRadius(int door) const;
		// The nearest door the ray from `from` along the unit `direction` hits within `range`,
		// and how far along; -1 for none.
		int DoorHit(const Vec3 &from, const Vec3 &direction, float range, float &distance) const;
		// s3dPickObjectOnScreen's second pass on the doors (an EQSwitch's actor has its pointer as user
		// data): the nearest door whose bounding sphere (its location, the radius times its scale) the
		// ray enters within `range`; -1 none.
		int DoorSphereHit(const Vec3 &from, const Vec3 &direction, float range, float &distance) const;

		size_t TriangleCount() const;
		const TextureCache &Textures() const { return m_textures; } // what Load read, for Renderer::Prepare
		const std::vector<Vec3> &SolidTriangles() const { return m_collision; } // 3 vertices each
		size_t ObjectCount() const { return m_object_count; }
		const std::vector<ZoneObject> &Objects() const { return m_objects; }
		const ZoneRegions &Regions() const { return m_regions; } // water, lava, zone lines
		// lights.wld's lights, which are baked into the zone's colors but light characters as
		// they go (createPointLightFromFileContext gives their flag 0x100 a scene influence), and
		// the regions each reaches.
		const std::vector<PointLight> &StaticLights() const { return m_static_lights; }
		const std::vector<std::vector<int>> &StaticLightRegions() const { return m_static_light_regions; }
		// The world's constant ambient (0x35), added to what has no baked colors; 0 in most zones.
		const Vec3 &ConstantAmbient() const { return m_constant_ambient; }
		const std::vector<std::string> &Warnings() const { return m_warnings; }

	private:
		// A mesh's batches into `meshes` (two, when some materials are full bright) and its solid
		// triangles into `collision` (3 vertices each) with each one's exposure.
		void AddMesh(const WldMesh &mesh, const Transform &transform, bool solid, const std::vector<WldLight> &lights,
			const ZoneLighting &lighting, std::vector<StaticMesh> &meshes, std::vector<Vec3> &collision,
			std::vector<float> &exposure, bool skeletal = false, bool object = true);
		// The object files, in the order the world has them (its first definition of a name is the one
		// kept): InitWorld's global_obj, then StartWorldDisplay's <zone>_obj2, <zone>_obj and
		// <zone>_2_obj.
		struct ObjectSource
		{
			PfsArchive archive;
			WldFile wld;
		};
		std::vector<std::unique_ptr<ObjectSource>> m_object_sources;
		std::shared_ptr<const EquipmentMaterials> m_equipment; // what the zone's materials give way to
		// The actor definition (0x14) of that name and the file it's in.
		const WldFile *FindObject(const std::string &name, int &actor) const;

		// An object's meshes from its actor definition: its own, its skeleton's skins and the meshes
		// its bones carry (a tree's trunk and branches, `skeletal` on), in the skeleton's rest pose.
		// `posed` false: left in their bones' space, `pieces` saying whose.
		struct ObjectMesh
		{
			WldMesh mesh;
			bool on_bone = false;
		};
		// `skeletal` meshes' untextured materials are drawn, in their pen (MaterialInfo::textured).
		std::vector<ObjectMesh> ObjectMeshes(const WldFile &wld, int actor, bool posed = true) const;

		// A placed object or a door that moves by itself: its skeleton's tracks have frames (trees
		// swaying, the Plane of Water's fish, the Plane of Justice's spheres, a windmill's blades), or
		// its mesh's vertices do (flags and banners). eqgfx plays each bone's own track round and round
		// from the world's start (processTransformationNode, t3dUpdateAnimationCycle), blended, and the
		// vertices' a whole frame at a time (updateSpriteFrameIndex), so all of a kind move together,
		// and one pose does for them.
		struct AnimatedModel
		{
			struct Track
			{
				std::vector<WldBoneTransform> frames;
				uint32_t frame_ms = 0;
			};
			struct Part
			{
				StaticMesh mesh; // in its bones' space
				std::vector<uint16_t> bones; // each vertex's
				size_t first_color = 0;      // its first vertex in an object's colors
				std::vector<std::vector<Vec3>> frames; // its vertex track's
				uint32_t frame_ms = 0;
				const std::vector<Vec3> *Frame(uint64_t now_ms) const // null: the mesh's own positions
				{
					return frames.empty() ? nullptr : &frames[now_ms / std::max(frame_ms, 1u) % frames.size()];
				}
				std::vector<Vec3> positions, normals; // posed, in the model's space
			};
			WldSkeleton skeleton;
			std::vector<Track> tracks; // per bone
			std::vector<Part> parts;
			float reach = 0; // how far from its origin a vertex gets
			std::vector<Transform> Pose(uint64_t now_ms) const;
		};
		struct AnimatedObject
		{
			size_t model = 0;
			Transform transform;
			float radius = 0; // the actor's, for the dynamic LOD
			std::vector<uint32_t> colors; // each part's vertices, lit where it is
			int door = -1;                // the door it is, whose placement it has
		};
		std::map<std::pair<const void *, bool>, size_t> m_animated_index; // by actor definition, with colors or not
		std::vector<AnimatedModel> m_animated_models;
		std::vector<AnimatedObject> m_animated;
		std::vector<std::vector<std::pair<uint32_t, uint32_t>>> m_animated_visible; // per model: lights, object
		std::vector<Vertex> m_animated_vertices;
		std::vector<uint32_t> m_animated_indices;
		size_t m_animated_drawn = 0, m_clouds_drawn = 0;
		// `rest`: AddMesh's of ObjectMeshes where it stands, for its light.
		void AddAnimated(const WldFile &wld, int actor, const Transform &transform, float radius,
			const std::vector<StaticMesh> &rest, bool colored, int door);
		static bool Moves(const WldFile &wld, int actor, const std::vector<ObjectMesh> &meshes);
		void DrawAnimated(Renderer &renderer, uint64_t now_ms, const std::vector<PointLight> &lights, bool sun);

		// An object's or door's particle clouds, on its skeleton's bones.
		struct Emitter
		{
			ParticleCloudDef def;
			Transform place; // in the world, or on a door in its space
			Transform made;  // ParticleCloud::SetEmitter's
			int door = -1;
			// On an object that moves (m_animated's, -1 none): its bone (and the bone's parent for a
			// ParentLocal one) go where the object's tracks have them each frame, from `base`, the
			// object's transform (the door's space for a door).
			int animated = -1;
			uint16_t bone = 0;
			int parent = -1;
			Transform base;
			std::unique_ptr<ParticleCloud> cloud; // made the first time it's in view
			uint64_t drawn_ms = 0;
		};
		std::vector<Emitter> m_emitters;
		// `animated`: the m_animated object the actor is, when it moves (its emitters go with its bones).
		void AddEmitters(const WldFile &wld, int actor, const Transform &transform, int door, int animated = -1);
		// An emitter on an object that moves onto its bone as the object's tracks have it at `now_ms`;
		// `poses` keeps each model's pose for the rest of the frame.
		void FollowBones(Emitter &emitter, uint64_t now_ms, std::map<size_t, std::vector<Transform>> &poses) const;
		// A triangle's details by its material (renderStaticMesh @10051cf0).
		void AddDetails(const WldMaterial &material, const uint16_t (&v)[3], StaticMesh &mesh);
		void DrawDetails(Renderer &renderer, const std::vector<PointLight> &lights, bool sun) const;
		void DrawDoors(Renderer &renderer, uint64_t now_ms, const std::vector<PointLight> &lights, bool sun) const;
		void BuildGrid();
		// The solid triangles (indices into m_collision / 3) a top-down box touches, in order.
		void Candidates(float x0, float y0, float x1, float y1, std::vector<uint32_t> &out) const;

		PfsArchive m_zone_archive;
		std::vector<WldLight> m_lights;
		ZoneLighting m_lighting;
		struct Door
		{
			// The model in its own space, lit where it was added, and `placed` where it is now.
			std::vector<StaticMesh> meshes, placed;
			std::vector<Vec3> collision, placed_collision; // solid triangles, 3 vertices each
			std::vector<float> exposure;                   // each one's
			std::vector<Vec3> triangles, placed_triangles; // every drawn one, for clicks
			float radius = 0;                              // the models' bounding radius, unscaled
			Transform placement;
			Vec3 low, high, center; // placed
			float placed_radius = 0;
			bool hidden = false;
			bool moves = false; // drawn as one of m_animated
			bool floor = true;
			bool player_floor = true;
		};
		std::vector<Door> m_doors;
		struct ActorShape
		{
			std::vector<Vec3> triangles;
			Vec3 low, high;
		};
		std::map<uint16_t, ActorShape> m_actor_shapes;
		std::map<uint32_t, ActorShape> m_item_shapes;
		static ActorShape Shape(std::vector<Vec3> triangles); // with its bounds
		TextureCache m_textures;
		// The detail palettes' pixels, by file.
		struct DetailPalette
		{
			int width = 0, height = 0;
			std::vector<uint8_t> indices;
		};
		std::map<std::string, DetailPalette> m_palettes;
		mutable std::map<const Texture *, std::vector<Vertex>> m_detail_vertices; // DrawDetails'
		mutable std::vector<uint32_t> m_detail_indices, m_detail_lit;
		mutable size_t m_details_drawn = 0;
		std::vector<StaticMesh> m_meshes;
		bool m_details = true;
		bool m_occlusion_culling = true;
		bool m_dynamic_lod = false;
		std::function<void(float)> m_load_progress;
		OcclusionBuffer m_occlusion;
		bool m_occlusion_ready = false; // m_occlusion holds the last Draw's view
		std::vector<std::pair<float, uint32_t>> m_order; // meshes in view, nearest first
		std::vector<uint8_t> m_hidden; // per mesh, for the last Draw
		size_t m_meshes_in_view = 0, m_meshes_hidden = 0;
		StaticVertices m_vertices; // every mesh's, once loaded
		ZoneRegions m_regions;
		std::vector<PointLight> m_static_lights;
		std::vector<std::vector<int>> m_static_light_regions;
		Vec3 m_constant_ambient;
		std::vector<Vec3> m_collision; // solid triangles, 3 vertices each
		std::vector<float> m_collision_exposure; // each one's, s3dGetActorScaledAmbient's
		std::vector<uint8_t> m_collision_clicked; // each one's: 1 when a click stops at it (ClickStopped)
		std::vector<Vec3> m_passable_clicked;     // the zone's own that aren't solid but stop a click
		// m_collision's triangles listed by the top-down grid cells their bounds touch, so the
		// floor and wall tests look at the triangles nearby instead of the whole zone.
		float m_cell_size = 16;
		float m_grid_x = 0, m_grid_y = 0; // the grid's low corner
		int m_grid_w = 0, m_grid_h = 0;
		std::vector<uint32_t> m_cell_start; // per cell, into m_cell_triangles; one more at the end
		std::vector<uint32_t> m_cell_triangles;
		size_t m_object_count = 0;
		std::vector<ZoneObject> m_objects;
		std::vector<std::string> m_warnings;
	};

	// pool: where the mesh's vertices are, when they've moved to a StaticVertices.
	void DrawStaticMesh(Renderer &renderer, const StaticMesh &mesh, uint64_t now_ms, const StaticVertices *pool = nullptr);
}
