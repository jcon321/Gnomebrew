#include "pvp_rules.h"

#include "spell_file.h"

#include <cstdlib>

namespace pvp
{
	namespace
	{
		constexpr int Invisibility = 12, BindAffinity = 25, CancelMagic = 27, InvisToUndead = 28, InvisToAnimals = 29,
					  Resurrect = 81;
		constexpr int ScaleOfWolf = 424, Torpor = 1576, CallOfTheHero = 1771;

		bool InvisibilityFirst(const SpellInfo &spell)
		{
			return spell.first_spa == Invisibility || spell.first_spa == InvisToUndead || spell.first_spa == InvisToAnimals;
		}
	}

	int DeityAlliance(int deity)
	{
		switch (deity) {
		case 201: case 203: case 206: case 211: return 3;
		case 202: case 205: case 207: case 209: case 213: case 214: case 216: return 2;
		case 204: case 208: case 210: case 212: case 215: return 1;
		default: return 0;
		}
	}

	bool NotOnSameDeity(int deity, int other, bool other_gm, bool spell)
	{
		if (other_gm && !spell)
			return false;
		int team = DeityAlliance(deity);
		return team != 0 && DeityAlliance(other) != team;
	}

	bool AllowedToAttack(const Fighter &attacker, const Fighter &target, const Fighter *attacker_owner,
		const Fighter *target_owner, const Rules &rules, const SpellInfo *spell)
	{
		// Us as an NPC to fight, either side: anyone, up to the highest level given when the
		// /becomenpc was our own (ActorInfo+0x420 is only set on the GM's client).
		if (attacker.us && attacker.type == 0 && attacker.become_npc)
			return attacker.npc_max_level < 1 || target.level <= attacker.npc_max_level;
		if (target.us && target.type == 0 && target.become_npc)
			return target.npc_max_level < 1 || attacker.level <= target.npc_max_level;
		int apart = std::abs(attacker.level - target.level); // a pet's own level, not its owner's
		auto never = [](uint16_t race) { return race == 72 || race == 141 || race == 73; };
		if (never(target.race) || never(attacker.race) || attacker.race == 114)
			return false;
		if (attacker.type != 1 && attacker.water != target.water && spell && spell->id != CallOfTheHero)
			return false;
		// Both in an arena: anything goes, but for a bind.
		if (attacker.arena && target.arena && (!spell || !spell->HasSpa(BindAffinity)))
			return true;
		if (attacker.id == target.id && spell)
			return true;

		// A player's pet counts as the player.
		const Fighter &them = target.type == 1 && target_owner && target_owner->type == 0 ? *target_owner : target;
		const Fighter &from = attacker.type == 1 && attacker_owner && attacker_owner->type == 0 ? *attacker_owner : attacker;
		if (them.type == 1 || from.type == 1)
			return true;

		bool beneficial = spell && spell->good_effect != 0;
		if (rules.dueling) {
			if (beneficial && them.pvp != from.pvp)
				return false;
			if (rules.opponent == them.id || rules.opponent == from.id)
				return true;
		}
		// Two guilded players' swings: left to the zone (the guild war check's all that's left of it).
		if (!spell && them.type == 0 && from.type == 0 && from.guild != -1 && them.guild != -1)
			return true;

		if (!beneficial) {
			bool grown = from.level >= 6 && them.level >= 6;
			// The race teams' own test is a stub that always says yes (ReturnTrueOr1 @0054f548).
			if (rules.ruleset == RaceTeams)
				return apart <= 8 && grown;
			if (rules.ruleset == DeityTeams && NotOnSameDeity(them.deity, from.deity, from.gm, spell != nullptr))
				return grown || !rules.newbie_zone;
			return them.pvp != 0 && from.pvp != 0 && apart <= 4 && grown;
		}

		if (from.gm)
			return true;
		bool group_only;
		if (spell->good_effect > 1) {
			if (them.type == 1 || from.type != 0)
				return false;
			group_only = !spell->HasSpa(Resurrect);
		}
		else
			group_only = InvisibilityFirst(*spell) || spell->id == ScaleOfWolf;
		if (group_only && !(them.us && from.in_our_group))
			return false;
		if (them.pvp != from.pvp || rules.dueling)
			return false;
		return !(rules.ruleset == DeityTeams && !spell->HasSpa(CancelMagic) &&
		         NotOnSameDeity(them.deity, from.deity, from.gm, true));
	}

	bool OnlyFromGroup(const SpellInfo &spell, bool caster_gm)
	{
		return spell.good_effect == 1 &&
		       (InvisibilityFirst(spell) || spell.id == Torpor || (spell.HasSpa(CancelMagic) && !caster_gm));
	}
}
