#include "trail.h"

#include <cmath>

float FlatDistance(const Place &a, const Place &b)
{
	return std::hypot(a.x - b.x, a.y - b.y);
}

float Distance(const Place &a, const Place &b)
{
	return std::hypot(FlatDistance(a, b), a.z - b.z);
}

void Trail::Add(const Place &place)
{
	if (!m_places.empty()) {
		float moved = Distance(m_places.back(), place);
		if (moved < Spacing)
			return;
		if (moved > Jump)
			m_places.clear();
	}
	m_places.push_back(place);
	if (m_places.size() > MaxPlaces)
		m_places.pop_front();
}

Place Trail::Next(const Place &from, const Place &goal)
{
	if (m_places.empty())
		return goal;
	// The nearest place, the latest of equal ones: a loop they walked is cut short where it crosses.
	size_t nearest = 0;
	float best = 0;
	for (size_t i = 0; i < m_places.size(); ++i) {
		float d = Distance(from, m_places[i]);
		if (i == 0 || d <= best) {
			best = d;
			nearest = i;
		}
	}
	m_places.erase(m_places.begin(), m_places.begin() + static_cast<std::ptrdiff_t>(nearest));
	// There already: on to the one after it.
	while (!m_places.empty() && FlatDistance(from, m_places.front()) < Spacing / 2)
		m_places.pop_front();
	return m_places.empty() ? goal : m_places.front();
}

Place StepTowards(const Place &from, const Place &to, float step)
{
	float d = FlatDistance(from, to);
	if (d <= step || d < 0.01f)
		return to;
	float part = step / d;
	return {from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part, from.z + (to.z - from.z) * part};
}

float HeadingTo(const Place &from, const Place &to)
{
	float heading = std::atan2(to.x - from.x, to.y - from.y) * 512.0f / (2 * 3.14159265f);
	return heading < 0 ? heading + 512 : heading;
}
