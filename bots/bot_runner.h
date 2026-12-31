#pragma once

// The bots inside the game: a Party on a thread of its own, about every 50 ms, and the calls the game makes
// to it (BotHooks). No session is used by two threads: the player's stays the game's, which only says each
// frame how they are, and a switch trades the two characters between steps, under the lock.

#include "party.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

// A character the bots can play. The list as text: "Fernleaf:6:11:4:singleplayer2,..." (name, class, race, level,
// account; no account: "bot" and the name, as /bot add makes it).
struct KnownBot
{
	std::string name;
	int class_id = 0, race = 0, level = 0;
	std::string account;
};
std::vector<KnownBot> ReadRoster(const std::string &text);
std::string WriteRoster(const std::vector<KnownBot> &roster);
// Which buffs the bots were told to cast, as text: "Fernleaf:haste=1:resist fire=0,...", 1 always and 0 never.
std::map<std::string, BotOrders> ReadBuffChoices(const std::string &text);
std::string WriteBuffChoices(const std::map<std::string, BotOrders> &orders);

class BotRunner
{
public:
	using Log = std::function<void(const std::string &)>; // from either thread
	BotRunner(const SpellFile *spells, Log log);
	~BotRunner();

	BotHooks Hooks();
	std::string Add(const BotAccount &account); // with an account of its own (tools); "" or why not
	void SetStringTable(const EqStr *strings) { m_strings = strings; }
	void SetRecordDir(const std::string &dir) { m_record_dir = dir; }
	void SetMapsDir(const std::string &dir); // the server's Maps; a login may name it too

private:
	void Run();
	void TellNews(); // what changed since the last step, for the player
	std::string Add(const NewBot &bot, const BotHooks::Login &login);
	std::string Come(const std::string &name); // /bot come
	std::string Sync(const std::string &name); // /bot sync, "" everyone
	std::string TopUp(const std::string &name); // /bot buff, "" everyone
	// The orders of one bot, or of everyone (""), changed. For one that isn't in the game, why not.
	std::string Order(const std::string &name, const std::function<void(BotOrders &)> &change);
	std::string ChooseBuff(const std::string &name, const std::string &kind, const std::string &choice); // /bot buffs
	std::string RaiseAll(); // /bot rez
	static std::string Status(const Bot &bot); // "online, waiting, in North Qeynos"
	std::string Dismiss(const std::string &name); // /bot camp
	std::vector<std::string> List();
	std::vector<BotHooks::Info> Infos();
	std::string Absent(const std::string &name) const; // why there's no such bot in the party
	void Remember(const Bot &bot);
	std::string Delete(const std::string &name, const BotHooks::Login &login); // /bot delete, once it's confirmed
	BotAccount AccountOf(const std::string &name, const BotHooks::Login &login) const; // m_mutex held

	const EqStr *m_strings = nullptr;
	std::string m_record_dir;
	Log m_log;

	std::mutex m_mutex; // the party's; taken before m_you_mutex when both are
	std::condition_variable m_wake;
	Party m_party;
	bool m_stop = false;
	bool m_camping = false; // with the player
	std::map<const Bot *, BotConnection::State> m_told;

	std::mutex m_you_mutex; // held for a copy only: the game takes it every frame
	BotHooks::You m_you;
	std::vector<Crossing> m_crossed;
	std::vector<std::string> m_news;
	std::deque<BotHooks::Note> m_notes; // the last MaxNotes
	uint64_t m_note_serial = 0;

	std::vector<KnownBot> m_roster; // every bot there is, in the game or not
	bool m_roster_changed = false, m_choices_changed = false;
	std::vector<std::string> m_deleted; // since the game last asked; under m_you_mutex

	std::thread m_thread; // from the first bot on
};
