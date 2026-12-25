#include "spell_use.h"

#include "buffs.h"
#include "healing.h"
#include "spell_file.h"

#include <algorithm>
#include <set>

namespace
{
	constexpr int SpaHp = 0, SpaAttackSpeed = 11, SpaCharm = 22, SpaMez = 31, SpaRoot = 99;
	constexpr int SingleTarget = 5, Tap = 13; // target types

	struct Want
	{
		SpellUse use;
		int count;
	};

	// Gems by class, the most needed first.
	std::vector<Want> WantsOf(int class_id)
	{
		using U = SpellUse;
		switch (class_id) {
		case 2: return {{U::Heal, 4}, {U::Root, 1}};                              // cleric
		case 6: return {{U::Heal, 3}, {U::Nuke, 2}, {U::Root, 1}};                // druid
		case 10: return {{U::Heal, 3}, {U::Slow, 1}, {U::Nuke, 1}, {U::Root, 1}}; // shaman
		case 11:                                                                 // necromancer, magician
		case 13: return {{U::Nuke, 3}, {U::Root, 1}};
		case 12: return {{U::Nuke, 4}, {U::Root, 1}};                             // wizard
		case 14: return {{U::Mez, 2}, {U::Slow, 1}, {U::Root, 1}, {U::Nuke, 2}};  // enchanter
		default: return {{U::Heal, 2}};
		}
	}

	int EffectValue(const SpellInfo &spell, int level, int spa)
	{
		int total = 0;
		for (int i = 0; i < 12; ++i)
			if (spell.spas[i] == spa && spell.base[i] != 0)
				total += Buffs::Value(spell, level, i, nullptr);
		return total;
	}
}

const char *SpellUseName(SpellUse use)
{
	switch (use) {
	case SpellUse::Heal: return "heal";
	case SpellUse::Nuke: return "nuke";
	case SpellUse::Mez: return "mez";
	case SpellUse::Root: return "root";
	case SpellUse::Slow: return "slow";
	case SpellUse::Buff: return "buff";
	default: return "none";
	}
}

bool Taps(const SpellInfo &spell)
{
	return spell.target_type == Tap;
}

SpellUse UseOf(const SpellInfo &spell, int level)
{
	if (HealAmount(spell, level) > 0)
		return SpellUse::Heal;
	if (spell.good_effect || (spell.target_type != SingleTarget && !Taps(spell)) || spell.HasSpa(SpaCharm))
		return SpellUse::None;
	if (spell.duration_formula == 0)
		return EffectValue(spell, level, SpaHp) < 0 ? SpellUse::Nuke : SpellUse::None;
	if (spell.HasSpa(SpaMez))
		return SpellUse::Mez;
	if (spell.HasSpa(SpaRoot))
		return SpellUse::Root;
	if (int speed = EffectValue(spell, level, SpaAttackSpeed); speed > 0 && speed < 100)
		return SpellUse::Slow;
	return SpellUse::None;
}

int PowerOf(const SpellInfo &spell, int level)
{
	switch (UseOf(spell, level)) {
	case SpellUse::Heal: return HealAmount(spell, level);
	case SpellUse::Nuke: return -EffectValue(spell, level, SpaHp);
	case SpellUse::Mez:
		for (int i = 0; i < 12; ++i)
			if (spell.spas[i] == SpaMez)
				return spell.max[i]; // the server's rule: not on an NPC over it
		return 0;
	case SpellUse::Root: return Buffs::Duration(spell, level) * 6;
	case SpellUse::Slow: return 100 - EffectValue(spell, level, SpaAttackSpeed);
	default: return 0;
	}
}

std::vector<int> ChooseGems(const std::vector<const SpellInfo *> &known, int class_id, int level)
{
	std::vector<int> gems;
	for (const Want &want : WantsOf(class_id)) {
		std::vector<const SpellInfo *> of;
		for (const SpellInfo *spell : known)
			if (spell->ClassLevel(class_id) <= level && UseOf(*spell, level) == want.use &&
				(want.use == SpellUse::Heal || (spell->cast_ms <= 8000 && spell->recast_ms <= 30000)))
				of.push_back(spell);
		// The latest first, but the strongest slow and the mez that works on the highest level.
		std::stable_sort(of.begin(), of.end(), [&](const SpellInfo *a, const SpellInfo *b) {
			if (want.use == SpellUse::Slow || want.use == SpellUse::Mez)
				if (int pa = PowerOf(*a, level), pb = PowerOf(*b, level); pa != pb)
					return pa > pb;
			return a->ClassLevel(class_id) > b->ClassLevel(class_id);
		});
		std::vector<int> chosen;
		auto add = [&](const SpellInfo *spell) {
			if (static_cast<int>(chosen.size()) < want.count && std::find(chosen.begin(), chosen.end(), spell->id) == chosen.end())
				chosen.push_back(spell->id);
		};
		if (want.use == SpellUse::Heal && want.count > 3 && !of.empty()) {
			// The latest, and the biggest (Complete Healing) when it isn't one of them.
			for (size_t i = 0; i < of.size() && i + 1 < static_cast<size_t>(want.count); ++i)
				add(of[i]);
			add(*std::max_element(of.begin(), of.end(), [&](const SpellInfo *a, const SpellInfo *b) {
				return PowerOf(*a, level) < PowerOf(*b, level);
			}));
		}
		if (want.use == SpellUse::Nuke) { // against different resists before two against the same
			std::set<uint8_t> resists;
			int most = 0;
			for (const SpellInfo *spell : of)
				most = std::max(most, PowerOf(*spell, level));
			for (const SpellInfo *spell : of) // but not a weak one just for its resist
				if (PowerOf(*spell, level) * 3 >= most && resists.insert(spell->resist_type).second)
					add(spell);
		}
		for (const SpellInfo *spell : of)
			add(spell);
		gems.insert(gems.end(), chosen.begin(), chosen.end());
	}
	return gems;
}

Role RoleOf(int class_id)
{
	switch (class_id) {
	case 1: case 3: case 5: return Role::Tank;
	case 2: case 6: case 10: return Role::Healer;
	case 14: return Role::Control;
	case 11: case 12: case 13: return Role::Caster;
	default: return Role::Melee;
	}
}
