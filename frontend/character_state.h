#pragma once

// Everything a client keeps of a character outside its ZoneSession, so that a switch (HeadlessClientBots.md,
// Switching) can hand one from the front end to a bot and back with its buffs, cast and timers right. A bot
// keeps the parts it has no use for, and gives them back as they were. Times are NowMs's (steady_clock's ms),
// which both sides run on. Ours: eqgame has no such thing.

#include "abilities.h"
#include "buffs.h"
#include "login_client.h"
#include "raid_state.h"
#include "spell_cast.h"

#include <cstdint>
#include <string>
#include <vector>

struct CharacterState
{
	// The way back through world, and in again after a lost connection.
	std::string user, password;
	LoginResult login;
	bool hired = false; // came in as a bot: it may change its own spells

	Buffs::State buffs;
	SpellCast::State cast;
	Abilities::State abilities;
	std::string group_leader;
	RaidState raid;

	uint16_t target = 0, toggle_target = 0;
	bool attack = false, attack_sent = false;
	uint64_t attack_timer_ms = 0, secondary_timer_ms = 0;
	bool range_ready = false, secondary_ready = false;
	int last_attack = 0;

	bool stunned = false, frozen = false, frozen_silent = false, knocked_out = false;
	uint64_t stun_until_ms = 0;
	uint64_t sat_ms = 0;
	int air = -1; // -1: the profile's
	uint64_t air_tick_ms = 0, breath_window_ms = 0;
	uint64_t hunger_ms = 0, drunk_ms = 0;
	int last_fatigue = 0;
	int save_ticks = 0;
	uint64_t save_tick_ms = 0;
	int run_walk_state = -1; // what the zone was told, -1 nothing
	bool lfg = false, approval_off = false;
	std::vector<uint8_t> rez_request; // a resurrection offered and not answered yet
};
