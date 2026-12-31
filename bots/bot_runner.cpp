#include "bot_runner.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <sstream>

namespace
{
	uint64_t NowMs() // the game's clock too
	{
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	std::string Lower(std::string text)
	{
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return text;
	}

	std::string Describe(const std::string &name, int class_id, int race, int level)
	{
		return name + ", level " + std::to_string(level) + " " + RaceName(static_cast<uint16_t>(race)) + " " +
			ClassName(static_cast<uint8_t>(class_id));
	}

	void FollowAgain(Party &party, Bot &bot) // called to the player, it's done staying
	{
		BotOrders orders = bot.Orders();
		orders.stay = false;
		party.Order(bot, orders);
	}
}

std::vector<KnownBot> ReadRoster(const std::string &text)
{
	std::vector<KnownBot> roster;
	std::istringstream in(text);
	for (std::string entry; std::getline(in, entry, ',');) {
		std::istringstream fields(entry);
		KnownBot bot;
		char c1 = 0, c2 = 0;
		if (std::getline(fields >> std::ws, bot.name, ':') && fields >> bot.class_id >> c1 >> bot.race >> c2 >> bot.level &&
			!bot.name.empty() && c1 == ':' && c2 == ':') {
			if (fields.peek() == ':')
				std::getline(fields.ignore(), bot.account);
			roster.push_back(bot);
		}
	}
	return roster;
}

std::string WriteRoster(const std::vector<KnownBot> &roster)
{
	std::string text;
	for (const KnownBot &bot : roster)
		text += (text.empty() ? "" : ",") + bot.name + ":" + std::to_string(bot.class_id) + ":" + std::to_string(bot.race) + ":" +
			std::to_string(bot.level) + (bot.account.empty() ? "" : ":" + bot.account);
	return text;
}

std::map<std::string, BotOrders> ReadBuffChoices(const std::string &text)
{
	std::map<std::string, BotOrders> orders;
	std::istringstream in(text);
	for (std::string entry; std::getline(in, entry, ',');) {
		std::istringstream fields(entry);
		std::string name;
		if (!std::getline(fields >> std::ws, name, ':') || name.empty())
			continue;
		for (std::string choice; std::getline(fields, choice, ':');) {
			const size_t at = choice.find('=');
			const std::string value = at != std::string::npos ? choice.substr(at + 1) : "";
			if (const BuffKind kind = BuffKindNamed(choice.substr(0, at)); kind != BuffKind::None && (value == "0" || value == "1"))
				orders[name].buffs[BuffKindName(kind)] = value == "1";
		}
	}
	return orders;
}

std::string WriteBuffChoices(const std::map<std::string, BotOrders> &orders)
{
	std::string text;
	for (const auto &[name, order] : orders) {
		if (order.buffs.empty())
			continue;
		text += (text.empty() ? "" : ",") + name;
		for (const auto &[kind, always] : order.buffs)
			text += ":" + kind + (always ? "=1" : "=0");
	}
	return text;
}

BotRunner::BotRunner(const SpellFile *spells, Log log)
	: m_log(std::move(log)), m_party(spells, [this](const std::string &who, const std::string &line) {
		  m_log("bot " + who + ": " + line);
	  })
{
	m_party.on_note = [this](const std::string &who, const std::string &what, const std::string &why) {
		constexpr size_t MaxNotes = 500;
		std::lock_guard<std::mutex> lock(m_you_mutex);
		m_notes.push_back({++m_note_serial, NowMs(), who, what, why});
		if (m_notes.size() > MaxNotes)
			m_notes.pop_front();
	};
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
		Remember(*bot);
		if (connection.Finished() && connection.Deleting()) {
			if (connection.Deleted()) {
				m_roster.erase(std::remove_if(m_roster.begin(), m_roster.end(), [&](const KnownBot &k) { return k.name == bot->Name(); }),
					m_roster.end());
				m_roster_changed = m_choices_changed = true;
				m_party.Forget(bot->Name());
				std::lock_guard<std::mutex> lock(m_you_mutex);
				m_deleted.push_back(bot->Name());
			}
			news.push_back(connection.Deleted() ? bot->Name() + " has been deleted."
				: bot->Name() + " wasn't deleted: " + connection.Problem());
			m_told.erase(bot.get());
			continue;
		}
		if (connection.Finished() && connection.NoCharacter()) {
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

void BotRunner::SetMapsDir(const std::string &dir)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_party.SetMapsDir(dir);
}

std::string BotRunner::Add(const NewBot &bot, const BotHooks::Login &login)
{
	if (!login.maps.empty())
		SetMapsDir(login.maps);
	std::string name;
	for (char c : bot.name) {
		if (!std::isalpha(static_cast<unsigned char>(c)))
			return "A name is letters only.";
		name += static_cast<char>(name.empty() ? std::toupper(static_cast<unsigned char>(c)) : std::tolower(static_cast<unsigned char>(c)));
	}
	if (name.size() < 4 || name.size() > 15)
		return "A name is 4 to 15 letters.";

	BotAccount account;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		account = AccountOf(name, login);
	}
	account.create_class = bot.class_id;
	account.create_race = bot.race;
	account.create_gender = bot.gender;
	account.create_face = bot.face;
	return Add(account);
}

BotAccount BotRunner::AccountOf(const std::string &name, const BotHooks::Login &login) const
{
	BotAccount account;
	// An account each: the server lets one character of an account in. The one it's on, if we know it, else the one
	// /bot add makes.
	auto known = std::find_if(m_roster.begin(), m_roster.end(), [&](const KnownBot &k) { return Lower(k.name) == Lower(name); });
	account.user = known != m_roster.end() && !known->account.empty() ? known->account : "bot" + Lower(name);
	account.password = login.password;
	account.character = name;
	account.host = login.host;
	account.login_port = login.port;
	account.world_port = login.world_port;
	return account;
}

std::string BotRunner::Delete(const std::string &typed, const BotHooks::Login &login)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	// Only one on the list: not one only just left to us by a switch.
	auto known = std::find_if(m_roster.begin(), m_roster.end(), [&](const KnownBot &k) { return Lower(k.name) == Lower(typed); });
	if (known == m_roster.end())
		return "There's no bot called " + typed + ".";
	const std::string name = known->name;
	{
		std::lock_guard<std::mutex> you(m_you_mutex);
		if (m_you.name == name)
			return "You're playing " + name + ": switch to another character first.";
	}
	if (Bot *here = m_party.Find(name)) {
		if (!here->Connection().Deleting())
			here->Delete();
		return {};
	}
	Bot &bot = m_party.AddBot(AccountOf(name, login));
	if (!bot.Connection().Start(NowMs())) {
		std::string why = bot.Connection().Problem();
		m_party.Bots().pop_back();
		return why;
	}
	bot.Delete();
	if (!m_thread.joinable())
		m_thread = std::thread([this] { Run(); });
	return {};
}

std::string BotRunner::Add(const BotAccount &account)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	{
		std::lock_guard<std::mutex> you(m_you_mutex);
		if (m_you.name == account.character)
			return "That's you.";
	}
	if (const Bot *here = m_party.Find(account.character))
		return account.character + " is " + Status(*here) + ".";
	Bot &bot = m_party.AddBot(account);
	bot.ComeIfMade();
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

std::string BotRunner::Come(const std::string &name)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (name.empty()) {
		bool any = false;
		for (auto &bot : m_party.Bots())
			if (bot->Connection().InZone()) {
				FollowAgain(m_party, *bot);
				bot->Come();
				any = true;
			}
		return any ? "" : "None of your bots is in the game.";
	}
	Bot *bot = m_party.Find(name);
	if (!bot)
		return Absent(name);
	if (!bot->Connection().InZone())
		return bot->Name() + " can't come just now: " + Status(*bot) + ".";
	FollowAgain(m_party, *bot);
	bot->Come();
	return {};
}

std::string BotRunner::Sync(const std::string &name)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	BotHooks::You you;
	{
		std::lock_guard<std::mutex> lock_you(m_you_mutex);
		you = m_you;
	}
	if (you.level <= 0)
		return "You can't do that between zones.";
	if (!name.empty()) {
		Bot *bot = m_party.Find(name);
		if (!bot)
			return Absent(name);
		if (!bot->Connection().InZone())
			return bot->Name() + " can't do that just now: " + Status(*bot) + ".";
		bot->Sync(you.level, you.name, NowMs());
		return {};
	}
	bool any = false;
	for (auto &bot : m_party.Bots())
		if (bot->Connection().InZone()) {
			bot->Sync(you.level, you.name, NowMs());
			any = true;
		}
	return any ? "" : "None of your bots is in the game.";
}

std::string BotRunner::TopUp(const std::string &name)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (!name.empty()) {
		Bot *bot = m_party.Find(name);
		if (!bot)
			return Absent(name);
		if (!bot->Connection().InZone())
			return bot->Name() + " can't do that just now: " + Status(*bot) + ".";
		m_party.TopUp(*bot, NowMs());
		return {};
	}
	bool any = false;
	for (auto &bot : m_party.Bots())
		if (bot->Connection().InZone()) {
			m_party.TopUp(*bot, NowMs());
			any = true;
		}
	return any ? "" : "None of your bots is in the game.";
}

std::string BotRunner::Order(const std::string &name, const std::function<void(BotOrders &)> &change)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	auto order = [&](Bot &bot) {
		BotOrders orders = bot.Orders();
		change(orders);
		m_party.Order(bot, orders);
	};
	if (name.empty()) {
		for (auto &bot : m_party.Bots())
			order(*bot);
		return m_party.Bots().empty() ? "None of your bots is in the game." : "";
	}
	Bot *bot = m_party.Find(name);
	if (!bot)
		return Absent(name);
	order(*bot);
	return {};
}

std::string BotRunner::ChooseBuff(const std::string &name, const std::string &typed, const std::string &choice)
{
	const BuffKind kind = BuffKindNamed(typed);
	if (kind == BuffKind::None) {
		std::string all;
		for (int k = 1; k <= static_cast<int>(LastBuffKind); ++k)
			all += std::string(all.empty() ? "" : ", ") + BuffKindName(static_cast<BuffKind>(k));
		return "There's no kind of buff called " + typed + ": " + all + ".";
	}
	if (choice != "always" && choice != "never" && choice != "auto")
		return "Always, never or auto?";
	std::string why = Order(name, [&](BotOrders &orders) {
		if (choice == "auto")
			orders.buffs.erase(BuffKindName(kind));
		else
			orders.buffs[BuffKindName(kind)] = choice == "always";
	});
	if (why.empty()) {
		std::lock_guard<std::mutex> lock(m_mutex);
		m_choices_changed = true;
	}
	return why;
}

std::string BotRunner::RaiseAll()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_party.RaiseAll(NowMs());
}

std::string BotRunner::Status(const Bot &bot)
{
	using State = BotConnection::State;
	const BotConnection &connection = bot.Connection();
	if (connection.MakingAccount())
		return "being made";
	if (connection.Deleting())
		return "being deleted";
	switch (connection.GetState()) {
	case State::InZone:
		return "online, " + (bot.Doing().empty() ? std::string("waiting") : bot.Doing()) + ", in " + connection.Zone().Info().long_name +
			(bot.Orders().stay ? ", told to stay" : "") + (bot.Orders().stance == BotStance::Passive ? ", passive"
				: bot.Orders().stance == BotStance::Permissive ? ", permissive" : "");
	case State::Zoning: return "online, between zones";
	case State::Camping: return "online, camping";
	case State::LoggingIn:
	case State::AtWorld:
	case State::Entering: return "logging in";
	case State::Failed: return "offline, trying again (" + connection.Problem() + ")";
	default: return "offline";
	}
}

void BotRunner::Remember(const Bot &bot)
{
	// Any that's in the game, with its account: one made by /bot add, or a character of the player's left to us by a
	// switch (each has an account of its own in SINGLE PLAYER).
	const BotConnection &connection = bot.Connection();
	if (!connection.InZone())
		return;
	const ZoneProfile &me = connection.Zone().Profile();
	const std::string &user = connection.Account().user;
	KnownBot now{bot.Name(), me.class_id, me.race, me.level, user == "bot" + Lower(bot.Name()) ? "" : user};
	auto known = std::find_if(m_roster.begin(), m_roster.end(), [&](const KnownBot &k) { return k.name == now.name; });
	if (known == m_roster.end())
		known = m_roster.insert(m_roster.end(), KnownBot{now.name});
	if (known->class_id == now.class_id && known->race == now.race && known->level == now.level && known->account == now.account)
		return;
	*known = now;
	m_roster_changed = true;
}

std::string BotRunner::Dismiss(const std::string &name)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (name.empty()) {
		for (auto &bot : m_party.Bots())
			bot->Dismiss();
		return m_party.Bots().empty() ? "None of your bots is in the game." : "";
	}
	Bot *bot = m_party.Find(name);
	if (!bot)
		return Absent(name);
	if (bot->Connection().Deleting())
		return bot->Name() + " is being deleted.";
	bot->Dismiss();
	return {};
}

std::vector<BotHooks::Info> BotRunner::Infos()
{
	BotHooks::You you;
	{
		std::lock_guard<std::mutex> lock(m_you_mutex);
		you = m_you;
	}
	std::vector<BotHooks::Info> infos;
	auto fill = [this](BotHooks::Info &info, const Bot &bot) {
		const BotConnection &connection = bot.Connection();
		using State = BotConnection::State;
		const State state = connection.GetState();
		info.online = state != State::Offline && !connection.Finished();
		info.doing = Status(bot);
		info.deleting = connection.Deleting();
		info.orders = bot.Orders();
		info.buffs = m_party.BuffsOf(bot.Name());
		if (!connection.InZone())
			return;
		const ZoneSession &zone = connection.Zone();
		const ZoneProfile &me = zone.Profile();
		info.class_id = me.class_id;
		info.race = me.race;
		info.level = me.level;
		info.place = zone.Info().long_name;
		if (state == State::InZone) {
			info.zone = me.zone_id;
			info.doing = bot.Doing().empty() ? "waiting" : bot.Doing();
		}
		if (zone.MaxHp() > 0)
			info.hp = std::clamp(BotConnection::CurrentHp(zone) * 100 / zone.MaxHp(), 0, 100);
		if (int most = bot.MaxMana(); most > 0)
			info.mana = std::clamp(static_cast<int>(me.mana) * 100 / most, 0, 100);
	};
	for (const KnownBot &known : m_roster) {
		BotHooks::Info info;
		info.name = known.name;
		info.class_id = known.class_id;
		info.race = known.race;
		info.level = known.level;
		info.made = true;
		info.doing = "offline";
		if (const Bot *bot = m_party.Find(known.name))
			fill(info, *bot);
		else if (you.in_game && known.name == you.name) {
			info.online = info.you = true;
			info.zone = you.zone;
			info.level = you.level > 0 ? you.level : known.level;
			info.hp = you.max_hp > 0 ? std::clamp(you.hp * 100 / you.max_hp, 0, 100) : -1;
		}
		infos.push_back(info);
	}
	for (const auto &bot : m_party.Bots()) { // as List's
		if (std::any_of(m_roster.begin(), m_roster.end(), [&](const KnownBot &k) { return k.name == bot->Name(); }))
			continue;
		BotHooks::Info info;
		info.name = bot->Name();
		info.class_id = bot->Connection().Account().create_class;
		fill(info, *bot);
		infos.push_back(info);
	}
	return infos;
}

std::vector<std::string> BotRunner::List()
{
	std::string you;
	{
		std::lock_guard<std::mutex> lock(m_you_mutex);
		you = m_you.in_game ? m_you.name : "";
	}
	std::vector<std::string> lines;
	for (const KnownBot &known : m_roster) {
		const Bot *bot = m_party.Find(known.name);
		lines.push_back(Describe(known.name, known.class_id, known.race, known.level) + ": " +
			(bot ? Status(*bot) : known.name == you ? "online, played by you" : "offline"));
	}
	for (const auto &bot : m_party.Bots()) { // your own character while you're someone else, and any being made
		if (std::any_of(m_roster.begin(), m_roster.end(), [&](const KnownBot &k) { return k.name == bot->Name(); }))
			continue;
		std::string who = bot->Name();
		if (bot->Connection().InZone()) {
			const ZoneProfile &me = bot->Connection().Zone().Profile();
			who = Describe(who, me.class_id, me.race, me.level);
		}
		lines.push_back(who + ": " + Status(*bot));
	}
	return lines;
}

std::string BotRunner::Absent(const std::string &name) const
{
	for (const KnownBot &known : m_roster)
		if (Lower(known.name) == Lower(name))
			return known.name + " is offline.  /bot add " + known.name + " brings them in.";
	return "There's no bot called " + name + ".";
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
	hooks.come = [this](const std::string &name) { return Come(name); };
	hooks.sync = [this](const std::string &name) { return Sync(name); };
	hooks.buff = [this](const std::string &name) { return TopUp(name); };
	hooks.raise = [this] { return RaiseAll(); };
	hooks.choose_buff = [this](const std::string &name, const std::string &kind, const std::string &choice) { return ChooseBuff(name, kind, choice); };
	hooks.dismiss = [this](const std::string &name) { return Dismiss(name); };
	hooks.stance = [this](const std::string &name, BotStance stance) {
		return Order(name, [&](BotOrders &orders) { orders.stance = stance; });
	};
	hooks.stay = [this](const std::string &name, bool stay) {
		return Order(name, [&](BotOrders &orders) { orders.stay = stay; });
	};
	hooks.info = [this](std::vector<BotHooks::Info> &out) {
		std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock); // never waits for a step
		if (lock)
			out = Infos();
		return static_cast<bool>(lock);
	};
	hooks.can_switch = [this](const std::string &name) -> std::string {
		std::lock_guard<std::mutex> lock(m_mutex);
		const Bot *bot = m_party.Find(name);
		return bot ? bot->CantSwitch() : Absent(name);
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
		return List();
	};
	hooks.set_roster = [this](const std::string &text) {
		std::lock_guard<std::mutex> lock(m_mutex);
		m_roster = ReadRoster(text);
	};
	hooks.set_characters = [this](const std::vector<BotHooks::Character> &characters) {
		std::lock_guard<std::mutex> lock(m_mutex);
		std::vector<KnownBot> roster;
		for (const BotHooks::Character &c : characters)
			roster.push_back({c.name, c.class_id, c.race, c.level, c.account == "bot" + Lower(c.name) ? "" : c.account});
		std::sort(roster.begin(), roster.end(), [](const KnownBot &a, const KnownBot &b) { return a.name < b.name; });
		if (WriteRoster(roster) != WriteRoster(m_roster)) {
			m_roster = std::move(roster);
			m_roster_changed = true;
		}
	};
	hooks.set_buff_choices = [this](const std::string &text) {
		std::lock_guard<std::mutex> lock(m_mutex);
		m_party.SetOrders(ReadBuffChoices(text));
	};
	hooks.buff_choices_changed = [this](std::string &text) {
		std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock);
		if (!lock || !std::exchange(m_choices_changed, false))
			return false;
		text = WriteBuffChoices(m_party.Orders());
		return true;
	};
	hooks.roster_changed = [this](std::string &text) {
		std::unique_lock<std::mutex> lock(m_mutex, std::try_to_lock); // each frame: never waits for a step
		if (!lock || !std::exchange(m_roster_changed, false))
			return false;
		text = WriteRoster(m_roster);
		return true;
	};
	hooks.remove = [this](const std::string &name, const BotHooks::Login &login) { return Delete(name, login); };
	hooks.deleted = [this] {
		std::lock_guard<std::mutex> lock(m_you_mutex);
		return std::exchange(m_deleted, {});
	};
	hooks.notes = [this](uint64_t after) {
		std::lock_guard<std::mutex> lock(m_you_mutex);
		std::vector<BotHooks::Note> notes;
		for (const BotHooks::Note &note : m_notes)
			if (note.serial > after)
				notes.push_back(note);
		return notes;
	};
	hooks.news = [this] {
		std::lock_guard<std::mutex> lock(m_you_mutex);
		return std::exchange(m_news, {});
	};
	return hooks;
}
