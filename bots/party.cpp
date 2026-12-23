#include "party.h"

#include <algorithm>
#include <cctype>
#include <vector>

BotConnection &Party::AddLeader(const BotAccount &account)
{
	m_leader_name = account.character;
	std::string name = account.character;
	m_leader = std::make_unique<BotConnection>(account, m_spells, [this, name](const std::string &line) { m_log(name, line); });
	return *m_leader;
}

Bot &Party::AddBot(const BotAccount &account)
{
	// Under the name it has at the time: a switch changes that.
	auto bot = std::make_shared<Bot *>(nullptr);
	std::string name = account.character;
	m_bots.push_back(std::make_unique<Bot>(account, m_spells, [this, name, bot](const std::string &line) {
		m_log(*bot ? (*bot)->Name() : name, line);
	}));
	*bot = m_bots.back().get();
	return *m_bots.back();
}

void Party::SetLeader(const BotHooks::You &you)
{
	m_have_you = true;
	m_you = you;
	m_leader_name = you.name;
}

Bot *Party::Find(const std::string &name)
{
	for (auto &bot : m_bots)
		if (std::equal(name.begin(), name.end(), bot->Name().begin(), bot->Name().end(), [](unsigned char a, unsigned char b) {
				return std::tolower(a) == std::tolower(b);
			}))
			return bot.get();
	return nullptr;
}

std::string Party::Swap(const std::string &name, ZoneSession &zone, CharacterState &state, uint64_t now_ms)
{
	Bot *bot = Find(name);
	if (!bot)
		return "There's no bot called " + name + ".";
	if (std::string why = bot->CantSwitch(); !why.empty())
		return why;
	bot->SwapCharacter(zone, state, now_ms);
	const ZoneProfile &me = zone.Profile();
	BotHooks::You you;
	you.name = me.name;
	you.in_game = true;
	you.zone = me.zone_id;
	you.x = me.x, you.y = me.y, you.z = me.z;
	you.hp = BotConnection::CurrentHp(zone);
	you.max_hp = zone.MaxHp();
	you.level = me.level;
	SetLeader(you);
	return {};
}

bool Party::Start(uint64_t now_ms)
{
	bool ok = !m_leader || m_leader->Start(now_ms);
	for (auto &bot : m_bots)
		ok = bot->Connection().Start(now_ms) && ok;
	return ok;
}

PartyView Party::View() const
{
	PartyView view;
	view.leader = m_leader_name;
	auto add = [&](const ZoneSession &zone) {
		view.members.push_back({zone.Profile().name, BotConnection::CurrentHp(zone), zone.MaxHp()});
	};
	if (m_leader || m_have_you)
		view.crossings = &m_crossings;
	if (m_leader && m_leader->InZone()) {
		const ZoneProfile &me = m_leader->Zone().Profile();
		view.leader_zone = me.zone_id;
		view.leader_at = {me.x, me.y, me.z};
		add(m_leader->Zone());
	}
	else if (m_have_you && m_you.zone != 0) {
		view.leader_zone = m_you.zone;
		view.leader_at = {m_you.x, m_you.y, m_you.z};
		view.members.push_back({m_you.name, m_you.hp, m_you.max_hp});
	}
	for (const auto &bot : m_bots)
		if (bot->Connection().InZone())
			add(bot->Connection().Zone());
	return view;
}

void Party::Step(uint64_t now_ms)
{
	// One login at a time, the leader's first.
	bool busy = m_leader && m_leader->LoggingIn();
	for (const auto &bot : m_bots)
		busy |= bot->Connection().LoggingIn();

	m_leader_events.clear();
	if (m_leader) {
		// Where they are now: the zone's gone once it lets them leave.
		Crossing out;
		if (m_leader->InZone()) {
			const ZoneProfile &me = m_leader->Zone().Profile();
			out = {me.zone_id, 0, {me.x, me.y, me.z}};
		}
		m_leader->Pump(now_ms, !busy, m_leader_events);
		busy |= m_leader->LoggingIn();
		for (const ZoneSession::Event &event : m_leader_events) {
			using Type = ZoneSession::Event::Type;
			if (event.type == Type::InZone)
				m_leader_dead = false;
			else if (event.type == Type::Died && m_leader->InZone() && event.cast.target == m_leader->Zone().MySpawnId())
				m_leader_dead = true;
			else if (event.type == Type::ZoneApproved && out.from != 0 && !m_leader_dead) {
				out.to = static_cast<uint32_t>(event.value);
				m_crossings[out.from] = out;
			}
		}
	}
	// The view's sessions are looked up again after each pump: a pump can end one.
	for (auto &bot : m_bots) {
		bot->Pump(now_ms, !busy, View());
		busy |= bot->Connection().LoggingIn();
	}
	PartyView view = View();
	for (auto &bot : m_bots)
		bot->Act(now_ms, view);
}

void Party::Camp()
{
	if (m_leader)
		m_leader->Camp();
	for (auto &bot : m_bots)
		bot->Camp();
}

void Party::CancelCamp()
{
	for (auto &bot : m_bots)
		bot->CancelCamp();
}

void Party::DropFinished()
{
	m_bots.erase(std::remove_if(m_bots.begin(), m_bots.end(), [](const std::unique_ptr<Bot> &bot) {
		return bot->Connection().Finished();
	}), m_bots.end());
}

bool Party::Finished() const
{
	if (m_leader && !m_leader->Finished())
		return false;
	for (const auto &bot : m_bots)
		if (!bot->Connection().Finished())
			return false;
	return true;
}
