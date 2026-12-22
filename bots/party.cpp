#include "party.h"

BotConnection &Party::AddLeader(const BotAccount &account)
{
	m_leader_name = account.character;
	std::string name = account.character;
	m_leader = std::make_unique<BotConnection>(account, m_spells, [this, name](const std::string &line) { m_log(name, line); });
	return *m_leader;
}

Bot &Party::AddBot(const BotAccount &account)
{
	std::string name = account.character;
	m_bots.push_back(std::make_unique<Bot>(account, m_spells, [this, name](const std::string &line) { m_log(name, line); }));
	return *m_bots.back();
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
	if (m_leader) {
		view.crossings = &m_crossings;
		if (m_leader->InZone()) {
			view.leader_session = &m_leader->Zone();
			view.members.push_back(&m_leader->Zone());
		}
	}
	for (const auto &bot : m_bots)
		if (bot->Connection().InZone())
			view.members.push_back(&bot->Connection().Zone());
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

bool Party::Finished() const
{
	if (m_leader && !m_leader->Finished())
		return false;
	for (const auto &bot : m_bots)
		if (!bot->Connection().Finished())
			return false;
	return true;
}
