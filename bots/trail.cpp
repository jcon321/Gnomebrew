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

size_t Trail::Nearest(const Place &from) const
{
	size_t nearest = 0;
	float best = 0;
	for (size_t i = 0; i < m_places.size(); ++i) {
		float d = Distance(from, m_places[i]);
		if (i == 0 || d <= best) {
			best = d;
			nearest = i;
		}
	}
	return nearest;
}

float Trail::Away(const Place &from, const Place &goal) const
{
	float best = Distance(from, goal);
	for (size_t i = 0; i < m_places.size(); ++i) {
		const Place &a = m_places[i], &b = i + 1 < m_places.size() ? m_places[i + 1] : goal;
		const float x = b.x - a.x, y = b.y - a.y, z = b.z - a.z, length = x * x + y * y + z * z;
		float part = length > 0 ? ((from.x - a.x) * x + (from.y - a.y) * y + (from.z - a.z) * z) / length : 0;
		part = part < 0 ? 0 : part > 1 ? 1 : part;
		const float d = Distance(from, {a.x + x * part, a.y + y * part, a.z + z * part});
		if (d < best)
			best = d;
	}
	return best;
}

float Trail::Length(const Place &from, const Place &goal) const
{
	if (m_places.empty())
		return FlatDistance(from, goal);
	size_t i = Nearest(from);
	// The nearest may be behind us already.
	if (i + 1 < m_places.size() && FlatDistance(from, m_places[i + 1]) <= FlatDistance(m_places[i], m_places[i + 1]))
		++i;
	float length = FlatDistance(from, m_places[i]);
	for (; i + 1 < m_places.size(); ++i)
		length += FlatDistance(m_places[i], m_places[i + 1]);
	return length + FlatDistance(m_places.back(), goal);
}

Place Trail::Next(const Place &from, const Place &goal)
{
	if (m_places.empty())
		return goal;
	// A loop they walked is cut short where it crosses.
	size_t nearest = Nearest(from);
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
