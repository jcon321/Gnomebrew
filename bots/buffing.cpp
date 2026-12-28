#include "buffing.h"

#include "buffs.h"
#include "spell_file.h"
#include "spell_use.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace
{
	enum : int { Hp = 0, Ac = 1, Atk = 2, Move = 3, Str = 4, Dex = 5, Sta = 7, Speed = 11, Mana = 15, Absorb = 55, Shield = 59, MaxHp = 69, HealOverTime = 100 };
	constexpr int BattleAtk = 50; // attack that's worth a cast in a fight
	constexpr int ResistSpa[] = {50, 46, 47, 48, 49}; // magic, fire, cold, poison, disease
	// A shorter one is for a fight. Haste and damage shields don't get long ones until later.
	constexpr int LeastTicks = 50, LeastTicksShort = 15; // 5 minutes, 90 s

	int Effect(const SpellInfo &spell, int level, int spa)
	{
		int total = 0;
		for (int i = 0; i < 12; ++i)
			if (spell.spas[i] == spa && spell.base[i] != 0)
				total += Buffs::Value(spell, level, i, nullptr);
		return total;
	}

	// Has one that's a matter of taste, of a moment, or of a price: a pet's pacing (30, 86), illusions, invisibility,
	// levitation, blindness and the rest.
	bool Odd(const SpellInfo &spell)
	{
		for (int spa : {12, 13, 14, 18, 21, 22, 23, 28, 29, 30, 31, 40, 55, 57, 58, 73, 78, 86, 87, 89, 94, 99, 100, 114, 150})
			if (spell.HasSpa(spa))
				return true;
		return false;
	}

	// One that stops blows and does nothing else, but for the little mana of Manaskin's. Not the Berserker line, which
	// takes agility for it.
	bool IsRune(const SpellInfo &spell)
	{
		bool absorbs = false;
		for (int i = 0; i < 12; ++i) {
			if (spell.spas[i] == Absorb)
				absorbs = true;
			else if (spell.spas[i] != 254 && spell.spas[i] != 148 && spell.spas[i] != 149 && spell.spas[i] != Mana && spell.base[i] != 0)
				return false;
		}
		return absorbs;
	}

	// A pet that stays and does as it's told. Not enchanters' animations, which only guard their owner and would wake
	// what's mezzed, nor what's gone in a minute (hammers, swords, a decoy, Rage of Zomm), nor familiars (108).
	bool Summons(const SpellInfo &spell)
	{
		if (spell.target_type != 6 || (!spell.HasSpa(33) && !spell.HasSpa(71) && !spell.HasSpa(106)))
			return false;
		for (const char *no : {"Animation", "SumHammer", "SumSword", "SumDecoy", "Burnout"})
			if (spell.teleport_zone.rfind(no, 0) == 0)
				return false;
		return true;
	}

	// The later the better; of the magicians' four of a level, water: it does the most damage and roots nothing.
	int PetRank(const SpellInfo &spell)
	{
		int level = 255;
		for (int c = 1; c <= 15; ++c)
			level = std::min(level, spell.ClassLevel(c));
		return level * 10000 + spell.mana * 2 + (spell.teleport_zone.find("Water") != std::string::npos ? 1 : 0);
	}

	// To compare any two: which of them someone would rather have.
	int Worth(const SpellInfo &spell, int level)
	{
		const int haste = Effect(spell, level, Speed);
		return Effect(spell, level, MaxHp) + Effect(spell, level, Ac) + Effect(spell, level, Mana) * 50 + (haste > 100 ? (haste - 100) * 10 : 0) +
			(Effect(spell, level, Str) + Effect(spell, level, Dex) + Effect(spell, level, Sta)) * 3 + Effect(spell, level, Hp) * 30 +
			Effect(spell, level, Absorb) + std::abs(Effect(spell, level, Shield)) * 15 + Effect(spell, level, Move) * 3 + Effect(spell, level, Atk) * 2;
	}

	// Whether another spell's effect counts as having some of this kind, or only another of its kind does.
	bool AnySpellCounts(BuffKind kind)
	{
		return kind >= BuffKind::Mana && kind != BuffKind::Battle; // a wolf's little attack doesn't do for Avatar's
	}
}

const char *BuffKindName(BuffKind kind)
{
	switch (kind) {
	case BuffKind::Pet: return "pet";
	case BuffKind::SelfShield: return "shield";
	case BuffKind::Health: return "health";
	case BuffKind::Symbol: return "more health";
	case BuffKind::Armor: return "armor";
	case BuffKind::Mana: return "mana regeneration";
	case BuffKind::Haste: return "haste";
	case BuffKind::Strength: return "strength";
	case BuffKind::Dexterity: return "dexterity";
	case BuffKind::DamageShield: return "damage shield";
	case BuffKind::Speed: return "run speed";
	case BuffKind::Rune: return "rune";
	case BuffKind::SelfRune: return "self rune";
	case BuffKind::ResistMagic: return "resist magic";
	case BuffKind::ResistFire: return "resist fire";
	case BuffKind::ResistCold: return "resist cold";
	case BuffKind::ResistPoison: return "resist poison";
	case BuffKind::ResistDisease: return "resist disease";
	case BuffKind::Battle: return "avatar";
	case BuffKind::Regrowth: return "heal over time";
	default: return "none";
	}
}

BuffKind BuffKindNamed(const std::string &name)
{
	std::string lower = name;
	for (char &c : lower)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	for (int kind = 1; kind <= static_cast<int>(LastBuffKind); ++kind)
		if (lower == BuffKindName(static_cast<BuffKind>(kind)))
			return static_cast<BuffKind>(kind);
	return BuffKind::None;
}

bool OnlyHelpsAPet(int item)
{
	// Mob::HasSpellReagent's petfocusItems.
	for (int focus : {20508, 28144, 11571, 11569, 11567, 11566, 11568, 6360, 6361, 6362, 6363})
		if (item == focus)
			return true;
	return false;
}

BuffKind BuffKindOf(const SpellInfo &spell, int level)
{
	if (Summons(spell))
		return BuffKind::Pet;
	const int target = spell.target_type; // 3 and 41 a group, 5 one, 6 ourselves
	if (spell.good_effect && spell.mana > 0 && spell.duration_formula != 0) { // songs have no mana
		if (IsRune(spell) && (target == 5 || target == 6))
			return target == 5 ? BuffKind::Rune : BuffKind::SelfRune;
		// Not Torpor and its like, which slow down whoever they're on.
		if (target == 5 && Effect(spell, level, HealOverTime) > 0 && !spell.HasSpa(Move) && !spell.HasSpa(Speed))
			return BuffKind::Regrowth;
		if (target == 5 && Effect(spell, level, Atk) >= BattleAtk && !Odd(spell))
			return BuffKind::Battle;
	}
	if (!spell.good_effect || (target != 3 && target != 5 && target != 6 && target != 41) || Odd(spell))
		return BuffKind::None;
	const bool short_ones = spell.HasSpa(Speed) || spell.HasSpa(Shield) || target == 6;
	if (int ticks = Buffs::Duration(spell, level); ticks != -1 && ticks < (short_ones ? LeastTicksShort : LeastTicks))
		return BuffKind::None;
	const int hp = Effect(spell, level, MaxHp), ac = Effect(spell, level, Ac);
	if (target == 6)
		return hp > 0 || ac > 0 ? BuffKind::SelfShield : BuffKind::None;
	if (hp > 0)
		return ac > 0 ? BuffKind::Health : BuffKind::Symbol;
	if (Effect(spell, level, Mana) > 0)
		return BuffKind::Mana;
	if (int speed = Effect(spell, level, Speed); speed != 0)
		return speed > 100 ? BuffKind::Haste : BuffKind::None;
	if (Effect(spell, level, Move) > 0)
		return BuffKind::Speed;
	if (Effect(spell, level, Atk) != 0) // Avatar and its like: for a fight
		return BuffKind::None;
	if (Effect(spell, level, Shield) != 0)
		return BuffKind::DamageShield;
	if (Effect(spell, level, Str) > 0)
		return BuffKind::Strength;
	if (Effect(spell, level, Dex) > 0)
		return BuffKind::Dexterity;
	if (ac > 0)
		return BuffKind::Armor;
	for (int i = 0; i < 5; ++i)
		if (Effect(spell, level, ResistSpa[i]) > 0)
			return static_cast<BuffKind>(static_cast<int>(BuffKind::ResistMagic) + i);
	return BuffKind::None;
}

int BuffAmount(const SpellInfo &spell, int level, BuffKind kind)
{
	switch (kind) {
	case BuffKind::Pet: return PetRank(spell);
	case BuffKind::SelfShield:
	case BuffKind::Health:
	case BuffKind::Symbol:
	case BuffKind::Armor: return Effect(spell, level, MaxHp) + Effect(spell, level, Ac);
	case BuffKind::Mana: return Effect(spell, level, Mana);
	case BuffKind::Haste: return std::max(Effect(spell, level, Speed) - 100, 0);
	case BuffKind::Strength: return Effect(spell, level, Str);
	case BuffKind::Dexterity: return Effect(spell, level, Dex);
	case BuffKind::DamageShield: return std::abs(Effect(spell, level, Shield));
	case BuffKind::Speed: return Effect(spell, level, Move);
	case BuffKind::Rune:
	case BuffKind::SelfRune: return Effect(spell, level, Absorb);
	case BuffKind::ResistMagic:
	case BuffKind::ResistFire:
	case BuffKind::ResistCold:
	case BuffKind::ResistPoison:
	case BuffKind::ResistDisease: return Effect(spell, level, ResistSpa[static_cast<int>(kind) - static_cast<int>(BuffKind::ResistMagic)]);
	case BuffKind::Battle: return Effect(spell, level, Atk);
	case BuffKind::Regrowth: return Effect(spell, level, HealOverTime);
	default: return 0;
	}
}

bool BuffFor(BuffKind kind, int class_id, bool tank)
{
	const Role role = RoleOf(class_id);
	switch (kind) {
	case BuffKind::None: return false;
	case BuffKind::Mana: return class_id != 1 && class_id != 7 && class_id != 9; // warriors, monks and rogues have none
	case BuffKind::Haste:
	case BuffKind::Strength:
	case BuffKind::Dexterity:
	case BuffKind::Battle: return role == Role::Tank || role == Role::Melee;
	case BuffKind::DamageShield:
	case BuffKind::Rune:
	case BuffKind::Regrowth: return tank;
	default: return true;
	}
}

std::vector<BuffSpell> ChooseBuffs(const std::vector<const SpellInfo *> &known, int class_id, int level,
	const std::function<bool(const SpellInfo &)> &can)
{
	std::vector<BuffSpell> all;
	for (const SpellInfo *spell : known) {
		if (spell->ClassLevel(class_id) > level)
			continue;
		BuffSpell b;
		b.kind = BuffKindOf(*spell, level);
		if (b.kind == BuffKind::None || !can(*spell))
			continue;
		b.spell = spell->id;
		b.amount = BuffAmount(*spell, level, b.kind);
		b.mana = spell->mana;
		b.ticks = Buffs::Duration(*spell, level);
		b.self = spell->target_type == 6;
		b.group = spell->target_type == 3 || spell->target_type == 41;
		b.range = b.group ? spell->aoe_range : spell->range;
		b.name = spell->name;
		// Client::CheckSpellLevelRestriction, by the lowest level any class gets it at. Not for a group's, cast on
		// ourselves.
		int lowest = 255;
		for (int c = 1; c <= 15; ++c)
			lowest = std::min(lowest, spell->ClassLevel(c));
		if (lowest > 50 && !b.group && !b.self)
			b.least_level = lowest / 2 + 15;
		all.push_back(b);
		// One against fire and cold, say, is both.
		if (IsResist(b.kind))
			for (int kind = static_cast<int>(b.kind) + 1; kind <= static_cast<int>(BuffKind::ResistDisease); ++kind)
				if (int amount = BuffAmount(*spell, level, static_cast<BuffKind>(kind)); amount > 0) {
					b.kind = static_cast<BuffKind>(kind);
					b.amount = amount;
					all.push_back(b);
				}
	}
	// The best first; of two as good, the cheaper. One of each for everybody, and one for the low.
	std::stable_sort(all.begin(), all.end(), [](const BuffSpell &a, const BuffSpell &b) {
		return a.kind != b.kind ? a.kind < b.kind : a.amount != b.amount ? a.amount > b.amount : a.mana < b.mana;
	});
	std::vector<BuffSpell> best;
	for (const BuffSpell &b : all)
		if (std::none_of(best.begin(), best.end(), [&](const BuffSpell &o) {
				return o.kind == b.kind && o.group == b.group && o.least_level <= b.least_level;
			}))
			best.push_back(b);
	return best;
}

std::vector<BotHooks::Buff> ListBuffs(const std::vector<const SpellInfo *> &known, int class_id, int level,
	const std::function<std::string(const SpellInfo &)> &why_not)
{
	const std::vector<BuffSpell> all = ChooseBuffs(known, class_id, level, [](const SpellInfo &) { return true; });
	const std::vector<BuffSpell> now = ChooseBuffs(known, class_id, level, [&](const SpellInfo &spell) { return why_not(spell).empty(); });
	std::vector<BotHooks::Buff> list;
	for (int k = 1; k <= static_cast<int>(LastBuffKind); ++k) {
		BotHooks::Buff buff;
		buff.kind = BuffKindName(static_cast<BuffKind>(k));
		for (bool group : {false, true}) {
			auto first = [&](const std::vector<BuffSpell> &from) { // the best (ChooseBuffs)
				auto it = std::find_if(from.begin(), from.end(), [&](const BuffSpell &s) { return static_cast<int>(s.kind) == k && s.group == group; });
				return it != from.end() ? &*it : nullptr;
			};
			const BuffSpell *best = first(all), *can = first(now);
			if (!best)
				continue;
			std::string &text = group ? buff.group : buff.one;
			text = can ? can->name : best->name;
			buff.can |= can != nullptr;
			if (can && can->spell == best->spell)
				continue;
			auto spell = std::find_if(known.begin(), known.end(), [&](const SpellInfo *s) { return s->id == best->spell; });
			text += " (" + (can ? best->name + ", " : "") + why_not(**spell) + ")";
		}
		if (!buff.one.empty() || !buff.group.empty())
			list.push_back(buff);
	}
	return list;
}

std::string ReagentName(int item)
{
	switch (item) {
	case 10015: return "Malachite";
	case 10019: return "Bloodstone";
	case 10020: return "Jasper";
	case 10024: return "Pearl";
	case 10026: return "Cat's Eye Agate";
	case 10028: return "Peridot";
	case 10029: return "Emerald";
	case 13070: return "Snake Scales";
	case 13073: return "Bone Chips";
	default: return "a reagent";
	}
}

BuffFit FitBuff(const SpellFile &spells, const ZoneBuff (&buffs)[BuffSlots], const BuffSpell &buff, int caster_level, int caster_class)
{
	BuffFit fit;
	const SpellInfo *spell = spells.Find(buff.spell);
	if (!spell)
		return fit;
	for (const ZoneBuff &b : buffs) {
		const SpellInfo *old = b.type != 0 ? spells.Find(b.spell) : nullptr;
		if (!old)
			continue;
		if (b.spell == buff.spell) { // that's what counts, whatever else they have
			fit.have = buff.amount;
			fit.left = b.duration;
			fit.same = true;
			break;
		}
		const int amount = AnySpellCounts(buff.kind) || BuffKindOf(*old, b.level) == buff.kind ? BuffAmount(*old, b.level, buff.kind) : 0;
		if (amount > fit.have) {
			fit.have = amount;
			fit.left = b.duration;
		}
	}
	const int slot = Buffs::WouldTake(spells, buffs, buff.spell, caster_level, caster_class);
	fit.lands = slot >= 0;
	if (fit.lands && buffs[slot].type != 0 && buffs[slot].spell != buff.spell)
		if (const SpellInfo *old = spells.Find(buffs[slot].spell))
			fit.lands = Worth(*spell, caster_level) > Worth(*old, buffs[slot].level);
	return fit;
}
