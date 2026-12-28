#include "spell_use.h"

#include "buffing.h"
#include "buffs.h"
#include "curing.h"
#include "healing.h"
#include "spell_file.h"

#include <algorithm>
#include <set>

namespace
{
	constexpr int SpaHp = 0, SpaAc = 1, SpaCha = 10, SpaAttackSpeed = 11, SpaCharm = 22, SpaMez = 31, SpaRaise = 81, SpaRoot = 99, SpaBlank = 254;
	constexpr int SingleTarget = 5, Tap = 13, Corpse = 15; // target types

	struct Want
	{
		SpellUse use;
		int count;
		BuffKind buff = BuffKind::None; // one that's cast in a fight
	};

	// Gems by class, the most needed first: what doesn't fit any more is left out.
	std::vector<Want> WantsOf(int class_id)
	{
		using U = SpellUse;
		switch (class_id) {
		case 2: return {{U::Heal, 4}, {U::Buff, 1, BuffKind::Regrowth}, {U::Cure, 1}, {U::Root, 1}}; // cleric
		case 3: return {{U::Heal, 2}, {U::Cure, 1}, {U::Buff, 1, BuffKind::Rune}};                    // paladin
		case 6: return {{U::Heal, 3}, {U::Nuke, 1}, {U::Dot, 1}, {U::Root, 1}, {U::Cure, 1}, {U::Nuke, 1}}; // druid
		case 10:                                                                                    // shaman
			return {{U::Heal, 2}, {U::Slow, 1}, {U::Dot, 1}, {U::Cure, 1}, {U::Root, 1}, {U::Buff, 1, BuffKind::Battle}, {U::Heal, 1}, {U::Nuke, 1}};
		case 11: return {{U::Dot, 3}, {U::Nuke, 3}, {U::Root, 1}};                                    // necromancer
		case 13: return {{U::Nuke, 3}, {U::Root, 1}};                                                // magician
		case 12: return {{U::Nuke, 4}, {U::Root, 1}};                                                // wizard
		case 14: return {{U::Mez, 2}, {U::Slow, 1}, {U::Buff, 1, BuffKind::Rune}, {U::Root, 1}, {U::Nuke, 2}}; // enchanter
		default: return {{U::Heal, 2}, {U::Cure, 1}, {U::Buff, 1, BuffKind::Battle}};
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
	case SpellUse::Dot: return "damage over time";
	case SpellUse::Cure: return "cure";
	case SpellUse::Raise: return "resurrection";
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
	if (spell.target_type == Corpse && spell.HasSpa(SpaRaise))
		return SpellUse::Raise;
	if (CuresWhat(spell) != 0)
		return SpellUse::Cure;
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
	if (spell.target_type == SingleTarget && spell.mana > 0 && EffectValue(spell, level, SpaHp) < 0) // not a song
		return SpellUse::Dot;
	return SpellUse::None;
}

int PowerOf(const SpellInfo &spell, int level)
{
	switch (UseOf(spell, level)) {
	case SpellUse::Heal: return HealAmount(spell, level);
	case SpellUse::Nuke:
	case SpellUse::Dot: return -EffectValue(spell, level, SpaHp);
	case SpellUse::Raise:
		for (int i = 0; i < 12; ++i)
			if (spell.spas[i] == SpaRaise)
				return spell.base[i];
		return 0;
	case SpellUse::Cure: { // how many of poison and disease, the common ones, then how strong
		int strength = 0;
		for (int i = 0; i < 12; ++i)
			strength -= std::min<int>(spell.base[i], 0);
		const int what = CuresWhat(spell);
		return (((what & CuresPoison) != 0) + ((what & CuresDisease) != 0)) * 1000 + strength;
	}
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

bool DotsStack(const SpellInfo &there, const SpellInfo &another, bool same_caster)
{
	auto ignored = [](int spa) { // BuffStacking::IsSPAIgnoredByStacking, of what these have; and the damage itself never clashes
		return spa == SpaHp || spa == SpaAc || spa == 24 || spa == 35 || spa == 36 || spa == 79 || spa == 116 || spa == 148 || spa == 149;
	};
	if (there.id == another.id) {
		// From two casters it's there twice, unless the server's file says otherwise (dot_stacking_exempt, which ours
		// lacks): that's for the ones that weaken it too.
		return !same_caster && std::all_of(std::begin(another.spas), std::end(another.spas), [&](int spa) {
			return spa == SpaBlank || spa == SpaCha || (ignored(spa) && spa != SpaAc);
		});
	}
	for (int i = 0; i < 12; ++i) {
		const int a = there.spas[i], b = another.spas[i];
		if (a == SpaBlank || b == SpaBlank)
			break;
		if (a == b && !ignored(b) && !(b == SpaCha && (there.base[i] == 0 || another.base[i] == 0)))
			return false;
	}
	return true;
}

std::vector<int> ChooseGems(const std::vector<const SpellInfo *> &known, int class_id, int level, const std::function<bool(const SpellInfo &)> &can)
{
	// What a damage over time does in a minute: few fights last longer.
	auto in_a_minute = [&](const SpellInfo &spell) { return PowerOf(spell, level) * std::min(Buffs::Duration(spell, level), 10); };
	std::vector<int> gems;
	for (const Want &want : WantsOf(class_id)) {
		std::vector<const SpellInfo *> of;
		const bool buff = want.use == SpellUse::Buff;
		for (const SpellInfo *spell : known)
			if (spell->ClassLevel(class_id) <= level && std::find(gems.begin(), gems.end(), spell->id) == gems.end() &&
				(buff ? BuffKindOf(*spell, level) == want.buff && (!can || can(*spell)) : UseOf(*spell, level) == want.use) &&
				(buff || want.use == SpellUse::Heal || (spell->cast_ms <= 8000 && spell->recast_ms <= 30000)))
				of.push_back(spell);
		// The latest first, but the strongest slow and the mez that works on the highest level.
		std::stable_sort(of.begin(), of.end(), [&](const SpellInfo *a, const SpellInfo *b) {
			if (buff)
				if (int pa = BuffAmount(*a, level, want.buff), pb = BuffAmount(*b, level, want.buff); pa != pb)
					return pa > pb;
			if (want.use == SpellUse::Dot)
				if (int pa = in_a_minute(*a), pb = in_a_minute(*b); pa != pb)
					return pa > pb;
			if (want.use == SpellUse::Slow || want.use == SpellUse::Mez || want.use == SpellUse::Cure)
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
		if (want.use == SpellUse::Dot) { // that can all be on it at once
			std::vector<const SpellInfo *> together;
			for (const SpellInfo *spell : of)
				if (std::all_of(together.begin(), together.end(), [&](const SpellInfo *other) { return DotsStack(*other, *spell, true); })) {
					together.push_back(spell);
					add(spell);
				}
			of.clear();
		}
		for (const SpellInfo *spell : of)
			add(spell);
		gems.insert(gems.end(), chosen.begin(), chosen.end());
	}
	if (gems.size() > MostGems)
		gems.resize(MostGems);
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
