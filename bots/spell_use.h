#pragma once

// What a spell is for, and which ones each class keeps in its gems (HeadlessClientBots.md, Class tables).
// Told from the spell's effects, so there are no lists of spells by level to keep.

#include <cstdint>
#include <functional>
#include <vector>

struct SpellInfo;

// Dot is damage over time. Raise is a resurrection.
enum class SpellUse : uint8_t { None, Heal, Nuke, Mez, Root, Slow, Buff, Dot, Cure, Raise };
const char *SpellUseName(SpellUse use);

// Never Buff: those have kinds of their own (buffing.h). Single target only: anything that touches a whole area would wake what's mezzed.
SpellUse UseOf(const SpellInfo &spell, int level);
// How much of it at this level: hit points for a heal or a nuke, the highest level a mez works on, the
// percent a slow takes off, a root's seconds, a tick of a damage over time, the percent of the experience a
// resurrection gives back.
int PowerOf(const SpellInfo &spell, int level);
// A nuke whose damage heals the caster (Lifetap and its line).
bool Taps(const SpellInfo &spell);

// A damage over time that's on an enemy.
struct EnemyDot
{
	int spell = 0;
	uint16_t caster = 0;
	uint64_t until = 0;
};
// Whether another would do its damage beside one that's there (Mob::FindAffectSlot). Not the same from the same caster,
// which only starts it over; nor two that slow it down or weaken it alike, where one takes the other's place.
bool DotsStack(const SpellInfo &there, const SpellInfo &another, bool same_caster);

// Of the spells a character knows, the ones to have in the gems, the most needed first. One gem at the least is left
// for what's cast out of a fight. `can`: whether it has the reagents.
constexpr int MostGems = 7;
std::vector<int> ChooseGems(const std::vector<const SpellInfo *> &known, int class_id, int level,
	const std::function<bool(const SpellInfo &)> &can = {});

enum class Role : uint8_t { Tank, Melee, Healer, Control, Caster };
Role RoleOf(int class_id);
