#pragma once

// The brain that runs the party (HeadlessClientBots.md, The brain): from a picture of everyone in a zone and
// what they're fighting, one job for each bot, with why. No sessions, so it's tested on its own: Party makes
// the picture from the bots' sessions, and the bots carry the jobs out.

#include "bot_hooks.h"
#include "buffing.h"
#include "curing.h"
#include "spell_use.h"
#include "trail.h"
#include "zone_session.h"

#include <array>
#include <cstdint>
#include <deque>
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
	int ticks = 0; // a damage over time's
	int cast_ms = 0, mana = 0;
	float range = 0;
	bool ready = false;
	bool taps = false; // it heals its caster by its damage
	std::string name;
};

struct BrainEnemy;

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
	int cast_spell = 0;
	BuffKind cast_buff = BuffKind::None;
	bool cast_group = false;
	bool taunt_ready = false;
	bool buffs_known = false; // somebody else's client: we can't tell
	ZoneBuff buffs[BuffSlots];
	uint16_t pet = 0; // a bot's own, 0 none
	std::set<std::string> group;        // the names in its group
	std::vector<BuffSpell> buff_spells; // what it can cast on us, from the book too
	std::vector<BrainSpell> spells; // in the gems, ready or not
	std::vector<Ailment> ailments;  // that something could cure
	std::vector<BrainSpell> cures;  // from the book too, with a gem of -1
	std::vector<BrainSpell> raises; // the best resurrection it can cast, or none

	// The player's orders, for a bot.
	BotStance stance = BotStance::Active;
	bool stays = false; // at `post`: it goes no further from there than Leash
	Place post;
	std::map<std::string, bool> buff_choices; // BotOrders' buffs
	uint16_t blind = 0; // an enemy it can't get to see from near where it is: no spells on it

	static constexpr float Leash = 75;
	bool Fights() const { return !ours || stance == BotStance::Active; }
	bool Heals() const { return ours && stance != BotStance::Passive; }
	bool Reaches(const Place &there, float range = 0) const { return !stays || Distance(post, there) <= Leash + range * 0.8f; }
	bool CastsOn(const BrainEnemy &e, float range) const;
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
	uint16_t before = 0;                       // whom until then
	uint64_t first_ms = 0, last_ms = 0;        // of the fight with it
	uint64_t mezzed_until = 0, rooted_until = 0, slowed_until = 0;
	std::map<SpellUse, uint64_t> landed;       // when one last did
	std::map<SpellUse, int> resisted;          // in a row
	std::map<int, int> resisted_dots;          // the same, by spell
	std::vector<EnemyDot> dots;                // ours on it
	float lost_per_s = -1;                     // percent of its health, lately; -1 no telling yet

	// How long it has at this rate. With no telling, as long as a fight about takes.
	float SecondsLeft() const
	{
		constexpr float Usual = 40, Most = 600;
		const float left = static_cast<float>(hp);
		return lost_per_s < 0 ? left / 100 * Usual : lost_per_s * Most <= left ? Most : left / lost_per_s;
	}
	// Mezzed it would wake at the next tick.
	bool Dotted(uint64_t now_ms) const
	{
		for (const EnemyDot &dot : dots)
			if (dot.until > now_ms + 3000)
				return true;
		return false;
	}
};

inline bool BrainMember::CastsOn(const BrainEnemy &e, float range) const
{
	return e.id != blind && Reaches(e.at, range);
}

// One of ours lying in the zone.
struct BrainCorpse
{
	uint16_t id = 0;
	std::string name; // whose
	int class_id = 0; // 0 not known
	Place at;
	bool players = false;
	bool ready = false; // they're somewhere they can say yes
	bool here = false;  // in this zone, alive
};

struct Picture
{
	uint64_t now_ms = 0;
	std::vector<BrainCorpse> corpses; // to be raised
	std::array<bool, 5> thrown{};     // whether enemies here keep casting magic, fire, cold, poison, disease on us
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
	int spell = 0, gem = 0; // a buff's, a cure's or a resurrection's gem can be -1: it isn't in one yet
	float range = 0;
	std::string why;
	bool behind = false;   // an attack from behind it: it's busy with somebody else
	bool fighting = false; // the party is: not the time to scribe
	bool hunted = false;   // something's on us: not the time to sit
	uint16_t pet_on = 0;     // whom our pet is to fight, whatever we do ourselves; 0 nobody
	bool pet_taunts = false; // and whether it's to have them on itself
	uint16_t watch = 0;    // the enemy to have targeted meanwhile: the zone tells only them how it does
};

// What the zone tells of the enemies, from every bot's session in it.
class ZoneWatch
{
public:
	// `members`: the party's spawns, whose pets count as theirs; `player`: the player's, 0 not here. An event several bots see counts once.
	void Event(const ZoneSession::Event &event, const ZoneSession &zone, const std::set<uint16_t> &members, uint16_t player,
		const SpellFile &spells, uint64_t now_ms);
	// The player was on it when they switched, whether or not a blow's been seen.
	void PlayerOn(uint16_t id, uint64_t now_ms) { At(id, now_ms).by_player_ms = now_ms; }
	// A bot's spell went off: if it doesn't show as landed in a second, it was resisted.
	void WentOff(uint16_t target, SpellUse use, int spell, uint64_t now_ms);
	// Those still in the fight, with where they are and how they do from the sessions here.
	std::vector<BrainEnemy> Enemies(const std::vector<const ZoneSession *> &zones, uint64_t now_ms);
	std::array<bool, 5> Thrown(uint64_t now_ms) const; // Picture's

private:
	struct Shot
	{
		uint16_t target;
		SpellUse use;
		int spell;
		uint64_t ms;
	};
	struct Health
	{
		uint64_t ms;
		int hp;
	};
	struct Throw
	{
		uint64_t ms;
		uint16_t caster, target;
		int spell, resist;
	};
	BrainEnemy &At(uint16_t id, uint64_t now_ms);
	std::map<uint16_t, BrainEnemy> m_enemies;
	std::vector<Shot> m_shots;
	std::map<uint16_t, std::deque<Health>> m_health; // since they were first hurt
	std::deque<Throw> m_throws;
};

class Brain
{
public:
	// What it decided for the whole party, for the log. (A bot tells its own job as it takes it up.)
	std::function<void(const std::string &what, const std::string &why)> note;

	std::map<uint16_t, Job> Decide(const Picture &picture); // for each bot, by spawn
	// Whether a buff would do somebody good (FitBuff). Without it there's no buffing.
	std::function<BuffFit(const BrainMember &on, const BuffSpell &buff, const BrainMember &caster)> fit;
	// Whether a damage over time would work beside what's on it (DotsStack). Without it only the same one from the same caster doesn't.
	std::function<bool(const std::vector<EnemyDot> &there, int spell, uint16_t caster)> stacks;
	// CastsToCure. Without it there's no curing.
	std::function<int(int cure, const Ailment &ailment)> casts_to_cure;
	// A cure or a resurrection is over, and whether it went off.
	void CureCast(uint16_t target, int spell, bool went_off, uint64_t now_ms);
	void RaiseCast(uint16_t corpse, bool went_off, uint64_t now_ms);
	void RaiseAgain() { m_raisings.clear(); } // the player's asked: those we'd given up on too
	// A buff went off, or it didn't: if it doesn't show on them we stop trying after a while.
	void BuffCast(uint16_t target, int spell, bool went_off, uint64_t now_ms);
	// These cast all they can now, though there's time left on what we have.
	void TopUp(uint16_t caster, uint64_t now_ms);

	uint16_t MainTarget() const { return m_main; }
	uint16_t Tank() const { return m_tank; }

private:
	const BrainMember *PickTank(const Picture &p) const;
	const BrainEnemy *PickMain(const Picture &p) const;
	void Heal(const Picture &p, std::map<uint16_t, Job> &jobs) const;
	void Control(const Picture &p, const BrainEnemy &main, std::map<uint16_t, Job> &jobs) const;
	void Cure(const Picture &p, bool fighting, std::map<uint16_t, Job> &jobs);
	void Raise(const Picture &p, std::map<uint16_t, Job> &jobs);
	void BuffInFight(const Picture &p, const BrainEnemy &main, std::map<uint16_t, Job> &jobs) const;
	static bool LeavesItTo(const Picture &p, const BrainMember &caster, BuffKind kind, const BrainMember &on, bool fighting); // another's told to always cast it
	bool GivenUpOn(uint16_t target, int buff, uint64_t now_ms) const; // or it's still to be seen whether it took
	void SeeBuffsLand(const Picture &p);
	void Buff(const Picture &p, std::map<uint16_t, Job> &jobs);

	struct Attempt
	{
		uint64_t ms = 0;
		bool pending = false;       // it went off: does it show?
		int failures = 0;           // 1 for a cast lost, 2 for one that didn't take
		uint64_t given_up_until = 0;
	};
	std::map<std::pair<uint16_t, int>, Attempt> m_attempts; // by whom it's on, and the spell
	struct Cast
	{
		uint16_t target;
		int spell;
		bool went_off;
		uint64_t ms;
	};
	std::vector<Cast> m_cured; // since the last look
	struct Treatment
	{
		int casts = 0;      // that went off, and it's still there
		uint64_t ms = 0;    // the last
		bool given_up = false;
	};
	std::map<std::pair<uint16_t, int>, Treatment> m_treatments; // by whom, and the ailment
	struct Raising
	{
		int failures = 0; // 1 for a cast lost, 2 for one they didn't answer
		uint64_t next_ms = 0;
	};
	std::map<uint16_t, Raising> m_raisings; // by corpse
	std::map<uint16_t, uint64_t> m_top_up;                  // until when, by caster
	Place m_player_at;
	uint64_t m_player_moved_ms = 0;

	uint16_t m_main = 0, m_tank = 0;
	std::set<uint16_t> m_begun; // enemies we've all set about: no more waiting for the tank
	std::set<uint16_t> m_low; // healers we've said are low on mana
};
