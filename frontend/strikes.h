#pragma once

// Which of its combat abilities a character should use, a bot or our own (HeadlessClientBots.md, Abilities). The server
// (Client::OPCombatAbility) has kick, bash, slam, backstab and all the monk's strikes on one timer, so using one
// is not using the others: it's the best for its time. No sessions, so it's tested on its own.

#include <cstdint>
#include <functional>
#include <map>

struct ZoneItem;
struct ZoneProfile;

struct Striker
{
	int class_id = 0, level = 1;
	bool big = false;     // an ogre, troll or barbarian: slams, with or without a shield
	bool bashes = false;  // a shield in hand, or a weapon that does for one (Skills::CanBash)
	int shield_ac = 0;    // 0 no shield
	bool pierces = false; // a one-handed piercing weapon in the primary hand
	int weapon_damage = 0;
	std::function<int(int)> skill; // our value of one, 0 when we haven't got it (Skills::HasSkill)
};

struct Strike
{
	int skill = 0; // 0 none
	uint32_t reuse_ms = 0; // without haste
	float worth = 0;       // damage a go, and what a stun is worth
};

namespace Strikes
{
	enum Skill
	{
		Backstab = 8, Bash = 10, DragonPunch = 21, EagleStrike = 23, FlyingKick = 26, Kick = 30, Mend = 32, RoundKick = 38, TigerClaw = 52,
	};
	const char *Name(int skill, int race); // "round kick"; 21 is an iksar's tail rake
	int ShownAs(int skill); // the kind of blow the zone tells everyone of (SkillDamageTypes)
	Strike Best(const Striker &who);
	// `me` and what they wear; keeps a reference to `me`.
	Striker StrikerOf(const ZoneProfile &me, const std::map<int16_t, ZoneItem> &items, int race);
}
