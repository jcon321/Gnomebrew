#pragma once

// What a spell is for, and which ones each class keeps in its gems (HeadlessClientBots.md, Class tables).
// Told from the spell's effects, so there are no lists of spells by level to keep.

#include <cstdint>
#include <vector>

struct SpellInfo;

enum class SpellUse : uint8_t { None, Heal, Nuke, Mez, Root, Slow, Buff };
const char *SpellUseName(SpellUse use);

// Never Buff: those have kinds of their own (buffing.h). Single target only: anything that touches a whole area would wake what's mezzed.
SpellUse UseOf(const SpellInfo &spell, int level);
// How much of it at this level: hit points for a heal or a nuke, the highest level a mez works on, the
// percent a slow takes off, a root's seconds.
int PowerOf(const SpellInfo &spell, int level);
// A nuke whose damage heals the caster (Lifetap and its line).
bool Taps(const SpellInfo &spell);

// Of the spells a character knows, the ones to have in the gems, the most needed first.
std::vector<int> ChooseGems(const std::vector<const SpellInfo *> &known, int class_id, int level);

enum class Role : uint8_t { Tank, Melee, Healer, Control, Caster };
Role RoleOf(int class_id);
