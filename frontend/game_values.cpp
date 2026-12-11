#include "game_values.h"
#include "buffs.h"
#include "eqstr.h"
#include "group.h"
#include "inventory.h"
#include "skills.h"
#include "spell_book.h"
#include "spell_cast.h"
#include "spell_file.h"
#include "world_client.h"
#include "zone_session.h"
#include "mp3_player.h"

#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cmath>

namespace
{
	constexpr int FirstWornSlot = 1, LastWornSlot = 20; // ear .. waist; not the ammo slot (21)

	// The worn, common items' values of one stat.
	template <typename Field>
	int WornSum(const std::map<int16_t, ZoneItem> &items, Field field)
	{
		int sum = 0;
		for (const auto &[slot, item] : items)
			if (slot >= FirstWornSlot && slot <= LastWornSlot && item.item_class == 0)
				sum += item.*field;
		return sum;
	}

	// EQ_Character::GetAttributeModifierFromItems (@004ba538)'s, for food (14) and drink (15): a
	// value of the first one of item_type in the general slots, in order, each bag's contents
	// after it, even a 0; what we'd eat or drink next.
	int FirstOfType(const std::map<int16_t, ZoneItem> &items, int item_type, int8_t ZoneItem::*field)
	{
		for (int16_t slot = Inventory::FirstGeneral; slot <= Inventory::LastGeneral; ++slot) {
			auto it = items.find(slot);
			if (it == items.end())
				continue;
			const ZoneItem &item = it->second;
			if (item.item_class == 0 && item.item_type == item_type)
				return item.*field;
			if (item.item_class != 1)
				continue;
			for (int n = 0; n < item.bag_slots; ++n) {
				auto in = items.find(Inventory::BagSlot(slot, n));
				if (in != items.end() && in->second.item_class == 0 && in->second.item_type == item_type)
					return in->second.*field;
			}
		}
		return 0;
	}

	int FoodAndDrink(const std::map<int16_t, ZoneItem> &items, int8_t ZoneItem::*field)
	{
		return FirstOfType(items, 14, field) + FirstOfType(items, 15, field);
	}

	// gauge values are 0..1000
	int Permille(int64_t value, int64_t max)
	{
		return max > 0 ? static_cast<int>(std::clamp<int64_t>(value * 1000 / max, 0, 1000)) : 0;
	}

	// getComparisonColor (@004365e9): a value above what it's compared with green, below it red,
	// the same grey.
	uint32_t ComparisonColor(int value, int base)
	{
		return value == base ? 0xc0c0c0 : value > base ? 0x00ff00 : 0xff0000;
	}

	std::string EqText(const EqStr *eqstr, uint32_t id, const std::string &fallback)
	{
		return eqstr && eqstr->Has(id) ? eqstr->Format(id, {}) : fallback;
	}

	// KunarkClass's eqstr ids for classes 1..15: the class, its titles at 51, 55 and 60 (the next
	// three), and at 65. Rangers' and shadow knights' are the other way round from their numbers.
	constexpr uint32_t ClassNameIds[15] = {1502, 1506, 1510, 1518, 1514, 1522, 1526, 1530, 1534, 1538, 1542, 1546, 1550,
		1554, 1558};
	constexpr uint32_t ClassTitle65Ids[15] = {5755, 5756, 5757, 5759, 5758, 5760, 5761, 5762, 5763, 5764, 5765, 5766,
		5767, 5768, 5769};
	// Merchant and the GMs' classes, 16..32 (32 is 1485, the rest 1486 on, but 20 and 21 swapped).
	constexpr uint32_t OtherClassIds[17] = {1486, 1487, 1488, 1489, 1491, 1490, 1492, 1493, 1494, 1495, 1496, 1497, 1498,
		1499, 1500, 1501, 1485};

	// The deities, 201..216 (Bertoxxulous .. Veeshan).
	constexpr uint32_t DeityNameIds[16] = {3251, 3262, 3253, 3256, 3252, 3254, 3255, 3257, 3259, 3260, 3266, 3258, 3261,
		3263, 3264, 3265};
}

std::string GameValues::ClassTitle(const EqStr *eqstr, int class_id, int level)
{
	if (class_id >= 1 && class_id <= 15) {
		std::string fallback = ClassName(static_cast<uint8_t>(class_id));
		uint32_t id = ClassNameIds[class_id - 1];
		if (level > 50) {
			if (level >= 65)
				return EqText(eqstr, ClassTitle65Ids[class_id - 1], fallback);
			id += level < 55 ? 1 : level < 60 ? 2 : 3;
		}
		return EqText(eqstr, id, fallback);
	}
	// Above 50, only the player classes have a name.
	if (class_id >= 16 && class_id <= 32 && level <= 50)
		return EqText(eqstr, OtherClassIds[class_id - 16], "Unknown");
	return EqText(eqstr, 1484, "Unknown");
}

std::string GameValues::ClassDesc(const EqStr *eqstr, int class_id)
{
	if (class_id >= 1 && class_id <= 15)
		return EqText(eqstr, ClassNameIds[class_id - 1], ClassName(static_cast<uint8_t>(class_id)));
	if (class_id >= 16 && class_id <= 32)
		return EqText(eqstr, OtherClassIds[class_id - 16], "Unknown");
	return EqText(eqstr, 2456, "UNKNOWN CLASS");
}

std::string GameValues::DeityName(const EqStr *eqstr, int deity)
{
	if (deity >= 201 && deity <= 216)
		return EqText(eqstr, DeityNameIds[deity - 201], "");
	return EqText(eqstr, 3250, "Agnostic");
}

int GameValues::SkillUsed(int item_type)
{
	switch (item_type) {
	case 0: return 1;
	case 1: return 3;
	case 2: return 36;
	case 3: return 0;
	case 4: return 2;
	case 5: case 6: case 17: case 27: case 28: return 7;
	case 7: case 19: return 51;
	case 9: return 231;
	case 10: return 15;
	case 35: return 36;
	default: return 28;
	}
}

bool GameValues::IsWeapon(const ZoneItem &item)
{
	int t = item.item_type;
	return t != 27 && t != 28 && t != 43 && t != 44 && item.damage != 0;
}

int GameValues::Skill(int skill) const
{
	if (!zone || skill < 0 || skill >= static_cast<int>(std::size(zone->Profile().skills)))
		return 0;
	const ZoneProfile &me = zone->Profile();
	int value = me.skills[skill];
	if (!zone->Self().gm && skill < Skills::Count) {
		// Under the highest level we've reached (+0x1360), up to two levels more, to it.
		int level = me.level;
		if (level < me.highest_level)
			level = std::min(level + 2, static_cast<int>(me.highest_level));
		value = std::min(value, Skills::LevelLimit(me, skill, level));
		value = std::max(value, Skills::RacialLevel(me.race, skill));
	}
	// GetPCSpellAffect(0x7a): the first buff reducing a skill, if it's this one, by its percent.
	if (int slot = buffs ? buffs->AffectSlot(122) : -1; slot >= 0) {
		if (const SpellInfo *spell = buffs->SlotSpell(slot)) {
			int percent = static_cast<int8_t>(spell->formula[0]);
			if (spell->base[0] == skill && percent > 0 && percent < 101)
				value = (100 - percent) * value / 100;
		}
	}
	if (value < 252) {
		int mod = 0; // the ammo slot's counts too
		for (const auto &[slot, item] : zone->Items())
			if (slot >= FirstWornSlot && slot <= Inventory::Ammo && item.item_class == 0 && item.skill_mod_type == skill)
				mod = std::max<int>(mod, item.skill_mod_value);
		if (mod != 0)
			value += mod * value / 100;
		// Pick lock: the lockpicks (ItemType 12) on the cursor, by their own skill mod.
		if (skill == 35)
			if (auto it = zone->Items().find(Inventory::Cursor); it != zone->Items().end() && it->second.item_type == 12 &&
				it->second.skill_mod_type == 35 && it->second.skill_mod_value != 0)
				value += it->second.skill_mod_value * value / 100;
		value = std::min(value, 252);
	}
	return value;
}

int GameValues::SpellTotal(int spa) const
{
	return buffs ? static_cast<int16_t>(buffs->Total(spa, true)) : 0;
}

int GameValues::DrunkFactor(int value) const
{
	// compute_tohit and compute_defense past 20 (Drunkness / 2): (110 - that) hundredths, to 1.
	int drunk = zone ? zone->Profile().drunk / 2 : 0;
	if (drunk <= 20)
		return value;
	double factor = std::min((110 - drunk) * 0.01, 1.0);
	return static_cast<int16_t>(value * factor);
}

int GameValues::AntiTwinkAdj(const ZoneItem &item, int value) const
{
	if (!zone || value == 0)
		return value;
	const ZoneProfile &me = zone->Profile();
	double scaled;
	if (item.rec_level != 0 && me.level < item.rec_level)
		scaled = std::floor(value * (static_cast<double>(me.level) / item.rec_level) + 0.5);
	else {
		if (item.rec_skill == 0)
			return value;
		int skill = SkillUsed(item.item_type);
		if (Skill(skill) >= item.rec_skill)
			return value;
		// by the skill as it is, not as Skill has it
		int have = skill < static_cast<int>(std::size(me.skills)) ? me.skills[skill] : 0;
		scaled = std::floor(value * (static_cast<double>(std::max(have, 1)) / item.rec_skill) + 0.5);
	}
	return std::max(static_cast<int>(scaled), 1);
}

int GameValues::Stat(int eq_type, int &base) const
{
	base = 0;
	if (!zone)
		return 0;
	const ZoneProfile &p = zone->Profile();
	int8_t ZoneItem::*field;
	int spa = 0, index = 0; // index: EQ_Character's, for CalculateMaxStatAA2
	switch (eq_type) {
	case 5: base = p.str; field = &ZoneItem::str; spa = 4; index = 0; break;
	case 6: base = p.sta; field = &ZoneItem::sta; spa = 7; index = 1; break;
	case 7: base = p.dex; field = &ZoneItem::dex; spa = 5; index = 3; break;
	case 8: base = p.agi; field = &ZoneItem::agi; spa = 6; index = 2; break;
	case 9: base = p.wis; field = &ZoneItem::wis; spa = 9; index = 4; break;
	case 10: base = p.int_; field = &ZoneItem::int_; spa = 8; index = 5; break;
	case 11: base = p.cha; field = &ZoneItem::cha; spa = 10; index = 6; break;
	default: return 0;
	}
	AltAdv::Character ch = AltAdvCharacter();
	int value = base;
	for (const auto &[slot, item] : zone->Items())
		if (slot >= FirstWornSlot && slot <= LastWornSlot && item.item_class == 0)
			value += AntiTwinkAdj(item, item.*field);
	value += FoodAndDrink(zone->Items(), field);
	value += AltAdv::InnateBonus(ch, index);
	if (eq_type == 5) {
		// EQ_Character::Str: berserk (OP_BerserkStart) adds level / 10 + 9 while we're under 56
		// drunk; from 56, being drunk adds (Drunkness - 40) / 16 instead.
		if (p.drunk < 56) {
			if (zone->Berserk())
				value += p.level / 10 + 9;
		}
		else if ((p.drunk - 40) / 16 > 0)
			value += (p.drunk - 40) / 16;
	}
	// EQ_Character::Sta and Dex: from 56 drunk, (Drunkness - 40) / 16 more STA and less DEX.
	if ((eq_type == 6 || eq_type == 7) && p.drunk > 55 && (p.drunk - 40) / 16 > 0)
		value += eq_type == 6 ? (p.drunk - 40) / 16 : -((p.drunk - 40) / 16);
	value += SpellTotal(spa);
	// EQ_Character::Wis and Int: any drunkenness takes WIS and INT down by half a percent a point,
	// to a fifth at most.
	if ((eq_type == 9 || eq_type == 10) && p.drunk != 0)
		value = static_cast<int>(value * std::max(1.0 - p.drunk * 0.005, 0.2));
	if (eq_type == 8)
		value = static_cast<int>(value * EncumFactor());
	return AltAdv::CapStat(ch, value, index);
}

AltAdv::Character GameValues::AltAdvCharacter() const
{
	AltAdv::Character ch;
	if (!zone)
		return ch;
	const ZoneProfile &me = zone->Profile();
	ch.class_id = me.class_id;
	ch.level = me.level;
	ch.expansions = me.expansions;
	ch.unspent = me.aa_unspent;
	ch.ranks = me.aa_ranks;
	return ch;
}

int GameValues::Resist(int eq_type, int &base) const
{
	base = 0;
	if (!zone)
		return 0;
	const ZoneProfile &me = zone->Profile();
	int level = me.level, c = me.class_id, race = me.race;
	// how much a class's bonus grows from level 50: one more a level
	auto from50 = [level](int bonus, int at50) { return level > 49 ? level - 50 + at50 : bonus; };
	int8_t ZoneItem::*field;
	int bonus = 0;
	// EQ_Character's index (CalculateMaxStatAA2, InnateBonus): magic 7, cold 8, fire 9, poison 10,
	// disease 11.
	int index = eq_type == 16 ? 7 : eq_type == 15 ? 8 : eq_type == 14 ? 9 : eq_type == 12 ? 10 : 11;
	switch (eq_type) {
	case 12: // poison
		base = race == 11 || race == 8 ? 20 : 15;
		if (c == 7 && level > 50)
			base += level - 50;
		field = &ZoneItem::pr;
		if (c == 9) bonus = from50(8, 9);
		if (c == 5) bonus = from50(4, 5);
		break;
	case 13: // disease
		base = race == 11 ? 20 : race == 3 ? 10 : 15;
		if (c == 7 && level > 50)
			base += level - 50;
		field = &ZoneItem::dr;
		if (c == 3) bonus = from50(8, 9);
		if (c == 15 || c == 5) bonus = from50(4, 5);
		break;
	case 14: // fire
		base = race == 9 ? 5 : 25;
		if (race == 128)
			base += 5;
		field = &ZoneItem::fr;
		if (c == 7) bonus = from50(8, 9);
		if (c == 4) bonus = from50(4, 5);
		break;
	case 15: // cold
		base = race == 2 ? 35 : 25;
		if (race == 128)
			base -= 10;
		field = &ZoneItem::cr;
		if (c == 4 || c == 15) bonus = from50(4, 5);
		break;
	case 16: // magic
		base = race == 3 || race == 8 ? 30 : 25;
		field = &ZoneItem::mr;
		if (c == 1) bonus = level / 2;
		break;
	default: return 0;
	}
	int value = base;
	// The Resistant Discipline (the zone's OP_DisciplineChange of 30): 3, 4 past level 34, one
	// more past 40 and one a level past 45, five at most.
	if (zone->ActiveDiscipline() == 30) {
		value += level > 34 ? 4 : 3;
		if (level > 40)
			value += 1;
		if (level > 45)
			value += std::min(level - 45, 5);
	}
	for (const auto &[slot, item] : zone->Items())
		if (slot >= FirstWornSlot && slot <= LastWornSlot && item.item_class == 0)
			value += AntiTwinkAdj(item, item.*field);
	value += FoodAndDrink(zone->Items(), field);
	AltAdv::Character ch = AltAdvCharacter();
	value += AltAdv::InnateBonus(ch, index);
	int spa = eq_type == 12 ? 48 : eq_type == 13 ? 49 : eq_type == 14 ? 46 : eq_type == 15 ? 47 : 50;
	value += static_cast<int16_t>(SpellTotal(spa) + SpellTotal(111));
	value += bonus;
	// CalculateMaxStatAA2: no more than 500; unlike the stats, no least
	return AltAdv::CapStat(ch, value, index);
}

int GameValues::Weight() const
{
	if (!zone)
		return 0;
	const auto &items = zone->Items();
	// eqgame's float constants, added up in doubles
	const double tenth = 0.1f, hundredth = 0.01f;
	double weight = 0;
	auto add = [&](int16_t slot) {
		auto it = items.find(slot);
		if (it == items.end())
			return;
		const ZoneItem &item = it->second;
		weight += item.weight * tenth;
		if (item.item_class != 1)
			return;
		for (int n = 0; n < item.bag_slots; ++n) {
			auto in = items.find(Inventory::BagSlot(slot, n));
			if (in != items.end())
				weight += (100.0 - item.bag_wr) * hundredth * (in->second.weight * tenth);
		}
	};
	add(Inventory::Cursor);
	for (int16_t slot = FirstWornSlot; slot <= Inventory::Ammo; ++slot)
		add(slot);
	int reduction = 0;
	for (int16_t slot = Inventory::FirstGeneral; slot <= Inventory::LastGeneral; ++slot) {
		add(slot);
		// 17201..17210, 17211..17220 and 17221..17230: 10% off the coins' weight .. all of it
		auto it = items.find(slot);
		if (it != items.end() && it->second.id >= 17201 && it->second.id <= 17230)
			reduction = std::max(reduction, ((it->second.id - 17201) % 10 + 1) * 10);
	}
	// what's on the person; coins on the cursor count too, but we don't keep those
	const ZoneProfile &p = zone->Profile();
	double coins = static_cast<double>(p.platinum + p.gold + p.silver + p.copper) * 0.025f;
	if (reduction > 0)
		coins = (100 - reduction) * coins * hundredth;
	return static_cast<int>(std::clamp(weight + coins, 0.0, 32766.0));
}

double GameValues::EncumFactor() const
{
	if (!zone)
		return 1;
	const ZoneProfile &me = zone->Profile();
	float factor = 1;
	float hp = static_cast<float>(CurHp());
	float max = static_cast<float>(MaxHp());
	if (hp < max && me.level > (me.become_npc ? 0 : 3)) { // +0xd14: from level 1
		float part = hp / max;
		if (part < 0.2 && hp < 50.0)
			factor = 0.5f;
		else if (part < 0.33 && hp < 100.0)
			factor = 0.75f;
	}
	int base = 0;
	int str = Stat(5, base), weight = Weight();
	if (str >= weight || str == 0)
		return factor;
	if (me.zone_id == 151) // the Bazaar
		return 1;
	return std::max(factor - static_cast<double>(weight - str) / (static_cast<double>(str) + str), 0.0);
}

namespace
{
	// GetClassACBonus (@004b961b)'s multiplier for a rogue's or beastlord's AGI from 80.
	int AgiTimes(int agi)
	{
		return agi < 80 ? 1 : agi < 85 ? 2 : agi < 90 ? 3 : agi < 100 ? 4 : 5;
	}
}

int GameValues::Ac(bool with_buffs) const
{
	if (!zone)
		return 0;
	const ZoneProfile &me = zone->Profile();
	int level = me.level, c = me.class_id;
	bool caster = c >= 11 && c <= 14;
	int base = 0;
	int agi = Stat(8, base);

	// old_ac
	int ac = 0;
	for (const auto &[slot, item] : zone->Items())
		if (slot >= FirstWornSlot && slot <= LastWornSlot && item.item_class == 0)
			ac += AntiTwinkAdj(item, item.ac);
	if (!caster)
		ac = ac * 4 / 3;
	int bonus = 0;
	if (c == 7) { // monk: by what we carry, from a weight that goes up with our level
		int cap = 30, soft = 14;
		if (level > 14) cap = 32, soft = 15;
		if (level > 29) cap = 34, soft = 16;
		if (level > 44) cap = 36, soft = 17;
		if (level > 50) cap = 38, soft = 18;
		if (level > 54) cap = 40, soft = 20;
		if (level > 59) cap = 45, soft = 24;
		if (level > 61) cap = 47;
		if (level > 63) cap = 50;
		if (level > 64) cap = 53;
		int weight = Weight();
		double full = level + 5;
		if (weight < cap - 1) {
			double value = full;
			if (weight > soft) {
				double part = std::min((weight - soft) * 6.66667, 100.0);
				value = std::max((100.0 - part) * 0.01 * full, 0.0);
			}
			bonus = static_cast<int>(value * 4.0 * (1.0 / 3));
		}
		else if (weight > cap + 1) {
			double part = std::min((weight - (cap - 10.0)) * 0.01, 1.0);
			bonus -= static_cast<int>(full * 4.0 * (1.0 / 3) * part);
		}
	}
	else if (c == 9) { // rogue
		if (agi > 75 && level > 29)
			bonus = std::min((level - 26) * AgiTimes(agi) / 4, 12);
	}
	else if (c == 15) { // beastlord
		if (level > 10)
			bonus = std::min((level - 6) * AgiTimes(agi) / 5, 16);
	}
	if (me.race == 128) // iksar
		bonus += std::clamp(level, 10, 35);
	ac = std::max(ac + static_cast<int16_t>(bonus), 0);
	int defense = Skill(15);
	ac += caster ? defense / 2 : defense / 3;
	if (with_buffs)
		ac += SpellTotal(1) / (caster ? 3 : 4);
	if (agi > 70)
		ac += agi / 20;
	ac = static_cast<int16_t>(std::max(ac, 0));

	// compute_defense, with defense_agility_bonus
	int agi_bonus = 0;
	if (agi < 40)
		agi_bonus = (agi - 40) * 25 / 40;
	else if (agi >= 61 && agi < 75)
		agi_bonus = (28 - static_cast<int16_t>(200 - agi) / 5) * 2 / 3;
	else if (agi >= 75) {
		int most = level < 7 ? 35 : level < 20 ? 55 : level < 40 ? 70 : 80;
		agi_bonus = (most - std::max(200 - agi, 0) / 5) * 2 / 3;
	}
	int compute_defense = static_cast<int16_t>(agi_bonus + static_cast<int16_t>(std::max(defense, 0) * 400 / 225));
	compute_defense = DrunkFactor(compute_defense);
	compute_defense = std::max(compute_defense, 1);

	return (ac + compute_defense) * 1000 / 847;
}

int GameValues::Atk() const
{
	if (!zone)
		return 0;
	const ZoneProfile &me = zone->Profile();
	int skill = 28; // hand to hand
	auto primary = zone->Items().find(Inventory::Primary);
	if (primary != zone->Items().end() && primary->second.item_class == 0 && IsWeapon(primary->second))
		skill = SkillUsed(primary->second.item_type);

	// compute_tohit: berserk adds level * 2 / 5 while Drunkness / 2 is 20 or under. Past that eqgame
	// puts something of the drunkenness in its place (an __ftol of a value the decompile loses).
	int tohit = Skill(33) + 7 + Skill(skill);
	if (me.drunk / 2 <= 20) {
		if (zone->Berserk())
			tohit += me.level * 2 / 5;
	}
	else
		tohit = DrunkFactor(tohit);
	tohit = std::max(tohit, 1);

	int base = 0;
	int stat = skill == 7 || skill == 51 ? Stat(7, base) : Stat(5, base);
	int offense = Skill(skill);
	if (stat > 74)
		offense += (stat * 2 - 150) / 3;
	// The buffs' ATK (TotalSpellAffects 2 without the worn items) and the worn items' (their own
	// CalculateSpellEffectModifier, to 250); with spell 2434 on us (HasSpellEffect 0x982), 100 of
	// it moves from the buffs' to the items'.
	int buff_atk = buffs ? static_cast<int16_t>(buffs->Total(2, false)) : 0;
	int worn_atk = buffs ? static_cast<int16_t>(buffs->WornTotal(2)) : 0;
	if (buffs && buffs->HasSpell(2434)) {
		worn_atk += 100;
		buff_atk -= 100;
	}
	offense += std::min(worn_atk, 250) + buff_atk;
	if (me.class_id == 4 && me.level > 54) // ranger
		offense += me.level * 4 - 216;
	offense = std::max(offense, 1);

	return (offense + tohit) * 1000 / 744;
}

int GameValues::WornHp(const std::map<int16_t, ZoneItem> &items)
{
	return WornSum(items, &ZoneItem::hp);
}

int GameValues::MaxMana() const
{
	if (!zone)
		return 0;
	const ZoneProfile &p = zone->Profile();
	const std::map<int16_t, ZoneItem> &items = zone->Items();
	// Warriors, monks, rogues, berserkers and merchants have none; paladins, rangers, shadow
	// knights and beastlords none of their own before level 9.
	int level = p.level;
	switch (p.class_id) {
	case 1: case 7: case 9: case 16: case 32:
		return 0;
	case 3: case 4: case 5: case 15:
		if (level - 8 < 1)
			level = 0;
		break;
	default:
		break;
	}
	// Clerics, paladins, rangers, druids, shamans and beastlords cast from WIS; the rest from INT.
	bool wisdom = p.class_id == 2 || p.class_id == 3 || p.class_id == 4 || p.class_id == 6 || p.class_id == 10 || p.class_id == 15;
	int base = 0;
	int stat = Stat(wisdom ? 9 : 10, base);
	if (stat > 200)
		stat = (stat - 200) / 2 + 200;
	if (stat - 100 > 0)
		stat += (stat - 100) * 3 / 2;
	int spell_mana = std::min(SpellTotal(97), 500);
	int item_mana = 0; // the worn items' (AntiTwinkAdj, as the stats')
	for (const auto &[slot, item] : items)
		if (slot >= FirstWornSlot && slot <= LastWornSlot && item.item_class == 0)
			item_mana += AntiTwinkAdj(item, item.mana);
	int mana = level * 15 + static_cast<int16_t>(level * 15) * stat / 200 + spell_mana + item_mana;
	return std::max(static_cast<int16_t>(mana), static_cast<int16_t>(0));
}

int GameValues::MaxHp(bool with_buffs) const
{
	if (!zone)
		return 0;
	const ZoneProfile &me = zone->Profile();
	int level = me.level;
	int per_level = 20;
	switch (me.class_id) {
	case 1: // warrior
		per_level = level < 20 ? 22 : level < 30 ? 23 : level < 40 ? 25 : level < 53 ? 27 : level < 57 ? 28 : level < 60 ? 29 : 30;
		break;
	case 2: case 6: case 10: // cleric, druid, shaman
		per_level = 15;
		break;
	case 3: case 5: // paladin, shadow knight
		per_level = level < 35 ? 21 : level < 45 ? 22 : level < 51 ? 23 : level < 56 ? 24 : level < 60 ? 25 : 26;
		break;
	case 4: // ranger
		per_level = level < 58 ? 20 : 21;
		break;
	case 7: case 8: case 9: case 15: // monk, bard, rogue, beastlord
		per_level = level < 51 ? 18 : level < 58 ? 19 : 20;
		break;
	case 11: case 12: case 13: case 14: // the casters
		per_level = 12;
		break;
	}
	int levels = level * per_level;
	int base = 0;
	int sta = Stat(6, base);
	if (!with_buffs && buffs) // Stat counts them
		sta = std::clamp(sta - static_cast<int16_t>(buffs->Total(7, false)), 1, 255);
	if (sta > 255)
		sta = (sta - 255) / 2 + 255;
	int items = 0;
	for (const auto &[slot, item] : zone->Items())
		if (slot >= FirstWornSlot && slot <= LastWornSlot && item.item_class == 0)
			items += AntiTwinkAdj(item, item.hp);
	int hp = levels + sta * levels / 300 + std::max(items, 0);
	hp += AltAdv::MaxHpBonus(AltAdvCharacter(), hp); // Max_HP(0)'s AltAdvManager_CalculateMaxHPAA
	if (with_buffs)
		hp += SpellTotal(69);
	hp += 5;
	return std::min(hp, 0x7fff);
}

int GameValues::CurHp() const
{
	if (!zone)
		return 0;
	return std::min(zone->BaseHp() + WornHp(zone->Items()), MaxHp());
}

const ZoneSpawn *GameValues::Target() const
{
	if (!zone || !target)
		return nullptr;
	if (target == zone->MySpawnId()) {
		m_me = zone->Self();
		m_me.id = target;
		m_me.name = zone->Profile().name;
		int max = MaxHp();
		m_me.hp = static_cast<int16_t>(max > 0 ? std::clamp(CurHp() * 100 / max, 0, 100) : 100);
		return &m_me;
	}
	auto it = zone->Spawns().find(target);
	return it != zone->Spawns().end() ? &it->second : nullptr;
}

const ZoneSpawn *GameValues::Pet() const
{
	// Our ActorInfo's PetID, by __EQP_IDArray.
	uint16_t id = zone ? zone->MyPetId() : 0xffff;
	if (id == 0xffff || id == 0)
		return nullptr;
	auto it = zone->Spawns().find(id);
	return it != zone->Spawns().end() ? &it->second : nullptr;
}

int GameValues::Gauge(int eq_type, std::string &text)
{
	if (!zone)
		return -2;
	const ZoneProfile &me = zone->Profile();
	switch (eq_type) {
	case 1: { // HP, "Name Surname" on it
		text = me.last_name.empty() ? me.name : me.name + " " + me.last_name;
		if (zone->MaxHp() <= 0)
			return 1000; // not heard yet
		return Permille(CurHp(), MaxHp());
	}
	case 2: { // mana; none for those who never have any
		int max = MaxMana();
		if (max > 0)
			return Permille(std::clamp<int>(me.mana, 0, max), max);
		uint16_t c = me.class_id;
		bool caster = c >= 2 && (c <= 6 || c == 8 || (c >= 10 && c <= 15));
		return caster ? 0 : -1;
	}
	case 4: // experience: OP_ExpUpdate's 0..330 through the level, * 3.03031 (PCData+0x94)
		return static_cast<int>(std::min(static_cast<double>(me.exp) * 3.03031, 1000.0));
	case 5: // AA experience: OP_AAExpUpdate's 0..330 (PCData+0x1528)
		return static_cast<int>(std::clamp(static_cast<double>(me.aa_exp) * 3.03031, 0.0, 1000.0));
	case 3: // stamina: fatigue 0..100 counts down from full
		return me.fatigue <= 0 ? 1000 : 1000 - std::min<int>(me.fatigue, 100) * 10;
	case 6: { // the target's HP and name; a corpse has an empty bar
		const ZoneSpawn *spawn = Target();
		if (!spawn)
			return -1;
		text = spawn->DisplayName();
		return spawn->npc < 2 ? Permille(spawn->hp, 100) : -3;
	}
	case 16: { // our pet's HP and name
		const ZoneSpawn *pet = Pet();
		if (!pet)
			return -3;
		text = pet->DisplayName();
		return Permille(pet->hp, 100);
	}
	case 8: // breath: AirSupply * 1000 / MaxAirSupply
		return max_air_supply > 0 ? air_supply * 1000 / max_air_supply : 0;
	case 7: // GetSpellCastingTime
		return spell_cast ? spell_cast->Gauge() : -1;
	case 9: // GetSpellMemTicksLeft
		return spell_book ? spell_book->MemorizeGauge() : 0;
	case 10: // GetSpellScribeTicksLeft
		return spell_book ? spell_book->ScribeGauge() : 0;
	case 11: case 12: case 13: case 14: case 15: { // a group member's name, and HP while in the zone
		if (!group || group->Member(eq_type - 11).empty())
			return -1;
		text = group->Member(eq_type - 11);
		const ZoneSpawn *member = group->MemberSpawn(eq_type - 11);
		return member ? Permille(member->hp, 100) : -2;
	}
	case 17: case 18: case 19: case 20: case 21: { // a group member's pet
		const ZoneSpawn *member = group ? group->MemberSpawn(eq_type - 17) : nullptr;
		const ZoneSpawn *pet = member ? group->PetOf(*member) : nullptr;
		if (!pet)
			return -3;
		text = pet->DisplayName();
		return Permille(pet->hp, 100);
	}
	case 22: { // the music player's song: how far in, of its length in seconds (over 1 s long)
		if (!mp3)
			return 0;
		int64_t length = mp3->DurationMs();
		if (length < 1001)
			return 0;
		return static_cast<int>(std::clamp<int64_t>(mp3->ElapsedMs() / (length / 1000), -110, 1000));
	}
	default:
		return -3;
	}
}

bool GameValues::Label(int eq_type, std::string &text, uint32_t &color)
{
	if (!zone)
		return false;
	const ZoneSpawn *spawn = Target();
	const ZoneProfile &me = zone->Profile();
	switch (eq_type) {
	case 1:
		text = me.name;
		return true;
	case 2:
		text = std::to_string(me.level);
		return true;
	case 3:
		text = ClassTitle(eqstr, me.class_id, me.level);
		return true;
	case 4:
		text = DeityName(eqstr, me.deity);
		return true;
	case 5: case 6: case 7: case 8: case 9: case 10: case 11: { // colored against the base
		int base = 0;
		int value = Stat(eq_type, base);
		text = std::to_string(value);
		color = ComparisonColor(value, base);
		return true;
	}
	case 17: // our HP, with what worn items add (the zone leaves that out)
		text = std::to_string(CurHp());
		return true;
	case 18: { // our max HP, against itself less our buffs
		int max = MaxHp();
		text = std::to_string(max);
		color = ComparisonColor(max, MaxHp(false));
		return true;
	}
	case 22: case 23: { // AC and ATK, against themselves less our buffs (ATK counts none yet)
		int value = eq_type == 22 ? Ac() : Atk();
		text = std::to_string(value);
		color = ComparisonColor(value, eq_type == 22 ? Ac(false) : value);
		return true;
	}
	case 24: { // what we carry, grey, red over our STR
		int base = 0;
		int weight = Weight();
		text = std::to_string(weight);
		color = weight > Stat(5, base) ? 0xff0000 : 0xc0c0c0;
		return true;
	}
	case 25: { // what we can carry: our STR
		int base = 0;
		text = std::to_string(Stat(5, base));
		return true;
	}
	case 12: case 13: case 14: case 15: case 16: { // colored against the base, like the stats
		int base = 0;
		int value = Resist(eq_type, base);
		text = std::to_string(value);
		color = ComparisonColor(value, base);
		return true;
	}
	case 28:
		text = spawn ? spawn->DisplayName() : "";
		return true;
	case 29: // the target's HP percent; 0 without a living target, as eqgame prints it
		text = std::to_string(spawn && spawn->npc < 2 ? std::clamp<int>(spawn->hp, 0, 100) : 0);
		return true;
	case 68: { // our pet's name (CEverQuest::stripName: up to an apostrophe)
		text.clear();
		if (const ZoneSpawn *pet = Pet())
			for (char c : pet->name) {
				if (c == '\'')
					break;
				if (!std::isdigit(static_cast<unsigned char>(c)) && c != '#')
					text.push_back(c == '_' ? ' ' : c);
			}
		return true;
	}
	case 75: // the music player's song, while one's playing or paused
		text.clear();
		if (mp3 && mp3->Status() != 0)
			if (const audio::Mp3Player::Song *song = mp3->At(mp3->Current()))
				text = song->name;
		return true;
	case 76: case 77: case 78: case 79: { // its length and how far in: minutes ("%d"), seconds ("%02d")
		int64_t ms = 0;
		if (mp3 && mp3->Status() != 0)
			ms = eq_type <= 77 ? mp3->DurationMs() : mp3->ElapsedMs();
		char buf[16];
		if (eq_type == 76 || eq_type == 78)
			std::snprintf(buf, sizeof buf, "%d", static_cast<int>(ms / 60000));
		else
			std::snprintf(buf, sizeof buf, "%02d", static_cast<int>(ms % 60000 / 1000));
		text = buf;
		return true;
	}
	case 69: { // our pet's HP percent; 0 without one
		const ZoneSpawn *pet = Pet();
		text = std::to_string(pet ? std::clamp<int>(pet->hp, 0, 100) : 0);
		return true;
	}
	default:
		if (eq_type >= 45 && eq_type <= 59) { // the buff in that slot's spell name
			const SpellInfo *spell = buffs ? buffs->SlotSpell(eq_type - 45) : nullptr;
			text = spell ? spell->name : "";
			return true;
		}
		return false;
	}
}
