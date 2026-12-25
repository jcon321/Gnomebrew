#include "strikes.h"

#include "inventory.h"
#include "skills.h"
#include "zone_session.h"

#include <algorithm>

namespace Strikes
{
	namespace
	{
		// A 2 s stun, or a spell broken off, now and then (Mob::TryBashKickStun): worth more than the point or
		// two between a kick and a slam.
		constexpr float Stun = 5;

		// EQ::skills::GetSkillBaseDamage: the average of a hit, more or less.
		int Base(int skill, int value)
		{
			const int base = skill == Bash ? 2 : skill == Kick ? 3 : skill == DragonPunch ? 12 : skill == FlyingKick ? 25
			               : skill == RoundKick ? 5 : skill == EagleStrike ? 7 : 4;
			return base + (value >= 25) + (value >= 75) + (value >= 125) + (value >= 175);
		}
	}

	const char *Name(int skill, int race)
	{
		switch (skill) {
		case Backstab: return "backstab";
		case Bash: return "bash";
		case DragonPunch: return race == 128 ? "tail rake" : "dragon punch";
		case EagleStrike: return "eagle strike";
		case FlyingKick: return "flying kick";
		case Kick: return "kick";
		case RoundKick: return "round kick";
		case TigerClaw: return "tiger claw";
		default: return "";
		}
	}

	int ShownAs(int skill)
	{
		return skill == FlyingKick || skill == RoundKick ? Kick : skill == TigerClaw ? EagleStrike : skill;
	}

	Striker StrikerOf(const ZoneProfile &me, const std::map<int16_t, ZoneItem> &items, int race)
	{
		Striker who;
		who.class_id = me.class_id;
		who.level = me.level;
		who.big = race == 2 || race == 9 || race == 10;
		who.bashes = Skills::CanBash(me, items);
		if (auto it = items.find(Inventory::Secondary); it != items.end() && it->second.item_class == 0 && it->second.item_type == 8)
			who.shield_ac = it->second.ac;
		if (auto it = items.find(Inventory::Primary); it != items.end()) {
			who.pierces = it->second.item_type == 2;
			who.weapon_damage = it->second.damage;
		}
		who.skill = [&me](int skill) { return Skills::HasSkill(me, skill); };
		return who;
	}

	Strike Best(const Striker &who)
	{
		Strike best;
		float rate = 0;
		auto offer = [&](int skill, float worth) {
			const uint32_t reuse = Skills::Get(skill).reuse_ms;
			if (reuse == 0 || worth / static_cast<float>(reuse) <= rate)
				return;
			rate = worth / static_cast<float>(reuse);
			best = {skill, reuse, worth};
		};
		const int c = who.class_id;
		auto value = [&](int skill) { return who.skill ? who.skill(skill) : 0; };
		if (const int v = value(Backstab); c == 9 && v > 0 && who.pierces) {
			const float least = static_cast<float>(who.level) * (who.level >= 60 ? 2 : who.level > 50 ? 1.5f : 1);
			offer(Backstab, std::max((static_cast<float>(v) * 0.02f + 2) * static_cast<float>(who.weapon_damage), least));
		}
		// Only the classes the server lets.
		const int bash = value(Bash);
		if (who.big || (who.bashes && bash > 0 && (c == 1 || c == 2 || c == 3 || c == 5))) {
			int damage = bash > 0 ? Base(Bash, bash) : 1;
			if (bash > 0 && who.shield_ac > 0)
				damage += std::min(who.shield_ac, who.level / 5 + 2);
			offer(Bash, static_cast<float>(damage) + Stun);
		}
		if (const int v = value(Kick); v > 0 && (c == 1 || c == 4 || c == 7 || c == 15))
			offer(Kick, static_cast<float>(Base(Kick, v)) + (c == 1 && who.level >= 55 ? Stun : 0));
		if (c == 7) {
			for (int skill : {RoundKick, TigerClaw, EagleStrike, DragonPunch})
				if (const int v = value(skill); v > 0)
					offer(skill, static_cast<float>(Base(skill, v)));
			if (const int v = value(FlyingKick); v > 0) // it has a least damage too
				offer(FlyingKick, static_cast<float>(std::max(Base(FlyingKick, v), who.level * 4 / 5)));
		}
		return best;
	}
}
