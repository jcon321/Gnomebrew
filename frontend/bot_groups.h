#pragma once

// Groups of bots kept by name (ours: HeadlessClientBots.md), and getting bots into the player's group: logged
// in, brought to them and invited, a step at a time, as each gets there.

#include "bot_hooks.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct BotGroup
{
	std::string name;
	std::vector<std::string> bots;
};

// As Gnomebrew.ini keeps them: "Dungeon crew:Fernleaf,Oakheart|Raid:...".
class BotGroups
{
public:
	static constexpr size_t MaxName = 24;
	void Read(const std::string &text);
	std::string Write() const;
	const std::vector<BotGroup> &All() const { return m_groups; }
	const BotGroup *Find(const std::string &name) const; // in any case
	// In place of one with that name. "" or why not.
	std::string Save(const std::string &name, const std::vector<std::string> &bots);
	bool Delete(const std::string &name);
	bool Forget(const std::string &bot); // out of every group, and those left empty gone; whether any had it

private:
	std::vector<BotGroup> m_groups;
};

class BotGather
{
public:
	struct Host
	{
		std::function<std::string(const std::string &)> add, come; // "" or why not
		std::function<bool(const std::string &)> member;           // in our group already
		std::function<std::string()> cant_invite;                  // "" or why we can't invite anyone
		std::function<void(const std::string &)> invite;
		std::function<void(const std::string &)> say;
	};
	void SetHost(Host host) { m_host = std::move(host); }
	// `bring`: log in those who aren't, and fetch them. Else only whoever's in the zone is invited.
	void Start(const std::vector<std::string> &bots, bool bring, uint64_t now_ms);
	// One that's just been added: invited once it's in our zone, if there's room and we may. Nothing's said when not:
	// nobody asked for it in so many words.
	void Added(const std::string &bot, uint64_t now_ms);
	void Clear() { m_waiting.clear(); }
	void Forget(const std::string &bot);
	bool Busy() const { return !m_waiting.empty(); }
	void Frame(const std::vector<BotHooks::Info> &bots, uint32_t our_zone, uint64_t now_ms);

private:
	struct Waiting
	{
		std::string name;
		bool bring = false, added = false, quiet = false;
		uint64_t since_ms = 0, come_ms = 0, invited_ms = 0;
		int invited = 0;
	};
	std::vector<Waiting> m_waiting;
	Host m_host;
};
