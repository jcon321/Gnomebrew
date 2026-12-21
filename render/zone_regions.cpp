#include "zone_regions.h"

#include <algorithm>
#include <cstring>

namespace render
{
	namespace
	{
		// The prefixes GetEnvironment checks, in its order.
		bool Known(const std::string &type, Environment &environment)
		{
			static const struct
			{
				const char *prefix;
				Environment environment;
			} prefixes[] = {
				{"DR", Environment::Dry}, {"WT", Environment::Water}, {"LA", Environment::Lava}, {"SL", Environment::Slime},
				{"VW", Environment::VWater}, {"W2", Environment::Water2}, {"W3", Environment::Water3},
			};
			for (const auto &p : prefixes) {
				if (std::strncmp(type.c_str(), p.prefix, 2) == 0) {
					environment = p.environment;
					return true;
				}
			}
			return false;
		}
	}

	void ZoneRegions::Load(const WldRegionMap &map)
	{
		m_nodes = map.nodes;
		m_regions = map.regions;
		m_types.assign(map.region_count, {});
		m_flags.assign(map.region_count, 0);
		auto flag = [](const std::string &type) -> uint32_t {
			return type.compare(0, 2, "WT") == 0 ? WaterFlag : type.compare(0, 2, "SL") == 0 ? SlimeFlag
			     : type.compare(0, 2, "LA") == 0 ? LavaFlag : 0;
		};
		for (const auto &group : map.groups) {
			const std::string &type = group.name.size() < 20 && !group.user_data.empty() ? group.user_data : group.name;
			// The user data's prefix, unless the name has one of its own.
			uint32_t flags = flag(group.name) ? flag(group.name) : flag(group.user_data);
			for (uint32_t region : group.regions)
				if (region < m_types.size()) {
					m_types[region].push_back(type);
					m_flags[region] |= flags;
				}
		}
	}

	uint32_t ZoneRegions::Flags(int region) const
	{
		return region >= 0 && region < static_cast<int>(m_flags.size()) ? m_flags[region] : 0;
	}

	bool ZoneRegions::SegmentEnters(const Vec3 &from, const Vec3 &to, uint32_t mask, float &fraction, uint32_t &flags) const
	{
		// Down both sides of a split the segment crosses, the side `from` is on first, so the
		// first region found with the flags is the nearest.
		auto walk = [&](auto &self, int32_t index, float t0, float t1) -> bool {
			if (index < 1 || index > static_cast<int32_t>(m_nodes.size()))
				return false;
			const WldRegionMap::Node &node = m_nodes[index - 1];
			if (node.region != 0) {
				uint32_t found = Flags(node.region - 1) & mask;
				if (!found)
					return false;
				fraction = t0;
				flags = found;
				return true;
			}
			Vec3 a = from + (to - from) * t0, b = from + (to - from) * t1;
			float da = a.x * node.normal.x + a.y * node.normal.y + a.z * node.normal.z + node.distance;
			float db = b.x * node.normal.x + b.y * node.normal.y + b.z * node.normal.z + node.distance;
			if (da >= 0 && db >= 0)
				return self(self, node.front, t0, t1);
			if (da < 0 && db < 0)
				return self(self, node.back, t0, t1);
			float t = t0 + (t1 - t0) * (da / (da - db));
			int32_t near_side = da >= 0 ? node.front : node.back, far_side = da >= 0 ? node.back : node.front;
			return self(self, near_side, t0, t) || self(self, far_side, t, t1);
		};
		return walk(walk, m_nodes.empty() ? 0 : 1, 0, 1);
	}

	int ZoneRegions::RegionAt(const Vec3 &point) const
	{
		// t3dGetRegionNumberFromWorldAndXYZ: down the tree from the first node.
		int32_t index = m_nodes.empty() ? 0 : 1;
		while (index >= 1 && index <= static_cast<int32_t>(m_nodes.size())) {
			const WldRegionMap::Node &node = m_nodes[index - 1];
			if (node.region != 0)
				return node.region - 1;
			float side = point.x * node.normal.x + point.y * node.normal.y + point.z * node.normal.z;
			index = side < -node.distance ? node.back : node.front;
		}
		return -1;
	}

	std::vector<int> ZoneRegions::RegionsTouched(const Vec3 &center, float radius) const
	{
		// Down the front of each split, and the back too when the sphere crosses it.
		std::vector<int> regions;
		std::vector<int32_t> pending;
		if (!m_nodes.empty())
			pending.push_back(1);
		while (!pending.empty()) {
			int32_t index = pending.back();
			pending.pop_back();
			if (index < 1 || index > static_cast<int32_t>(m_nodes.size()))
				continue;
			const WldRegionMap::Node &node = m_nodes[index - 1];
			if (node.region != 0) {
				regions.push_back(node.region - 1);
				continue;
			}
			float side = center.x * node.normal.x + center.y * node.normal.y + center.z * node.normal.z + node.distance;
			if (side < -radius) {
				pending.push_back(node.back);
				continue;
			}
			if (side <= radius)
				pending.push_back(node.back);
			pending.push_back(node.front);
		}
		std::sort(regions.begin(), regions.end());
		regions.erase(std::unique(regions.begin(), regions.end()), regions.end());
		return regions;
	}

	std::vector<int> ZoneRegions::RegionsTouched(const std::array<Vec3, 8> &corners) const
	{
		std::vector<int> regions;
		std::vector<int32_t> pending;
		if (!m_nodes.empty())
			pending.push_back(1);
		while (!pending.empty()) {
			int32_t index = pending.back();
			pending.pop_back();
			if (index < 1 || index > static_cast<int32_t>(m_nodes.size()))
				continue;
			const WldRegionMap::Node &node = m_nodes[index - 1];
			if (node.region != 0) {
				regions.push_back(node.region - 1);
				continue;
			}
			bool front = false, back = false;
			for (const Vec3 &c : corners) {
				if (c.x * node.normal.x + c.y * node.normal.y + c.z * node.normal.z + node.distance < 0)
					back = true;
				else
					front = true;
				if (front && back)
					break;
			}
			if (!front) {
				pending.push_back(node.back);
				continue;
			}
			if (back)
				pending.push_back(node.back);
			pending.push_back(node.front);
		}
		std::sort(regions.begin(), regions.end());
		regions.erase(std::unique(regions.begin(), regions.end()), regions.end());
		return regions;
	}

	std::vector<int> ZoneRegions::VisibleRegions(int region) const
	{
		std::vector<int> out;
		if (region < 0 || region >= static_cast<int>(m_regions.size()))
			return out;
		const WldRegionMap::Region &r = m_regions[region];
		const std::vector<uint8_t> &d = r.pvs;
		int next = 0; // the region the next run starts at
		auto skip = [&](int n) { next += n; };
		auto take = [&](int n) {
			for (; n > 0; --n)
				out.push_back(next++);
		};
		if (r.pvs_encoding == 1) {
			// Words: 0x0000 skip the low 14 bits; 0x4000 skip bits 7..13, take 0..6; 0x8000 take
			// bits 7..13, skip 0..6; 0xc000 take the low 14.
			for (uint32_t i = 0; i < r.pvs_count && i * 2 + 1 < d.size(); ++i) {
				int w = d[i * 2] | d[i * 2 + 1] << 8;
				int low = w & 0x3fff;
				switch (w & 0xc000) {
				case 0x0000: skip(low); break;
				case 0x4000: skip(low >> 7); take(w & 0x7f); break;
				case 0x8000: take(low >> 7); skip(w & 0x7f); break;
				default: take(low); break;
				}
			}
		}
		else if (r.pvs_encoding == 2) {
			// Bytes: 0x3f and 0xff with a word after (skip, take); else by the top two bits, 0x00
			// skip the low 6, 0x40 skip bits 3..5 then take 0..2, 0x80 take 3..5 then skip 0..2,
			// 0xc0 take the low 6.
			size_t i = 0;
			while (i < d.size()) {
				int b = d[i];
				if ((b == 0x3f || b == 0xff) && i + 2 < d.size()) {
					int n = d[i + 1] | d[i + 2] << 8;
					if (b == 0x3f)
						skip(n);
					else
						take(n);
					i += 3;
					continue;
				}
				switch (b & 0xc0) {
				case 0x00: skip(b & 0x3f); break;
				case 0x40: skip((b & 0x3f) >> 3); take(b & 7); break;
				case 0x80: take((b & 0x3f) >> 3); skip(b & 7); break;
				default: take(b & 0x3f); break;
				}
				++i;
			}
		}
		else {
			// The words in order, with the region itself put in before the first past it.
			uint32_t i = 0;
			for (; i < r.pvs_count && i * 2 + 1 < d.size() && (d[i * 2] | d[i * 2 + 1] << 8) < region; ++i)
				out.push_back(d[i * 2] | d[i * 2 + 1] << 8);
			out.push_back(region);
			for (; i < r.pvs_count && i * 2 + 1 < d.size(); ++i)
				out.push_back(d[i * 2] | d[i * 2 + 1] << 8);
		}
		return out;
	}

	bool ZoneRegions::RegionSphere(int region, Vec3 &center, float &radius) const
	{
		if (region < 0 || region >= static_cast<int>(m_regions.size()) || !m_regions[region].sphere)
			return false;
		const WldRegionMap::Region &r = m_regions[region];
		center = {r.center.x, r.center.y, r.center.z};
		radius = r.radius;
		return true;
	}

	const std::vector<std::string> &ZoneRegions::Types(int region) const
	{
		static const std::vector<std::string> none;
		return region >= 0 && region < static_cast<int>(m_types.size()) ? m_types[region] : none;
	}

	Environment ZoneRegions::EnvironmentAt(const Vec3 &point, bool *zone_line) const
	{
		if (zone_line)
			*zone_line = false;
		for (const std::string &type : Types(RegionAt(point))) {
			if (zone_line && type.size() > 4 && type[3] == 'T' && type[4] == 'P')
				*zone_line = true;
			Environment environment;
			if (Known(type, environment))
				return environment;
		}
		return Environment::Dry;
	}

	ZoneRegions::Feet ZoneRegions::FeetAt(const Vec3 &point) const
	{
		Feet feet;
		for (const std::string &type : Types(RegionAt(point))) {
			Known(type, feet.environment);
			if (type.size() > 2 && type[2] == 'P')
				feet.arena = true;
			if (type.size() > 4 && type[3] == 'T' && type[4] == 'P')
				feet.zone_line = type;
			if (type.size() > 32 && type[32] == 'S')
				feet.slippery = true;
		}
		return feet;
	}
}
