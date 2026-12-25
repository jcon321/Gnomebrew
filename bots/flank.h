#pragma once

// Which side of an enemy to hit it from (HeadlessClientBots.md, Movement 5). The server (Mob::AvoidDamage) lets it
// dodge, parry, block and riposte only what comes from within 56 degrees of the way it faces, and a backstab
// needs more than 90 (BehindMob). No sessions, so it's tested on its own.

#include "trail.h"

#include <cstdint>
#include <functional>
#include <optional>

// How far round from the way it faces somebody is, in degrees: 0 in front of it, 180 right behind.
float OffFront(const Place &enemy, float heading, const Place &from);

class Flank
{
public:
	struct Enemy
	{
		uint16_t id = 0;
		Place at; // as high as we are
		float heading = 0;
		bool moving = false;
	};
	struct Step
	{
		Place to;
		bool last = false; // it's where we'll stand
	};
	// Whether one can walk straight from a place to another.
	using CanWalk = std::function<bool(const Place &from, const Place &to)>;

	void Clear() { *this = Flank(); }
	bool Going() const { return m_going; }
	// Where to walk next to get behind it, round and not through it. Nothing: we're there, it's on the move, or
	// there's no better place than ours.
	std::optional<Step> Next(const Enemy &enemy, const Place &here, const CanWalk &can_walk, uint64_t now_ms);

private:
	bool Choose(const Enemy &enemy, const Place &here, bool near, const CanWalk &can_walk);

	uint16_t m_enemy = 0;
	bool m_going = false;
	bool m_behind = false;     // we've been there
	Place m_spot;              // where we're going
	Place m_chosen_at;         // where it was then, and the way it faced
	float m_chosen_heading = 0;
	uint64_t m_front_ms = 0;   // since when we aren't behind it; 0 we are
	uint64_t m_near_ms = 0;    // since when we've been going round it close by; 0 not yet
	uint64_t m_again_ms = 0;   // no other try before
};
