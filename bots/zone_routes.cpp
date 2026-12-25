#include "zone_routes.h"

#include "inflate.h"
#include "zone_names.h"

#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <queue>
#include <tuple>

namespace
{
	constexpr float Stride = 5; // between the places of a route

	template <typename T> bool Take(const std::vector<uint8_t> &data, size_t &at, T &value)
	{
		if (data.size() - at < sizeof(T))
			return false;
		std::memcpy(&value, data.data() + at, sizeof(T));
		at += sizeof(T);
		return true;
	}

	Place Part(const Place &a, const Place &b, float part)
	{
		return {a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part, a.z + (b.z - a.z) * part};
	}
}

// ---- .nav: Detour's mesh, whose y is up

struct ZoneRoutes::Mesh
{
	// IPathfinder's kinds of ground, and what the server's NPCs think of them.
	enum Area : uint8_t { Normal, Water, Lava, PvP = 4, Slime, Ice, ColdWater, General, Portal, Prefer };
	static constexpr unsigned short PortalFlag = 512, DisabledFlag = 2048;

	struct FreeMesh { void operator()(dtNavMesh *m) const { dtFreeNavMesh(m); } };
	struct FreeQuery { void operator()(dtNavMeshQuery *q) const { dtFreeNavMeshQuery(q); } };
	std::unique_ptr<dtNavMesh, FreeMesh> mesh;
	std::unique_ptr<dtNavMeshQuery, FreeQuery> query;
	dtQueryFilter filter;
	uint32_t tiles = 0;

	Mesh()
	{
		// Not by a portal: walking over one doesn't take a player anywhere.
		filter.setExcludeFlags(PortalFlag | DisabledFlag);
		filter.setAreaCost(Water, 3);
		filter.setAreaCost(Lava, 5);
		filter.setAreaCost(Slime, 2);
		filter.setAreaCost(Ice, 2);
		filter.setAreaCost(ColdWater, 4);
	}
	static bool Wet(unsigned char area) { return area == Water || area == Lava || area == Slime || area == ColdWater; }
	dtPolyRef Near(const float *at, float *on) const
	{
		for (const float up : {8.0f, 60.0f}) {
			const float reach[3] = {10, up, 10};
			dtPolyRef ref = 0;
			query->findNearestPoly(at, reach, &filter, &ref, on);
			if (ref)
				return ref;
		}
		return 0;
	}
};

bool ZoneRoutes::LoadMesh(const std::string &path)
{
	const std::vector<uint8_t> file = ReadMapFile(path);
	size_t at = 9;
	uint32_t version = 0, packed = 0, size = 0;
	if (file.size() < at || std::memcmp(file.data(), "EQNAVMESH", 9) != 0 || !Take(file, at, version) || version != 2 ||
		!Take(file, at, packed) || !Take(file, at, size) || file.size() - at < packed)
		return false;
	std::vector<uint8_t> data;
	if (!Inflate::Zlib(file.data() + at, packed, data))
		return false;

	auto mesh = std::make_unique<Mesh>();
	dtNavMeshParams params;
	at = 0;
	mesh->mesh.reset(dtAllocNavMesh());
	mesh->query.reset(dtAllocNavMeshQuery());
	if (!Take(data, at, mesh->tiles) || !Take(data, at, params) || dtStatusFailed(mesh->mesh->init(&params)))
		return false;
	for (uint32_t i = 0; i < mesh->tiles; ++i) {
		uint32_t ref = 0;
		int32_t bytes = 0;
		if (!Take(data, at, ref) || !Take(data, at, bytes) || ref == 0 || bytes <= 0 || data.size() - at < static_cast<size_t>(bytes))
			return false;
		auto *tile = static_cast<unsigned char *>(dtAlloc(static_cast<size_t>(bytes), DT_ALLOC_PERM));
		if (!tile)
			return false;
		std::memcpy(tile, data.data() + at, static_cast<size_t>(bytes));
		at += static_cast<size_t>(bytes);
		if (dtStatusFailed(mesh->mesh->addTile(tile, bytes, DT_TILE_FREE_DATA, ref, nullptr)))
			dtFree(tile);
	}
	if (dtStatusFailed(mesh->query->init(mesh->mesh.get(), 8184))) // Pathing:MaxNavmeshNodes
		return false;
	m_mesh = std::move(mesh);
	return true;
}

std::vector<Place> ZoneRoutes::OverMesh(const Place &from, const Place &to) const
{
	constexpr int MaxPolys = 1024;
	constexpr float Near = 10; // the mesh may end a little short of somebody
	const dtNavMeshQuery &query = *m_mesh->query;
	const float a[3] = {from.x, from.z, from.y}, b[3] = {to.x, to.z, to.y};
	float start[3], end[3];
	const dtPolyRef first = m_mesh->Near(a, start), last = m_mesh->Near(b, end);
	if (!first || !last)
		return {};
	std::vector<dtPolyRef> polys(MaxPolys), corner_polys(MaxPolys);
	int count = 0;
	query.findPath(first, last, start, end, &m_mesh->filter, polys.data(), &count, MaxPolys);
	if (count == 0)
		return {};
	if (polys[static_cast<size_t>(count) - 1] != last) {
		float short_of[3];
		query.closestPointOnPoly(polys[static_cast<size_t>(count) - 1], end, short_of, nullptr);
		if (dtVdist(short_of, end) > Near)
			return {};
		dtVcopy(end, short_of);
	}
	std::vector<float> corners(MaxPolys * 3);
	std::vector<unsigned char> flags(MaxPolys);
	int turns = 0;
	query.findStraightPath(start, end, polys.data(), count, corners.data(), flags.data(), corner_polys.data(), &turns, MaxPolys,
		DT_STRAIGHTPATH_AREA_CROSSINGS);

	std::vector<Place> route;
	for (int i = 0; i < turns; ++i) {
		const size_t n = static_cast<size_t>(i);
		const Place corner = {corners[n * 3], corners[n * 3 + 2], corners[n * 3 + 1]};
		if (i > 0) {
			// The corners may be hills apart: along the ground between them, but over the water and a jump.
			const Place before = {corners[n * 3 - 3], corners[n * 3 - 1], corners[n * 3 - 2]};
			unsigned char area = 0;
			m_mesh->mesh->getPolyArea(corner_polys[n - 1], &area);
			const bool ground = !Mesh::Wet(area) && !(flags[n - 1] & DT_STRAIGHTPATH_OFFMESH_CONNECTION);
			std::vector<Place> way;
			if (ground && m_walls.CanWalk(before, corner, &way)) {
				route.insert(route.end(), way.begin(), way.end());
				continue;
			}
			const int steps = static_cast<int>(FlatDistance(before, corner) / Stride);
			float z = before.z;
			for (int s = 1; s <= steps; ++s) {
				Place p = Part(before, corner, static_cast<float>(s) / static_cast<float>(steps + 1));
				if (ground && m_walls.Floor({p.x, p.y, z}, 6, 14, z))
					p.z = z;
				else
					z = p.z;
				route.push_back(p);
			}
		}
		route.push_back(corner);
	}
	return route;
}

// ---- .path: places, and which of them are next to each other

struct ZoneRoutes::Graph
{
	struct Next
	{
		int to = 0;
		float far = 0;
	};
	std::vector<Place> places; // on the floor
	std::vector<std::vector<Next>> next;
};

bool ZoneRoutes::LoadGraph(const std::string &path)
{
	constexpr size_t Neighbours = 50;
	const std::vector<uint8_t> file = ReadMapFile(path);
	size_t at = 9;
	uint32_t version = 0, count = 0;
	if (file.size() < at || std::memcmp(file.data(), "EQEMUPATH", 9) != 0 || !Take(file, at, version) || version < 2 || version > 4 ||
		!Take(file, at, count))
		return false;
	const size_t each = 2 + 3 * 4 + 4 + Neighbours * 9; // PathNode
	if (count == 0 || (file.size() - at) / each < count)
		return false;
	auto graph = std::make_unique<Graph>();
	graph->places.resize(count);
	graph->next.resize(count);
	for (uint32_t i = 0; i < count; ++i) {
		at += 2;
		Place &p = graph->places[i];
		float best_z = 0;
		Take(file, at, p.x), Take(file, at, p.y), Take(file, at, p.z), Take(file, at, best_z);
		// They're at a body's height, about 2 to 6 up.
		if (float z = 0; m_walls.Floor(p, 1, 8, z))
			p.z = z;
		else
			p.z -= 3.5f;
		for (size_t n = 0; n < Neighbours; ++n) {
			int16_t to = 0, door = 0;
			float far = 0;
			uint8_t teleports = 0;
			Take(file, at, to), Take(file, at, far), Take(file, at, teleports), Take(file, at, door);
			// The unused ones are -1, or all zeros. Not by a teleport: that takes more than walking there.
			if (to >= 0 && static_cast<uint32_t>(to) < count && static_cast<uint32_t>(to) != i && teleports == 0 && (to != 0 || far > 0))
				graph->next[i].push_back({to, 0});
		}
	}
	for (uint32_t i = 0; i < count; ++i)
		for (Graph::Next &n : graph->next[i])
			n.far = Distance(graph->places[i], graph->places[static_cast<size_t>(n.to)]);
	// (Version 4 has the answers worked out too, but for the shortest list of places, one start at a time: we search.)
	m_graph = std::move(graph);
	return true;
}

std::vector<Place> ZoneRoutes::OverGraph(const Place &from, const Place &to) const
{
	constexpr float Reach = 200, UpAndDown = 25; // Pathing:CandidateNodeRangeXY and Z
	constexpr size_t Doors = 4, MaxTries = 24;   // ways in and out, and how many are looked at for them
	const Graph &graph = *m_graph;
	// The nearest places there's nothing in the way to. `back`: from them, rather than to them.
	auto ways = [&](const Place &at, bool back) {
		std::vector<std::pair<float, int>> near;
		for (size_t i = 0; i < graph.places.size(); ++i) {
			const Place &p = graph.places[i];
			if (std::fabs(p.x - at.x) <= Reach && std::fabs(p.y - at.y) <= Reach && std::fabs(p.z - at.z) <= UpAndDown)
				near.emplace_back(Distance(at, p), static_cast<int>(i));
		}
		std::sort(near.begin(), near.end());
		std::vector<std::pair<float, int>> found;
		for (size_t i = 0; i < near.size() && i < MaxTries && found.size() < Doors; ++i) {
			const Place &p = graph.places[static_cast<size_t>(near[i].second)];
			if (back ? m_walls.CanWalk(p, at) : m_walls.CanWalk(at, p))
				found.push_back(near[i]);
		}
		// Off the floor (on a ledge, in the water): one it can see will do.
		for (size_t i = 0; i < near.size() && i < MaxTries && found.empty(); ++i) {
			const Place &p = graph.places[static_cast<size_t>(near[i].second)];
			if (m_walls.Clear({at.x, at.y, at.z + 3}, {p.x, p.y, p.z + 3}))
				found.push_back(near[i]);
		}
		return found;
	};
	const auto in = ways(from, false), out = ways(to, true);
	if (in.empty() || out.empty())
		return {};

	constexpr float Far = 1e30f;
	std::vector<float> cost(graph.places.size(), Far), rest(graph.places.size(), Far);
	std::vector<int> before(graph.places.size(), -1);
	for (const auto &[far, n] : out)
		rest[static_cast<size_t>(n)] = far;
	using Entry = std::pair<float, int>; // the least it can come to, a place
	std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
	auto guess = [&](int n) { return cost[static_cast<size_t>(n)] + Distance(graph.places[static_cast<size_t>(n)], to); };
	for (const auto &[far, n] : in) {
		cost[static_cast<size_t>(n)] = far;
		open.push({guess(n), n});
	}
	float best = Far;
	int end = -1;
	while (!open.empty() && open.top().first < best) {
		const auto [least, n] = open.top();
		open.pop();
		const size_t here = static_cast<size_t>(n);
		if (least > guess(n) + 0.01f)
			continue; // there's been a shorter way since
		if (cost[here] + rest[here] < best) {
			best = cost[here] + rest[here];
			end = n;
		}
		for (const Graph::Next &next : graph.next[here]) {
			const size_t there = static_cast<size_t>(next.to);
			if (cost[here] + next.far < cost[there]) {
				cost[there] = cost[here] + next.far;
				before[there] = n;
				open.push({guess(next.to), next.to});
			}
		}
	}
	if (end < 0)
		return {};
	std::vector<Place> corners;
	for (int n = end; n >= 0; n = before[static_cast<size_t>(n)])
		corners.push_back(graph.places[static_cast<size_t>(n)]);
	corners.push_back(from);
	std::reverse(corners.begin(), corners.end());

	// Along the floor between them; over it where that can't be walked: water, a pit, a door's sill.
	std::vector<Place> route;
	for (size_t i = 0; i + 1 < corners.size(); ++i) {
		std::vector<Place> way;
		if (m_walls.CanWalk(corners[i], corners[i + 1], &way)) {
			route.insert(route.end(), way.begin(), way.end());
			continue;
		}
		const int steps = static_cast<int>(FlatDistance(corners[i], corners[i + 1]) / Stride);
		for (int s = 1; s <= steps; ++s) {
			Place p = Part(corners[i], corners[i + 1], static_cast<float>(s) / static_cast<float>(steps + 1));
			if (float z = 0; m_walls.Floor(p, 3, 3, z))
				p.z = z;
			route.push_back(p);
		}
		route.push_back(corners[i + 1]);
	}
	return route;
}

// ---- Neither: a search over the floor, in steps

std::vector<Place> ZoneRoutes::OverFloor(const Place &from, const Place &to) const
{
	constexpr float Furthest = 500, Step = 7, Storey = 8;
	constexpr int MostLooks = 1200; // some 10 ms: every bot waits for it
	constexpr float Eager = 1.4f;      // rather a good way soon than the best one
	if (FlatDistance(from, to) > Furthest)
		return {};
	struct Spot
	{
		Place at;
		int before = -1, x = 0, y = 0;
		float cost = 0;
	};
	std::vector<Spot> spots{{from}};
	using Entry = std::pair<float, int>;
	std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
	std::set<std::tuple<int, int, int>> done;
	open.push({0.0f, 0});
	int end = -1, looks = 0;
	while (!open.empty() && looks < MostLooks) {
		const int n = open.top().second;
		open.pop();
		const Spot spot = spots[static_cast<size_t>(n)];
		const std::tuple<int, int, int> key{spot.x, spot.y, static_cast<int>(std::floor(spot.at.z / Storey))};
		if (done.count(key) != 0)
			continue;
		// Whether one can get here is only looked at now: most never come up.
		++looks;
		if (spot.before >= 0 && !m_walls.CanWalk(spots[static_cast<size_t>(spot.before)].at, spot.at))
			continue;
		done.insert(key);
		if (FlatDistance(spot.at, to) < Step * 1.5f && m_walls.CanWalk(spot.at, to)) {
			end = n;
			break;
		}
		for (int dx = -1; dx <= 1; ++dx)
			for (int dy = -1; dy <= 1; ++dy) {
				if (dx == 0 && dy == 0)
					continue;
				Spot next;
				next.x = spot.x + dx, next.y = spot.y + dy;
				next.before = n;
				next.at = {from.x + static_cast<float>(next.x) * Step, from.y + static_cast<float>(next.y) * Step, spot.at.z};
				if (!m_walls.Floor(next.at, 6, 14, next.at.z))
					continue;
				if (done.count({next.x, next.y, static_cast<int>(std::floor(next.at.z / Storey))}) != 0)
					continue;
				next.cost = spot.cost + Distance(spot.at, next.at);
				open.push({next.cost + Eager * Distance(next.at, to), static_cast<int>(spots.size())});
				spots.push_back(next);
			}
	}
	if (end < 0)
		return {};
	std::vector<Place> steps{to};
	for (int n = end; n >= 0; n = spots[static_cast<size_t>(n)].before)
		steps.push_back(spots[static_cast<size_t>(n)].at);
	std::reverse(steps.begin(), steps.end());
	// Straight on where there's nothing in the way of it.
	constexpr size_t Ahead = 12;
	std::vector<Place> route;
	for (size_t i = 0; i + 1 < steps.size();) {
		size_t next = std::min(i + Ahead, steps.size() - 1);
		std::vector<Place> way;
		for (; next > i + 1; --next) {
			way.clear();
			if (m_walls.CanWalk(steps[i], steps[next], &way))
				break;
		}
		if (next == i + 1)
			way = {steps[next]};
		route.insert(route.end(), way.begin(), way.end());
		i = next;
	}
	return route;
}

// ---- Either

ZoneRoutes::ZoneRoutes() = default;
ZoneRoutes::~ZoneRoutes() = default;

std::unique_ptr<ZoneRoutes> ZoneRoutes::Load(const std::string &maps_dir, const std::string &zone, std::string &error)
{
	auto routes = std::make_unique<ZoneRoutes>();
	const std::string base = maps_dir + "/" + zone;
	if (!routes->m_walls.Load(base + ".map", error)) {
		error = zone + ".map: " + error;
		return nullptr;
	}
	if (!routes->LoadGraph(base + ".path") && !routes->LoadMesh(base + ".nav")) { // the server looks for them in this order
		error = "no " + zone + ".path or " + zone + ".nav that can be read";
		return nullptr;
	}
	return routes;
}

std::string ZoneRoutes::Describe() const
{
	return std::to_string(m_walls.Triangles()) + " triangles, " +
	       (m_mesh ? "a mesh of " + std::to_string(m_mesh->tiles) + " tiles" : std::to_string(m_graph->places.size()) + " places");
}

Place ZoneRoutes::OnFloor(const Place &at, float body) const
{
	float z = 0;
	return {at.x, at.y, m_walls.Floor(at, 1, body + 8, z) ? z : at.z - body};
}

RoutePlan ZoneRoutes::Find(const Place &from, const Place &to, float body) const
{
	constexpr float Straight = 200; // further than this it's looked for on the map
	const Place start = OnFloor(from, body), end = OnFloor(to, body);
	RoutePlan plan;
	if (FlatDistance(start, end) <= Straight && m_walls.CanWalk(start, end, &plan.places))
		plan.kind = RoutePlan::Kind::Straight;
	else {
		plan.places = m_mesh ? OverMesh(start, end) : OverGraph(start, end);
		if (plan.places.empty())
			plan.places = OverFloor(start, end);
		if (plan.places.empty())
			return plan;
		plan.kind = RoutePlan::Kind::Round;
	}
	for (Place &p : plan.places)
		p.z += body;
	// To the very place.
	if (FlatDistance(plan.places.back(), to) < 1)
		plan.places.back() = to;
	else
		plan.places.push_back(to);
	return plan;
}

// ---- The zones

void ZoneMaps::SetDir(const std::string &dir)
{
	if (dir == m_dir)
		return;
	m_dir = dir;
	m_zones.clear();
}

void ZoneMaps::Use(const std::set<uint32_t> &zones, uint64_t now_ms)
{
	constexpr uint64_t KeepMs = 60000; // they may be back
	if (m_dir.empty())
		return;
	for (uint32_t zone : zones) {
		auto [it, added] = m_zones.try_emplace(zone);
		it->second.used_ms = now_ms;
		if (!added)
			continue;
		const std::string name = ShortZoneName(zone);
		if (name.empty())
			continue;
		it->second.coming = std::async(std::launch::async, [dir = m_dir, name] {
			const auto start = std::chrono::steady_clock::now();
			Result result;
			result.routes = ZoneRoutes::Load(dir, name, result.error);
			result.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
			return result;
		});
	}
	for (auto it = m_zones.begin(); it != m_zones.end();) {
		Entry &entry = it->second;
		if (entry.coming.valid()) {
			if (entry.coming.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
				Result result = entry.coming.get();
				entry.routes = std::move(result.routes);
				const std::string name = ShortZoneName(it->first);
				m_log(entry.routes ? "routes in " + name + ": " + entry.routes->Describe() + ", " + std::to_string(static_cast<int>(result.ms)) + " ms"
				                   : "no routes in " + name + ", so straight lines there: " + result.error);
			}
		}
		else if (now_ms - entry.used_ms > KeepMs) {
			it = m_zones.erase(it);
			continue;
		}
		++it;
	}
}

const ZoneRoutes *ZoneMaps::In(uint32_t zone) const
{
	auto it = m_zones.find(zone);
	return it == m_zones.end() ? nullptr : it->second.routes.get();
}

bool ZoneMaps::Reading() const
{
	return std::any_of(m_zones.begin(), m_zones.end(), [](const auto &zone) { return zone.second.coming.valid(); });
}

// ---- One's sight

bool Sighting::Look(uint16_t target, bool sees, uint64_t now_ms)
{
	constexpr uint64_t RoundMs = 300; // four units, running
	if (target != m_target) {
		*this = Sighting();
		m_target = target;
	}
	if (!sees) {
		m_clear_ms = 0;
		if (m_lost_ms == 0)
			m_lost_ms = now_ms;
		return false;
	}
	if (m_lost_ms == 0)
		return true;
	if (m_clear_ms == 0)
		m_clear_ms = now_ms;
	if (now_ms - m_clear_ms < RoundMs)
		return false;
	m_lost_ms = m_clear_ms = 0;
	going = false;
	return true;
}

// ---- One's way

Place RouteWalk::Next(const ZoneRoutes *routes, const Place &here, const Place &goal, float body, uint64_t now_ms)
{
	constexpr uint64_t AgainMs = 500, NoneMs = 5000; // between looks, after one that found nothing too
	constexpr float Reached = 2.5f, Lost = 15;
	if (!routes) {
		Clear();
		return goal;
	}
	const uint64_t since = now_ms - m_planned_ms;
	bool look = m_planned_ms == 0;
	if (!look && since >= (m_plan.kind == RoutePlan::Kind::None ? NoneMs : AgainMs)) {
		// The goal's gone somewhere else, by more the further off it is, or we're not where we should be.
		const float moved = Distance(goal, m_goal);
		look = m_plan.kind == RoutePlan::Kind::None || moved > std::max(3.0f, FlatDistance(here, goal) * 0.1f) ||
		       (!Over() && FlatDistance(here, m_plan.places[m_next]) > Lost) || (Over() && FlatDistance(here, goal) > Lost);
	}
	if (look) {
		m_plan = routes->Find(here, goal, body);
		m_goal = goal;
		m_next = 0;
		m_planned_ms = now_ms;
	}
	// Past the ones we're at, or that are behind us already.
	const auto &places = m_plan.places;
	while (!Over() && (FlatDistance(here, places[m_next]) < Reached ||
						  (m_next + 1 < places.size() && FlatDistance(here, places[m_next + 1]) < FlatDistance(places[m_next], places[m_next + 1]))))
		++m_next;
	return Over() ? goal : places[m_next];
}

bool RouteWalk::Leads(const Place &here, float most, const std::function<bool(const Place &)> &allowed,
	const std::function<bool(const Place &)> &good) const
{
	float walked = 0;
	Place last = here;
	for (size_t i = m_next; i < m_plan.places.size(); ++i) {
		const Place &place = m_plan.places[i];
		walked += Distance(last, place);
		if (walked > most || !allowed(place))
			return false;
		if (good(place))
			return true;
		last = place;
	}
	return false;
}
