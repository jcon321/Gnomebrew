#pragma once

// Gnomebrew's single player launcher: gets the single player server bundle (a GitHub release of
// Gnomebrew-SinglePlayer-Server, pinned in singleplayer.ini), sets it up once (unpacks it, makes the
// MariaDB database and imports the world), and starts the server on 127.0.0.1 for the client to
// log in to; stops it all again when Gnomebrew closes. The bundle's layout is the server repo's
// contract (its singleplayer/README.md); this side only knows that layout.
//
// Everything lives under one folder (Settings::root: Gnomebrew's singleplayer-data, next to its exe):
//   downloads/            the bundle's zip while it's fetched and checked (deleted once unpacked)
//   server/<version>/     the unpacked bundle; replaced by the next version's
//   db/                   MariaDB's data: the world and your characters, kept across versions
//   runtime/              the servers' working folder: their config, logs/, shared/
//   launcher.log          what the launcher did, and every program's console output is in runtime/logs/console/
//
// Start() runs on a thread of its own; the UI polls GetStatus().

#include "platform.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sp
{
	// singleplayer.ini: which bundle, and what its config uses.
	struct Pins
	{
		std::string version;      // the release tag
		std::string url;          // the zip's download
		std::string sha256;       // the zip's (empty: no release pinned yet)
		uint64_t size = 0;        // the zip's bytes
		uint64_t unpacked = 0;    // its files' bytes
		std::string page;         // the release's page, for the message
		uint16_t db_port = 3316;  // MariaDB's, on 127.0.0.1 (@DB_PORT@ in the bundle's config)
		uint16_t login_port = 6000;
		uint16_t world_port = 9000;
		uint16_t world_login_port = 5998; // the login server's port for the world
		std::string launcher = "singleplayer"; // eqlaunch's launcher (its dynamic zones are in the DB)
		std::string server_name = "Gnomebrew Single Player";
	};
	bool ParsePins(const std::string &ini_text, Pins &pins, std::string &error);

	// my-client.ini's [SinglePlayer].
	struct Settings
	{
		std::string root;        // the folder everything goes in (the host's singleplayer-data)
		std::string bundle_file; // BundleFile: a bundle zip already on disk, used instead of the download
		std::string bundle_dir;  // BundleDir: an unpacked bundle, used as it is (testing)
		std::string account, password; // the local login (made the first time)
		std::string db_password;        // MariaDB's root password (made with the database)
	};

	class Launcher
	{
	public:
		enum class State { Idle, Working, Ready, Failed };
		struct Status
		{
			State state = State::Idle;
			std::string text; // Working: the step; Failed: why
		};

		Launcher(Pins pins, Settings settings);
		~Launcher(); // stops the servers

		const Pins &GetPins() const { return m_pins; }
		std::string Root() const { return m_root; }
		std::string LogPath() const;

		// What Start() will do from where things stand, for the user to OK.
		std::string Plan() const;
		void Start();
		void Cancel();
		Status GetStatus() const;
		// The servers stopped (each asked nicely, then killed), MariaDB last. Blocks.
		void Stop();

		// The local account and MariaDB password, once Start() has made them: for my-client.ini.
		Settings CurrentSettings() const;
		// Called (on the launcher's thread) when CurrentSettings() changed and should be saved.
		std::function<void(const Settings &)> save_settings;
		std::function<void(const std::string &)> log; // also into launcher.log

	private:
		struct Running
		{
			std::string name;
			std::unique_ptr<Process> process;
		};

		void Work();
		void Set(State state, const std::string &text);
		void Step(const std::string &text) { Set(State::Working, text); }
		void Log(const std::string &line);
		bool Cancelled() const { return m_cancel; }

		bool PrepareBundle(std::string &error);
		bool UseZip(const std::string &zip, bool check_hash, std::string &error);
		bool PrepareDatabase(std::string &error);
		bool StartDatabase(std::string &error);
		// The mariadb client on `file` (its stdin) or `sql` (-e), in `database`; output: what it printed.
		bool Sql(const std::string &file, const std::string &sql, std::string *output, std::string &error,
			const std::string &database = "peq");
		bool Migrate(std::string &error);
		bool WriteRuntime(std::string &error);
		bool StartServers(std::string &error);
		bool WaitForPort(uint16_t port, int timeout_ms, Running *watch, std::string &error);
		void StopAll();

		std::string BundleDir() const;
		std::string Exe(const std::string &dir, const std::string &name) const;
		ProcessSpec Spec(const std::string &exe, std::vector<std::string> args, const std::string &log_name) const;
		bool BundleUnpacked() const;
		bool DatabaseMade() const;

		Pins m_pins;
		mutable std::mutex m_mutex;
		Settings m_settings;
		std::string m_root;
		Status m_status;
		std::thread m_thread;
		std::atomic<bool> m_cancel{false};
		std::vector<Running> m_running; // in start order
		std::unique_ptr<Process> m_mariadb;
		std::string m_bundle; // the bundle folder in use
	};
}
