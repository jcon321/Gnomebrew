#pragma once

// A headless character that plays beside its leader: follows them, through zone lines too, attacks what they
// fight, heals, rests, eats, answers a resurrection and goes home when it dies. Phase 1a of
// HeadlessClientBots.md: each bot decides for itself, and only healers have more than that. The shared
// picture and the leader that hands out jobs come in phase 2.

#include "buffs.h"
#include "bot_connection.h"
#include "brain.h"
#include "flank.h"
#include "healing.h"
#include "trail.h"
#include "walk.h"
#include "zone_routes.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class SpellFile;

// Where the leader left a zone, and for which.
struct Crossing
{
	uint32_t from = 0, to = 0;
	Place place;
};

// What the party knows that a bot's own session can't tell it.
struct PartyView
{
	struct Member
	{
		std::string name;
		int hp = 0, max_hp = 0;
	};
	std::string leader;                    // whom we follow
	uint32_t leader_zone = 0;              // where they are, when this program runs them; 0 not known
	Place leader_at;                       // in that zone
	const std::map<uint32_t, Crossing> *crossings = nullptr; // the leader's last way out of each zone
	std::vector<Member> members;           // every character of ours in a zone, the leader's too
};

// Casts since the last look, for a load test.
struct CastRecord
{
	int asked = 0, landed = 0, failed = 0, unanswered = 0;
	std::vector<int> answer_ms; // from asking to the zone saying it began, as our loop sees it
};

// Hit points a character of this class about has: the server tells us only others' percentages.
int GuessMaxHp(int class_id, int level);

class Bot
{
public:
	Bot(BotAccount account, const SpellFile *spells, BotConnection::Log log);

	BotConnection &Connection() { return m_connection; }
	const BotConnection &Connection() const { return m_connection; }
	const std::string &Name() const { return m_connection.Account().character; }

	void Pump(uint64_t now_ms, bool may_login, const PartyView &party);
	void Act(uint64_t now_ms, const PartyView &party);
	void SetRoutes(const ZoneRoutes *routes) { m_routes = routes; } // our zone's, before each Act; null: none (yet)
	// The zone's events of the last Pump, for the brain's watch.
	const std::vector<ZoneSession::Event> &Events() const { return m_events; }
	// Us, as the brain sees us; and what it wants of us, until it says otherwise.
	BrainMember Describe(uint64_t now_ms) const;
	std::vector<BotHooks::Buff> KnownBuffs(uint64_t now_ms) const; // it knows, for the player to look at
	void SetJob(const Job &job);
	// A spell of ours at an enemy that went off since the last call, for the watch to see if it lands.
	const Buffs &OnUs() const { return m_buffs; }
	uint16_t Fighting() const { return m_enemy; } // whom we swing at, 0 nobody
	// A buff, a cure or a resurrection of ours that's over, for the brain: on whom, and whether it went off.
	struct CastDone
	{
		uint16_t target = 0;
		int spell = 0;
		bool went_off = false;
		SpellUse use = SpellUse::None;
	};
	std::optional<CastDone> TakeFriendlyDone() { return std::exchange(m_friendly_done, std::nullopt); }
	std::optional<CastDone> TakeWentOff() { return std::exchange(m_went_off, std::nullopt); }
	bool Dead() const { return m_dead; }
	// Each thing we take up, and why: the player's log.
	std::function<void(const std::string &what, const std::string &why)> on_doing;
	void Camp();
	void CancelCamp()
	{
		if (!m_dismissed)
			m_connection.CancelCamp();
	}
	void Dismiss() // out, whatever the player does
	{
		m_dismissed = true;
		Camp();
	}
	void Delete() // the character, for good
	{
		m_dismissed = true;
		Camp(); // sits, and stops fighting
		m_connection.Delete();
	}
	// To the leader at once, wherever they are and however near, by the server's #botcome (its quests/lua_modules/gnomebrew-bots).
	void Come()
	{
		m_come = true;
		m_come_ms = 0;
	}
	// Up to this level, with its skills, and the leader's keys and flags if they're here: the server's
	// #botsync. What comes of it is news.
	void Sync(int level, const std::string &leader, uint64_t now_ms);
	// The player's orders. Staying is where it is when it's told, or where it comes into the zone.
	void SetOrders(const BotOrders &orders);
	const BotOrders &Orders() const { return m_orders; }
	void ComeIfMade() { m_come_if_made = true; } // the same, once we're in, if this makes our character
	std::string TakeNews() { return std::exchange(m_news, {}); } // for the player
	// Why the player can't switch with us now, or "".
	std::string CantSwitch() const;
	// The player takes our character and we take theirs (HeadlessClientBots.md, Switching), both in a zone.
	void SwapCharacter(ZoneSession &zone, CharacterState &state, uint64_t now_ms);
	// For a load test: cast our cheapest heal on the leader over and over, needed or not.
	void SetDrill(bool on) { m_drill = on; }
	CastRecord TakeCastRecord() { return std::exchange(m_record, CastRecord()); }

	int MaxMana() const;
	const std::string &Doing() const { return m_doing; } // the current job, for a status line
	int HealsLanded() const { return m_heals_landed; }
	int Deaths() const { return m_deaths; }
	float DamageRate(uint16_t id, uint64_t now_ms) const; // what someone's taken lately, as we see it

private:
	struct Cast
	{
		int spell = 0; // 0 none
		SpellUse use = SpellUse::None;
		int gem = 0;
		uint16_t target = 0;
		bool began = false, went_off = false, stopped = false, drill = false;
		bool players = false; // begun by the player before a switch: we let it be
		bool for_fight = false; // a buff that's for the fight we're in
		uint64_t asked_ms = 0, ends_ms = 0;
	};
	struct Hit
	{
		uint64_t ms;
		int damage;
	};

	void Handle(const ZoneSession::Event &event, uint64_t now_ms, const PartyView &party);
	void EnterZone(uint64_t now_ms);
	void Settle(uint64_t now_ms); // nothing under way yet, where we are
	CharacterState Save(uint64_t now_ms) const;
	void TakeOver(CharacterState state, uint64_t now_ms);
	void Do(const std::string &what, const std::string &why = {}); // the log, when it changes

	bool BeDead(uint64_t now_ms);
	bool ComeToLeader(uint64_t now_ms, const PartyView &party);
	bool KeepCasting(uint64_t now_ms, const PartyView &party);
	bool CastJob(uint64_t now_ms, const PartyView &party);
	bool Drill(uint64_t now_ms, const PartyView &party);
	void BeginCast(uint64_t now_ms); // the job's
	void CastLost();                 // it never went off
	bool Buff(uint64_t now_ms);
	enum class GemState { Ready, Busy, Never };
	GemState GetInGem(const std::string &what_for, uint64_t now_ms); // the job's spell, from the book if it has to be
	void Raised(const std::vector<uint8_t> &answer, uint64_t now_ms); // our own resurrection
	bool HasReagents(const SpellInfo &spell) const { return Lacks(spell) == 0; }
	int Lacks(const SpellInfo &spell) const; // the first item it needs and we haven't enough of; 0 none
	// What keeps a spell we know from being cast here, "" nothing.
	std::function<std::string(const SpellInfo &)> WhyNot(uint64_t now_ms) const;
	bool Scribe(uint64_t now_ms);
	bool Memorize(uint64_t now_ms);
	bool FollowOut(uint64_t now_ms, const PartyView &party);
	bool Fight(uint64_t now_ms);
	uint16_t OurPet() const; // 0 none
	void LeadPet(uint64_t now_ms); // at whom the brain says
	void EndTrade();
	bool TradeFits() const; // what's offered, in our bags
	void StowCursor();
	void UseStrike(const Place &enemy, float heading, uint64_t now_ms); // the ability on the combat timer, beside them
	uint64_t Hastened(uint32_t reuse_ms) const; // the combat timer, at our attack speed
	void Mend(uint64_t now_ms); // a monk's own
	bool Follow(uint64_t now_ms, const PartyView &party);
	void Rest(uint64_t now_ms);
	bool KeepPost(uint64_t now_ms); // on its way back to where it stays
	void Eat(uint64_t now_ms);

	const ZoneSpawn *Leader(const PartyView &party) const;
	Patient PatientOf(uint16_t id, uint64_t now_ms, const PartyView &party) const;
	std::vector<HealSpell> ReadyHeals(uint64_t now_ms) const;
	std::vector<int> WantedSpells() const; // the spells to have in the gems

	Place Here() const;
	void Walk(const Place &to, uint64_t now_ms, float speed = 0); // `speed`: 0 as fast as it runs
	float Easing(const Place &goal) const; // a speed that slows down as it gets there
	// The next step on the way to a place, round the walls. `whose`: for the log, when there's no way known.
	Place WayTo(const Place &goal, const std::string &whose, uint64_t now_ms);
	// The same for one at the end of the leader's trail: along that, when we're on it.
	Place AlongTrail(const Place &goal, const std::string &whose, uint64_t now_ms);
	float BodyHeight() const; // the server's z over our feet
	float MostSpeed() const;
	void SendWalk();
	Place Level(const ZoneSpawn &spawn) const; // where someone is, at our own height over the floor they're on
	void Stop(uint64_t now_ms);
	void Face(const Place &at);
	void Stand();
	void Sit();
	void SetAttacking(bool on);
	bool InSight(const ZoneSpawn &target, uint64_t now_ms);
	bool Sees(const Place &from, const Place &target) const; // as the zone looks before a spell that harms
	void Target(uint16_t id);

	BotConnection m_connection;
	const SpellFile *m_spells;
	BotConnection::Log m_log;
	Buffs m_buffs;
	// What the character came with that we've no use for (its abilities, its timers), for the player to
	// have back; and what we do follow of it, the group's leader.
	CharacterState m_kept;
	bool m_dismissed = false;
	std::string m_doing;
	std::string m_news;

	bool m_come = false, m_come_if_made = false;
	bool m_come_moved = false; // the server's moved us since we asked, or it's another zone we're to come to
	uint64_t m_come_ms = 0;   // when we asked; 0 not yet
	uint32_t m_come_zone = 0; // for where
	Place m_come_to;

	uint64_t m_sync_ms = 0; // when we asked; 0 not waiting for an answer

	BotOrders m_orders;
	Place m_post; // where we stay

	Trail m_trail;
	bool m_following = false;
	bool m_moving = false;
	Walker m_walk;
	void KeepAboveGround();
	LeaderMotion m_leader;
	const ZoneRoutes *m_routes = nullptr;
	RouteWalk m_route;
	uint64_t m_no_way_ms = 0; // when we last said so
	uint64_t m_step_ms = 0;    // the last step
	uint64_t m_stopped_ms = 0; // since when we've stood still
	uint64_t m_helpless_until_ms = 0;
	bool m_frozen = false;

	Cast m_cast;
	uint64_t m_next_cast_ms = 0;
	uint64_t m_gem_ready_ms[ZoneProfile::Gems] = {};
	int m_failed_casts = 0; // in a row: closer to the target each time
	Sighting m_sight;       // of whom we're to cast on
	uint16_t m_blind = 0;   // whom we can't cast on from anywhere near
	uint64_t m_blind_until_ms = 0;
	uint64_t m_next_memorize_ms = 0;
	int m_scribing = 0;        // the spell of the scroll on our cursor
	int m_scribe_tries = 0;    // for that scroll
	int m_heals_landed = 0;
	bool m_drill = false;
	CastRecord m_record;

	std::map<uint16_t, std::deque<Hit>> m_hits; // damage taken lately, by whom it's done to
	Job m_job;
	std::vector<ZoneSession::Event> m_events;
	std::optional<CastDone> m_went_off, m_friendly_done;
	struct Refused // the zone wouldn't have a spell in a gem
	{
		int tries = 0;
		uint64_t until_ms = 0; // not asked again before
	};
	std::map<int, Refused> m_refused;
	std::vector<uint8_t> m_rez_request; // the question we said yes to: it has the corpse's place
	uint64_t m_gem_used_ms[ZoneProfile::Gems] = {}; // the last cast from each, for which buff makes room
	uint16_t m_enemy = 0;    // whom we swing at
	Flank m_flank;           // the way round behind them
	uint16_t m_targeted = 0; // as the zone has it
	uint64_t m_taunt_ms = 0; // the last
	int m_strike = 0;            // asked for, and nothing seen of it yet
	int m_strikes_lost = 0;      // in a row, that nothing came of
	uint64_t m_strike_ms = 0;    // when
	uint64_t m_strike_ready_ms = 0;
	uint32_t m_strike_reuse_ms = 0; // the last one's, for the player to have back
	uint64_t m_mend_ms = 0, m_mend_ready_ms = 0;
	std::string m_attack_doing; // what Doing said of the last attack
	bool m_attacking = false;

	bool m_dead = false;
	// Whose steps we follow out of a zone: the leader we were with. Not one who was never here, or whom
	// the player has switched to elsewhere: then we stay where we are.
	std::string m_with;
	bool m_following_out = false; // the zone change under way is after them
	bool m_home = false; // sent home by a death: we wait there, for the leader or a resurrection
	int m_deaths = 0;
	uint64_t m_next_home_ms = 0;
	uint64_t m_eat_ms = 0;

	// Our gear back off our corpse after a resurrection (HeadlessClientBots.md, After a wipe): the corpse
	// found by its name near where the resurrection put us, walked to, opened (the zone gives us its coins),
	// each item taken with the right button's auto loot (the zone puts it in a worn slot it fits, else the
	// bags), then what went in the wrong slot moved back to where it was worn.
	struct Recovery
	{
		enum class Step { Find, Open, Loot, Close, Dress };
		bool on = false;
		uint32_t zone = 0; // the corpse's
		Place at;          // where it lay
		uint16_t corpse = 0;
		Step step = Step::Find;
		uint64_t until_ms = 0; // the whole of it, else we give up
		uint64_t step_ms = 0;  // the step's start, or its last packet
		uint64_t next_ms = 0;  // not before
		bool asked = false;    // a loot slot asked for, its answer not in
		int opens = 0;         // loot requests
		int taken = 0;
		int shown = 0;         // what the corpse showed when it opened: all 30, and there may be more
		int moves = 0;         // in the Dress step
		uint32_t asked_id = 0; // the item last asked for
		std::set<uint32_t> refused; // items the zone wouldn't give us (a lore one we have): passed over
	};
	std::map<int16_t, uint32_t> m_gear; // what we wore as we died, by worn slot
	Recovery m_recovery;
	bool Recovering() const { return m_recovery.on && m_connection.InZone() && m_connection.Zone().Profile().zone_id == m_recovery.zone; }
	bool Recover(uint64_t now_ms);
	bool Dress(); // one move toward m_gear; false when there's none left
	void EndRecovery(const std::string &why);

	Place m_leader_seen;          // where the leader last was in this zone
	uint64_t m_leader_seen_ms = 0;
	uint64_t m_next_who_ms = 0;
	uint64_t m_next_zone_ms = 0;
	int m_zone_refusals = 0;
	Crossing m_asked;             // the zone /who found the leader in, when nothing else says
	uint16_t m_trade_with = 0; // the leader, giving us something
	uint16_t m_pet = 0, m_pet_on = 0;  // and whom we last sent it at
	uint64_t m_pet_told_ms = 0;
	std::optional<bool> m_pet_taunts;  // as it was last told; not known of one the player had
	std::string m_inviter;
	uint64_t m_accept_ms = 0;
	void JoinRaid();
	std::string m_raid_inviter;
	bool m_raid_new = false;
	uint64_t m_raid_accept_ms = 0;
};
