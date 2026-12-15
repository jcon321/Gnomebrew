#pragma once

// eqgame's player against player rules, by the server's ruleset (OP_LogServer's, DAT_006ec740: 0 none,
// 1 Rallos Zek, 2 the race teams of Tallon and Vallon Zek, 4 the deity teams of Sullon Zek):
//   - EQPlayer::AllowedToAttack (@0050996a), asked by CanIHit of a swing or shot (spell -1) and by
//     HitBySpell of a spell landing on us (the caster first).
//   - EQPlayer::NotOnSameDeity (@005097d2) and EQPlayer_WhatDeityAlliance (@0050976e).
// The zone has the last word on all of it; this is what the client refuses, or won't take, by itself.

#include <cstdint>

struct SpellInfo;

namespace pvp
{
	constexpr uint32_t RaceTeams = 2, DeityTeams = 4;

	// EQPlayer_WhatDeityAlliance: 1, 2 or 3 by deity; 0 the agnostic and anyone else.
	int DeityAlliance(int deity);
	// EQPlayer::NotOnSameDeity(this, other, spell): `deity` has a team and `other` isn't on it. A GM
	// as the other is on everyone's, unless it's asked of a spell.
	bool NotOnSameDeity(int deity, int other, bool other_gm, bool spell);

	// What AllowedToAttack reads of an EQPlayer.
	struct Fighter
	{
		uint16_t id = 0;
		uint8_t type = 0; // 0 a player, 1 an NPC, 2 and 3 corpses
		uint16_t race = 0;
		int level = 0;
		uint8_t pvp = 0; // IsPlayerKill
		int guild = -1;
		bool gm = false;
		int deity = 0;
		uint8_t water = 0;       // SwimmingWaterType
		bool arena = false;      // SwimmingUnknown2: our feet's region is an arena's
		bool us = false;         // it has a CharInfo
		bool become_npc = false; // ours (+0xd14): an NPC to fight
		int npc_max_level = 0;   // ActorInfo+0x420, /becomenpc's: the highest level we fight then (0 any)
		bool in_our_group = false; // EQ_PC::IsAGroupMember of its name
	};

	struct Rules
	{
		uint32_t ruleset = 0;
		bool newbie_zone = false; // EQWorldData::IsNewbieZone of the zone
		bool dueling = false;     // DAT_00798678
		uint16_t opponent = 0;    // DAT_00798674
	};

	// `attacker_owner` and `target_owner` are the owners of a pet, null for none (or one not here).
	// `spell` is null for a swing or shot (eqgame's -1).
	bool AllowedToAttack(const Fighter &attacker, const Fighter &target, const Fighter *attacker_owner,
		const Fighter *target_owner, const Rules &rules, const SpellInfo *spell);

	// HitBySpell's own refusal before that: a beneficial spell from a player not in our group whose
	// first effect is an invisibility (SPA 12, 28, 29), or Torpor (1576), or one with a dispel (27)
	// unless the caster's a GM.
	bool OnlyFromGroup(const SpellInfo &spell, bool caster_gm);
}
