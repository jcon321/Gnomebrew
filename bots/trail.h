#pragma once

// Where someone walked, for a bot to walk the same way (HeadlessClientBots.md, Movement 1). It needs no map:
// where they could go, so can we. Positions are the server's.

#include <cstddef>
#include <deque>

struct Place
{
	float x = 0, y = 0, z = 0;
};

float FlatDistance(const Place &a, const Place &b); // across only
float Distance(const Place &a, const Place &b);

class Trail
{
public:
	static constexpr float Spacing = 4;     // a step shorter than this isn't kept
	static constexpr float Jump = 250;      // a longer one is a teleport: the way there isn't known
	static constexpr size_t MaxPlaces = 600;

	void Clear() { m_places.clear(); }
	bool Empty() const { return m_places.empty(); }
	size_t Size() const { return m_places.size(); }
	void Add(const Place &place);
	// Where to walk next from `from`, on the way to `goal` (where they are now): along the trail from the
	// place nearest us, which forgets what's behind; straight to the goal when the trail's walked out.
	Place Next(const Place &from, const Place &goal);

	// How far `from` is from the way they walked to `goal`: near it, it can be walked with no map.
	float Away(const Place &from, const Place &goal) const;
	// How far it is that way, from the place nearest `from`.
	float Length(const Place &from, const Place &goal) const;

private:
	size_t Nearest(const Place &from) const; // the latest of equal ones
	std::deque<Place> m_places; // oldest first
};

// One step of `step` units from `from` towards `to`, stopping there. The height comes along evenly.
Place StepTowards(const Place &from, const Place &to, float step);
// The heading (0..512, as the server has it) that faces `to`.
float HeadingTo(const Place &from, const Place &to);
