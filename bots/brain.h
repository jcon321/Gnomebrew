#pragma once

// The brain that runs the party (HeadlessClientBots.md, The brain): from a picture of everyone in a zone and
// what they're fighting, one job for each bot, with why. No sessions, so it's tested on its own: Party makes
// the picture from the bots' sessions, and the bots carry the jobs out.

#include "bot_hooks.h"
#include "spell_use.h"
#include "trail.h"
#include "zone_session.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

class SpellFile;

struct BrainSpell
{
	int spell = 0, gem = 0;
	SpellUse use = SpellUse::None;
	int power = 0; // PowerOf
	int cast_ms = 0, mana = 0;
	float range = 0;
	bool ready = false;
	std::string name;
};

struct BrainMember
{
	uint16_t id = 0;
	std::string name;
	int class_id = 0, level = 1;
	int hp = 0, max_hp = 0;
	float damage_per_s = 0; // taken lately
	int mana = 0, max_mana = 0;
	Place at;
	bool ours = false; // a bot; else the player, who gets no jobs
	bool up = true;    // neither dead nor knocked out
	bool able = true;  // nor stunned: it can do something now
	// A cast under way.
	bool casting = false;
	SpellUse cast_use = SpellUse::None;
	uint16_t cast_target = 0;
	int cast_power = 0;
	bool taunt_ready = false;
	std::vector<BrainSpell> spells; // in the gems, ready or not

	// The player's orders, for a bot.
	BotStance stance = BotStance::Active;
	bool stays = false; // at `post`: it goes no further from there than Leash
	Place post;

	static constexpr float Leash = 75;
	bool Fights() const { return !ours || stance == BotStance::Active; }
	bool Heals() const { return ours && stance != BotStance::Passive; }
	bool Reaches(const Place &there, float range = 0) const { return !stays || Distance(post, there) <= Leash + range * 0.8f; }
	int ManaPercent() const { return max_mana > 0 ? mana * 100 / max_mana : 100; }
};

struct BrainEnemy
{
	uint16_t id = 0;
	std::string name;
	int level = 1;
	int hp = 100; // percent, as whoever has it targeted hears
	Place at;
	uint16_t hitting = 0; // whom it last went for
	uint64_t hitting_ms = 0, by_player_ms = 0; // when it, and when the player last went for it; 0 never
	uint64_t hitting_since = 0;                // the same one
	uint64_t first_ms = 0, last_ms = 0;        // of the fight with it
	uint64_t mezzed_until = 0, rooted_until = 0, slowed_until = 0;
	std::map<SpellUse, uint64_t> landed;       // when one last did
	std::map<SpellUse, int> resisted;          // in a row
};

struct Picture
{
	uint64_t now_ms = 0;
	std::vector<BrainMember> members;
	std::vector<BrainEnemy> enemies; // whoever we're in a fight with
};

struct Job
{
	enum class Kind : uint8_t { None, Cast, Attack, Taunt };
	Kind kind = Kind::None;
	uint16_t target = 0;
	std::string target_name;
	SpellUse use = SpellUse::None;
	int spell = 0, gem = 0;
	float range = 0;
	std::string why;
	bool fighting = false; // the party is: not the time to scribe
	bool hunted = false;   // something's on us: not the time to sit
};

// What the zone tells of the enemies, from every bot's session in it.
class ZoneWatch
{
public:
	// `members`: the party's spawns; `player`: the player's, 0 not here. An event several bots see counts once.
	void Event(const ZoneSession::Event &event, const ZoneSession &zone, const std::set<uint16_t> &members, uint16_t player,
		const SpellFile &spells, uint64_t now_ms);
	// The player was on it when they switched, whether or not a blow's been seen.
	void PlayerOn(uint16_t id, uint64_t now_ms) { At(id, now_ms).by_player_ms = now_ms; }
	// A bot's spell went off: if it doesn't show as landed in a second, it was resisted.
	void WentOff(uint16_t target, SpellUse use, uint64_t now_ms);
	// Those still in the fight, with where they are and how they do from the sessions here.
	std::vector<BrainEnemy> Enemies(const std::vector<const ZoneSession *> &zones, uint64_t now_ms);

private:
	struct Shot
	{
		uint16_t target;
		SpellUse use;
		uint64_t ms;
	};
	BrainEnemy &At(uint16_t id, uint64_t now_ms);
	std::map<uint16_t, BrainEnemy> m_enemies;
	std::vector<Shot> m_shots;
};

class Brain
{
public:
	// What it decided for the whole party, for the log. (A bot tells its own job as it takes it up.)
	std::function<void(const std::string &what, const std::string &why)> note;

	std::map<uint16_t, Job> Decide(const Picture &picture); // for each bot, by spawn
	uint16_t MainTarget() const { return m_main; }
	uint16_t Tank() const { return m_tank; }

private:
	const BrainMember *PickTank(const Picture &p) const;
	const BrainEnemy *PickMain(const Picture &p) const;
	void Heal(const Picture &p, std::map<uint16_t, Job> &jobs) const;
	void Control(const Picture &p, const BrainEnemy &main, std::map<uint16_t, Job> &jobs) const;

	uint16_t m_main = 0, m_tank = 0;
	std::set<uint16_t> m_low; // healers we've said are low on mana
};
