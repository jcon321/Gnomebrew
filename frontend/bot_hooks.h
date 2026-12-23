#pragma once

// What the game needs from the bots (ours: HeadlessClientBots.md), which the host fills in from bots/'s
// BotRunner. Without them there are no bots, and /bot isn't a command. The bots run on a thread of their
// own; these are called from the game's.

#include "new_bot.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class ZoneSession;
struct CharacterState;

struct BotHooks
{
	// Whoever the player is just now, each frame: the bots never look at the game's own session.
	struct You
	{
		std::string name;
		bool in_game = false; // false: at the front end, or logged out
		bool camping = false;
		uint32_t zone = 0;    // 0: between zones
		float x = 0, y = 0, z = 0;
		int hp = 0, max_hp = 0;
		int level = 0;
	};
	// The local server, as the player logged in to it. Each bot has an account of its own there.
	struct Login
	{
		std::string host;
		uint16_t port = 0, world_port = 0;
		std::string password;
	};

	// Something the brain or a bot decided, and why.
	struct Note
	{
		uint64_t serial = 0; // counts up, for asking what's new
		uint64_t ms = 0;     // steady_clock's
		std::string who;     // "" the brain
		std::string what, why;
	};

	std::function<void(const You &)> frame;
	std::function<void(uint32_t from, uint32_t to, float x, float y, float z)> crossed; // you left by a zone line; `to` 0: not by one
	// These answer "", or why not.
	std::function<std::string(const NewBot &, const Login &)> add; // one that's made now comes to you; others stay where they are
	std::function<std::string(const std::string &name)> come; // to you, from anywhere
	std::function<std::string(const std::string &name)> sync; // up to your level, skills too; "" all of them
	std::function<std::string(const std::string &name)> dismiss;
	std::function<std::string(const std::string &name)> can_switch;
	// The bot's character into `zone` and `state`, and the one that was there to the bot.
	std::function<std::string(const std::string &name, ZoneSession &zone, CharacterState &state)> swap;
	std::function<std::vector<std::string>()> list; // a line each, the ones that aren't in the game too
	// The bots there are, as Gnomebrew.ini keeps them: what it had, and what to keep now, "" for no change.
	std::function<void(const std::string &)> set_roster;
	std::function<std::string()> roster_changed;
	std::function<std::vector<Note>(uint64_t after)> notes; // the latest there are, after that serial
	std::function<std::vector<std::string>()> news; // what's happened since the last call

	// For the preview tools: with any login, not only SINGLE PLAYER's. The bots still refuse a server that
	// isn't on this computer.
	bool any_login = false;

	explicit operator bool() const { return static_cast<bool>(swap); }
};
