#pragma once

// Ours (EnhancedItemInfo in Gnomebrew.ini, on by default, SINGLE PLAYER only), after what Zeal shows: what the item display
// says past eqgame's own text (item_display.h, which calls these):
//   - an item's value in coins, a weapon's ratio (damage / delay, with its bane damage too), an
//     instrument's percent, a food's or drink's duration;
//   - "Class", "Race" and "Deity" green when we can use it, red when not, and each class's level for
//     a scroll;
//   - the level an effect needs, and a worn haste's percent;
//   - what a scroll's, an item's, a focus's, the book's, a gem's or a buff's spell does
//     (spell_texts.h: generated from the server's data, only looked up here).
// The rest is from the item the zone sent.

#include <cstdint>
#include <string>

class GameValues;
struct ZoneItem;

namespace ItemInfo
{
	std::string Coins(int32_t copper);         // "1p 2g 3s 4c"
	std::string Ratio(int damage, int delay);  // "0.345", "" without either
	// The level an item's effect needs (EffectLevel1): a proc's or an equipped click's; 0 none.
	int EffectLevel(const ZoneItem &item);
	// A "Class: ..." line with its label green or red.
	std::string Highlight(const std::string &line, bool ours);

	// What's under eqgame's text for an item: the effect's spell (a scroll's, a proc, a click, a worn
	// effect) and the focus effect's. "" for none.
	std::string EffectText(const GameValues &values, const ZoneItem &item);
	std::string FocusText(const GameValues &values, const ZoneItem &item);
	// A scroll's "Class: SHM (1) ENC (1) ", its spell's classes with the level each gets it at; "" for others.
	std::string ScrollClasses(const ZoneItem &item);
	// And for a spell in the book or a gem: its recast time, target, duration, resist, range, classes
	// and effects; `cast_time` when eqgame's own lines don't say that.
	std::string SpellText(int spell, bool cast_time);
	// A buff on us (the buff window, where eqgame says nothing): its caster's level and its effects.
	std::string BuffText(const GameValues &values, int spell);
}
