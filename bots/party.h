#pragma once

// Every character this program runs, on one loop: the bots, and in tests the leader too (with no jobs of its
// own). See HeadlessClientBots.md.

#include "bot.h"

#include <memory>
#include <string>
#include <vector>

class Party
{
public:
	using Log = std::function<void(const std::string &who, const std::string &line)>;
	Party(const SpellFile *spells, Log log) : m_spells(spells), m_log(std::move(log)) {}

	// Whom the bots follow. With an account it's a character of ours, else someone else in the game.
	void SetLeader(const std::string &name) { m_leader_name = name; }
	BotConnection &AddLeader(const BotAccount &account);
	Bot &AddBot(const BotAccount &account);

	bool Start(uint64_t now_ms); // false: one of them wasn't for a local server
	void Step(uint64_t now_ms);  // call it about every 50 ms
	void Camp();                 // everyone out
	bool Finished() const;       // and they're all gone

	std::vector<std::unique_ptr<Bot>> &Bots() { return m_bots; }
	BotConnection *Leader() { return m_leader.get(); }
	// The leader's zone events of the last step, for whoever drives them.
	const std::vector<ZoneSession::Event> &LeaderEvents() const { return m_leader_events; }

private:
	PartyView View() const;

	const SpellFile *m_spells;
	Log m_log;
	std::string m_leader_name;
	std::unique_ptr<BotConnection> m_leader;
	std::vector<ZoneSession::Event> m_leader_events;
	bool m_leader_dead = false; // going home isn't a way to follow
	std::map<uint32_t, Crossing> m_crossings;
	std::vector<std::unique_ptr<Bot>> m_bots;
};
