#pragma once

// Every character this program runs, on one loop: the bots, and in tests the leader too (with no jobs of its
// own). See HeadlessClientBots.md.

#include "bot.h"
#include "bot_hooks.h"
#include "brain.h"
#include "zone_routes.h"

#include <memory>
#include <string>
#include <vector>

class Party
{
public:
	using Log = std::function<void(const std::string &who, const std::string &line)>;
	Party(const SpellFile *spells, Log log) : m_spells(spells), m_log(std::move(log)), m_maps([this](const std::string &line) { m_log("the map", line); }) {}

	// Whom the bots follow. With an account it's a character of ours, else someone else in the game.
	void SetLeader(const std::string &name) { m_leader_name = name; }
	BotConnection &AddLeader(const BotAccount &account);
	// Or the player, whose session the game runs: how they are now (HeadlessClientBots.md, Switching).
	void SetLeader(const BotHooks::You &you);
	// The server's Maps folder, for ways round the walls (zone_routes.h); without it they walk straight.
	void SetMapsDir(const std::string &dir) { m_maps.SetDir(dir); }
	const ZoneMaps &Maps() const { return m_maps; }
	// What the brain and the bots decide, as they do: who ("" the brain), what and why.
	std::function<void(const std::string &who, const std::string &what, const std::string &why)> on_note;
	void LeaderCrossed(const Crossing &crossing) { m_crossings[crossing.from] = crossing; }
	const BotHooks::You &You() const { return m_you; }
	Bot *Find(const std::string &name); // in any case; null when there's none
	// The player into the bot's character and the bot into theirs, whose session `zone` is; whom the bots
	// follow changes with it. "" or why not, with nothing done.
	std::string Swap(const std::string &name, ZoneSession &zone, CharacterState &state, uint64_t now_ms);
	Bot &AddBot(const BotAccount &account);
	void TopUp(const Bot &bot, uint64_t now_ms); // buffs for everyone here, though there's time left on them
	void Order(Bot &bot, const BotOrders &orders); // kept by its character
	const std::map<std::string, BotOrders> &Orders() const { return m_orders; }
	void SetOrders(std::map<std::string, BotOrders> orders) { m_orders = std::move(orders); } // before there's any bot
	void Forget(const std::string &name) { m_orders.erase(name); }
	std::vector<BotHooks::Buff> BuffsOf(const std::string &name) const // as of the last look, between zones too
	{
		auto it = m_buff_lists.find(name);
		return it != m_buff_lists.end() ? it->second.buffs : std::vector<BotHooks::Buff>();
	}
	// Everyone of ours whose corpse lies in a zone with a bot who can resurrect, the ones who are here again too; else why not.
	std::string RaiseAll(uint64_t now_ms);

	bool Start(uint64_t now_ms); // false: one of them wasn't for a local server
	void Step(uint64_t now_ms);  // call it about every 50 ms
	void Camp();                 // everyone out
	void CancelCamp();
	std::vector<std::pair<std::string, std::string>> BuffsOnUs() const; // by name, for a test
	bool Finished() const;       // and they're all gone
	void DropFinished();         // those who are gone, off the list

	std::vector<std::unique_ptr<Bot>> &Bots() { return m_bots; }
	BotConnection *Leader() { return m_leader.get(); }
	// The leader's zone events of the last step, for whoever drives them.
	const std::vector<ZoneSession::Event> &LeaderEvents() const { return m_leader_events; }

private:
	PartyView View() const;
	void Watch(const Bot &bot, uint64_t now_ms); // its last events, into its zone's watch
	void Think(uint64_t now_ms);                 // the brain, and its jobs to the bots
	std::set<uint16_t> SpawnsIn(uint32_t zone) const; // the party's, the leader's too

	// A brain for each zone with bots in it. Who's in another zone from the player fends for itself.
	struct Mind
	{
		ZoneWatch watch;
		Brain brain;
		uint64_t next_ms = 0;
		uint64_t raise_all_until = 0; // the player's asked
		std::set<uint16_t> raised;    // corpses that have had one: they stay where they are
	};
	std::map<uint32_t, Mind> m_minds;
	std::vector<BrainCorpse> CorpsesIn(uint32_t zone, const std::vector<const ZoneSession *> &sessions, Mind &mind, uint64_t now_ms);

	// Who's died, and hasn't been back since: they're resurrected without being told. By name, the last time only.
	struct Fallen
	{
		uint32_t zone = 0;
		uint16_t corpse = 0;
		uint64_t ms = 0;
	};
	std::map<std::string, Fallen> m_fallen;

	const SpellFile *m_spells;
	Log m_log;
	ZoneMaps m_maps;
	std::string m_leader_name;
	std::unique_ptr<BotConnection> m_leader;
	bool m_have_you = false; // SetLeader's
	BotHooks::You m_you;
	std::vector<ZoneSession::Event> m_leader_events;
	Buffs m_leader_buffs; // of a leader that's run here
	bool m_leader_dead = false; // going home isn't a way to follow
	std::map<uint32_t, Crossing> m_crossings;
	struct BuffList
	{
		uint64_t ms = 0;
		std::vector<BotHooks::Buff> buffs;
	};
	std::map<std::string, BuffList> m_buff_lists;
	std::map<std::string, BotOrders> m_orders;
	std::vector<std::unique_ptr<Bot>> m_bots;
};
