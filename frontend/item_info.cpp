#include "item_info.h"
#include "buffs.h"
#include "game_values.h"
#include "spell_file.h"
#include "spell_texts.h"
#include "zone_session.h"

#include <algorithm>
#include <cstdio>

namespace
{
	const char *const Br = "<BR>";
	constexpr int Scroll = 20, Potion = 21, Poison = 42; // ItemType
	constexpr int Combat = 0, Worn = 2, MustEquip = 4, CanEquip = 5; // EffectType1

	// The potions whose spell goes by the item's level rather than the drinker's.
	bool GoesByItemLevel(int spell)
	{
		return (spell >= 1252 && spell <= 1266) || spell == 3999;
	}
}

std::string ItemInfo::Coins(int32_t copper)
{
	copper = std::max(copper, 0);
	return std::to_string(copper / 1000) + "p " + std::to_string(copper / 100 % 10) + "g " +
		std::to_string(copper / 10 % 10) + "s " + std::to_string(copper % 10) + "c";
}

std::string ItemInfo::Ratio(int damage, int delay)
{
	if (damage <= 0 || delay <= 0)
		return "";
	char text[32];
	snprintf(text, sizeof(text), "%.3f", static_cast<double>(damage) / delay);
	return text;
}

int ItemInfo::EffectLevel(const ZoneItem &item)
{
	if (item.item_class != 0 || item.item_type == Scroll || item.item_type == Potion || item.item_type == Poison)
		return 0;
	int type = item.effect_type;
	return type == Combat || type == MustEquip || type == CanEquip ? item.effect_level : 0;
}

std::string ItemInfo::Highlight(const std::string &line, bool ours)
{
	size_t colon = line.find(':');
	if (colon == std::string::npos)
		return line;
	return std::string("<c \"") + (ours ? "#00FF00" : "#FF4040") + "\">" + line.substr(0, colon) + "</c>" +
		line.substr(colon);
}

std::string ItemInfo::EffectText(const GameValues &values, const ZoneItem &item)
{
	const SpellTexts::Spell *spell = SpellTexts::Find(item.effect1);
	if (!spell || !values.zone || item.item_class != 0)
		return "";
	if (item.item_type == Scroll)
		return std::string(Br) + spell->cast + spell->recast + spell->reach + spell->effects;
	if (item.effect_type < Combat || item.effect_type > CanEquip)
		return "";
	// The level it goes off at: the item's (EffectLevel2) for a worn effect or a potion that goes by it,
	// else ours.
	int level = values.zone->Profile().level;
	if (item.properties[1] > 0 && (item.effect_type == Worn || (item.item_type == Potion && GoesByItemLevel(spell->id))))
		level = item.properties[1];
	std::string out = Br + ("Effect casting level: " + std::to_string(level)) + Br;
	if (item.effect_type != Worn) // a worn effect is always on, and on us
		out += spell->reach;
	return out + spell->effects;
}

std::string ItemInfo::FocusText(const GameValues &values, const ZoneItem &item)
{
	const SpellTexts::Spell *spell = SpellTexts::Find(item.focus_effect);
	const SpellInfo *info = values.spells ? values.spells->Find(item.focus_effect) : nullptr;
	if (!spell || !info || item.item_class != 0)
		return "";
	return Br + ("<c \"#ff7eff\">" + info->name + ":</c>") + Br + spell->effects;
}

std::string ItemInfo::ScrollClasses(const ZoneItem &item)
{
	const SpellTexts::Spell *spell = item.item_type == Scroll ? SpellTexts::Find(item.effect1) : nullptr;
	return spell ? spell->classes : "";
}

std::string ItemInfo::SpellText(int id, bool cast_time)
{
	const SpellTexts::Spell *spell = SpellTexts::Find(id);
	if (!spell)
		return "";
	return std::string(cast_time ? spell->cast : "") + spell->recast + spell->reach + spell->classes +
		(*spell->classes ? Br : "") + Br + spell->effects;
}

std::string ItemInfo::BuffText(const GameValues &values, int id)
{
	const SpellTexts::Spell *spell = SpellTexts::Find(id);
	if (!spell)
		return "";
	for (int i = 0; values.buffs && i < Buffs::Slots; ++i)
		if (const ZoneBuff &on = values.buffs->Slot(i); on.type != 0 && on.spell == id)
			return "Caster level: " + std::to_string(on.level) + Br + spell->effects;
	return spell->effects;
}
