#pragma once

// What the game needs from the bots (ours: HeadlessClientBots.md), which the host fills in from bots/'s
// BotRunner. Without them there are no bots, and /bot isn't a command. The bots run on a thread of their
// own; these are called from the game's.

#include "new_bot.h"
#include "zone_session.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct CharacterState;

// What the player's told a bot. By character, until the game's closed: a switch leaves the one who's left with
// their own.
enum class BotStance : uint8_t
{
	Active,     // fights, and does all else
	Permissive, // no part in a fight, but heals and buffs
	Passive,    // neither: it only follows, rests and eats
};
struct BotOrders
{
	BotStance stance = BotStance::Active;
	bool stay = false; // where it is, rather than follow
	// By kind (BuffKindName): true, it casts them before any other bot does, and a resist or a rune on everyone, called for or
	// not; false, never. The rest as the brain sees fit. Kept, unlike the others.
	std::map<std::string, bool> buffs;
};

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
		ZoneBuff buffs[ZoneProfile::BuffSlots];
	};
	// The local server, as the player logged in to it. Each bot has an account of its own there.
	struct Login
	{
		std::string host;
		uint16_t port = 0, world_port = 0;
		std::string password;
		std::string maps; // its Maps folder, "" not known: the bots' ways round the walls
	};

	// Something the brain or a bot decided, and why.
	struct Note
	{
		uint64_t serial = 0; // counts up, for asking what's new
		uint64_t ms = 0;     // steady_clock's
		std::string who;     // "" the brain
		std::string what, why;
	};

	// A kind of buff a bot knows, and what it casts of it: on one, and on the group. What it can't just now has why with it.
	struct Buff
	{
		std::string kind, one, group; // BuffKindName; "Heroism (Aegolism, needs Peridot)", or "" none
		bool can = false;             // either of them
	};

	// A bot there is, in the game or not.
	struct Info
	{
		std::string name;
		int class_id = 0, race = 0, level = 0;
		bool made = false;   // on the list of those there are; else one only just left to us by a switch
		bool online = false; // in the game, or on its way in
		bool you = false;    // you play it just now
		bool deleting = false;
		BotOrders orders;
		std::vector<Buff> buffs;
		uint32_t zone = 0;   // 0 between zones, or not in one yet
		std::string place, doing;
		int hp = -1, mana = -1; // percent; -1 no telling, or it has none
	};

	std::function<void(const You &)> frame;
	std::function<void(uint32_t from, uint32_t to, float x, float y, float z)> crossed; // you left by a zone line; `to` 0: not by one
	// These answer "", or why not.
	std::function<std::string(const NewBot &, const Login &)> add; // one that's made now comes to you; others stay where they are
	std::function<std::string(const std::string &name)> come; // to you, from anywhere; "" all of them
	std::function<std::string(const std::string &name)> sync; // up to your level, skills too; "" all of them
	std::function<std::string(const std::string &name)> buff; // casts all the buffs it can now; "" all of them
	std::function<std::string()> raise; // resurrects everyone of yours whose corpse is near
	// Which buffs one casts: a kind by its name, and "always", "never" or "auto" (as the brain sees fit).
	std::function<std::string(const std::string &name, const std::string &kind, const std::string &choice)> choose_buff;
	std::function<std::string(const std::string &name, BotStance)> stance; // "" all of them
	std::function<std::string(const std::string &name, bool stay)> stay;   // or follow again; "" all of them
	std::function<std::string(const std::string &name)> dismiss; // "" all of them
	std::function<std::string(const std::string &name)> can_switch;
	// The bot's character into `zone` and `state`, and the one that was there to the bot.
	std::function<std::string(const std::string &name, ZoneSession &zone, CharacterState &state)> swap;
	std::function<bool(std::vector<Info> &)> info; // every bot; false: they're busy, ask again next frame
	std::function<std::vector<std::string>()> list; // a line each, the ones that aren't in the game too
	// A bot's character off the server for good, in the game or not: whoever asks has confirmed it. Those that
	// are gone since the last call are in `deleted`.
	std::function<std::string(const std::string &name, const Login &)> remove;
	std::function<std::vector<std::string>()> deleted;
	// The bots there are, as Gnomebrew.ini keeps them: what it had, and what to keep now (false: no change).
	std::function<void(const std::string &)> set_roster;
	// SINGLE PLAYER: every character on the server, each on an account of its own, as its database has them. They're
	// the bots there are from now (set_roster's list, which roster_changed then gives back).
	struct Character
	{
		std::string name, account;
		int class_id = 0, race = 0, level = 0;
	};
	std::function<void(const std::vector<Character> &)> set_characters;
	std::function<bool(std::string &)> roster_changed;
	std::function<void(const std::string &)> set_buff_choices; // the same for choose_buff's
	std::function<bool(std::string &)> buff_choices_changed;
	std::function<std::vector<Note>(uint64_t after)> notes; // the latest there are, after that serial
	std::function<std::vector<std::string>()> news; // what's happened since the last call

	// For the preview tools: with any login, not only SINGLE PLAYER's. The bots still refuse a server that
	// isn't on this computer.
	bool any_login = false;

	explicit operator bool() const { return static_cast<bool>(swap); }
};
