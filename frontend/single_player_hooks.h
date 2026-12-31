#pragma once

// What the start screen's SINGLE PLAYER button needs from the host (ours: eqgame has no such
// thing). The host's single player launcher (singleplayer/, Windows) fills these in; without them
// the button is off. The front end shows the releases to pick from and what the launcher will do
// with the picked one, starts it, shows how it's going, and once the local server is up logs in to
// it on its own and picks its world.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct SinglePlayerHooks
{
	struct Status
	{
		enum class State { Idle, Working, Ready, Failed };
		State state = State::Idle;
		std::string text;  // Working: the step it's on ("Downloading the server: 41%"); Failed: why
		std::string logs;  // Failed: where to look
	};
	struct Login
	{
		std::string host;
		uint16_t port = 0;
		std::string user, password; // the local account (the login server makes it on the first try)
		std::string server;         // the world's name in the server list
		std::string maps;           // the server's Maps folder
	};
	// The question's list: the releases to pick from (the newest first), as lines to show.
	struct Release
	{
		std::string tag;
		std::string label; // "v1.0.0   2026-12-01   312 MB"
		std::string badge; // "your release", "installed", "newest"...
	};
	struct Catalog
	{
		std::vector<Release> releases;
		int selected = -1;
		std::string note;       // under the list: "Checking GitHub...", or why the list didn't come
		bool startable = false; // OK is on
		uint64_t revision = 0;  // changes when anything here (or the plan) does
	};

	// Once Ready: every character on the server, each on an account of its own, the last played
	// first; and the account a new one would be made on.
	struct Character
	{
		std::string account, name;
		int level = 0, race = 0, class_id = 0;
		std::string zone;
	};
	struct Characters
	{
		std::vector<Character> list;
		std::string free_account; // for a new character
		std::string last_account; // the one picked last time
		std::string note;         // "Reading your characters...", or why they didn't come
		bool loading = false;
		uint64_t revision = 0;
	};

	std::function<void()> refresh;                    // the list again, as the question opens
	std::function<Catalog()> catalog;
	std::function<void(const std::string &)> select;  // a release picked in the list
	std::function<std::string()> plan;                // what start() is going to do with it
	std::function<void()> start;                      // in the background; status() follows it
	std::function<void()> cancel;                     // while Working
	std::function<Status()> status;
	std::function<Login()> login;                     // once Ready: with the account last picked
	std::function<void()> refresh_characters;         // as the characters' question opens
	std::function<Characters()> characters;
	std::function<void(const std::string &)> use_account; // the one picked: login() logs in to it

	explicit operator bool() const { return static_cast<bool>(start); }
};
