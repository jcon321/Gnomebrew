#include "launcher.h"

#include "json.h"
#include "sha256.h"
#include "zip_reader.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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
	const char *const MariadbMarker = "gnomebrew-mariadb";   // in db/, the MariaDB version it's upgraded to

	// What db/ and runtime/ take, for a release whose bundle-info.ini has no [installed].
	constexpr uint64_t UsualDbBytes = 400000000ull, UsualRuntimeBytes = 20000000ull;

	// "11.8.10-MariaDB..." as numbers, to compare.
	std::vector<int> VersionNumbers(const std::string &text)
	{
		std::vector<int> numbers;
		std::istringstream in(text);
		int number = 0;
		while (numbers.size() < 3 && in >> number) {
			numbers.push_back(number);
			if (in.get() != '.')
				break;
		}
		return numbers;
	}
}

std::string sp::Pins::ReleasesUrl() const
{
	return releases_url.empty() ? "https://api.github.com/repos/" + repository + "/releases?per_page=30" : releases_url;
}

bool sp::ParsePins(const std::string &ini_text, Pins &pins, std::string &error)
{
	auto text = [&](const char *section, const char *key, std::string &field) {
		std::string value = IniValue(ini_text, section, key);
		if (!value.empty())
			field = value;
	};
	text("source", "repository", pins.repository);
	text("source", "releases_url", pins.releases_url);
	text("source", "zip_prefix", pins.zip_prefix);
	text("source", "zip_suffix", pins.zip_suffix);
	text("source", "info_asset", pins.info_asset);
	text("server", "launcher", pins.launcher);
	text("server", "server_name", pins.server_name);
	auto number = [&](const char *section, const char *key, uint16_t &field) {
		std::string value = IniValue(ini_text, section, key);
		if (!value.empty())
			field = static_cast<uint16_t>(std::stoul(value));
	};
	try {
		number("server", "db_port", pins.db_port);
		number("server", "login_port", pins.login_port);
		number("server", "world_port", pins.world_port);
		number("server", "world_login_port", pins.world_login_port);
	}
	catch (...) {
		error = "singleplayer.ini: a port isn't a number";
		return false;
	}
	if (pins.repository.empty() && pins.releases_url.empty()) {
		error = "singleplayer.ini: [source] needs repository";
		return false;
	}
	return true;
}

sp::Launcher::Launcher(Pins pins, Settings settings) : m_pins(std::move(pins)), m_settings(std::move(settings))
{
	// The host says where (Gnomebrew: singleplayer-data next to its exe); else the working folder's.
	m_root = m_settings.root.empty() ? "singleplayer-data" : m_settings.root;
	m_selected = m_settings.release;
}

sp::Launcher::~Launcher()
{
	Stop();
	std::vector<std::thread> threads;
	{
		std::lock_guard<std::mutex> lock(m_threads_mutex);
		threads.swap(m_threads);
	}
	for (auto &thread : threads)
		if (thread.joinable())
			thread.join();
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

std::string sp::Launcher::ServerDir(const std::string &tag) const
{
	if (!m_settings.bundle_dir.empty())
		return m_settings.bundle_dir;
	return Join(Join(m_root, "server"), tag);
}

std::string sp::Launcher::MapsDir() const
{
	return Join(m_bundle, "Maps");
}

bool sp::Launcher::Unpacked(const std::string &tag) const
{
	std::error_code ec;
	if (!m_settings.bundle_dir.empty())
		return fs::is_regular_file(P(Join(m_settings.bundle_dir, "bundle.ini")), ec);
	return !tag.empty() && fs::is_regular_file(P(Join(ServerDir(tag), ".complete")), ec);
}

bool sp::Launcher::DatabaseMade() const
{
	std::error_code ec;
	return fs::is_regular_file(P(Join(Join(m_root, "db"), ImportedMarker)), ec);
}

std::vector<std::string> sp::Launcher::InstalledTags() const
{
	std::vector<std::string> tags;
	std::error_code ec;
	for (const auto &dir : fs::directory_iterator(P(Join(m_root, "server")), ec)) {
		std::string tag = S(dir.path().filename());
		if (dir.is_directory(ec) && Unpacked(tag))
			tags.push_back(tag);
	}
	return tags;
}

// ---------------------------------------------------------------- the releases

void sp::Launcher::Background(std::function<void()> work)
{
	std::lock_guard<std::mutex> lock(m_threads_mutex);
	m_threads.emplace_back(std::move(work));
}

sp::Release *sp::Launcher::Find(const std::string &tag)
{
	for (auto &release : m_releases)
		if (release.tag == tag)
			return &release;
	return nullptr;
}

const sp::Release *sp::Launcher::Find(const std::string &tag) const
{
	for (const auto &release : m_releases)
		if (release.tag == tag)
			return &release;
	return nullptr;
}

void sp::Launcher::Refresh()
{
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_list_loading)
			return;
		m_list_loading = true;
		m_list_error.clear();
		++m_revision;
	}
	Background([this] { FetchList(); });
}

namespace
{
	// file:// (the server repo's linux-test-release.sh) read here; https through the platform.
	bool Get(const std::string &url, std::string &body, std::string &error)
	{
		if (url.rfind("file://", 0) == 0) {
			if (!ReadFile(url.substr(7), body)) {
				error = "can't read " + url;
				return false;
			}
			return true;
		}
		return sp::HttpGet(url, body, error);
	}
}

void sp::Launcher::FetchList()
{
	std::string body, error;
	std::vector<Release> releases;
	bool ok = Get(m_pins.ReleasesUrl(), body, error);
	Json list;
	if (ok && !Json::Parse(body, list, error))
		ok = false;
	if (ok && list.type != Json::Type::Array) {
		error = "GitHub's answer isn't a list of releases";
		ok = false;
	}
	if (ok) {
		for (const Json &item : list.array) {
			if (item.Bool("draft"))
				continue;
			Release release;
			release.tag = item.Str("tag_name");
			release.name = item.Str("name");
			release.date = item.Str("published_at").substr(0, 10);
			release.page = item.Str("html_url");
			release.on_github = true;
			for (const Json &asset : item["assets"].array) {
				std::string name = asset.Str("name");
				if (name == m_pins.info_asset)
					release.info_url = asset.Str("browser_download_url");
				else if (name.rfind(m_pins.zip_prefix, 0) == 0 && name.size() > m_pins.zip_suffix.size() &&
				         name.compare(name.size() - m_pins.zip_suffix.size(), std::string::npos, m_pins.zip_suffix) == 0) {
					release.zip_name = name;
					release.zip_url = asset.Str("browser_download_url");
					release.zip_size = static_cast<uint64_t>(asset.Num("size"));
					std::string digest = asset.Str("digest");
					if (digest.rfind("sha256:", 0) == 0)
						release.digest = digest.substr(7);
				}
			}
			// A release without the bundle (a tag still building, say) isn't one to offer.
			if (!release.tag.empty() && !release.zip_url.empty())
				releases.push_back(std::move(release));
		}
	}
	std::string fetch_info;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_list_loading = false;
		if (ok) {
			// Keep what's been read of each one already.
			for (auto &release : releases)
				if (const Release *old = Find(release.tag); old && old->info == Release::Info::Ready) {
					release.info = old->info;
					release.sha256 = old->sha256;
					release.mariadb = old->mariadb;
					release.unpacked = old->unpacked;
					release.db_bytes = old->db_bytes;
					release.runtime_bytes = old->runtime_bytes;
					release.contents = old->contents;
				}
			m_releases = std::move(releases);
		}
		else
			m_list_error = error;
		++m_revision;
		if (Release *selected = Find(m_selected); selected && selected->info == Release::Info::None) {
			selected->info = Release::Info::Loading;
			fetch_info = m_selected;
		}
	}
	Log(ok ? "releases: " + std::to_string(m_releases.size()) + " from " + m_pins.ReleasesUrl() : "releases: " + error);
	if (!fetch_info.empty())
		FetchInfo(fetch_info);
}

void sp::Launcher::FetchInfo(const std::string &tag)
{
	std::string url;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (const Release *release = Find(tag))
			url = release->info_url;
	}
	std::string body, error;
	bool ok = !url.empty();
	if (!ok)
		error = "the release has no " + m_pins.info_asset;
	if (ok)
		ok = Get(url, body, error);
	std::lock_guard<std::mutex> lock(m_mutex);
	Release *release = Find(tag);
	if (!release)
		return;
	++m_revision;
	if (!ok) {
		release->info = Release::Info::Failed;
		release->info_error = error;
		return;
	}
	release->info = Release::Info::Ready;
	release->sha256 = IniValue(body, "zip", "sha256");
	std::transform(release->sha256.begin(), release->sha256.end(), release->sha256.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	release->mariadb = IniValue(body, "bundle", "mariadb");
	auto bytes = [&](const char *section, const char *key) -> uint64_t {
		try {
			std::string value = IniValue(body, section, key);
			return value.empty() ? 0 : std::stoull(value);
		}
		catch (...) {
			return 0;
		}
	};
	release->unpacked = bytes("zip", "unpacked");
	release->db_bytes = bytes("installed", "db");
	release->runtime_bytes = bytes("installed", "runtime");
	// [contents]: folder=files bytes description
	release->contents.clear();
	std::istringstream in(body);
	std::string line, section;
	while (std::getline(in, line)) {
		line = Trim(line);
		if (line.empty() || line[0] == ';')
			continue;
		if (line.front() == '[') {
			section = line;
			continue;
		}
		size_t eq = line.find('=');
		if (section != "[contents]" || eq == std::string::npos)
			continue;
		BundleFolder folder;
		folder.folder = line.substr(0, eq);
		std::istringstream fields(line.substr(eq + 1));
		fields >> folder.files >> folder.bytes;
		std::getline(fields, folder.description);
		folder.description = Trim(folder.description);
		release->contents.push_back(folder);
	}
}

void sp::Launcher::Select(const std::string &tag)
{
	bool fetch = false;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_selected == tag)
			return;
		m_selected = tag;
		++m_revision;
		if (Release *release = Find(tag); release && release->info != Release::Info::Ready && release->info != Release::Info::Loading) {
			release->info = Release::Info::Loading;
			fetch = true;
		}
	}
	if (fetch)
		Background([this, tag] { FetchInfo(tag); });
}

bool sp::Launcher::Startable() const
{
	if (!m_settings.bundle_dir.empty() || !m_settings.bundle_file.empty())
		return true;
	if (m_selected.empty())
		return false;
	if (Unpacked(m_selected))
		return true;
	const Release *release = Find(m_selected);
	// Not unpacked: it has to be on GitHub, and its SHA-256 known to check the download against.
	return release && !release->zip_url.empty() &&
	       (release->info == Release::Info::Ready ? !release->sha256.empty() : !release->digest.empty() && release->info == Release::Info::Failed);
}

sp::Launcher::Catalog sp::Launcher::GetCatalog() const
{
	std::vector<std::string> installed = InstalledTags();
	std::lock_guard<std::mutex> lock(m_mutex);
	Catalog catalog;
	catalog.loading = m_list_loading;
	catalog.error = m_list_error;
	catalog.releases = m_releases;
	catalog.newest = m_releases.empty() ? "" : m_releases.front().tag;
	// What's unpacked here, and the player's release, are offered even when GitHub doesn't list
	// them (offline, or a release since taken down).
	auto add = [&](const std::string &tag) {
		if (tag.empty() || Find(tag))
			return;
		for (const auto &release : catalog.releases)
			if (release.tag == tag)
				return;
		Release local;
		local.tag = tag;
		catalog.releases.push_back(local);
	};
	for (const auto &tag : installed)
		add(tag);
	add(m_settings.release);
	catalog.installed = installed;
	catalog.selected = m_selected;
	catalog.chosen = m_settings.release;
	catalog.startable = Startable();
	catalog.revision = m_revision + installed.size() * 1000003;
	return catalog;
}

namespace
{
	// Bytes and files under `dir` (0 when it isn't there).
	std::pair<uint64_t, uint64_t> DiskUse(const std::string &dir)
	{
		uint64_t bytes = 0, files = 0;
		std::error_code ec;
		for (fs::recursive_directory_iterator it(P(dir), ec), end; !ec && it != end; it.increment(ec))
			if (it->is_regular_file(ec)) {
				bytes += it->file_size(ec);
				++files;
			}
		return {bytes, files};
	}

	std::string Size(uint64_t bytes)
	{
		if (bytes >= 1000000000ull) {
			char text[32];
			std::snprintf(text, sizeof(text), "%.1f GB", bytes / 1e9);
			return text;
		}
		if (bytes >= 1000000)
			return std::to_string((bytes + 500000) / 1000000) + " MB";
		return std::to_string((bytes + 999) / 1000) + " KB";
	}

	std::string Native(std::string path)
	{
#ifdef _WIN32
		std::replace(path.begin(), path.end(), '/', '\\');
#endif
		return path;
	}

	std::string Sep()
	{
#ifdef _WIN32
		return "\\";
#else
		return "/";
#endif
	}
}

std::string sp::Launcher::Plan() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const std::string root = Native(m_root), sep = Sep();
	const std::string tag = m_selected;
	const Release *release = Find(tag);
	const bool unpacked = Unpacked(tag);
	const bool dev = !m_settings.bundle_dir.empty() || !m_settings.bundle_file.empty();
	std::ostringstream plan;

	if (!dev && tag.empty()) {
		plan << "Pick a server release above. Gnomebrew keeps the one you start, even when newer ones come "
		        "out, until you pick another one here.\n\n"
		     << "Everything Single Player downloads and makes goes in " << root << ", next to Gnomebrew; "
		     << "the rest of this computer isn't touched.";
		return plan.str();
	}
	if (!dev) {
		plan << "Server release " << tag;
		if (release && !release->date.empty())
			plan << ", published " << release->date;
		if (!m_releases.empty() && m_releases.front().tag == tag)
			plan << " (the newest)";
		plan << ". ";
		if (tag == m_settings.release)
			plan << "It's your release: Gnomebrew keeps using it, even when newer ones come out, until you pick another one here.";
		else
			plan << "Once started, it's your release: Gnomebrew keeps it, even when newer ones come out, until you pick "
			        "another one here.";
		plan << "\n";
		if (!m_settings.release.empty() && m_settings.release != tag)
			plan << "Changing from " << m_settings.release << ": your characters and the database are kept, and " << tag
			     << "'s new database changes are applied. An older release than the database has had may not work with it.\n";
	}

	// The downloads.
	uint64_t downloaded = 0, written = 0, freed = 0, partial = 0;
	const uint64_t db_bytes = release && release->db_bytes ? release->db_bytes : UsualDbBytes;
	const uint64_t runtime_bytes = release && release->runtime_bytes ? release->runtime_bytes : UsualRuntimeBytes;
	plan << "\n# Downloads\n";
	if (!m_settings.bundle_dir.empty())
		plan << "- None: the server is the one in " << Native(m_settings.bundle_dir) << " (BundleDir in Gnomebrew.ini).\n";
	else if (!m_settings.bundle_file.empty() && !unpacked)
		plan << "- None: the server is unpacked from " << Native(m_settings.bundle_file) << " (BundleFile in Gnomebrew.ini).\n";
	else if (unpacked)
		plan << "- None: " << tag << " is already unpacked in " << root << sep << "server" << sep << tag << ".\n";
	else {
		plan << "- The list of releases from api.github.com (" << m_pins.repository << ") and " << tag << "'s "
		     << m_pins.info_asset << " (a few KB), already read to show you this.\n";
		if (release && !release->zip_name.empty()) {
			downloaded = release->zip_size;
			plan << "- " << release->zip_name << ", " << Size(release->zip_size) << ", from " << (release->page.empty() ? release->zip_url : release->page)
			     << " (GitHub). Checked against its SHA-256 before anything is unpacked.\n";
			std::error_code ec;
			uint64_t part = fs::file_size(P(Join(Join(m_root, "downloads"), release->zip_name + ".part")), ec);
			if (!ec && part && part < downloaded) {
				partial = part;
				plan << "    - " << Size(part) << " of it is here from a download that stopped: it goes on from there.\n";
			}
		}
		else
			plan << "- " << tag << " isn't on GitHub's list (offline?), so it can't be downloaded now.\n";
	}

	// The files.
	plan << "\n# Files, all in " << root << "\n";
	if (!m_settings.bundle_dir.empty()) {
	}
	else if (unpacked)
		plan << "- server" << sep << tag << sep << ": the server, already there (" << Size(DiskUse(ServerDir(tag)).first) << "). Unchanged.\n";
	else {
		if (downloaded)
			plan << "- downloads" << sep << (release ? release->zip_name : "") << ": " << Size(downloaded)
			     << " while it's checked and unpacked, then deleted.\n";
		uint64_t unpacked_bytes = release ? release->unpacked : 0;
		plan << "- server" << sep << tag << sep << ": made, " << (unpacked_bytes ? Size(unpacked_bytes) : std::string("its size not known yet"))
		     << ", unpacked from the download:\n";
		written += unpacked_bytes;
		if (release && release->info == Release::Info::Loading)
			plan << "    - (reading what the release holds...)\n";
		else if (release && release->info == Release::Info::Failed)
			plan << "    - (what it holds couldn't be read: " << release->info_error << ")\n";
		else if (release)
			for (const auto &folder : release->contents)
				plan << "    - " << folder.folder << sep << ": " << folder.description << " (" << folder.files << " files, "
				     << Size(folder.bytes) << ")\n";
		plan << "    - bundle.ini: which release it is\n";
		std::error_code ec;
		for (const auto &old : fs::directory_iterator(P(Join(m_root, "server")), ec)) {
			std::string old_tag = S(old.path().filename());
			if (old_tag == tag)
				continue;
			uint64_t old_bytes = DiskUse(S(old.path())).first;
			freed += old_bytes;
			plan << "- server" << sep << old_tag << sep << ": deleted once " << tag << " is unpacked (" << Size(old_bytes)
			     << (old_tag == m_settings.release ? ", the release you had" : "") << ").\n";
		}
	}
	if (DatabaseMade())
		plan << "- db" << sep << ": your database (" << Size(DiskUse(Join(m_root, "db")).first)
		     << ", the world and your characters). Kept; any new database changes the release brings are applied.\n";
	else {
		plan << "- db" << sep << ": the MariaDB database, made and loaded with the world, about " << Size(db_bytes) << ", a minute or "
		        "two. Your characters will live here; it's kept when you change releases.\n";
		written += db_bytes;
	}
	plan << "- runtime" << sep << ": the servers' working folder, about " << Size(runtime_bytes) << ": their config (written again each start), "
	     << "shared" << sep << " (the game data the servers share) and logs" << sep << " (which grow as you play).\n";
	plan << "- launcher.log: what Single Player did.\n";
	std::error_code ec;
	if (!fs::exists(P(Join(m_root, "runtime")), ec))
		written += runtime_bytes;

	plan << "\n# Settings\n";
	plan << "- Gnomebrew.ini, next to Gnomebrew, [SinglePlayer]: Release=" << (dev ? std::string("(BundleDir / BundleFile)") : tag)
	     << ", and the first time a local account (Account, Password) and the database's password (DbPassword).\n";

	if (m_settings.gm)
		plan << "- GM is on ([SinglePlayer] GM): the local account is a GM.\n";
	if (m_settings.keep_items)
		plan << "- Keep items on death is on ([SinglePlayer] KeepItemsOnDeath): dying leaves a naked corpse.\n";

	plan << "\n# Programs, on 127.0.0.1 only (nothing reachable from the network), stopped when you close Gnomebrew\n";
	plan << "- MariaDB (port " << m_pins.db_port << "), shared_memory (runs once), the login server (ports " << m_pins.login_port
	     << " and " << m_pins.world_login_port << "), world (" << m_pins.world_port << "), and eqlaunch with its zones (7000 and up).\n";

	plan << "\nThen Gnomebrew logs you in with the local account and goes to character select. ";
	if (downloaded || written || freed) {
		plan << "In all: ";
		if (downloaded)
			plan << Size(downloaded - partial) << " downloaded; about " << Size(written + downloaded - partial) << " more on disk while it's unpacked, "
			     << Size(written) << " once the download's deleted";
		else
			plan << "about " << Size(written) << " more on disk";
		if (freed)
			plan << ", and " << Size(freed) << " freed";
		plan << ". ";
	}
	plan << "Nothing is installed into Windows or changed outside " << root << " and Gnomebrew.ini.";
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
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_target = m_selected;
	}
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
	Log("root " + m_root + ", release " + (m_target.empty() ? std::string("(BundleDir / BundleFile)") : m_target));

	for (uint16_t port : {m_pins.db_port, m_pins.world_port, m_pins.world_login_port})
		if (TcpListening(port))
			return fail("Something on this computer is already using port " + std::to_string(port) +
			            " (another server, or Single Player in another Gnomebrew?).");

	if (!PrepareBundle(error) || Cancelled())
		return fail(error);
	if (!m_target.empty() && m_settings.bundle_dir.empty()) {
		// It's the player's release now, until they pick another.
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_settings.release = m_target;
			++m_revision;
		}
		if (save_settings)
			save_settings(CurrentSettings());
	}
	if (!PrepareDatabase(error) || Cancelled())
		return fail(error);
	if (!UpgradeDatabase(error) || Cancelled())
		return fail(error);
	if (!Migrate(error) || Cancelled())
		return fail(error);
	if (!SetAccountStatus(error) || Cancelled())
		return fail(error);
	if (!SetDeathItemLoss(error) || Cancelled())
		return fail(error);
	if (!TurnBotsOn(error) || Cancelled())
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
	if (!m_settings.bundle_dir.empty()) {
		if (!Unpacked("")) {
			error = "BundleDir " + m_settings.bundle_dir + " has no bundle.ini.";
			return false;
		}
		m_bundle = m_settings.bundle_dir;
		Log("bundle " + m_bundle);
		return true;
	}
	if (!m_settings.bundle_file.empty() && !Unpacked(m_target))
		return UseZip(m_settings.bundle_file, "", error);
	if (Unpacked(m_target)) {
		m_bundle = ServerDir(m_target);
		Log("bundle " + m_bundle);
		return true;
	}

	Release release;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		const Release *found = Find(m_target);
		if (found)
			release = *found;
	}
	std::string sha256 = release.info == Release::Info::Ready && !release.sha256.empty() ? release.sha256 : release.digest;
	if (m_target.empty() || release.zip_url.empty()) {
		error = "No server release picked, or it isn't on GitHub's list.";
		return false;
	}
	if (sha256.empty()) {
		error = "Release " + m_target + "'s SHA-256 isn't known (no " + m_pins.info_asset + "), so its download can't be checked.";
		return false;
	}
	// The zip, the server, and the database and runtime/ if they aren't made yet; and some room to play.
	uint64_t need = release.zip_size + release.unpacked + 100000000ull;
	if (!DatabaseMade())
		need += (release.db_bytes ? release.db_bytes : UsualDbBytes) + (release.runtime_bytes ? release.runtime_bytes : UsualRuntimeBytes);
	uint64_t free = FreeSpace(m_root);
	if (free && free < need) {
		error = "Not enough disk space in " + m_root + ": it needs about " + Mb(need) + ", and " + Mb(free) + " is free.";
		return false;
	}
	std::string downloads = Join(m_root, "downloads");
	std::error_code ec;
	fs::create_directories(P(downloads), ec);
	std::string zip = Join(downloads, release.zip_name);
	if (!fs::is_regular_file(P(zip), ec) || Sha256File(zip) != sha256) {
		Log("downloading " + release.zip_url);
		auto progress = [&](uint64_t done, uint64_t total) {
			uint64_t of = total ? total : release.zip_size;
			std::string text = "Downloading the server " + m_target + ": " + Mb(done);
			if (of)
				text = "Downloading the server " + m_target + ": " + std::to_string(done * 100 / std::max<uint64_t>(of, 1)) + "% (" +
				       Mb(done) + " of " + Mb(of) + ")";
			std::lock_guard<std::mutex> lock(m_mutex);
			m_status.text = text;
			return !m_cancel.load();
		};
		bool ok;
		if (release.zip_url.rfind("file://", 0) == 0) {
			fs::copy_file(P(release.zip_url.substr(7)), P(zip), fs::copy_options::overwrite_existing, ec);
			ok = !ec;
			if (!ok)
				error = "can't copy " + release.zip_url + ": " + ec.message();
		}
		else
			ok = Download(release.zip_url, zip, progress, error);
		if (!ok)
			return false;
	}
	return UseZip(zip, sha256, error);
}

bool sp::Launcher::UseZip(const std::string &zip, const std::string &sha256, std::string &error)
{
	if (!sha256.empty()) {
		Step("Checking the download");
		std::string hash = Sha256File(zip, [&](uint64_t, uint64_t) { return !m_cancel.load(); });
		if (hash != sha256) {
			std::error_code ec;
			fs::remove(P(zip), ec);
			error = "The download's SHA-256 (" + hash + ") isn't the release's (" + sha256 + "), so it was deleted. Try again.";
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
	if (!m_target.empty() && version != m_target && m_settings.bundle_file.empty())
		Log("note: the bundle says it's " + version + ", the release is " + m_target);
	std::string tag = m_target.empty() || !m_settings.bundle_file.empty() ? version : m_target;

	std::string servers = Join(m_root, "server");
	std::string target = Join(servers, tag);
	std::string partial = target + ".partial";
	std::error_code ec;
	fs::remove_all(P(partial), ec);
	Log("unpacking " + zip + " into " + target);
	bool ok = reader.ExtractAll(partial,
		[&](uint64_t done, uint64_t total) {
			std::lock_guard<std::mutex> lock(m_mutex);
			m_status.text = "Unpacking the server " + tag + ": " + std::to_string(done * 100 / std::max<uint64_t>(total, 1)) + "%";
			return !m_cancel.load();
		},
		error);
	if (!ok) {
		fs::remove_all(P(partial), ec);
		return false;
	}
	WriteFile(Join(partial, ".complete"), tag + "\n");
	fs::remove_all(P(target), ec);
	fs::rename(P(partial), P(target), ec);
	if (ec) {
		error = "can't rename " + partial + ": " + ec.message();
		return false;
	}
	m_bundle = target;
	m_target = tag;
	// The other releases' folders and the download go.
	for (const auto &old : fs::directory_iterator(P(servers), ec))
		if (old.path().filename() != P(tag)) {
			Log("removing " + S(old.path()));
			fs::remove_all(old.path(), ec);
		}
	if (!sha256.empty())
		fs::remove_all(P(Join(m_root, "downloads")), ec); // the zip, and any other release's .part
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
	// Made by this MariaDB, so there's nothing to upgrade.
	std::string version;
	if (!Sql("", "SELECT VERSION()", &version, error, ""))
		return false;
	WriteFile(Join(db, MariadbMarker), Trim(version) + "\n");
	WriteFile(Join(db, ImportedMarker), m_target + "\n");
	return true;
}

bool sp::Launcher::UpgradeDatabase(std::string &error)
{
	// A release with a newer MariaDB than made db/: its system tables have to be brought up to date.
	// db/gnomebrew-mariadb says which version it's been upgraded to (none: a db/ from before it did).
	std::string version, done;
	if (!Sql("", "SELECT VERSION()", &version, error, ""))
		return false;
	version = Trim(version);
	const std::string marker = Join(Join(m_root, "db"), MariadbMarker);
	ReadFile(marker, done);
	done = Trim(done);
	if (!done.empty() && VersionNumbers(version) <= VersionNumbers(done)) {
		if (VersionNumbers(version) < VersionNumbers(done))
			Log("note: MariaDB " + version + " is older than the database's " + done);
		return true;
	}
	std::string bin = Join(Join(m_bundle, "mariadb"), "bin");
	std::string upgrade = Exe(bin, "mariadb-upgrade");
	std::error_code ec;
	if (!fs::is_regular_file(P(upgrade), ec)) {
		Log("note: this release has no mariadb-upgrade; the database stays as " + (done.empty() ? "it was" : done) + " made it");
		return true;
	}
	Step("Updating the database for MariaDB " + version);
	std::vector<std::string> args = {"--protocol=TCP", "-h127.0.0.1", "-P" + std::to_string(m_pins.db_port), "-uroot"};
	if (!m_settings.db_password.empty())
		args.push_back("-p" + m_settings.db_password);
	int code = Run(Spec(upgrade, args, "mariadb-upgrade"), 10 * 60 * 1000, error);
	if (code != 0) {
		if (error.empty())
			error = "mariadb-upgrade failed; see " + Join(Join(m_root, "runtime"), "logs/console/mariadb-upgrade.log");
		return false;
	}
	WriteFile(marker, version + "\n");
	return true;
}

bool sp::Launcher::TurnBotsOn(std::string &error)
{
	// The commands Gnomebrew's bots send work for any account, so the server has them off until this is set.
	return Sql("", "DELETE FROM data_buckets WHERE `key`='gnomebrew-bots'; "
		"INSERT INTO data_buckets (`key`, value) VALUES ('gnomebrew-bots', '1')", nullptr, error);
}

bool sp::Launcher::SetAccountStatus(std::string &error)
{
	// The world makes an account's row the first time it logs in, with the config's defaultstatus
	// (WriteRuntime); this is for those it's made already. Every account here is the player's: each
	// character has one, and a switch plays another's. Off only takes back what GM gave.
	return Sql("", m_settings.gm ? "UPDATE account SET status=255" : "UPDATE account SET status=0 WHERE status=255", nullptr,
		error);
}

bool sp::Launcher::SetDeathItemLoss(std::string &error)
{
	// The zone moves a dead player's items and coin to the corpse from level DeathItemLossLevel up (10:
	// under it they stay on you and the corpse is naked, still there to resurrect for the experience;
	// LeaveNakedCorpses). 255 is that at every level. Each ruleset that has the rule gets it (a zone's
	// own ruleset loads over the default one) and the default one gets it if it had none. Off only
	// takes back what this gave.
	const char *rule = "'Character:DeathItemLossLevel'";
	std::string sql = m_settings.keep_items
		? std::string("UPDATE rule_values SET rule_value='255' WHERE rule_name=") + rule +
		      "; INSERT IGNORE INTO rule_values (ruleset_id, rule_name, rule_value, notes) SELECT ruleset_id, " + rule +
		      ", '255', '' FROM rule_sets WHERE name='default'"
		: std::string("UPDATE rule_values SET rule_value='10' WHERE rule_value='255' AND rule_name=") + rule;
	return Sql("", sql, nullptr, error);
}

void sp::Launcher::RefreshCharacters()
{
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (m_characters.loading || m_status.state != State::Ready)
			return;
		m_characters.loading = true;
		++m_characters.revision;
	}
	Background([this] { ReadCharacters(); });
}

void sp::Launcher::ReadCharacters()
{
	// The login server's accounts (it makes one the first time it's used), the world's row for each
	// (made as it first logs in) and a character on it, if there is one.
	std::string text, error;
	bool ok = Sql("",
		"SELECT l.AccountName, IFNULL(c.name, ''), IFNULL(c.level, 0), IFNULL(c.race, 0), IFNULL(c.class, 0), "
		"IFNULL(z.long_name, '') FROM tblLoginServerAccounts l "
		"LEFT JOIN account a ON a.lsaccount_id = l.LoginServerID "
		"LEFT JOIN character_data c ON c.account_id = a.id AND c.is_deleted = 0 "
		"LEFT JOIN zone z ON z.zoneidnumber = c.zone_id "
		"ORDER BY IFNULL(c.last_login, 0) DESC, c.name",
		&text, error);
	std::vector<Character> list;
	std::set<std::string> taken; // accounts with a character
	std::istringstream lines(text);
	for (std::string line; std::getline(lines, line);) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		std::vector<std::string> fields;
		std::istringstream cells(line);
		for (std::string cell; std::getline(cells, cell, '\t');)
			fields.push_back(cell);
		if (fields.size() < 6 || fields[0].empty())
			continue;
		if (fields[1].empty())
			continue;
		taken.insert(fields[0]);
		Character c;
		c.account = fields[0];
		c.name = fields[1];
		c.level = std::atoi(fields[2].c_str());
		c.race = std::atoi(fields[3].c_str());
		c.class_id = std::atoi(fields[4].c_str());
		c.zone = fields[5];
		list.push_back(c);
	}
	std::string free_account = "singleplayer";
	for (int n = 2; taken.count(free_account); ++n)
		free_account = "singleplayer" + std::to_string(n);
	if (!ok)
		Log("characters: " + error);
	std::lock_guard<std::mutex> lock(m_mutex);
	m_characters.loading = false;
	m_characters.error = ok ? "" : error;
	m_characters.list = std::move(list);
	m_characters.free_account = free_account;
	++m_characters.revision;
}

sp::Launcher::Characters sp::Launcher::GetCharacters() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_characters;
}

void sp::Launcher::UseAccount(const std::string &account)
{
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		if (account.empty() || account == m_settings.account)
			return;
		m_settings.account = account;
	}
	if (save_settings)
		save_settings(CurrentSettings());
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
		if (m_settings.gm) // what the world gives an account it makes
			ReplaceAll(text, "\"defaultstatus\": \"0\"", "\"defaultstatus\": \"255\"");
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
