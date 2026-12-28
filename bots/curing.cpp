#include "curing.h"

#include "buffs.h"
#include "spell_file.h"

#include <algorithm>

namespace
{
	enum : int { Hp = 0, AttackSpeed = 11, Mana = 15, Blind = 20, Disease = 35, Poison = 36, Curse = 116, Blank = 254 };

	// The counters it starts with: Mob's CalculateCounters, the first kind there is.
	int Counters(const SpellInfo &spell, int kind)
	{
		int total = 0;
		for (int i = 0; i < 12; ++i)
			if (spell.spas[i] == kind && spell.base[i] > 0)
				total += spell.base[i];
		return total;
	}

	int Effect(const SpellInfo &spell, int level, int spa)
	{
		int total = 0;
		for (int i = 0; i < 12; ++i)
			if (spell.spas[i] == spa && spell.base[i] != 0)
				total += Buffs::Value(spell, level, i, nullptr);
		return total;
	}
}

int CuresWhat(const SpellInfo &spell)
{
	// On one of us or our group; the pets' heals (14) cure too, and songs aren't cast as spells are.
	if (!spell.good_effect || spell.duration_formula != 0 || spell.mana <= 0 || (spell.target_type != 5 && spell.target_type != 3 && spell.target_type != 41) ||
		spell.HasSpa(Hp))
		return 0;
	int cures = 0;
	for (int i = 0; i < 12; ++i) {
		if (spell.spas[i] == Blind)
			cures |= CuresBlindness;
		if (spell.base[i] >= 0)
			continue;
		cures |= spell.spas[i] == Poison ? CuresPoison : spell.spas[i] == Disease ? CuresDisease : spell.spas[i] == Curse ? CuresCurse : 0;
	}
	return cures;
}

int CastsToCure(const SpellInfo &cure, const SpellInfo &ailment, int ailment_level)
{
	constexpr int Most = 6;
	const int cures = CuresWhat(cure);
	if ((cures & CuresBlindness) != 0 && ailment.HasSpa(Blind))
		return 1;
	int left = 0;
	for (int kind : {Poison, Disease, Curse})
		if (left == 0)
			left = Counters(ailment, kind);
	if (left <= 0)
		return 0;
	int each = 0;
	for (int i = 0; i < 12; ++i) {
		const int kind = cure.spas[i];
		if ((kind != Poison && kind != Disease && kind != Curse) || cure.base[i] >= 0 || Counters(ailment, kind) == 0)
			continue;
		// Sony's, and the zone keeps it: the cure's effect against whatever the ailment has in the same place.
		const int there = ailment.spas[i] != Blank && ailment.base[i] != 0 ? Buffs::Value(ailment, ailment_level, i, nullptr) : 0;
		if (cure.base[i] + there <= 6)
			each -= cure.base[i];
	}
	const int casts = each > 0 ? (left + each - 1) / each : 0;
	return casts <= Most ? casts : 0;
}

std::vector<Ailment> AilmentsOf(const SpellFile &spells, const ZoneBuff (&buffs)[ZoneProfile::BuffSlots])
{
	std::vector<Ailment> ailments;
	for (const ZoneBuff &b : buffs) {
		const SpellInfo *spell = b.type != 0 ? spells.Find(b.spell) : nullptr;
		if (!spell || spell->good_effect ||
			(!spell->HasSpa(Blind) && Counters(*spell, Poison) == 0 && Counters(*spell, Disease) == 0 && Counters(*spell, Curse) == 0))
			continue;
		Ailment a;
		a.spell = b.spell;
		a.level = b.level;
		a.ticks = b.duration;
		a.damage = std::max(-Effect(*spell, b.level, Hp), 0);
		const int speed = Effect(*spell, b.level, AttackSpeed);
		a.hinders = (speed > 0 && speed < 100) || Effect(*spell, b.level, Mana) < 0 || spell->HasSpa(Blind);
		a.name = spell->name;
		ailments.push_back(a);
	}
	return ailments;
}

std::string CorpseOwner(const std::string &name)
{
	// An NPC's has "s_corpse" (Corpse::Corpse, and ours, CorpseName).
	const size_t at = name.find("'s corpse");
	return at != std::string::npos ? name.substr(0, at) : std::string();
}
