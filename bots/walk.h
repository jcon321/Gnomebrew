#pragma once

// How a bot walks (HeadlessClientBots.md, Movement). The same physics as every client uses to draw it between
// its updates (frontend/spawn_actor.*, eqgame's process_physics): a push along the heading, damped, so that
// what others see and where the bot is stay together. No sessions, so it's tested on its own.

#include "trail.h"

#include <cstdint>
#include <deque>

// Ground covered in a 50 ms tick at a speed (MovementSpeed, a runner's 0.7): 1.49, 30 units a second.
constexpr float TickDistance(float speed) { return speed * 0.8f / (1 - 0.625f); }
// A speed as an update carries it: tenths.
float WholeTenths(float speed);

struct Walker
{
	Place at;
	float heading = 0;
	float speed = 0;      // the push
	float vx = 0, vy = 0; // each tick

	void Step(const Place &to, float push, float ms); // towards it; its height comes along evenly
	void Coast(float ms);                             // no push any more
	bool Still() const { return vx * vx + vy * vy < 0.0004f; }

private:
	float Move(float ms);
};

// The leader's motion, from where they are each step.
class LeaderMotion
{
public:
	void Clear() { *this = LeaderMotion(); }
	void Add(const Place &at, uint64_t now_ms);
	const Place &At() const { return m_at; }
	float Speed() const { return m_speed; } // as a push
	// The way they've been going: it swings round behind them as they walk, and not as they turn on the spot.
	bool HasDirection() const { return m_dx != 0 || m_dy != 0; }
	float DirectionX() const { return m_dx; }
	float DirectionY() const { return m_dy; }

private:
	struct Sample
	{
		uint64_t ms;
		Place at;
	};
	std::deque<Sample> m_samples;
	Place m_at, m_behind; // m_behind trails them as if on a rope
	float m_speed = 0, m_dx = 0, m_dy = 0;
};

struct FollowStep
{
	bool go = false;
	Place towards;
	float speed = 0;
};
// A bot's next step after its leader: along the trail, the way they walked, to a little behind them. Every bot
// has the same place, so they may stand in each other: places of their own had some walking about for good.
// `now`: its speed so far, 0 standing. `slack`: how much further they may get before one that stands goes.
FollowStep PlanFollow(const Place &here, const LeaderMotion &leader, Trail &trail, float most, float now, float slack = 0);
