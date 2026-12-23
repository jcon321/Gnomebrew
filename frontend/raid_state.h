#pragma once

// What CRaid keeps of a raid (frontend/raid.h), without its windows and messages, for a switch (ours:
// HeadlessClientBots.md, Switching): Raid saves and restores one, and a bot keeps its own up to date, so
// that the player finds the raid as it is.

#include "zone_session.h"

#include <array>
#include <cstdint>
#include <string>

struct RaidState
{
	static constexpr int MaxMembers = 72, MaxLooters = 9;

	struct Member
	{
		std::string name;
		uint16_t class_id = 0;
		uint8_t level = 0;
		bool flag = false;            // +0xca, the byte before group leader in InitializeRaid's list
		bool group_leader = false;    // +0xcb
		uint32_t group = 0xffffffff;  // +0xcc: 0..9, or -1 in none
	};

	std::array<bool, MaxMembers> used{};
	std::array<Member, MaxMembers> members;
	int count = 0;
	uint32_t raid_id = 0;
	std::string leader, inviter;
	uint32_t state = 1; // 1 none, 2 invited, 4 in a raid
	bool invite_new = false;
	bool leading = false;
	uint32_t loot_type = 1;
	std::array<std::string, MaxLooters> looters;
	uint32_t level_sum = 0;

	bool InRaid() const { return (state & 4) != 0; }
	int Find(const std::string &name) const; // in any case; -1 none
	void Reset(); // ResetRaid: the invitation's inviter stays
	void Apply(const ZoneRaid &r, const std::string &me); // OP_RaidUpdate, as Raid::ZoneEvent takes it
};
