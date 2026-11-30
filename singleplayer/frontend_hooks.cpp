#include "frontend_hooks.h"

#include "pins.h"

#include <filesystem>
#include <fstream>
#include <sstream>

SinglePlayerHooks sp::MakeHooks(Launcher &launcher)
{
	SinglePlayerHooks hooks;
	hooks.plan = [&launcher] { return launcher.Plan(); };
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
		return login;
	};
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
