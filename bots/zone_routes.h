#pragma once

// The way from one place in a zone to another, round its walls (HeadlessClientBots.md, Movement 2), from the
// server's Maps folder: a zone's walls (.map) and either a mesh to walk on (.nav) or places to walk between
// (.path). Places are given and answered as bodies are, `body` over the floor. No sessions, so it's tested on
// its own. One thread at a time.

#include "zone_walls.h"

#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

struct RoutePlan
{
	enum class Kind
	{
		Straight, // nothing's in the way
		Round,
		None, // no way there is known
	};
	Kind kind = Kind::None;
	std::vector<Place> places; // a few units apart, the last one the goal
};

class ZoneRoutes
{
public:
	ZoneRoutes();
	~ZoneRoutes();
	// Null, and why, without the walls or a way of finding routes.
	static std::unique_ptr<ZoneRoutes> Load(const std::string &maps_dir, const std::string &zone, std::string &error);

	RoutePlan Find(const Place &from, const Place &to, float body) const;
	// No wall between two bodies.
	bool Sees(const Place &a, const Place &b) const { return m_walls.Clear(a, b); }
	// Straight over the floor from one body to another: no wall, no ledge.
	bool CanWalk(const Place &a, const Place &b, float body) const { return m_walls.CanWalk(OnFloor(a, body), OnFloor(b, body)); }
	const ZoneWalls &Walls() const { return m_walls; }
	std::string Describe() const; // "38211 triangles, a mesh of 19 tiles"

private:
	struct Mesh;  // .nav
	struct Graph; // .path
	bool LoadMesh(const std::string &path);
	bool LoadGraph(const std::string &path);
	// On the floor, both ends; empty when there's no way.
	std::vector<Place> OverMesh(const Place &from, const Place &to) const;
	std::vector<Place> OverGraph(const Place &from, const Place &to) const;
	// Felt out over the floor, for not too far: the files leave out some of every zone.
	std::vector<Place> OverFloor(const Place &from, const Place &to) const;
	Place OnFloor(const Place &body_at, float body) const;

	ZoneWalls m_walls;
	std::unique_ptr<Mesh> m_mesh;
	std::unique_ptr<Graph> m_graph;
};

// The zones' routes, read on threads of their own and shared by the bots in each.
class ZoneMaps
{
public:
	explicit ZoneMaps(std::function<void(const std::string &)> log) : m_log(std::move(log)) {}
	void SetDir(const std::string &dir); // "": none, and no routes
	// The zones with bots in them just now: reads the new ones, and lets go of the ones left a while ago.
	void Use(const std::set<uint32_t> &zones, uint64_t now_ms);
	const ZoneRoutes *In(uint32_t zone) const; // null: not read yet, or there aren't any
	bool Reading() const;

private:
	struct Result
	{
		std::unique_ptr<ZoneRoutes> routes;
		std::string error;
		double ms = 0;
	};
	struct Entry
	{
		std::future<Result> coming;
		std::unique_ptr<ZoneRoutes> routes;
		uint64_t used_ms = 0;
	};
	std::function<void(const std::string &)> m_log;
	std::string m_dir;
	std::map<uint32_t, Entry> m_zones;
};

// Whether a caster has its target in sight, from one look to the next.
class Sighting
{
public:
	// `sees`: the line's clear now. Once it's been lost it has to stay clear for a moment, so that whoever
	// walks for it comes round the corner and not just to its edge.
	bool Look(uint16_t target, bool sees, uint64_t now_ms);
	uint64_t LostFor(uint64_t now_ms) const { return m_lost_ms != 0 ? now_ms - m_lost_ms : 0; }
	bool going = false; // on our way to where we see it; until we do

private:
	uint16_t m_target = 0;
	uint64_t m_lost_ms = 0, m_clear_ms = 0; // since when; 0 it isn't
};

// Somebody's way to a goal that may move, a step at a time.
class RouteWalk
{
public:
	void Clear() { *this = RouteWalk(); }
	// Where to walk next. Straight to the goal without `routes`, or when they know no way.
	Place Next(const ZoneRoutes *routes, const Place &here, const Place &goal, float body, uint64_t now_ms);
	// It's at the end of its way, or there was none: nothing more to go round.
	bool Over() const { return m_next >= m_plan.places.size(); }
	RoutePlan::Kind Kind() const { return m_plan.kind; }
	// The first of the places left where `good` holds, within a walk of `most` and all of it `allowed`.
	bool Leads(const Place &here, float most, const std::function<bool(const Place &)> &allowed,
		const std::function<bool(const Place &)> &good) const;

private:
	RoutePlan m_plan;
	Place m_goal;
	size_t m_next = 0;
	uint64_t m_planned_ms = 0; // 0 never
};
