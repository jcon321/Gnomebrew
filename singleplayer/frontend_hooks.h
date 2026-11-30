#pragma once

// The launcher as the front end sees it (frontend/single_player_hooks.h), and its pins.

#include "launcher.h"
#include "single_player_hooks.h"

namespace sp
{
	// The front end's hooks onto `launcher`, which has to outlive them.
	SinglePlayerHooks MakeHooks(Launcher &launcher);

	// singleplayer.ini at `override_path` if there's one there, else the one built in. `source` says
	// which.
	bool LoadPins(const std::string &override_path, Pins &pins, std::string &source, std::string &error);
}
