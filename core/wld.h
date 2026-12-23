#pragma once

// WLD world files (inside .s3d archives): the zone geometry, placed objects,
// lights, and the character models with their skeletons. t3dLoadWorldFile takes the
// older version (0x15500) and the newer (0x1000xxxx; some Luclin and Planes of Power
// zones' 0x1000c800), which differs only in a 0x36 mesh's texture coordinates: 32-bit
// floats in place of 16-bit 256ths.
//
// Layout: 28-byte header {magic 0x54503d02, version, fragment count, region
// count, max object bytes, string hash size, string count}, the string hash
// (XOR-encoded), then the fragments: {u32 size, u32 type, i32 name ref, data}.
// A fragment reference is 1-based; a negative reference is a string hash offset.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct WldVec3
{
	float x = 0, y = 0, z = 0;
};

// One texture slot of a mesh (fragment 0x30 -> 0x05 -> 0x04 -> 0x03).
struct WldMaterial
{
	std::string name;           // e.g. "BRICKFLO01_MDF"
	uint32_t render_method = 0; // 0x80000000 = user-defined method in the low bits
	// The 0x30 fragment's flags bit 1: drawn from both sides (createMaterialDefinitionFromFileContext's
	// s3dSetMaterialDefTwoSided; the material's +0x20, which the back face culling skips).
	bool two_sided = false;
	uint32_t pen = 0; // the 0x30's color, 0xRRGGBB: what an untextured one on a skeleton is drawn in
	std::vector<std::string> textures; // file names; more than one is an animation
	uint32_t frame_ms = 0;
	// The bitmap's second name when it's "<file>_LAYER" (the Luclin models' armor over their
	// skin, t3dDefineBMInfoMIPMapped): drawn over textures[0] by its alpha. Empty: none.
	std::string layer;
	// "<file>_DETAIL_<n>": a texture drawn over it near the camera, repeated n times as often.
	std::string detail;
	uint32_t detail_tile = 0;
	// Any other second name: a terrain's detail palette, an 8 bit BMP whose pixels say which of the
	// entries after it ("<number>, <tile>, <n>, <file>", numbered from 0 here) is drawn over it there.
	struct PaletteEntry
	{
		std::string texture;
		uint32_t tile = 1;
	};
	std::string palette;
	std::vector<PaletteEntry> palette_entries;
};

// A DmSpriteDef2 (0x36): the zone's region meshes, objects and body parts.
struct WldMesh
{
	struct Triangle
	{
		uint16_t v[3];
		uint16_t flags; // 0x10 = passable (no collision)
		uint16_t material;
	};
	struct Piece
	{
		uint16_t count; // consecutive vertices ...
		uint16_t bone;  // ... attached to this skeleton bone
	};

	std::string name;
	WldVec3 center;
	float radius = 0;
	std::vector<WldVec3> positions; // center already added
	std::vector<float> uvs;         // 2 per vertex
	std::vector<WldVec3> normals;
	std::vector<uint32_t> colors;   // 0xAARRGGBB, one per vertex or empty
	std::vector<Triangle> triangles;
	std::vector<Piece> pieces;
	std::vector<WldMaterial> materials; // the mesh's palette (0x31)
	// Its vertex animation (0x2f -> 0x37): every vertex in each frame, center added; empty without.
	std::vector<std::vector<WldVec3>> frames;
	uint32_t frame_ms = 0;
};

// An object placement (0x15) from objects.wld.
struct WldPlacement
{
	std::string actor; // actor definition name in the zone's _obj.s3d
	// The 0x15's flags. 0x200: createActorFromFileContext's t3dCreateActorEx flag, the actor's
	// 0x10000000, which puts a mesh's actor in the regions its bounding box reaches.
	uint32_t flags = 0;
	WldVec3 position;
	WldVec3 rotation; // 0..512 units: [0] about z (heading), [1] about y, [2] about x
	float scale = 1;
	// The object's own vertex colors (0x33 -> 0x32), its meshes' vertices in turn, lit like a
	// zone mesh's (0xAARRGGBB, AA its exposure to the ambient light); empty when not given.
	std::vector<uint32_t> colors;
};

// A particle cloud definition (0x34), as createParticleCloudFromFileContext (@1002f690) hands it
// to t3dDefineParticleCloud, and its blit sprite (0x26 -> 0x05 -> 0x04).
struct WldParticleCloud
{
	uint32_t kind = 0;        // 1 points, 2 lines, 3 sprites, 4 rings
	uint32_t spawn_type = 0;  // 0 a box, 3 a cone along the normal, 4 a disk across it...
	uint32_t flags = 0;       // t3dPaintParticleCloud's and t3dUpdateParticleCloud's
	uint32_t max_particles = 0;
	float gravity = 0;
	WldVec3 gravity_direction;
	WldVec3 low, high;        // the box (spawn type 0)
	float radius = 0;         // the disk's (4)
	float angle = 0;          // the cone's spread, in 512ths of a turn (3)
	uint32_t lifespan_ms = 0;
	float speed = 0;
	WldVec3 normal;
	uint32_t interval_ms = 0; // between each one made; 0xffffffff none
	float size = 0;
	uint32_t color = 0;       // 0x..RRGGBB
	WldMaterial sprite;       // the blit sprite's render method and frames (no textures: none)
};

// A point light (0x28 -> 0x1c -> 0x1b) from lights.wld.
struct WldLight
{
	WldVec3 position;
	float radius = 0;
	float r = 1, g = 1, b = 1;
};

// One keyframe of a bone track (0x12): rotation quaternion and translation,
// relative to the parent bone.
struct WldBoneTransform
{
	float w = 1, x = 0, y = 0, z = 0;
	WldVec3 shift;
	float scale = 1; // this bone's and, multiplied down, its children's (the halfling male's pelvis is 1.6)
};

// A skeleton (0x10). Bones are in parent-before-child order; the meshes are the
// skinned body parts.
struct WldSkeleton
{
	struct Bone
	{
		std::string name; // e.g. "HUMPE_DAG"
		std::string track; // base pose track name, e.g. "HUMPE_TRACK"
		WldBoneTransform pose;
		int parent = -1;
		std::vector<int> children;
		int mesh = -1; // a 0x36 mesh the bone itself carries (item models: a torch's IT36_O_DAG)
		int particle_cloud = -1; // a 0x34 particle cloud it carries (the torch's flame, IT36_P1_DAG)
		// Not from the file: a Luclin attachment's bone (a tunic's IT4370PEPELVIS_DAG) hung on a body
		// plays the body bone's animation of the same name (CDisplay::UpdateAttachmentAnimations);
		// that bone's index here, else -1 (its own frames).
		int animation_bone = -1;
	};
	std::string name;
	std::vector<Bone> bones;
	// The hierarchical sprite's bounding radius (flag 2), unscaled; 0 without one
	// (t3dGetScaledActorBoundingRadius scales it).
	float bounding_radius = 0;
	std::vector<int> meshes; // fragment indices of the 0x36 meshes
};

// The zone's BSP tree (0x21), which finds the region (0x22) a point is in, and the
// region groups (0x29) that say what some regions are: water, lava, zone lines...
struct WldRegionMap
{
	// A split plane: points with Dot(normal, p) < -distance go back, the rest front, until a
	// node with a region. Regions and nodes are 1-based; 0 is none.
	struct Node
	{
		WldVec3 normal;
		float distance = 0;
		int32_t region = 0;
		int32_t front = 0, back = 0;
	};
	struct Group
	{
		std::string name;      // e.g. "Z0002_ZONE"
		std::string user_data; // e.g. "WTN__01258000000000000000000000___000000000000"
		std::vector<uint32_t> regions; // 0-based
	};
	// A region (0x22), as eqgfx's createSphereListObject reads one: its bounding sphere (flags & 1)
	// and its PVS, the regions it can see, as the file has it: encoding 1 (flags & 0x20) a word
	// run-length list, 2 (flags & 0x80) a byte one, 0 a plain list of words; `pvs_count` its words
	// (or bytes for 2).
	struct Region
	{
		bool sphere = false;
		WldVec3 center;
		float radius = 0;
		uint32_t pvs_encoding = 0;
		uint32_t pvs_count = 0;
		std::vector<uint8_t> pvs;
	};
	std::vector<Node> nodes;
	size_t region_count = 0;
	std::vector<Region> regions; // region_count of them, in order
	std::vector<Group> groups;
};

class WldFile
{
public:
	struct Fragment
	{
		uint32_t type;
		std::string name;
		size_t offset; // data, after the name reference
		size_t size;
	};

	bool Load(std::vector<uint8_t> data);

	const std::vector<Fragment> &Fragments() const { return m_fragments; }
	// Fragment by 1-based reference; nullptr when out of range.
	const Fragment *Ref(int32_t ref) const;
	int FragmentIndex(int32_t ref) const { return ref >= 1 && ref <= static_cast<int>(m_fragments.size()) ? ref - 1 : -1; }
	std::string String(int32_t ref) const; // a negative name reference
	int Find(const std::string &name) const; // fragment index by (case-insensitive) name, or -1

	bool ReadMesh(int index, WldMesh &mesh) const;
	// A material (0x30) by name, e.g. "GNNCH0201_MDF"; false when there's none.
	bool FindMaterial(const std::string &name, WldMaterial &material) const;
	// Meshes reached from an actor definition (0x14) through its 0x2d references.
	// What eqgfx's collision goes by (processCollisionWithObject @10002480): a 0x14 actor definition
	// that's as solid as its sprite (flag 0x80, volume 0x2e), and a 0x36 mesh that is by its
	// polygons (flag 0x10000, volume 0x52). Solid takes both.
	bool ActorCollides(int actor_index) const;
	bool MeshCollides(int mesh_index) const;
	std::vector<int> ActorMeshes(int actor_index) const;
	// The skeleton (0x10) an actor definition uses through its 0x11 reference, or -1.
	int ActorSkeleton(int actor_index) const;
	bool ReadSkeleton(int index, WldSkeleton &skeleton) const;
	bool ReadParticleCloud(int index, WldParticleCloud &cloud) const;
	// A blit sprite (0x26 -> 0x05 -> 0x04) by name, e.g. "GENA10_SPRITE", or an actor definition's
	// (0x14 -> 0x27 -> 0x26, "GENA10_ACTORDEF"): its render method and frames.
	bool FindBlitSprite(const std::string &name, WldMaterial &sprite) const;
	// First frame of a track instance (0x13) by name, e.g. "P01HUMPE_TRACK".
	bool ReadTrackPose(const std::string &track, WldBoneTransform &pose) const;
	// Every frame of a track instance, and its frame time (0 when not given).
	bool ReadTrack(const std::string &track, std::vector<WldBoneTransform> &frames, uint32_t &frame_ms) const;

	std::vector<WldPlacement> Placements() const;
	std::vector<WldLight> Lights() const;
	// The world's constant ambient light (0x35, s3dSetWorldConstantAmbient), 0x00RRGGBB; false when none.
	bool ConstantAmbient(uint32_t &color) const;
	// The zone's BSP tree and region groups; false when there's no tree.
	bool ReadRegionMap(WldRegionMap &map) const;

private:
	bool ReadMaterial(int index, WldMaterial &material) const;
	void ReadSpriteFrames(const Fragment *sprite, WldMaterial &material) const; // a 0x05's 0x04
	bool ActorReferences(int index, size_t &refs, uint32_t &count) const;
	bool ReadTrackFrames(int track_instance, std::vector<WldBoneTransform> &frames, size_t limit) const;

	template <typename T>
	T Get(size_t offset) const;

	std::vector<uint8_t> m_data;
	bool m_new_version = false;
	std::vector<char> m_strings;
	std::vector<Fragment> m_fragments;
	std::map<std::string, int> m_by_name; // lowercase
};
