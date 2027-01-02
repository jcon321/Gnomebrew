#pragma once

// Gnomebrew's single player launcher: lists the Gnomebrew-SinglePlayer-Server releases on GitHub,
// gets the one the player picks (its zip, checked against its SHA-256), sets it up once (unpacks
// it, makes the MariaDB database and imports the world), and starts the server on 127.0.0.1 for the
// client to log in to; stops it all again when Gnomebrew closes. The release the player starts
// stays theirs ([SinglePlayer] Release) until they pick another, whatever comes out after it. The
// bundle's layout is the server repo's contract (its singleplayer/README.md).
//
// Everything lives under one folder (Settings::root: Gnomebrew's singleplayer-data, next to its exe):
//   downloads/            a release's zip while it's fetched and checked (deleted once unpacked)
//   server/<tag>/         the unpacked release; replaced by the next one picked
//   db/                   MariaDB's data: the world and your characters, kept across releases
//   runtime/              the servers' working folder: their config, logs/, shared/
//   launcher.log          what the launcher did
//
// Refresh(), Select() and Start() work on threads of their own; the UI polls GetCatalog() and
// GetStatus().

#include "platform.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sp
{
	// singleplayer.ini: where the releases are, and what the bundle's config uses.
	struct Pins
	{
		std::string repository = "jcon321/Gnomebrew-SinglePlayer-Server";
		std::string releases_url; // GitHub's API list (empty: made from repository)
		std::string zip_prefix = "gnomebrew-sp-server-", zip_suffix = "-win64.zip";
		std::string info_asset = "bundle-info.ini";
		uint16_t db_port = 3316;  // MariaDB's, on 127.0.0.1 (@DB_PORT@ in the bundle's config)
		uint16_t login_port = 6000;
		uint16_t world_port = 9000;
		uint16_t world_login_port = 5998; // the login server's port for the world
		std::string launcher = "singleplayer"; // eqlaunch's launcher (its dynamic zones are in the DB)
		std::string server_name = "Gnomebrew Single Player";
		std::string ReleasesUrl() const;
	};
	bool ParsePins(const std::string &ini_text, Pins &pins, std::string &error);

	// Gnomebrew.ini's [SinglePlayer].
	struct Settings
	{
		std::string root;        // the folder everything goes in (the host's singleplayer-data)
		std::string release;     // Release: the one the player started last, used until they pick another
		std::string bundle_file; // BundleFile: a bundle zip already on disk, used instead of a release (testing)
		std::string bundle_dir;  // BundleDir: an unpacked bundle, used as it is (testing)
		std::string account, password; // the local login (made the first time)
		std::string db_password;        // MariaDB's root password (made with the database)
		bool gm = false;                // GM: the local account is a GM (status 255), else a player (0)
		bool keep_items = true;         // KeepItemsOnDeath: dying leaves a naked corpse, the items stay on you
	};

	// One folder of a release ([contents] in its bundle-info.ini).
	struct BundleFolder
	{
		std::string folder, description;
		uint64_t files = 0, bytes = 0;
	};

	// A release, as GitHub lists it, and what its bundle-info.ini says once it's read.
	struct Release
	{
		std::string tag, name, date, page; // date: YYYY-MM-DD
		std::string zip_name, zip_url, info_url, digest; // digest: GitHub's sha256 of the zip, if it gives one
		uint64_t zip_size = 0;
		bool on_github = false; // in the list (an installed one may not be, or the list didn't come)
		enum class Info { None, Loading, Ready, Failed } info = Info::None;
		std::string info_error;
		std::string sha256, mariadb;
		uint64_t unpacked = 0;
		uint64_t db_bytes = 0, runtime_bytes = 0; // [installed]: once set up (0: it doesn't say)
		std::vector<BundleFolder> contents;
	};

	// A character on the local server and its account (in SINGLE PLAYER, one each).
	struct Character
	{
		std::string account, name;
		int level = 0, race = 0, class_id = 0;
		std::string zone; // its long name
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
		// What the SINGLE PLAYER question shows: the releases (GitHub's, newest first, and any
		// installed one it doesn't list), which is picked, and whether it can start.
		struct Catalog
		{
			bool loading = false;
			std::string error; // the list didn't come (offline?): only what's installed
			std::vector<Release> releases;
			std::string newest, selected, chosen;
			std::vector<std::string> installed;
			bool startable = false;
			uint64_t revision = 0; // changes whenever any of it does
		};

		Launcher(Pins pins, Settings settings);
		~Launcher(); // stops the servers

		const Pins &GetPins() const { return m_pins; }
		std::string Root() const { return m_root; }
		std::string LogPath() const;
		std::string MapsDir() const; // the running server's zone maps; once Ready

		// GitHub's list again (in the background), and the selected release's bundle-info.ini.
		void Refresh();
		Catalog GetCatalog() const;
		// The release Start() would use (and its bundle-info.ini fetched in the background).
		void Select(const std::string &tag);
		// What Start() will do with the selected release: every download, every file and folder it
		// makes, changes or deletes, with sizes, and the programs it starts. For the player to OK.
		std::string Plan() const;

		void Start(); // the selected release, which becomes the player's (save_settings)
		void Cancel();
		Status GetStatus() const;
		// The servers stopped (each asked nicely, then killed), MariaDB last. Blocks.
		void Stop();

		// Every character on the server, from its database (in the background, once Ready), the last played
		// first; and the first of our accounts that has none, for a new one ("singleplayer", "singleplayer2"...).
		struct Characters
		{
			bool loading = false;
			std::string error;
			std::vector<Character> list;
			std::string free_account;
			uint64_t revision = 0; // changes whenever any of it does
		};
		void RefreshCharacters();
		Characters GetCharacters() const;
		// The account picked to play: Settings::account from now (save_settings), and the one picked
		// first next time.
		void UseAccount(const std::string &account);

		// The release, the local account and MariaDB password, once made: for Gnomebrew.ini.
		Settings CurrentSettings() const;
		// Called (on a launcher thread) when CurrentSettings() changed and should be saved.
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

		void FetchList();
		void FetchInfo(const std::string &tag);
		void Background(std::function<void()> work);
		std::vector<std::string> InstalledTags() const;
		bool Startable() const; // m_mutex held
		Release *Find(const std::string &tag); // m_mutex held
		const Release *Find(const std::string &tag) const;

		bool PrepareBundle(std::string &error);
		bool UseZip(const std::string &zip, const std::string &sha256, std::string &error);
		bool PrepareDatabase(std::string &error);
		bool StartDatabase(std::string &error);
		// The mariadb client on `file` (its stdin) or `sql` (-e), in `database`; output: what it printed.
		bool Sql(const std::string &file, const std::string &sql, std::string *output, std::string &error,
			const std::string &database = "peq");
		bool UpgradeDatabase(std::string &error); // mariadb-upgrade, when the bundle's MariaDB is newer
		bool Migrate(std::string &error);
		bool TurnBotsOn(std::string &error); // for the server's quests/lua_modules/gnomebrew-bots
		bool SetAccountStatus(std::string &error); // Settings::gm, on every account already made
		bool SetDeathItemLoss(std::string &error); // Settings::keep_items, as the rule Character:DeathItemLossLevel
		void ReadCharacters();
		bool WriteRuntime(std::string &error);
		bool StartServers(std::string &error);
		bool WaitForPort(uint16_t port, int timeout_ms, Running *watch, std::string &error);
		void StopAll();

		std::string ServerDir(const std::string &tag) const;
		std::string Exe(const std::string &dir, const std::string &name) const;
		ProcessSpec Spec(const std::string &exe, std::vector<std::string> args, const std::string &log_name) const;
		bool Unpacked(const std::string &tag) const;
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

		// The catalog (m_mutex): GitHub's releases, newest first; which one's picked.
		std::vector<Release> m_releases;
		bool m_list_loading = false;
		std::string m_list_error;
		std::string m_selected;
		uint64_t m_revision = 1;
		std::string m_target; // the tag Start() is working on
		Characters m_characters; // m_mutex
		std::mutex m_threads_mutex;
		std::vector<std::thread> m_threads; // Refresh's and Select's, joined at the end
	};
}
