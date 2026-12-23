#include "raid_state.h"

#include <algorithm>
#include <cctype>

namespace
{
	bool Same(const std::string &a, const std::string &b)
	{
		return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) {
			return std::tolower(x) == std::tolower(y);
		});
	}
}

int RaidState::Find(const std::string &name) const
{
	for (int i = 0; i < MaxMembers; ++i)
		if (used[i] && Same(name, members[i].name))
			return i;
	return -1;
}

void RaidState::Reset()
{
	std::string kept = inviter;
	bool kept_new = invite_new;
	*this = RaidState();
	inviter = kept;
	invite_new = kept_new;
}

void RaidState::Apply(const ZoneRaid &r, const std::string &me)
{
	const int i = Find(r.name);
	switch (r.action) {
	case 0: { // a member joined
		auto open = std::find(used.begin(), used.end(), false);
		if (open == used.end())
			break;
		*open = true;
		Member &m = members[static_cast<size_t>(open - used.begin())];
		m = Member();
		m.name = r.name;
		m.class_id = r.class_id;
		m.level = r.level;
		m.group_leader = r.group_leader;
		m.group = static_cast<uint32_t>(r.param);
		++count;
		level_sum += r.level;
		break;
	}
	case 1: // one left
		if (Same(r.name, me))
			Reset();
		else if (i != -1) {
			level_sum -= members[i].level;
			members[i] = Member();
			used[i] = false;
			--count;
		}
		break;
	case 2: // a rename
		if (i != -1)
			members[i].name = r.renamed;
		if (Same(leader, r.name))
			leader = r.renamed;
		break;
	case 3: // into another group
		if (i != -1)
			members[i].group = static_cast<uint32_t>(r.param);
		break;
	case 4: // the invitation dropped
		state = 1;
		leader.clear();
		break;
	case 5:
	case 10:
		Reset();
		break;
	case 6: // the whole raid
		Reset();
		for (const ZoneRaidMember &in : r.members) {
			if (count == MaxMembers)
				break;
			members[count] = {in.name, in.class_id, in.level, in.flag, in.group_leader, in.group};
			used[count++] = true;
			level_sum += in.level;
		}
		raid_id = r.raid_id;
		loot_type = r.loot_type;
		for (size_t n = 0; n < r.looters.size() && n < looters.size(); ++n)
			looters[n] = r.looters[n];
		leader = r.leader;
		leading = Same(leader, me);
		state = 4;
		break;
	case 8: // we formed it
		leader = me;
		leading = true;
		raid_id = r.raid_id;
		state = 4;
		break;
	case 13: // a group's new leader
		if (i != -1) {
			for (int n = 0; n < MaxMembers; ++n)
				if (used[n] && members[n].group == static_cast<uint32_t>(r.param))
					members[n].group_leader = false;
			members[i].group_leader = true;
		}
		break;
	case 0x14: // the raid's new leader
		leader = r.name;
		leading = Same(leader, me);
		break;
	case 0x16:
		loot_type = static_cast<uint32_t>(r.param);
		if (loot_type == 1 || loot_type == 2)
			looters.fill({});
		break;
	case 0x17:
		if (auto empty = std::find(looters.begin(), looters.end(), std::string()); empty != looters.end())
			*empty = r.name;
		break;
	case 0x18:
		for (std::string &looter : looters)
			if (Same(looter, r.name))
				looter.clear();
		break;
	default:
		break;
	}
}
