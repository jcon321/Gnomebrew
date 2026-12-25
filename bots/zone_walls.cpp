#include "zone_walls.h"

#include "inflate.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

namespace
{
	float Along(const Place &p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }
	Place Less(const Place &a, const Place &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
	Place Cross(const Place &a, const Place &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
	float Dot(const Place &a, const Place &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

	// What's left of a file, read in order; nothing past its end.
	struct Reader
	{
		const uint8_t *at, *end;
		bool ok = true;

		template <typename T> T Get()
		{
			T value{};
			if (static_cast<size_t>(end - at) < sizeof(T)) {
				ok = false;
				at = end;
				return value;
			}
			std::memcpy(&value, at, sizeof(T));
			at += sizeof(T);
			return value;
		}
		Place Spot()
		{
			Place p;
			p.x = Get<float>();
			p.y = Get<float>();
			p.z = Get<float>();
			return p;
		}
		std::string Name()
		{
			const uint8_t *zero = std::find(at, end, uint8_t(0));
			std::string name(reinterpret_cast<const char *>(at), static_cast<size_t>(zero - at));
			ok = ok && zero != end;
			at = zero == end ? end : zero + 1;
			return name;
		}
		// Whether that many things of that size are still there, before room is made for them.
		bool Has(uint32_t count, size_t each)
		{
			ok = ok && static_cast<size_t>(end - at) / each >= count;
			return ok;
		}
	};

	// Map::RotateVertex: about x, then y, then z.
	Place Turned(Place v, const Place &by)
	{
		v = {v.x, std::cos(by.x) * v.y - std::sin(by.x) * v.z, std::sin(by.x) * v.y + std::cos(by.x) * v.z};
		v = {std::cos(by.y) * v.x + std::sin(by.y) * v.z, v.y, -std::sin(by.y) * v.x + std::cos(by.y) * v.z};
		return {std::cos(by.z) * v.x - std::sin(by.z) * v.y, std::sin(by.z) * v.x + std::cos(by.z) * v.y, v.z};
	}

	// Map::LoadV1: bare triangles, each with its plane.
	bool ReadV1(Reader &in, std::vector<Place> &corners)
	{
		const uint32_t faces = in.Get<uint32_t>();
		in.Get<uint16_t>();
		in.Get<uint32_t>();
		if (!in.Has(faces, 13 * sizeof(float)))
			return false;
		for (uint32_t i = 0; i < faces; ++i) {
			for (int c = 0; c < 3; ++c)
				corners.push_back(in.Spot());
			in.at += 4 * sizeof(float);
		}
		return in.ok;
	}

	// Map::LoadV2: the zone's own triangles, and the objects placed in it.
	bool ReadV2(Reader &in, std::vector<Place> &corners, std::string &error)
	{
		const uint32_t vertices = in.Get<uint32_t>(), indices = in.Get<uint32_t>();
		const uint32_t loose_vertices = in.Get<uint32_t>(), loose_indices = in.Get<uint32_t>(); // walked through
		const uint32_t models = in.Get<uint32_t>(), placed = in.Get<uint32_t>();
		const uint32_t groups = in.Get<uint32_t>(), tiles = in.Get<uint32_t>();
		in.Get<uint32_t>();
		in.Get<float>();
		if (groups != 0 || tiles != 0) {
			error = "it has object groups or terrain tiles, which no zone of this era has";
			return false;
		}
		if (!in.Has(vertices, 12))
			return false;
		std::vector<Place> spots(vertices);
		for (Place &p : spots)
			p = in.Spot();
		if (!in.Has(indices, 4))
			return false;
		for (uint32_t i = 0; i < indices / 3 * 3; ++i) {
			uint32_t n = in.Get<uint32_t>();
			if (n >= vertices)
				return false;
			corners.push_back(spots[n]);
		}
		in.at += (indices % 3) * 4;
		if (!in.Has(loose_vertices, 12))
			return false;
		in.at += size_t(loose_vertices) * 12;
		if (!in.Has(loose_indices, 4))
			return false;
		in.at += size_t(loose_indices) * 4;

		std::map<std::string, std::vector<Place>> shapes;
		for (uint32_t m = 0; m < models && in.ok; ++m) {
			std::vector<Place> &shape = shapes[in.Name()];
			shape.clear();
			const uint32_t count = in.Get<uint32_t>(), faces = in.Get<uint32_t>();
			if (!in.Has(count, 12))
				return false;
			spots.resize(count);
			for (Place &p : spots)
				p = in.Spot();
			if (!in.Has(faces, 13))
				return false;
			for (uint32_t f = 0; f < faces; ++f) {
				uint32_t n[3] = {in.Get<uint32_t>(), in.Get<uint32_t>(), in.Get<uint32_t>()};
				const bool solid = in.Get<uint8_t>() != 0;
				if (n[0] >= count || n[1] >= count || n[2] >= count)
					return false;
				if (solid)
					for (uint32_t each : n)
						shape.push_back(spots[each]);
			}
		}
		for (uint32_t i = 0; i < placed && in.ok; ++i) {
			auto shape = shapes.find(in.Name());
			const Place at = in.Spot(), turn = in.Spot(), scale = in.Spot();
			if (shape == shapes.end())
				continue;
			for (const Place &corner : shape->second) {
				Place p = Turned(corner, turn);
				p = {p.x * scale.x + at.x, p.y * scale.y + at.y, p.z * scale.z + at.z};
				corners.push_back({p.y, p.x, p.z}); // objects are the other way round
			}
		}
		return in.ok;
	}
}

std::vector<uint8_t> ReadMapFile(const std::string &path)
{
	std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
	return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

bool ZoneWalls::Load(const std::string &path, std::string &error)
{
	const std::vector<uint8_t> bytes = ReadMapFile(path);
	Reader in{bytes.data(), bytes.data() + bytes.size()};
	const uint32_t version = in.Get<uint32_t>();
	std::vector<Place> corners;
	std::vector<uint8_t> data;
	bool ok = false;
	if (version == 0x01000000)
		ok = ReadV1(in, corners);
	else if (version == 0x02000000) {
		const uint32_t packed = in.Get<uint32_t>();
		in.Get<uint32_t>();
		if (in.Has(packed, 1) && Inflate::Zlib(in.at, packed, data)) {
			Reader inside{data.data(), data.data() + data.size()};
			ok = ReadV2(inside, corners, error);
		}
	}
	if (!ok || corners.empty()) {
		if (error.empty())
			error = bytes.empty() ? "it isn't there" : "it can't be read";
		return false;
	}
	Build(corners);
	return true;
}

void ZoneWalls::Build(const std::vector<Place> &corners)
{
	std::vector<Triangle> all(corners.size() / 3);
	std::vector<uint32_t> order(all.size());
	for (uint32_t i = 0; i < all.size(); ++i) {
		const Place &a = corners[i * 3];
		all[i] = {a, Less(corners[i * 3 + 1], a), Less(corners[i * 3 + 2], a)};
		order[i] = i;
	}
	m_nodes.clear();
	m_triangles.clear();
	if (all.empty())
		return;
	m_nodes.reserve(all.size() / 2);
	Split(order, all, 0, static_cast<uint32_t>(all.size()), 0);
	m_nodes.shrink_to_fit();
	m_triangles.reserve(all.size());
	for (uint32_t i : order)
		m_triangles.push_back(all[i]);
}

void ZoneWalls::Split(std::vector<uint32_t> &order, const std::vector<Triangle> &all, uint32_t first, uint32_t count, int depth)
{
	constexpr uint32_t LeafSize = 4;
	constexpr int MaxDepth = 40; // Hit's list is this long
	const size_t me = m_nodes.size();
	m_nodes.emplace_back();
	float low[3], high[3], mid_low[3], mid_high[3];
	std::fill_n(low, 3, 1e30f), std::fill_n(high, 3, -1e30f);
	std::fill_n(mid_low, 3, 1e30f), std::fill_n(mid_high, 3, -1e30f);
	auto middle = [&all](uint32_t t, int axis) { // three times it
		return 3 * Along(all[t].a, axis) + Along(all[t].ab, axis) + Along(all[t].ac, axis);
	};
	for (uint32_t i = first; i < first + count; ++i) {
		const Triangle &t = all[order[i]];
		for (int axis = 0; axis < 3; ++axis) {
			const float a = Along(t.a, axis), b = a + Along(t.ab, axis), c = a + Along(t.ac, axis);
			low[axis] = std::min({low[axis], a, b, c});
			high[axis] = std::max({high[axis], a, b, c});
			mid_low[axis] = std::min(mid_low[axis], middle(order[i], axis));
			mid_high[axis] = std::max(mid_high[axis], middle(order[i], axis));
		}
	}
	for (int axis = 0; axis < 3; ++axis) {
		m_nodes[me].low[axis] = low[axis] - 0.01f;
		m_nodes[me].high[axis] = high[axis] + 0.01f;
	}
	if (count <= LeafSize || depth >= MaxDepth) {
		m_nodes[me].first = first;
		m_nodes[me].count = count;
		return;
	}
	int axis = 0;
	for (int other = 1; other < 3; ++other)
		if (mid_high[other] - mid_low[other] > mid_high[axis] - mid_low[axis])
			axis = other;
	const uint32_t half = count / 2;
	std::nth_element(order.begin() + first, order.begin() + first + half, order.begin() + first + count,
		[&](uint32_t a, uint32_t b) { return middle(a, axis) < middle(b, axis); });
	Split(order, all, first, half, depth + 1);
	m_nodes[me].first = static_cast<uint32_t>(m_nodes.size());
	Split(order, all, first + half, count - half, depth + 1);
}

float ZoneWalls::Hit(const Place &from, const Place &to, bool any) const
{
	float best = 1;
	if (m_nodes.empty())
		return best;
	const Place way = Less(to, from);
	const float start[3] = {from.x, from.y, from.z};
	float over[3];
	for (int axis = 0; axis < 3; ++axis) {
		const float d = Along(way, axis);
		over[axis] = 1 / (std::fabs(d) > 1e-9f ? d : 1e-9f);
	}
	uint32_t waiting[64];
	int count = 0;
	waiting[count++] = 0;
	while (count > 0) {
		const uint32_t n = waiting[--count];
		const Node &node = m_nodes[n];
		float in = 0, out = best;
		for (int axis = 0; axis < 3; ++axis) {
			const float a = (node.low[axis] - start[axis]) * over[axis], b = (node.high[axis] - start[axis]) * over[axis];
			in = std::max(in, std::min(a, b));
			out = std::min(out, std::max(a, b));
		}
		if (in > out)
			continue;
		if (node.count == 0) {
			waiting[count++] = node.first;
			waiting[count++] = n + 1;
			continue;
		}
		for (uint32_t i = node.first; i < node.first + node.count; ++i) {
			const Triangle &t = m_triangles[i];
			const Place p = Cross(way, t.ac);
			const float det = Dot(t.ab, p);
			if (std::fabs(det) < 1e-9f)
				continue;
			const Place s = Less(from, t.a);
			const float u = Dot(s, p) / det;
			if (u < -1e-5f || u > 1 + 1e-5f)
				continue;
			const Place q = Cross(s, t.ab);
			const float v = Dot(way, q) / det;
			if (v < -1e-5f || u + v > 1 + 1e-5f)
				continue;
			const float at = Dot(t.ac, q) / det;
			if (at >= 0 && at < best) {
				best = at;
				if (any)
					return best;
			}
		}
	}
	return best;
}

bool ZoneWalls::Clear(const Place &from, const Place &to) const
{
	return Hit(from, to, true) >= 1;
}

bool ZoneWalls::Floor(const Place &at, float up, float down, float &z) const
{
	const float hit = Hit({at.x, at.y, at.z + up}, {at.x, at.y, at.z - down}, false);
	if (hit >= 1)
		return false;
	z = at.z + up - hit * (up + down);
	return true;
}

void ZoneWalls::Raise(Place &feet, float up) const
{
	Floor(feet, up, 0, feet.z);
}

bool ZoneWalls::CanWalk(const Place &from, const Place &to, std::vector<Place> *steps) const
{
	constexpr float Stride = 4;
	constexpr float Climb = 5, Drop = 12; // in one stride
	constexpr float Knee = 2.2f, Chest = 5, Side = 1;
	const float d = FlatDistance(from, to);
	const int count = std::max(1, static_cast<int>(std::ceil(d / Stride)));
	const float sx = d > 0.01f ? -(to.y - from.y) / d * Side : 0, sy = d > 0.01f ? (to.x - from.x) / d * Side : 0;
	Place last = from;
	for (int i = 1; i <= count; ++i) {
		const float part = static_cast<float>(i) / static_cast<float>(count);
		Place next = {from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part, last.z};
		if (!Floor(next, Climb, Drop, next.z))
			return false;
		auto clear = [&](float side, float height) {
			return Clear({last.x + sx * side, last.y + sy * side, last.z + height}, {next.x + sx * side, next.y + sy * side, next.z + height});
		};
		if (!clear(0, Knee) || !clear(0, Chest) || !clear(1, 3) || !clear(-1, 3))
			return false;
		if (steps)
			steps->push_back(next);
		last = next;
	}
	return std::fabs(last.z - to.z) < 6; // the same floor
}
