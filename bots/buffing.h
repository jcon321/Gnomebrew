#pragma once

// Which spells are buffs worth keeping up, for whom, and whether one would take (HeadlessClientBots.md, Buffs).
// Told from the spells' effects, as in spell_use.h. No sessions, so it's tested on its own.

#include "bot_hooks.h"
#include "zone_session.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class SpellFile;
struct SpellInfo;

// In the order they're cast. Pet is a summoned one, which goes the same way: kept up between fights, from the book,
// with its reagents. Health has armor with it (Courage), Symbol hasn't (the Symbols, shamans' talismans),
// and Armor is nothing else: the three go together. A Rune takes blows instead of whoever it's on; SelfRune is one that's
// only for its caster. The last two are for a fight: Battle is Avatar and its like, Regrowth heals over a few ticks.
enum class BuffKind : uint8_t
{
	None, Pet, SelfShield, Health, Symbol, Armor, Mana, Haste, Strength, Dexterity, DamageShield, Speed, Rune, SelfRune,
	ResistMagic, ResistFire, ResistCold, ResistPoison, ResistDisease, // as spells' resist types go, 1 to 5
	Battle, Regrowth
};
constexpr BuffKind LastQuietKind = BuffKind::ResistDisease, LastBuffKind = BuffKind::Regrowth;
const char *BuffKindName(BuffKind kind); // what the player calls it, too
BuffKind BuffKindNamed(const std::string &name); // in any case; None when there's no such
constexpr bool IsResist(BuffKind kind) { return kind >= BuffKind::ResistMagic && kind <= BuffKind::ResistDisease; }
constexpr bool ForAFight(BuffKind kind) { return kind > LastQuietKind; }

// The items the zone never asks for, though a spell says it needs them: they only make a pet stronger.
bool OnlyHelpsAPet(int item);

BuffKind BuffKindOf(const SpellInfo &spell, int level);
// How much of its kind it gives: a pet's rank, hit points and armor, mana a tick, percent of haste, points.
int BuffAmount(const SpellInfo &spell, int level, BuffKind kind);
// Whether it's for someone of this class. The damage shield and the runes are the tank's, whoever that is.
bool BuffFor(BuffKind kind, int class_id, bool tank);

struct BuffSpell
{
	int spell = 0, gem = -1; // -1: only in the book
	BuffKind kind = BuffKind::None;
	int amount = 0;
	int mana = 0;
	int ticks = 0;         // how long it lasts, 6 s each
	int least_level = 1;   // the zone's rule for whom it's cast on: spells over 50 aren't for the low
	float range = 0;       // for a group's, around the caster
	bool self = false, group = false;
	bool ready = false;
	std::string name;
};

// Of the spells a character knows, the best buffs of each kind. `can`: whether it can be cast at all here (its
// reagents, a spell that's only for outdoors).
std::vector<BuffSpell> ChooseBuffs(const std::vector<const SpellInfo *> &known, int class_id, int level,
	const std::function<bool(const SpellInfo &)> &can);

// The kinds there are among those spells, for the player to look at. `why_not`: what keeps it from being cast here, "" nothing.
std::vector<BotHooks::Buff> ListBuffs(const std::vector<const SpellInfo *> &known, int class_id, int level,
	const std::function<std::string(const SpellInfo &)> &why_not);
std::string ReagentName(int item); // of the ones buffs take

// How a buff would do on someone with these.
struct BuffFit
{
	bool lands = false; // and nothing better goes for it
	int have = 0;       // how much of the kind they have
	int left = 0;       // ticks left of that; -1 for ever
	bool same = false;  // it's this very spell
};
constexpr int BuffSlots = 15;
BuffFit FitBuff(const SpellFile &spells, const ZoneBuff (&buffs)[BuffSlots], const BuffSpell &buff, int caster_level, int caster_class);
