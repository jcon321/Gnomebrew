#pragma once

// What a place in the zone is (water, lava, a zone line...), from <zone>.wld's BSP
// tree and region groups (WldRegionMap), read the way eqgame.exe does:
//   CDisplay::GetEnvironment (@004b3eeb)  a point's environment: the first of its region's
//     groups whose type starts with a known prefix (DR dry, WT water, SL slime, LA lava,
//     VW, W2 and W3 more water).
//   CDisplay::MovePlayer (@00504765)       the feet's region: the last known prefix, a zone
//     line when the type has TP at 3 ("DRNTP...", the destination or an OP_SendZonepoints
//     index), slippery ground with an S at 32, and an arena (PvP) with a P at 2.
// A group's type is its name, or its user data when the name is under 20 characters (classic
// zones name them "Z0002_ZONE" and put "WTN__01258000..." in the user data).

#include "math3d.h"
#include "wld.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace render
{
	// ActorInfo::SwimmingWaterType's values.
	enum class Environment : uint8_t
	{
		Dry = 0,
		Water = 5,
		Slime = 6,
		Lava = 7,
		VWater = 8,
		Water2 = 9,
		Water3 = 10,
	};
	inline bool Swimming(Environment environment) { return static_cast<uint8_t>(environment) > 4; }

	class ZoneRegions
	{
	public:
		void Load(const WldRegionMap &map);
		bool Empty() const { return m_nodes.empty(); }
		int RegionAt(const Vec3 &point) const; // 0-based; -1 outside every region
		// The regions a sphere reaches (traverseBspTree, as a light is put in them), sorted.
		std::vector<int> RegionsTouched(const Vec3 &center, float radius) const;
		// The regions a box reaches, from its 8 corners in place (eqgfx's
		// updateActorRegionCollisions @10008b60): down the front of a split when any corner is in
		// front of it, the back too when any is behind; all behind, the back only. Sorted.
		std::vector<int> RegionsTouched(const std::array<Vec3, 8> &corners) const;
		// s3dDecodePVSForRegion (eqgfx @100283b0): the regions `region` can see, 0-based, in order;
		// a plain list has `region` put in its place among them.
		std::vector<int> VisibleRegions(int region) const;
		// A region's bounding sphere (the 0x22's, flags & 1); false for none.
		bool RegionSphere(int region, Vec3 &center, float &radius) const;
		// `zone_line` (GetEnvironment's out flag): a type looked at, up to the first known one, has
		// TP at 3 and 4.
		Environment EnvironmentAt(const Vec3 &point, bool *zone_line = nullptr) const;

		struct Feet
		{
			Environment environment = Environment::Dry;
			std::string zone_line; // the "DRNTP..." type, empty when none
			bool slippery = false;
			bool arena = false; // a P at 2: PvP, SwimmingUnknown2
		};
		Feet FeetAt(const Vec3 &point) const;
		// A region's group types, for the debug menu.
		const std::vector<std::string> &Types(int region) const;
		// t3dTranslateZonesToRegionEnvironmentFlags: a region's flags from its groups' user data
		// or name, WaterFlag for WT, LavaFlag for LA, SlimeFlag for SL.
		static constexpr uint32_t WaterFlag = 0x80000000, LavaFlag = 0x40000000, SlimeFlag = 0x20000000;
		uint32_t Flags(int region) const;
		// s3dCollideRayWithWorld's walk down the tree: the first region along the segment with any
		// of `mask`'s flags, as a fraction of the segment, and its flags.
		bool SegmentEnters(const Vec3 &from, const Vec3 &to, uint32_t mask, float &fraction, uint32_t &flags) const;

	private:
		std::vector<WldRegionMap::Node> m_nodes;
		std::vector<std::vector<std::string>> m_types; // per region
		std::vector<uint32_t> m_flags;                  // per region
		std::vector<WldRegionMap::Region> m_regions;    // per region: its sphere and PVS
	};
}
