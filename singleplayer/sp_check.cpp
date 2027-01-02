// sp_check: Gnomebrew's single player launcher without the game, on Linux, against a bundle made
// from the native server build (the server repo's singleplayer/linux-test-bundle.sh):
//
//   build/sp_check [--release TAG | --bundle-dir /tmp/sp-bundle] [--root /tmp/sp-root] [--pins INI]
//                  [--hold SECONDS] [--plan] [--gm] [--lose-items]
//
// --release picks a release from the list (GitHub's, or [source] releases_url in --pins, like the
// server repo's linux-test-release.sh's file:// one), as the question does; without it, the
// player's release ([SinglePlayer] Release) is used.
//
// ROOT defaults to ./singleplayer-data, as Gnomebrew's is next to its exe.
//
// Sets up (the first time: the database and the world) and starts the server as Single Player does,
// prints each step, says the login once it's up, keeps it running for --hold seconds (or until
// Enter), then stops it all. The settings Gnomebrew would keep in Gnomebrew.ini's [SinglePlayer]
// go in <root>/sp_check.ini instead. While it's held, log in with build/eqclient.

#include "frontend_hooks.h"
#include "ini_file.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>

#include <poll.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	sp::Settings settings;
	int hold = -1;
	bool plan_only = false;
	std::string pins_file, release;
	for (int i = 1; i < argc; ++i) {
		std::string arg = argv[i];
		auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
		if (arg == "--bundle-dir")
			settings.bundle_dir = next();
		else if (arg == "--bundle-file")
			settings.bundle_file = next();
		else if (arg == "--root")
			settings.root = next();
		else if (arg == "--pins")
			pins_file = next();
		else if (arg == "--release")
			release = next();
		else if (arg == "--hold")
			hold = std::atoi(next().c_str());
		else if (arg == "--gm")
			settings.gm = true;
		else if (arg == "--lose-items")
			settings.keep_items = false;
		else if (arg == "--plan")
			plan_only = true;
		else {
			std::cerr << "usage: sp_check [--release TAG | --bundle-dir DIR | --bundle-file ZIP] [--root DIR] [--pins INI] "
			             "[--hold SECONDS] [--plan] [--gm] [--lose-items]\n";
			return 2;
		}
	}

	sp::Pins pins;
	std::string source, error;
	if (!sp::LoadPins(pins_file, pins, source, error)) {
		std::cerr << error << "\n";
		return 1;
	}
	std::cout << "pins: " << source << ", releases from " << pins.ReleasesUrl() << "\n";

	if (settings.root.empty())
		settings.root = "singleplayer-data"; // as Gnomebrew's, but in the working folder
	std::string root = settings.root;
	std::string ini_path = root + "/sp_check.ini";
	IniFile ini;
	ini.Load(ini_path);
	settings.release = ini.Get("SinglePlayer", "Release");
	settings.account = ini.Get("SinglePlayer", "Account");
	settings.password = ini.Get("SinglePlayer", "Password");
	settings.db_password = ini.Get("SinglePlayer", "DbPassword");

	sp::Launcher launcher(pins, settings);
	launcher.log = [](const std::string &line) { std::cout << "  log: " << line << "\n" << std::flush; };
	launcher.save_settings = [&](const sp::Settings &s) {
		ini.Set("SinglePlayer", "Release", s.release);
		ini.Set("SinglePlayer", "Account", s.account);
		ini.Set("SinglePlayer", "Password", s.password);
		ini.Set("SinglePlayer", "DbPassword", s.db_password);
		ini.Save(ini_path);
	};
	SinglePlayerHooks hooks = sp::MakeHooks(launcher);

	// The question's list, as the GUI shows it: GitHub's releases (and what's here), the player's
	// release picked, or --release.
	hooks.refresh();
	auto settle = [&] {
		// Until the list's in and the picked release's bundle-info.ini is read (or 60 s).
		auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
		uint64_t last = 0;
		int quiet = 0;
		while (std::chrono::steady_clock::now() < until) {
			SinglePlayerHooks::Catalog catalog = hooks.catalog();
			quiet = catalog.revision == last ? quiet + 1 : 0;
			last = catalog.revision;
			if (!catalog.note.empty() && catalog.note.find("Checking") == 0)
				quiet = 0;
			if (quiet >= 10 && hooks.plan().find("reading what the release holds") == std::string::npos)
				return catalog;
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		return hooks.catalog();
	};
	SinglePlayerHooks::Catalog catalog = settle();
	if (!release.empty()) {
		hooks.select(release);
		catalog = settle();
	}
	std::cout << "---- releases" << (catalog.note.empty() ? "" : " (" + catalog.note + ")") << "\n";
	for (size_t i = 0; i < catalog.releases.size(); ++i)
		std::cout << (static_cast<int>(i) == catalog.selected ? " (*) " : " ( ) ") << catalog.releases[i].label
		          << (catalog.releases[i].badge.empty() ? "" : "   [" + catalog.releases[i].badge + "]") << "\n";
	std::cout << "startable: " << (catalog.startable ? "yes" : "no") << "\n";
	std::cout << "---- plan\n" << hooks.plan() << "\n----\n";
	if (!catalog.startable && !plan_only) {
		std::cout << "not startable: pick a release with --release TAG\n";
		return 1;
	}
	if (plan_only)
		return 0;

	auto started = std::chrono::steady_clock::now();
	hooks.start();
	std::string last;
	SinglePlayerHooks::Status status;
	for (;;) {
		status = hooks.status();
		if (status.text != last) {
			auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started).count();
			std::cout << "[" << seconds << "s] " << status.text << "\n" << std::flush;
			last = status.text;
		}
		if (status.state == SinglePlayerHooks::Status::State::Ready || status.state == SinglePlayerHooks::Status::State::Failed)
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
	if (status.state == SinglePlayerHooks::Status::State::Failed) {
		std::cout << "FAILED (logs: " << status.logs << ")\n";
		launcher.Stop();
		return 1;
	}

	SinglePlayerHooks::Login login = hooks.login();
	std::cout << "READY: login " << login.host << ":" << login.port << " user " << login.user << " password " << login.password
	          << " server \"" << login.server << "\" maps " << login.maps << "\n"
	          << std::flush;
	if (hold < 0) {
		std::cout << "Enter stops it.\n";
		std::string line;
		std::getline(std::cin, line);
	}
	else {
		auto until = std::chrono::steady_clock::now() + std::chrono::seconds(hold);
		bool stdin_open = true; // no stdin (run in the background): just the time
		while (std::chrono::steady_clock::now() < until) {
			pollfd in{0, POLLIN, 0};
			if (stdin_open && poll(&in, 1, 200) > 0 && (in.revents & (POLLIN | POLLHUP))) {
				char c = 0;
				if (read(0, &c, 1) <= 0)
					stdin_open = false;
				else if (c == '\n')
					break;
			}
			else if (!stdin_open)
				std::this_thread::sleep_for(std::chrono::milliseconds(200));
		}
	}
	std::cout << "stopping\n" << std::flush;
	launcher.Stop();
	std::cout << "stopped\n";
	return 0;
}
