#pragma once

// Whom a healer heals and with what (HeadlessClientBots.md, Healing). No sessions: the caller says how
// everyone is, so it's tested on its own.

#include <cstdint>
#include <string>
#include <vector>

struct SpellInfo;

// A heal in one of the gems, ready to cast.
struct HealSpell
{
	int spell = 0;
	int gem = 0;
	int amount = 0; // hit points at the caster's level
	int cast_ms = 0;
	int mana = 0;
	float range = 100;
};

// Hit points it heals at once, on one target, at this level; 0 when it isn't such a heal.
int HealAmount(const SpellInfo &spell, int level);

struct Patient
{
	uint16_t id = 0;
	int hp = 0, max_hp = 0;   // estimated from a percentage when that's all we're told
	float damage_per_s = 0;   // taken lately
	bool priority = false;    // the tank, or whoever leads: healed a little sooner
	std::string name;         // for the log
};

struct HealChoice
{
	int patient = -1; // an index; -1 nobody needs one, or nothing we can cast helps
	int spell = -1;   // an index into the spells
	int expected = 0; // percent they'd be at when it lands, without it
	explicit operator bool() const { return patient >= 0; }
};

// `now` heals below this much, `priority` below this.
constexpr int HealBelow = 65, HealPriorityBelow = 75;

// `below`: heals everyone under this instead; 0 the two above.
HealChoice ChooseHeal(const std::vector<Patient> &patients, const std::vector<HealSpell> &spells, int mana, int below = 0);
// A heal under way isn't needed any more: they'd be at full with almost none of it used.
bool HealWasted(const Patient &patient, const HealSpell &spell);
