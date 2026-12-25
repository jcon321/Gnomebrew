#include "flank.h"

#include <algorithm>
#include <cmath>

namespace
{
	constexpr float Pi = 3.14159265f;
	constexpr float Stand = 7;    // how far from it we stand
	constexpr float Near = 10;    // no more than this is beside it
	constexpr float Behind = 95;  // past this we stay where we are
	constexpr float Better = 20;  // a place that's no more than this further round isn't worth the walk
	constexpr float Arrived = 2;
	constexpr uint64_t TurnedMs = 500;  // it may only have looked round
	constexpr uint64_t AgainMs = 1000;  // after there was nowhere
	constexpr uint64_t GiveUpMs = 4000; // it turns as fast as we go round it...
	constexpr uint64_t RestMs = 3000;   // ...so we hit it from where we are for a while

	// -180 to 180.
	float Round(const Place &enemy, float heading, const Place &from)
	{
		return std::remainder((HeadingTo(enemy, from) - heading) * 360 / 512, 360.0f);
	}

	Place Beside(const Place &enemy, float heading, float degrees)
	{
		const float angle = heading * 2 * Pi / 512 + degrees * Pi / 180;
		return {enemy.x + std::sin(angle) * Stand, enemy.y + std::cos(angle) * Stand, enemy.z};
	}
}

float OffFront(const Place &enemy, float heading, const Place &from)
{
	return std::fabs(Round(enemy, heading, from));
}

bool Flank::Choose(const Enemy &enemy, const Place &here, bool near, const CanWalk &can_walk)
{
	const float now = Round(enemy.at, enemy.heading, here);
	const float side = now < 0 ? -1.0f : 1.0f; // ours first
	m_chosen_at = enemy.at;
	m_chosen_heading = enemy.heading;
	// Right behind, or as near that as there's room; its sides at least, where it doesn't dodge.
	for (float degrees : {180.0f, 150.0f, 120.0f, 100.0f, 75.0f}) {
		if (near && degrees - std::fabs(now) < Better)
			return false;
		for (float which : {side, -side}) {
			const Place spot = Beside(enemy.at, enemy.heading, degrees * which);
			if (!can_walk(enemy.at, spot))
				continue;
			m_spot = spot;
			return true;
		}
	}
	return false;
}

std::optional<Flank::Step> Flank::Next(const Enemy &enemy, const Place &here, const CanWalk &can_walk, uint64_t now_ms)
{
	if (enemy.id != m_enemy) {
		Clear();
		m_enemy = enemy.id;
	}
	if (enemy.moving) { // after it, and round it once it stands
		m_going = false;
		m_front_ms = 0;
		return std::nullopt;
	}
	const bool near = FlatDistance(here, enemy.at) <= Near;
	if (!m_going) {
		if (near && OffFront(enemy.at, enemy.heading, here) > Behind) {
			m_behind = true;
			m_front_ms = 0;
			return std::nullopt;
		}
		if (m_front_ms == 0)
			m_front_ms = now_ms;
		if (now_ms < m_again_ms || (near && m_behind && now_ms - m_front_ms < TurnedMs))
			return std::nullopt;
		if (!Choose(enemy, here, near, can_walk)) {
			m_again_ms = now_ms + AgainMs;
			return std::nullopt;
		}
		m_going = true;
		m_near_ms = 0;
	}
	else if (FlatDistance(enemy.at, m_chosen_at) > 2 || std::fabs(std::remainder(enemy.heading - m_chosen_heading, 512.0f)) > 28) {
		if (!Choose(enemy, here, near, can_walk)) {
			m_going = false;
			return std::nullopt;
		}
	}
	if (near && m_near_ms == 0)
		m_near_ms = now_ms;
	if (FlatDistance(here, m_spot) < Arrived) {
		m_going = false;
		m_behind = true;
		m_front_ms = 0;
		return std::nullopt;
	}
	if (m_near_ms != 0 && now_ms - m_near_ms > GiveUpMs) {
		m_going = false;
		m_again_ms = now_ms + RestMs;
		return std::nullopt;
	}

	// Past it, if it stands in the way: by the side that's nearer.
	const float d = FlatDistance(here, m_spot);
	const float dx = (m_spot.x - here.x) / d, dy = (m_spot.y - here.y) / d;
	const float ex = enemy.at.x - here.x, ey = enemy.at.y - here.y;
	const float along = ex * dx + ey * dy, aside = ey * dx - ex * dy; // + it's on our left
	constexpr float Room = Stand * 0.6f;
	if (along > 0 && along < d && std::fabs(aside) < Room && FlatDistance(here, enemy.at) > Room) {
		const float side = aside < 0 ? 1.0f : -1.0f;
		for (float which : {side, -side}) {
			const Place by = {enemy.at.x - dy * which * Stand, enemy.at.y + dx * which * Stand, enemy.at.z};
			if (can_walk(enemy.at, by) && can_walk(by, m_spot))
				return Step{by, false};
		}
	}
	return Step{m_spot, true};
}
