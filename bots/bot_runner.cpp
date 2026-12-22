#include "bot_runner.h"

#include <algorithm>
#include <cctype>
#include <chrono>

namespace
{
	uint64_t NowMs() // the game's clock too
	{
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}
}

BotRunner::BotRunner(const SpellFile *spells, Log log)
	: m_log(std::move(log)), m_party(spells, [this](const std::string &who, const std::string &line) {
		  m_log("bot " + who + ": " + line);
	  })
{
}

BotRunner::~BotRunner()
{
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_stop = true;
	}
	m_wake.notify_all();
	if (m_thread.joinable())
		m_thread.join();
}

void BotRunner::Run()
{
	std::unique_lock<std::mutex> lock(m_mutex);
	while (!m_stop) {
		{
			std::lock_guard<std::mutex> you(m_you_mutex);
			m_party.SetLeader(m_you);
			for (const Crossing &crossing : m_crossed)
				m_party.LeaderCrossed(crossing);
			m_crossed.clear();
			// Out with the player, and not if they change their mind.
			bool camping = m_you.camping || !m_you.in_game;
			if (camping != m_camping) {
				m_camping = camping;
				if (camping)
					m_party.Camp();
				else
					m_party.CancelCamp();
			}
		}
		m_party.Step(NowMs());
		TellNews();
		m_party.DropFinished();
		m_wake.wait_for(lock, std::chrono::milliseconds(50), [this] { return m_stop; });
	}
}

void BotRunner::TellNews()
{
	using State = BotConnection::State;
	std::vector<std::string> news;
	for (const auto &bot : m_party.Bots()) {
		const BotConnection &connection = bot->Connection();
		State state = connection.GetState();
		auto told = m_told.find(bot.get());
		State before = told == m_told.end() ? State::Offline : told->second;
		if (std::string line = bot->TakeNews(); !line.empty())
			news.push_back(line);
		const BotAccount &account = connection.Account();
		if (connection.Finished() && before != State::Camping && account.create_class == 0 && connection.ZonesEntered() == 0) {
			m_log("bot " + bot->Name() + ": " + connection.Problem());
			news.push_back("There's no bot called " + bot->Name() + " yet.  /bot add " + bot->Name() + " <class> [race] makes one.");
			m_told.erase(bot.get());
			continue;
		}
		if (connection.Finished()) {
			news.push_back(connection.Problem().empty() || before == State::Camping
				? bot->Name() + " has left." : bot->Name() + " has left: " + connection.Problem());
			m_told.erase(bot.get());
			continue;
		}
		if (state == before)
			continue;
		if (connection.MakingAccount())
			news.push_back("Making " + bot->Name() + ", a " + RaceName(account.create_race) + " " + ClassName(account.create_class) +
				".  It takes a few seconds.");
		else if (state == State::Failed && !connection.GivenUp()) // else it's gone the next step, and said so then
			news.push_back(bot->Name() + " lost the connection (" + connection.Problem() + ").");
		else if (state == State::InZone && connection.ZonesEntered() == 1 && before == State::Entering) {
			const ZoneProfile &me = connection.Zone().Profile();
			news.push_back(bot->Name() + ", a level " + std::to_string(me.level) + " " + RaceName(me.race) + " " +
				ClassName(static_cast<uint8_t>(me.class_id)) + ", is in " + connection.Zone().Info().long_name + ".");
		}
		m_told[bot.get()] = state;
	}
	if (news.empty())
		return;
	std::lock_guard<std::mutex> lock(m_you_mutex);
	m_news.insert(m_news.end(), news.begin(), news.end());
}

std::string BotRunner::Add(const NewBot &bot, const BotHooks::Login &login)
{
	std::string name;
	for (char c : bot.name) {
		if (!std::isalpha(static_cast<unsigned char>(c)))
			return "A name is letters only.";
		name += static_cast<char>(name.empty() ? std::toupper(static_cast<unsigned char>(c)) : std::tolower(static_cast<unsigned char>(c)));
	}
	if (name.size() < 4 || name.size() > 15)
		return "A name is 4 to 15 letters.";

	BotAccount account;
	account.user = "bot" + name; // an account each: the server lets one character of an account in
	std::transform(account.user.begin(), account.user.end(), account.user.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	account.password = login.password;
	account.character = name;
	account.create_class = bot.class_id;
	account.create_race = bot.race;
	account.create_gender = bot.gender;
	account.host = login.host;
	account.login_port = login.port;
	account.world_port = login.world_port;
	return Add(account);
}

std::string BotRunner::Add(const BotAccount &account)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	{
		std::lock_guard<std::mutex> you(m_you_mutex);
		if (m_you.name == account.character)
			return "That's you.";
	}
	if (Bot *here = m_party.Find(account.character)) {
		uint32_t zone = 0;
		{
			std::lock_guard<std::mutex> you(m_you_mutex);
			zone = m_you.zone;
		}
		if (here->Connection().InZone() && zone != 0 && here->Connection().Zone().Profile().zone_id != zone) {
			here->Come();
			return {};
		}
		return account.character + " is already in: " + Status(*here) + ".";
	}
	Bot &bot = m_party.AddBot(account);
	bot.Come();
	bot.Connection().SetStringTable(m_strings);
	bot.Connection().SetRecordDir(m_record_dir);
	if (!bot.Connection().Start(NowMs())) {
		std::string why = bot.Connection().Problem();
		m_party.Bots().pop_back();
		return why;
	}
	if (!m_thread.joinable())
		m_thread = std::thread([this] { Run(); });
	return {};
}

std::string BotRunner::Status(const Bot &bot)
{
	const BotConnection &connection = bot.Connection();
	if (connection.InZone())
		return (bot.Doing().empty() ? std::string("waiting") : bot.Doing()) + ", in " + connection.Zone().Info().long_name;
	if (connection.MakingAccount())
		return "being made";
	std::string line = BotConnection::StateName(connection.GetState());
	if (connection.GetState() == BotConnection::State::Failed)
		line += ": " + connection.Problem();
	return line;
}

BotHooks BotRunner::Hooks()
{
	BotHooks hooks;
	hooks.frame = [this](const BotHooks::You &you) {
		std::lock_guard<std::mutex> lock(m_you_mutex);
		m_you = you;
	};
	hooks.crossed = [this](uint32_t from, uint32_t to, float x, float y, float z) {
		std::lock_guard<std::mutex> lock(m_you_mutex);
		m_crossed.push_back({from, to, {x, y, z}});
	};
	hooks.add = [this](const NewBot &bot, const BotHooks::Login &login) { return Add(bot, login); };
	hooks.dismiss = [this](const std::string &name) -> std::string {
		std::lock_guard<std::mutex> lock(m_mutex);
		Bot *bot = m_party.Find(name);
		if (!bot)
			return "There's no bot called " + name + ".";
		bot->Dismiss();
		return {};
	};
	hooks.can_switch = [this](const std::string &name) -> std::string {
		std::lock_guard<std::mutex> lock(m_mutex);
		const Bot *bot = m_party.Find(name);
		return bot ? bot->CantSwitch() : "There's no bot called " + name + ".";
	};
	hooks.swap = [this](const std::string &name, ZoneSession &zone, CharacterState &state) {
		std::lock_guard<std::mutex> lock(m_mutex);
		std::string why = m_party.Swap(name, zone, state, NowMs());
		if (why.empty()) {
			// Whom the next step follows, before the game's next frame says so.
			std::lock_guard<std::mutex> you(m_you_mutex);
			m_you = m_party.You();
		}
		return why;
	};
	hooks.list = [this] {
		std::lock_guard<std::mutex> lock(m_mutex);
		std::vector<std::string> lines;
		for (const auto &bot : m_party.Bots()) {
			lines.push_back(bot->Name() + ": " + Status(*bot));
		}
		return lines;
	};
	hooks.news = [this] {
		std::lock_guard<std::mutex> lock(m_you_mutex);
		return std::exchange(m_news, {});
	};
	return hooks;
}
