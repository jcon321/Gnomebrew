#include "healing.h"

#include "buffs.h"
#include "spell_file.h"

#include <algorithm>

int HealAmount(const SpellInfo &spell, int level)
{
	// Beneficial, on one target (5), at once (no duration), its hit points up (SPA 0).
	if (!spell.good_effect || spell.target_type != 5 || spell.duration_formula != 0)
		return 0;
	int total = 0;
	for (int i = 0; i < 12; ++i)
		if (spell.spas[i] == 0 && spell.base[i] > 0)
			total += Buffs::Value(spell, level, i, nullptr);
	return std::max(total, 0);
}

namespace
{
	int ExpectedHp(const Patient &p, int cast_ms)
	{
		return static_cast<int>(static_cast<float>(p.hp) - p.damage_per_s * static_cast<float>(cast_ms) / 1000.0f);
	}

	int Percent(int hp, int max_hp)
	{
		return max_hp > 0 ? std::clamp(hp * 100 / max_hp, 0, 100) : 100;
	}
}

HealChoice ChooseHeal(const std::vector<Patient> &patients, const std::vector<HealSpell> &spells, int mana, int all_below)
{
	HealChoice best;
	int best_urgency = 0;
	int quickest = 0;
	for (const HealSpell &s : spells)
		if (s.mana <= mana && (quickest == 0 || s.cast_ms < quickest))
			quickest = s.cast_ms;
	if (quickest == 0)
		return best;

	for (size_t i = 0; i < patients.size(); ++i) {
		const Patient &p = patients[i];
		if (p.max_hp <= 0 || p.hp <= 0)
			continue;
		int expected = Percent(ExpectedHp(p, quickest), p.max_hp);
		int below = all_below > 0 ? all_below : p.priority ? HealPriorityBelow : HealBelow;
		int urgency = below - expected;
		if (urgency <= 0 || (best && urgency <= best_urgency))
			continue;

		// Of the spells that land in time (over a tenth left), the cheapest that fills them; when none
		// fills them, the one that heals most each second (the biggest when they aren't being hit).
		int chosen = -1;
		bool chosen_fills = false, chosen_in_time = false;
		for (size_t s = 0; s < spells.size(); ++s) {
			const HealSpell &spell = spells[s];
			if (spell.mana > mana || spell.amount <= 0)
				continue;
			int at_landing = ExpectedHp(p, spell.cast_ms);
			bool in_time = at_landing * 10 > p.max_hp || (p.damage_per_s <= 0 && at_landing > 0);
			bool fills = (at_landing + spell.amount) * 10 >= p.max_hp * 9;
			bool better;
			if (chosen < 0)
				better = true;
			else {
				const HealSpell &other = spells[static_cast<size_t>(chosen)];
				if (in_time != chosen_in_time)
					better = in_time;
				else if (!in_time)
					better = spell.cast_ms < other.cast_ms;
				else if (fills != chosen_fills)
					better = fills;
				else if (fills)
					better = spell.mana < other.mana;
				else if (p.damage_per_s > 0)
					better = static_cast<int64_t>(spell.amount) * std::max(other.cast_ms, 1) >
					         static_cast<int64_t>(other.amount) * std::max(spell.cast_ms, 1);
				else
					better = spell.amount > other.amount;
			}
			if (better) {
				chosen = static_cast<int>(s);
				chosen_fills = fills;
				chosen_in_time = in_time;
			}
		}
		if (chosen < 0)
			continue;
		best.patient = static_cast<int>(i);
		best.spell = chosen;
		best.expected = expected;
		best_urgency = urgency;
	}
	return best;
}

bool HealWasted(const Patient &patient, const HealSpell &spell)
{
	if (patient.max_hp <= 0 || patient.damage_per_s > 0)
		return false;
	int missing = patient.max_hp - patient.hp;
	return missing * 20 <= patient.max_hp && missing * 4 < spell.amount;
}
