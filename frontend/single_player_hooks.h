#pragma once

// What the start screen's SINGLE PLAYER button needs from the host (ours: eqgame has no such
// thing). The host's single player launcher (singleplayer/, Windows) fills these in; without them
// the button is off. The front end only asks what the launcher will do, starts it, shows how it's
// going, and once the local server is up logs in to it on its own and picks its world.

#include <cstdint>
#include <functional>
#include <string>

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
	};

	std::function<std::string()> plan; // what start() is going to do, for the OK / Cancel question
	std::function<void()> start;       // in the background; status() follows it
	std::function<void()> cancel;      // while Working
	std::function<Status()> status;
	std::function<Login()> login;      // once Ready

	explicit operator bool() const { return static_cast<bool>(start); }
};
