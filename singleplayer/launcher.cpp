#include "launcher.h"

#include "sha256.h"
#include "zip_reader.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace
{
	namespace fs = std::filesystem;

	fs::path P(const std::string &utf8)
	{
		return fs::u8path(utf8);
	}

	std::string S(const fs::path &path)
	{
		return path.u8string();
	}

	std::string Join(const std::string &a, const std::string &b)
	{
		return S(P(a) / P(b));
	}

	std::string Slashes(std::string path)
	{
		std::replace(path.begin(), path.end(), '\\', '/');
		return path;
	}

	std::string Mb(uint64_t bytes)
	{
		return std::to_string((bytes + 500000) / 1000000) + " MB";
	}

	std::string Trim(const std::string &value)
	{
		size_t a = value.find_first_not_of(" \t\r\n");
		size_t b = value.find_last_not_of(" \t\r\n");
		return a == std::string::npos ? "" : value.substr(a, b - a + 1);
	}

	bool ReadFile(const std::string &path, std::string &out)
	{
		std::ifstream file(P(path), std::ios::binary);
		if (!file)
			return false;
		std::ostringstream text;
		text << file.rdbuf();
		out = text.str();
		return true;
	}

	bool WriteFile(const std::string &path, const std::string &text)
	{
		std::ofstream file(P(path), std::ios::binary | std::ios::trunc);
		file << text;
		return static_cast<bool>(file);
	}

	// key=value under [section], for the small ini files here (singleplayer.ini, bundle.ini).
	std::string IniValue(const std::string &text, const std::string &section, const std::string &key)
	{
		std::istringstream in(text);
		std::string line, current;
		while (std::getline(in, line)) {
			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#')
				continue;
			if (line.front() == '[' && line.back() == ']') {
				current = line.substr(1, line.size() - 2);
				continue;
			}
			size_t eq = line.find('=');
			if (eq != std::string::npos && current == section && Trim(line.substr(0, eq)) == key)
				return Trim(line.substr(eq + 1));
		}
		return "";
	}

	void ReplaceAll(std::string &text, const std::string &from, const std::string &to)
	{
		for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
			text.replace(at, from.size(), to);
	}

	// The dump's four parts, in the order they're imported (as the server repo's init scripts do).
	const char *const DumpParts[] = {"alkabor_", "data_tables_", "login_tables_", "player_tables_"};
	constexpr int BundleFormat = 1;
	const char *const ImportedMarker = "gnomebrew-imported"; // in db/, once the world's in
}

bool sp::ParsePins(const std::string &ini_text, Pins &pins, std::string &error)
{
	pins.version = IniValue(ini_text, "bundle", "version");
	pins.url = IniValue(ini_text, "bundle", "url");
	pins.sha256 = IniValue(ini_text, "bundle", "sha256");
	std::transform(pins.sha256.begin(), pins.sha256.end(), pins.sha256.begin(), [](unsigned char c) { return std::tolower(c); });
	pins.page = IniValue(ini_text, "bundle", "page");
	auto number = [&](const char *section, const char *key, auto &field) {
		std::string value = IniValue(ini_text, section, key);
		if (!value.empty())
			field = static_cast<std::remove_reference_t<decltype(field)>>(std::stoull(value));
	};
	try {
		number("bundle", "size", pins.size);
		number("bundle", "unpacked", pins.unpacked);
		number("server", "db_port", pins.db_port);
		number("server", "login_port", pins.login_port);
		number("server", "world_port", pins.world_port);
		number("server", "world_login_port", pins.world_login_port);
	}
	catch (...) {
		error = "singleplayer.ini: a number isn't one";
		return false;
	}
	std::string launcher = IniValue(ini_text, "server", "launcher");
	if (!launcher.empty())
		pins.launcher = launcher;
	std::string name = IniValue(ini_text, "server", "server_name");
	if (!name.empty())
		pins.server_name = name;
	if (pins.version.empty() || pins.url.empty()) {
		error = "singleplayer.ini: [bundle] needs version and url";
		return false;
	}
	return true;
}

sp::Launcher::Launcher(Pins pins, Settings settings) : m_pins(std::move(pins)), m_settings(std::move(settings))
{
	// The host says where (Gnomebrew: singleplayer-data next to its exe); else the working folder's.
	m_root = m_settings.root.empty() ? "singleplayer-data" : m_settings.root;
}

sp::Launcher::~Launcher()
{
	Stop();
}

std::string sp::Launcher::LogPath() const
{
	return Join(m_root, "launcher.log");
}

void sp::Launcher::Log(const std::string &line)
{
	std::time_t now = std::time(nullptr);
	char stamp[32] = {};
	std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
	std::error_code ec;
	fs::create_directories(P(m_root), ec);
	std::ofstream file(P(LogPath()), std::ios::app);
	file << stamp << " " << line << "\n";
	if (log)
		log("single player: " + line);
}

void sp::Launcher::Set(State state, const std::string &text)
{
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_status.state = state;
		m_status.text = text;
	}
	Log(text);
}

sp::Launcher::Status sp::Launcher::GetStatus() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_status;
}

sp::Settings sp::Launcher::CurrentSettings() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_settings;
}

std::string sp::Launcher::BundleDir() const
{
	if (!m_settings.bundle_dir.empty())
		return m_settings.bundle_dir;
	return Join(Join(m_root, "server"), m_pins.version);
}

bool sp::Launcher::BundleUnpacked() const
{
	std::error_code ec;
	if (!m_settings.bundle_dir.empty())
		return fs::is_regular_file(P(Join(m_settings.bundle_dir, "bundle.ini")), ec);
	return fs::is_regular_file(P(Join(BundleDir(), ".complete")), ec);
}

bool sp::Launcher::DatabaseMade() const
{
	std::error_code ec;
	return fs::is_regular_file(P(Join(Join(m_root, "db"), ImportedMarker)), ec);
}

std::string sp::Launcher::Plan() const
{
	std::string db = Join(m_root, "db");
	std::ostringstream plan;
	plan << "SINGLE PLAYER runs your own server on this computer, reachable from this computer only.\n\n";
	plan << "Gnomebrew will:\n";
	if (!m_settings.bundle_dir.empty())
		plan << "- Use the server in " << m_settings.bundle_dir << " (BundleDir)\n";
	else if (!BundleUnpacked()) {
		std::string where = Join(m_root, "server");
		if (!m_settings.bundle_file.empty())
			plan << "- Unpack " << m_settings.bundle_file << " (BundleFile) into " << where << "\n";
		else if (m_pins.sha256.empty())
			plan << "- (It can't: this Gnomebrew has no single player server release pinned yet.)\n";
		else {
			std::string from = m_pins.page.empty() ? m_pins.url : m_pins.page;
			plan << "- Download the server " << m_pins.version << " (" << Mb(m_pins.size) << ") from " << from
			     << " and check its SHA-256\n";
			plan << "- Unpack it into " << where << " (" << Mb(m_pins.unpacked)
			     << "): the server programs, MariaDB, the quests and the zone maps\n";
		}
	}
	if (!DatabaseMade())
		plan << "- Make the database in " << db << " and load the world into it (a minute or two)\n";
	plan << "- Start MariaDB and the login, world and zone servers, on 127.0.0.1 only\n";
	plan << "- Log you in with a local account and go to character select\n";
	plan << "- Stop them all when you close Gnomebrew\n\n";
	plan << "Your characters stay in " << db << ". Nothing is installed into Windows or changed anywhere else.";
	return plan.str();
}

void sp::Launcher::Start()
{
	if (m_thread.joinable()) {
		if (GetStatus().state == State::Working)
			return;
		m_thread.join();
	}
	if (GetStatus().state == State::Ready)
		return;
	m_cancel = false;
	Set(State::Working, "Starting");
	m_thread = std::thread([this] { Work(); });
}

void sp::Launcher::Cancel()
{
	m_cancel = true;
}

void sp::Launcher::Work()
{
	std::string error;
	auto fail = [&](const std::string &why) {
		Log("failed: " + why);
		StopAll();
		Set(State::Failed, m_cancel ? "Cancelled." : why + "\n\nDetails: " + LogPath());
	};

	std::string safe = ServerSafePath(m_root, error);
	if (safe.empty())
		return fail(error);
	m_root = safe;
	Log("root " + m_root + ", bundle " + m_pins.version);

	for (uint16_t port : {m_pins.db_port, m_pins.world_port, m_pins.world_login_port})
		if (TcpListening(port))
			return fail("Something on this computer is already using port " + std::to_string(port) +
			            " (another server, or Single Player in another Gnomebrew?).");

	if (!PrepareBundle(error) || Cancelled())
		return fail(error);
	if (!PrepareDatabase(error) || Cancelled())
		return fail(error);
	if (!Migrate(error) || Cancelled())
		return fail(error);
	if (!WriteRuntime(error) || Cancelled())
		return fail(error);
	if (!StartServers(error) || Cancelled())
		return fail(error);
	Set(State::Ready, "The server is up.");
}

// ---------------------------------------------------------------- the bundle

bool sp::Launcher::PrepareBundle(std::string &error)
{
	if (BundleUnpacked()) {
		m_bundle = BundleDir();
		Log("bundle " + m_bundle);
		return true;
	}
	if (!m_settings.bundle_dir.empty()) {
		error = "BundleDir " + m_settings.bundle_dir + " has no bundle.ini.";
		return false;
	}
	if (!m_settings.bundle_file.empty())
		return UseZip(m_settings.bundle_file, false, error);

	if (m_pins.sha256.empty()) {
		error = "This Gnomebrew has no single player server release pinned yet (singleplayer.ini has no sha256).";
		return false;
	}
	uint64_t need = m_pins.size + m_pins.unpacked + 600000000ull; // and the database
	uint64_t free = FreeSpace(m_root);
	if (free && free < need) {
		error = "Not enough disk space in " + m_root + ": it needs about " + Mb(need) + ", and " + Mb(free) + " is free.";
		return false;
	}
	std::string downloads = Join(m_root, "downloads");
	std::error_code ec;
	fs::create_directories(P(downloads), ec);
	std::string name = m_pins.url.substr(m_pins.url.find_last_of('/') + 1);
	std::string zip = Join(downloads, name);
	if (!fs::is_regular_file(P(zip), ec) || Sha256File(zip) != m_pins.sha256) {
		Log("downloading " + m_pins.url);
		bool ok = Download(m_pins.url, zip,
			[&](uint64_t done, uint64_t total) {
				uint64_t of = total ? total : m_pins.size;
				std::string text = "Downloading the server: " + Mb(done);
				if (of)
					text = "Downloading the server: " + std::to_string(done * 100 / std::max<uint64_t>(of, 1)) + "% (" + Mb(done) +
					       " of " + Mb(of) + ")";
				std::lock_guard<std::mutex> lock(m_mutex);
				m_status.text = text;
				return !m_cancel.load();
			},
			error);
		if (!ok)
			return false;
	}
	return UseZip(zip, true, error);
}

bool sp::Launcher::UseZip(const std::string &zip, bool check_hash, std::string &error)
{
	if (check_hash) {
		Step("Checking the download");
		std::string hash = Sha256File(zip, [&](uint64_t, uint64_t) { return !m_cancel.load(); });
		if (hash != m_pins.sha256) {
			std::error_code ec;
			fs::remove(P(zip), ec);
			error = "The download's SHA-256 (" + hash + ") isn't the one this Gnomebrew expects, so it was deleted. Try again.";
			return false;
		}
	}
	ZipReader reader;
	if (!reader.Open(zip, error))
		return false;
	std::string ini;
	std::vector<uint8_t> data;
	for (const auto &entry : reader.Entries())
		if (entry.name == "bundle.ini" && reader.Read(entry, data, error))
			ini.assign(data.begin(), data.end());
	if (ini.empty()) {
		error = zip + " isn't a single player server bundle (no bundle.ini).";
		return false;
	}
	std::string format = IniValue(ini, "bundle", "format");
	std::string version = IniValue(ini, "bundle", "version");
	if (format != std::to_string(BundleFormat) || version.empty()) {
		error = zip + " is a bundle this Gnomebrew can't use (format " + format + "; it knows " + std::to_string(BundleFormat) + ").";
		return false;
	}
	if (check_hash && version != m_pins.version)
		Log("note: the bundle says it's " + version + ", singleplayer.ini says " + m_pins.version);
	m_pins.version = version;

	std::string servers = Join(m_root, "server");
	std::string target = Join(servers, version);
	std::string partial = target + ".partial";
	std::error_code ec;
	fs::remove_all(P(partial), ec);
	Log("unpacking " + zip + " into " + target);
	bool ok = reader.ExtractAll(partial,
		[&](uint64_t done, uint64_t total) {
			std::lock_guard<std::mutex> lock(m_mutex);
			m_status.text = "Unpacking the server: " + std::to_string(done * 100 / std::max<uint64_t>(total, 1)) + "%";
			return !m_cancel.load();
		},
		error);
	if (!ok) {
		fs::remove_all(P(partial), ec);
		return false;
	}
	WriteFile(Join(partial, ".complete"), version + "\n");
	fs::remove_all(P(target), ec);
	fs::rename(P(partial), P(target), ec);
	if (ec) {
		error = "can't rename " + partial + ": " + ec.message();
		return false;
	}
	m_bundle = target;
	// The older versions' folders and the download go.
	for (const auto &old : fs::directory_iterator(P(servers), ec))
		if (old.path().filename() != P(version)) {
			Log("removing " + S(old.path()));
			fs::remove_all(old.path(), ec);
		}
	if (check_hash)
		fs::remove(P(zip), ec);
	return true;
}

// ---------------------------------------------------------------- the database

std::string sp::Launcher::Exe(const std::string &dir, const std::string &name) const
{
	return Join(dir, name + ExeSuffix());
}

sp::ProcessSpec sp::Launcher::Spec(const std::string &exe, std::vector<std::string> args, const std::string &log_name) const
{
	ProcessSpec spec;
	spec.exe = exe;
	spec.args = std::move(args);
	spec.cwd = Join(m_root, "runtime");
	if (!log_name.empty())
		spec.log = Join(Join(Join(m_root, "runtime"), "logs/console"), log_name + ".log");
	spec.path_dirs = {Join(m_bundle, "bin"), Join(Join(m_bundle, "mariadb"), "bin")};
	return spec;
}

bool sp::Launcher::Sql(const std::string &file, const std::string &sql, std::string *output, std::string &error,
	const std::string &database)
{
	std::string mariadb = Exe(Join(Join(m_bundle, "mariadb"), "bin"), "mariadb");
	std::vector<std::string> args = {"--protocol=TCP", "-h127.0.0.1", "-P" + std::to_string(m_pins.db_port), "-uroot"};
	if (!m_settings.db_password.empty())
		args.push_back("-p" + m_settings.db_password);
	if (!sql.empty()) {
		args.insert(args.end(), {"-N", "-B", "-e", sql});
	}
	if (!database.empty())
		args.push_back(database);
	ProcessSpec spec = Spec(mariadb, args, "");
	spec.stdin_file = file;
	std::string out = Join(Join(m_root, "runtime"), "logs/sql.out");
	std::error_code ec;
	fs::remove(P(out), ec);
	spec.log = out;
	int code = Run(spec, 30 * 60 * 1000, error);
	std::string text;
	ReadFile(out, text);
	if (code != 0) {
		if (error.empty())
			error = "mariadb: " + Trim(text.substr(0, 800));
		Log("sql failed (" + (file.empty() ? sql : file) + "): " + Trim(text.substr(0, 2000)));
		return false;
	}
	if (output)
		*output = text;
	return true;
}

bool sp::Launcher::StartDatabase(std::string &error)
{
	std::string bin = Join(Join(m_bundle, "mariadb"), "bin");
	std::string db = Join(m_root, "db");
	std::vector<std::string> args = {
#ifdef _WIN32
		"--defaults-file=" + Join(db, "my.ini"),
#else
		// The socket isn't used (everything's TCP), but it has to fit a Unix socket's 107 characters.
		"--no-defaults", "--datadir=" + db, "--socket=/tmp/gnomebrew-sp-" + std::to_string(m_pins.db_port) + ".sock",
		"--pid-file=" + Join(db, "mariadb.pid"),
#endif
		"--port=" + std::to_string(m_pins.db_port), "--bind-address=127.0.0.1"};
	m_mariadb = Spawn(Spec(Exe(bin, "mariadbd"), args, "mariadbd"), error);
	if (!m_mariadb)
		return false;
	auto until = std::chrono::steady_clock::now() + std::chrono::seconds(120);
	while (!TcpListening(m_pins.db_port)) {
		if (!m_mariadb->Running()) {
			error = "MariaDB stopped as it started; see " + Join(Join(m_root, "runtime"), "logs/console/mariadbd.log");
			return false;
		}
		if (m_cancel || std::chrono::steady_clock::now() > until) {
			error = m_cancel ? "cancelled" : "MariaDB didn't start in two minutes";
			return false;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
	}
	return true;
}

bool sp::Launcher::PrepareDatabase(std::string &error)
{
	std::string db = Join(m_root, "db");
	std::string runtime = Join(m_root, "runtime");
	std::error_code ec;
	fs::create_directories(P(Join(runtime, "logs/console")), ec);
	std::string bin = Join(Join(m_bundle, "mariadb"), "bin");

	if (DatabaseMade()) {
		Step("Starting the database");
		return StartDatabase(error);
	}

	// A db/ without the marker is one whose import never finished: nothing to keep.
	Step("Making the database");
	fs::remove_all(P(db), ec);
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_settings.db_password = RandomToken(20);
	}
	if (save_settings)
		save_settings(CurrentSettings());
#ifdef _WIN32
	// mariadb-install-db makes the folder, root's password and db/my.ini (the port, the folder).
	std::vector<std::string> args = {"--datadir=" + db, "--port=" + std::to_string(m_pins.db_port),
		"--password=" + m_settings.db_password};
	int code = Run(Spec(Exe(bin, "mariadb-install-db"), args, "mariadb-install-db"), 5 * 60 * 1000, error);
#else
	std::vector<std::string> args = {"--no-defaults", "--datadir=" + db, "--auth-root-authentication-method=normal", "--skip-test-db"};
	int code = Run(Spec(Exe(bin, "mariadb-install-db"), args, "mariadb-install-db"), 5 * 60 * 1000, error);
#endif
	if (code != 0) {
		if (error.empty())
			error = "mariadb-install-db failed; see " + Join(runtime, "logs/console/mariadb-install-db.log");
		return false;
	}
	if (!StartDatabase(error))
		return false;
#ifndef _WIN32
	// Root comes with no password here: give it ours.
	{
		std::string password = m_settings.db_password;
		m_settings.db_password.clear();
		std::string sql = "ALTER USER 'root'@'localhost' IDENTIFIED BY '" + password + "'; FLUSH PRIVILEGES;";
		bool ok = Sql("", sql, nullptr, error, "");
		m_settings.db_password = password;
		if (!ok)
			return false;
	}
#endif
	// peq: the database the servers' config names.
	if (!Sql("", "CREATE DATABASE IF NOT EXISTS peq", nullptr, error, ""))
		return false;

	std::vector<std::string> files;
	std::string dump = Join(Join(m_bundle, "sql"), "dump");
	for (const char *part : DumpParts) {
		std::vector<std::string> matches;
		for (const auto &file : fs::directory_iterator(P(dump), ec)) {
			std::string name = S(file.path().filename());
			if (name.rfind(part, 0) == 0 && name.size() > 4 && name.substr(name.size() - 4) == ".sql")
				matches.push_back(S(file.path()));
		}
		if (matches.empty()) {
			error = "The bundle's sql/dump has no " + std::string(part) + "*.sql.";
			return false;
		}
		std::sort(matches.begin(), matches.end());
		files.insert(files.end(), matches.begin(), matches.end());
	}
	for (size_t i = 0; i < files.size(); ++i) {
		Step("Loading the world into the database (" + std::to_string(i + 1) + " of " + std::to_string(files.size()) + ")");
		if (!Sql(files[i], "", nullptr, error))
			return false;
		if (m_cancel) {
			error = "cancelled";
			return false;
		}
	}
	WriteFile(Join(db, ImportedMarker), m_pins.version + "\n");
	return true;
}

bool sp::Launcher::Migrate(std::string &error)
{
	// The server repo's sql/migrate.sh, done here: sql/migrations/*.sql in name order, each once,
	// recorded in gnomebrew_migrations.
	Step("Updating the database");
	if (!Sql("", "CREATE TABLE IF NOT EXISTS gnomebrew_migrations (name VARCHAR(255) NOT NULL PRIMARY KEY, "
	             "applied_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP)",
			nullptr, error))
		return false;
	std::string applied_text;
	if (!Sql("", "SELECT name FROM gnomebrew_migrations", &applied_text, error))
		return false;
	std::set<std::string> applied;
	std::istringstream lines(applied_text);
	for (std::string line; std::getline(lines, line);)
		if (!Trim(line).empty())
			applied.insert(Trim(line));

	std::vector<std::string> files;
	std::error_code ec;
	for (const auto &file : fs::directory_iterator(P(Join(Join(m_bundle, "sql"), "migrations")), ec))
		if (file.path().extension() == ".sql")
			files.push_back(S(file.path()));
	std::sort(files.begin(), files.end());
	for (const auto &file : files) {
		std::string name = S(P(file).filename());
		if (applied.count(name))
			continue;
		Step("Updating the database: " + name);
		if (!Sql(file, "", nullptr, error))
			return false;
		if (!Sql("", "INSERT INTO gnomebrew_migrations (name) VALUES ('" + name + "')", nullptr, error))
			return false;
	}
	return true;
}

// ---------------------------------------------------------------- the servers

bool sp::Launcher::WriteRuntime(std::string &error)
{
	// Everything in the bundle's config/ goes into runtime/, the .json with its @TOKENS@ filled in.
	Step("Writing the server's config");
	std::string runtime = Join(m_root, "runtime");
	std::error_code ec;
	for (const char *dir : {"logs/console", "logs/zone", "shared"})
		fs::create_directories(P(Join(runtime, dir)), ec);
	std::string bundle = Slashes(m_bundle);
	std::string key = RandomToken(32);
	for (const auto &file : fs::directory_iterator(P(Join(m_bundle, "config")), ec)) {
		if (!file.is_regular_file())
			continue;
		std::string target = Join(runtime, S(file.path().filename()));
		if (file.path().extension() != ".json") {
			fs::copy_file(file.path(), P(target), fs::copy_options::overwrite_existing, ec);
			if (ec) {
				error = "can't copy " + S(file.path()) + ": " + ec.message();
				return false;
			}
			continue;
		}
		std::string text;
		if (!ReadFile(S(file.path()), text)) {
			error = "can't read " + S(file.path());
			return false;
		}
		ReplaceAll(text, "@BUNDLE@", bundle);
		ReplaceAll(text, "@ZONE_EXE@", Slashes(Exe(Join(m_bundle, "bin"), "zone")));
		ReplaceAll(text, "@DB_PORT@", std::to_string(m_pins.db_port));
		ReplaceAll(text, "@DB_PASSWORD@", m_settings.db_password);
		ReplaceAll(text, "@WORLD_KEY@", key);
		if (!WriteFile(target, text)) {
			error = "can't write " + target;
			return false;
		}
	}
	return true;
}

bool sp::Launcher::WaitForPort(uint16_t port, int timeout_ms, Running *watch, std::string &error)
{
	auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
	while (!TcpListening(port)) {
		if (watch && watch->process && !watch->process->Running()) {
			error = watch->name + " stopped as it started; see " + Join(Join(m_root, "runtime"), "logs/console/" + watch->name + ".log");
			return false;
		}
		if (m_cancel) {
			error = "cancelled";
			return false;
		}
		if (std::chrono::steady_clock::now() > until) {
			error = (watch ? watch->name : std::string("the server")) + " didn't open port " + std::to_string(port);
			return false;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
	}
	return true;
}

bool sp::Launcher::StartServers(std::string &error)
{
	std::string bin = Join(m_bundle, "bin");
	std::string console = Join(Join(m_root, "runtime"), "logs/console");
	std::error_code ec;
	for (const char *name : {"shared_memory", "loginserver", "world", "eqlaunch"})
		fs::remove(P(Join(console, std::string(name) + ".log")), ec);

	Step("Loading the game data (shared memory)");
	int code = Run(Spec(Exe(bin, "shared_memory"), {}, "shared_memory"), 5 * 60 * 1000, error);
	if (code != 0) {
		if (error.empty())
			error = "shared_memory failed; see " + Join(console, "shared_memory.log");
		return false;
	}

	m_running.reserve(8); // the pointers below stay good
	auto launch = [&](const std::string &name, std::vector<std::string> args, const std::string &log_name) -> Running * {
		auto process = Spawn(Spec(Exe(bin, name), std::move(args), log_name), error);
		if (!process)
			return nullptr;
		m_running.push_back({log_name, std::move(process)});
		return &m_running.back();
	};

	Step("Starting the login server");
	Running *login = launch("loginserver", {}, "loginserver");
	if (!login || !WaitForPort(m_pins.world_login_port, 60000, login, error))
		return false;
	Step("Starting the world server");
	Running *world = launch("world", {}, "world");
	if (!world || !WaitForPort(m_pins.world_port, 120000, world, error))
		return false;
	Step("Starting the zones");
	Running *zones = launch("eqlaunch", {m_pins.launcher}, "eqlaunch");
	if (!zones)
		return false;
	// The launcher connects to the world and boots its zones over the next seconds; the client
	// waits for the world in the server list.
	std::this_thread::sleep_for(std::chrono::seconds(2));
	if (!m_running.back().process->Running()) {
		error = "eqlaunch stopped as it started; see " + Join(console, "eqlaunch.log");
		return false;
	}

	// The local account, made by the login server the first time it's used.
	bool changed = false;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_settings.account.empty()) {
			m_settings.account = "singleplayer";
			changed = true;
		}
		if (m_settings.password.empty()) {
			m_settings.password = RandomToken(12);
			changed = true;
		}
	}
	if (changed && save_settings)
		save_settings(CurrentSettings());
	return true;
}

void sp::Launcher::StopAll()
{
	// Newest first: the zones' launcher (its zones share its console, so they get the Ctrl+C too),
	// then the world, then the login server; each given time to finish.
	for (auto it = m_running.rbegin(); it != m_running.rend(); ++it) {
		if (!it->process->Running())
			continue;
		Log("stopping " + it->name);
		it->process->Interrupt();
		if (!it->process->Wait(it->name == "eqlaunch" ? 15000 : 10000)) {
			Log(it->name + " didn't stop; killing it");
			it->process->Kill();
			it->process->Wait(5000);
		}
	}
	m_running.clear();
	if (m_mariadb && m_mariadb->Running()) {
		Log("stopping MariaDB");
		std::string error;
		std::string bin = Join(Join(m_bundle, "mariadb"), "bin");
		std::vector<std::string> args = {"--protocol=TCP", "-h127.0.0.1", "-P" + std::to_string(m_pins.db_port), "-uroot"};
		if (!m_settings.db_password.empty())
			args.push_back("-p" + m_settings.db_password);
		args.push_back("shutdown");
		Run(Spec(Exe(bin, "mariadb-admin"), args, "mariadb-admin"), 30000, error);
		if (!m_mariadb->Wait(60000)) {
			Log("MariaDB didn't stop; killing it");
			m_mariadb->Kill();
			m_mariadb->Wait(5000);
		}
	}
	m_mariadb.reset();
	KillAll();
}

void sp::Launcher::Stop()
{
	m_cancel = true;
	if (m_thread.joinable())
		m_thread.join();
	if (!m_running.empty() || m_mariadb) {
		StopAll();
		Set(State::Idle, "Stopped.");
	}
}
