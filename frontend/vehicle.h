#pragma once

// Boats, as eqgame.exe carries what stands on them:
//   isSpecialRace_allBoatTypes (@004f30be): races 72 (ship), 73 (launch), 114 (ghost ship) and
//     141 (boat) are vehicles. CDisplay_IsCollisionValid (@004b36ba) makes their actors solid, and
//     a player whose collision meets one has it as ActorInfo's AttachedEntity (+0x190); DoFloorCheck
//     clears it before each floor check, so it's the boat under our feet.
//   vehicle_premove (@0054d664) and vehicle_postmove (@0054d7a9) around every move of a boat
//     (process_physics, an update's unpack_physics in ProcessUpdateStats, MovePlayer): first everyone
//     attached to it goes into the boat's own frame (turned back by its heading and pitch, from its
//     position), then back out from where the boat is now. So they go along and turn with it, their
//     heading and motion too.
// World space is the WLD frame (x = the server's y, y = the server's x).

#include "math3d.h"
#include "zone_regions.h"

#include <cmath>
#include <cstdint>

inline bool IsBoatRace(uint16_t race)
{
	return race == 72 || race == 73 || race == 114 || race == 141;
}

// A boat's move in one frame: from where it was to where it is now (its feet and heading, 512ths).
struct VehicleMove
{
	render::Vec3 from, to;
	float from_heading = 0, to_heading = 0;

	float Turn() const { return to_heading - from_heading; }
	// premove then postmove on one of its passengers. Their matrix is the boat's heading and
	// ViewActorPitch, but a boat's pitch is always 0 in eqgame (UnPackNetPlayer zeroes it and
	// nothing that moves a spawn sets it; only a rider's, process_physics, and our death's), so the
	// heading alone is the same.
	render::Vec3 Carry(const render::Vec3 &position) const
	{
		return to + Rotate(position - from);
	}
	render::Vec3 Rotate(const render::Vec3 &v) const
	{
		float a = render::HeadingToRadians(Turn());
		float c = std::cos(a), s = std::sin(a);
		return {v.x * c - v.y * s, v.x * s + v.y * c, v.z};
	}
	float CarryHeading(float heading) const
	{
		heading = std::fmod(heading + Turn(), 512.0f); // CDisplay_FixHeading
		return heading < 0 ? heading + 512 : heading;
	}
};

// CDisplay::FindZoneTopZ (@004b3e35): from `floor` (ActorInfo's Z) up a tenth at a time while the
// environment stays what it is there, the top of it (a lake's surface over its bed); none (-1e27:
// dry there, outside every region, or 3000 up) gives the floor back, as process_physics takes it.
inline float FindZoneTopZ(const render::ZoneRegions &regions, const render::Vec3 &floor)
{
	if (regions.Empty())
		return floor.z;
	render::Environment at = regions.EnvironmentAt(floor);
	if (at == render::Environment::Dry)
		return floor.z;
	render::Vec3 p = floor;
	do {
		p.z += 0.1f;
		if (regions.RegionAt(p) < 0 || p.z - floor.z > 3000)
			return floor.z;
	} while (regions.EnvironmentAt(p) == at);
	return p.z - 0.1f;
}

// SetHeights' race 141 (a rowboat): SetNoGrav(2), LevitationSize 4 and LevitationMovementModifier
// 0.005, as process_physics moves it (no gravity; across and up 0.625 kept a frame, 0.8 of the push).
//   Sink: `over` is Position.z (its center) less FindZoneTopZ under it. Past 15 it comes down
//     0.1 a tick (past 30 0.2, past 60 0.3, and 0.05 more either way while MovementSpeed isn't 0);
//     from there to 0.4 over, 0.1 a tick. What it gives is taken off MovementSpeedZ before the damping.
//   Bob: each frame Position.z goes sin(LevitationMovementCounter) * 0.005 a tick, the counter (1
//     from SetNoGrav) 4 more, back to 0 past 0x200.
struct BoatLevitation
{
	int counter = 1;

	static float Sink(float over, bool moving, float ticks)
	{
		if (over > 15) {
			if (over <= 30)
				return 0.1f * ticks;
			float extra = moving ? 0.05f : 0;
			return (over > 60 ? extra + 0.3f : extra + 0.2f) * ticks;
		}
		return over > 0.4f ? 0.1f * ticks : 0;
	}
	float Bob(float ticks)
	{
		if (counter > 0x200)
			counter = 0;
		float z = std::sin(render::HeadingToRadians(static_cast<float>(counter))) * 0.005f * ticks;
		counter += 4;
		return z;
	}
};
