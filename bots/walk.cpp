#include "walk.h"

#include <algorithm>
#include <cmath>

namespace
{
	constexpr float Friction = 0.625f, Control = 0.8f; // MovementFriction1 and 2
	constexpr float FrameTicks = 1.0f / 3;             // the damping is once a frame of this (spawn_actor.cpp)
	constexpr float Pi = 3.14159265f;
}

float WholeTenths(float speed)
{
	return std::floor(speed * 10 + 0.01f) / 10;
}

float Walker::Move(float ms)
{
	Place from = at;
	const float angle = heading * 2 * Pi / 512;
	float ticks = std::min(ms / 50, 5.0f); // no leap after a pause
	while (ticks > 0.0001f) {
		float t = std::min(ticks, FrameTicks);
		float keep = std::pow(Friction, t / FrameTicks);
		float push = speed * Control * (1 - keep) / (1 - Friction);
		vx = vx * keep + std::sin(angle) * push;
		vy = vy * keep + std::cos(angle) * push;
		at.x += vx * t;
		at.y += vy * t;
		ticks -= t;
	}
	return FlatDistance(from, at);
}

void Walker::Step(const Place &to, float push, float ms)
{
	const float d = FlatDistance(at, to);
	if (d > 0.5f)
		heading = std::floor(HeadingTo(at, to) / 2) * 2; // as an update carries it
	speed = WholeTenths(push);
	float moved = Move(ms);
	at.z += (to.z - at.z) * (d > 0.01f ? std::min(moved / d, 1.0f) : 1.0f);
}

void Walker::Coast(float ms)
{
	speed = 0;
	Move(ms);
	if (Still())
		vx = vy = 0;
}

void LeaderMotion::Add(const Place &at, uint64_t now_ms)
{
	constexpr float Rope = 6, Leap = 60;
	constexpr uint64_t WindowMs = 300;
	if (m_samples.empty() || Distance(at, m_at) > Leap) {
		Clear();
		m_behind = at;
	}
	m_at = at;
	m_samples.push_back({now_ms, at});
	while (m_samples.size() > 2 && now_ms - m_samples[1].ms >= WindowMs)
		m_samples.pop_front();
	uint64_t passed = now_ms - m_samples.front().ms;
	m_speed = passed >= 100 ? FlatDistance(m_samples.front().at, at) * 50 / static_cast<float>(passed) / TickDistance(1) : 0;
	float d = FlatDistance(m_behind, at);
	if (d > Rope) {
		m_dx = (at.x - m_behind.x) / d;
		m_dy = (at.y - m_behind.y) / d;
		m_behind.x = at.x - m_dx * Rope;
		m_behind.y = at.y - m_dy * Rope;
	}
}

FormationSpot SpotOf(int slot)
{
	// Two, then three, then two: nobody straight behind another of the next row.
	int row = slot / 5 * 2, in_row = slot % 5;
	float right;
	if (in_row < 2)
		right = in_row == 0 ? -5.0f : 5.0f;
	else {
		++row;
		right = in_row == 2 ? 0.0f : in_row == 3 ? -9.0f : 9.0f;
	}
	return {8.0f + 7.0f * static_cast<float>(row), right};
}

FollowStep PlanFollow(const Place &here, const LeaderMotion &leader, Trail &trail, int slot, bool loose, float most, float now, float slack)
{
	constexpr float Gain = 0.06f;    // of speed, for each unit out of place
	constexpr float Ahead = 10;      // we walk towards a place in front of our own, so as to go their way
	constexpr float Near = 45, Steep = 0.25f;
	const Place &them = leader.At();
	const FormationSpot spot = SpotOf(slot);
	const bool moving = leader.Speed() > 0.15f;

	const float direct = FlatDistance(here, them), way = trail.Length(here, them);
	const float rise = std::fabs(them.z - here.z);
	// Straight to our spot only where the way they walked is as good as straight: round a corner or up a stair
	// we go as they went.
	loose = loose && leader.HasDirection() && direct < Near && way < direct * 1.15f + 6 && rise < std::max(direct, 8.0f) * Steep;

	FollowStep step;
	float behind; // how far we are behind our place
	if (loose) {
		const float dx = leader.DirectionX(), dy = leader.DirectionY();
		Place place = {them.x - dx * spot.behind + dy * spot.right, them.y - dy * spot.behind - dx * spot.right, them.z};
		if (moving) {
			behind = (place.x - here.x) * dx + (place.y - here.y) * dy;
			place.x += dx * Ahead;
			place.y += dy * Ahead;
		}
		else
			behind = FlatDistance(here, place);
		step.towards = place;
	}
	else {
		behind = way - (7.0f + 6.0f * static_cast<float>(slot));
		step.towards = trail.Next(here, them);
	}

	if (moving) {
		step.speed = std::clamp(leader.Speed() + behind * Gain, 0.0f, most);
		step.go = step.speed >= 0.15f && (now > 0 || behind > 3 + slack);
	}
	else {
		step.go = behind > (now > 0 ? 1.5f : 6.0f + slack);
		step.speed = std::clamp(behind * Gain, std::min(0.3f, most), most);
	}
	if (!step.go)
		step.speed = 0;
	else if (now > 0 && std::fabs(step.speed - now) < 0.08f)
		step.speed = now; // no fidgeting between two tenths
	else
		step.speed = std::max(WholeTenths(step.speed + 0.05f), 0.1f);
	return step;
}
