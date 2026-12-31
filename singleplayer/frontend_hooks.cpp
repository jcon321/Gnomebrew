#include "frontend_hooks.h"

#include "pins.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

SinglePlayerHooks sp::MakeHooks(Launcher &launcher)
{
	SinglePlayerHooks hooks;
	hooks.plan = [&launcher] { return launcher.Plan(); };
	hooks.refresh = [&launcher] { launcher.Refresh(); };
	hooks.select = [&launcher](const std::string &tag) { launcher.Select(tag); };
	hooks.catalog = [&launcher] {
		Launcher::Catalog catalog = launcher.GetCatalog();
		SinglePlayerHooks::Catalog out;
		out.revision = catalog.revision;
		out.startable = catalog.startable;
		if (catalog.loading)
			out.note = "Checking GitHub for server releases...";
		else if (!catalog.error.empty())
			out.note = "GitHub's list of releases didn't come (" + catalog.error + "). What's already here can still start.";
		else if (catalog.releases.empty())
			out.note = "There are no server releases on GitHub yet.";
		for (const auto &release : catalog.releases) {
			SinglePlayerHooks::Release row;
			row.tag = release.tag;
			row.label = release.tag;
			if (!release.date.empty())
				row.label += "     " + release.date;
			if (release.zip_size)
				row.label += "     " + std::to_string((release.zip_size + 500000) / 1000000) + " MB";
			std::vector<std::string> badges;
			if (release.tag == catalog.chosen)
				badges.push_back("your release");
			if (std::find(catalog.installed.begin(), catalog.installed.end(), release.tag) != catalog.installed.end())
				badges.push_back("downloaded");
			if (release.tag == catalog.newest)
				badges.push_back("newest");
			if (!release.on_github && !catalog.loading && catalog.error.empty())
				badges.push_back("not on GitHub");
			for (size_t i = 0; i < badges.size(); ++i)
				row.badge += (i ? ", " : "") + badges[i];
			if (release.tag == catalog.selected)
				out.selected = static_cast<int>(out.releases.size());
			out.releases.push_back(row);
		}
		return out;
	};
	hooks.start = [&launcher] { launcher.Start(); };
	hooks.cancel = [&launcher] { launcher.Cancel(); };
	hooks.status = [&launcher] {
		Launcher::Status status = launcher.GetStatus();
		SinglePlayerHooks::Status out;
		using State = SinglePlayerHooks::Status::State;
		switch (status.state) {
		case Launcher::State::Idle: out.state = State::Idle; break;
		case Launcher::State::Working: out.state = State::Working; break;
		case Launcher::State::Ready: out.state = State::Ready; break;
		case Launcher::State::Failed: out.state = State::Failed; break;
		}
		out.text = status.text;
		out.logs = launcher.LogPath();
		return out;
	};
	hooks.login = [&launcher] {
		Settings settings = launcher.CurrentSettings();
		SinglePlayerHooks::Login login;
		login.host = "127.0.0.1";
		login.port = launcher.GetPins().login_port;
		login.user = settings.account;
		login.password = settings.password;
		login.server = launcher.GetPins().server_name;
		login.maps = launcher.MapsDir();
		return login;
	};
	hooks.refresh_characters = [&launcher] { launcher.RefreshCharacters(); };
	hooks.characters = [&launcher] {
		Launcher::Characters characters = launcher.GetCharacters();
		SinglePlayerHooks::Characters out;
		out.revision = characters.revision;
		out.loading = characters.loading;
		out.free_account = characters.free_account;
		out.last_account = launcher.CurrentSettings().account;
		if (characters.loading)
			out.note = "Reading your characters...";
		else if (!characters.error.empty())
			out.note = "Your characters couldn't be read (" + characters.error + ").";
		for (const Character &c : characters.list)
			out.list.push_back({c.account, c.name, c.level, c.race, c.class_id, c.zone});
		return out;
	};
	hooks.use_account = [&launcher](const std::string &account) { launcher.UseAccount(account); };
	return hooks;
}

bool sp::LoadPins(const std::string &override_path, Pins &pins, std::string &source, std::string &error)
{
	std::string text = BuiltInPins();
	source = "built in";
	std::error_code ec;
	if (!override_path.empty() && std::filesystem::is_regular_file(std::filesystem::u8path(override_path), ec)) {
		std::ifstream file(std::filesystem::u8path(override_path), std::ios::binary);
		std::ostringstream read;
		read << file.rdbuf();
		text = read.str();
		source = override_path;
	}
	return ParsePins(text, pins, error);
}
