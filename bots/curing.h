#pragma once

// What's wrong with someone and what takes it off, and whose corpse is whose (HeadlessClientBots.md, Cures and
// Resurrection). Told from the spells' effects, as in spell_use.h. No sessions, so it's tested on its own.

#include "zone_session.h"

#include <string>
#include <vector>

class SpellFile;
struct SpellInfo;

enum : int { CuresPoison = 1, CuresDisease = 2, CuresCurse = 4, CuresBlindness = 8 };
// What a spell cures on one target or a group, those bits; 0 when it's no cure.
int CuresWhat(const SpellInfo &spell);
// How many casts of it take the other off, by the zone's rule (Mob::SpellEffect's SE_PoisonCounter and its like);
// 0 when none ever would: a weak cure does nothing at all to a strong poison.
int CastsToCure(const SpellInfo &cure, const SpellInfo &ailment, int ailment_level);

struct Ailment
{
	int spell = 0, level = 1;
	int ticks = 0;         // left; -1 for ever
	int damage = 0;        // a tick
	bool hinders = false;  // slows our blows, drains mana or blinds: not to be left for after the fight
	std::string name;
};
// Those that something could cure. The rest only time takes off.
std::vector<Ailment> AilmentsOf(const SpellFile &spells, const ZoneBuff (&buffs)[ZoneProfile::BuffSlots]);

// "Fernleaf's corpse12", as the zone names it: Fernleaf. "" when it's no player's.
std::string CorpseOwner(const std::string &name);
