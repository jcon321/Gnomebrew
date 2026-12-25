#pragma once

// A zone's walls and floors, from the server's Maps folder (HeadlessClientBots.md, Movement 2): a .map file's
// triangles, and what a line through them hits first. Positions are the server's.

#include "trail.h"

#include <cstdint>
#include <string>
#include <vector>

std::vector<uint8_t> ReadMapFile(const std::string &path); // UTF-8; empty: it isn't there

class ZoneWalls
{
public:
	bool Load(const std::string &path, std::string &error);
	void Build(const std::vector<Place> &corners); // three to a triangle

	size_t Triangles() const { return m_triangles.size(); }
	// Nothing solid between them, from either side.
	bool Clear(const Place &from, const Place &to) const;
	// The highest floor from `up` over a place to `down` under it.
	bool Floor(const Place &at, float up, float down, float &z) const;
	// Feet that are under a floor, by no more than `up`, onto it. Never down to one: they may be swimming.
	void Raise(Place &feet, float up) const;
	// Whether somebody can walk straight from one place to another, both on the floor: no wall, no ledge.
	// With `steps`, the places on the way, each on the floor.
	bool CanWalk(const Place &from, const Place &to, std::vector<Place> *steps = nullptr) const;

private:
	struct Triangle
	{
		Place a, ab, ac; // a corner, and the edges from it
	};
	struct Node
	{
		float low[3], high[3];
		uint32_t first = 0; // a leaf's triangle, else the second child (the first is the next node)
		uint32_t count = 0; // 0: not a leaf
	};
	void Split(std::vector<uint32_t> &order, const std::vector<Triangle> &all, uint32_t first, uint32_t count, int depth);
	// The first hit, as a part of the way; 1 or more: none. `any`: whichever is found first.
	float Hit(const Place &from, const Place &to, bool any) const;

	std::vector<Triangle> m_triangles;
	std::vector<Node> m_nodes;
};
