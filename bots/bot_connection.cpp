#include "bot_connection.h"

#include "creation_rules.h"

#include <algorithm>

BotConnection::BotConnection(BotAccount account, const SpellFile *spells, Log log)
	: m_account(std::move(account)), m_spells(spells), m_log(std::move(log))
{
}

const char *BotConnection::StateName(State state)
{
	switch (state) {
	case State::Offline: return "offline";
	case State::LoggingIn: return "logging in";
	case State::AtWorld: return "at world";
	case State::Entering: return "entering";
	case State::InZone: return "in zone";
	case State::Zoning: return "zoning";
	case State::Camping: return "camping";
	case State::Failed: return "failed";
	}
	return "?";
}

void BotConnection::To(State state)
{
	if (state == m_state)
		return;
	m_state = state;
	m_log(StateName(state));
}

bool BotConnection::LoggingIn() const
{
	return m_state == State::LoggingIn || m_state == State::AtWorld || m_state == State::Entering;
}

bool BotConnection::Start(uint64_t now_ms)
{
	if (m_account.host != "127.0.0.1" && m_account.host != "localhost") {
		m_problem = "bots only play on this computer's own server, not " + m_account.host;
		m_log(m_problem);
		return false;
	}
	m_account.host = "127.0.0.1";
	m_wanted = true;
	m_failures = m_rejections = 0;
	m_retry_ms = now_ms;
	return true;
}

void BotConnection::Camp()
{
	if (m_delete)
		return; // it's on its way out already
	m_wanted = false;
	Leave();
}

void BotConnection::Delete()
{
	m_delete = m_wanted = true;
	m_retry_ms = 0;
	Leave();
}

void BotConnection::Leave()
{
	if (m_state == State::InZone && m_zone->Camp()) {
		m_camp_ms = 0; // the next pump sets it
		To(State::Camping);
	}
}

void BotConnection::CancelCamp()
{
	if (m_delete)
		return;
	m_wanted = true;
	if (m_state != State::Camping || m_zone->GetState() != ZoneSession::State::InZone)
		return;
	m_zone->CancelCamp();
	m_zone->SetStance(100); // the zone ends its own camp when we stand
	To(State::InZone);
}

void BotConnection::SwapCharacter(ZoneSession &zone, CharacterState &state)
{
	std::string name = zone.Profile().name;
	m_zone->SwapCharacter(zone);
	m_account.character = name;
	m_account.create_class = 0;
	std::swap(m_account.user, state.user);
	std::swap(m_account.password, state.password);
	std::swap(m_login_result, state.login);
	m_dead = false;
	m_failures = m_rejections = 0;
}

void BotConnection::Fail(uint64_t now_ms, const std::string &why, bool may_retry)
{
	m_problem = why;
	m_login.reset();
	m_world.reset();
	m_zone.reset();
	To(State::Failed);
	if (!may_retry)
		m_wanted = false;
	// 5 s, 10, 20 ... 2 minutes: about as long as the zone keeps a lost character linkdead.
	uint64_t wait = std::min<uint64_t>(5000ull << std::min(m_failures, 5), 120000);
	++m_failures;
	m_retry_ms = now_ms + wait;
	m_log(why + (m_wanted ? "; trying again in " + std::to_string(wait / 1000) + " s" : "; giving up"));
}

void BotConnection::Pump(uint64_t now_ms, bool may_login, std::vector<ZoneSession::Event> &events)
{
	switch (m_state) {
	case State::Offline:
	case State::Failed: {
		if (!m_wanted) {
			To(State::Offline);
			return;
		}
		if (!may_login || now_ms < m_retry_ms)
			return;
		m_played = false;
		m_login = std::make_unique<LoginSession>();
		m_login->SetVerbose(m_verbose);
		if (m_verbose)
			m_login->SetLogger(m_log);
		To(State::LoggingIn);
		if (!m_login->Begin(m_account.host, m_account.login_port, m_account.user, m_account.password))
			Fail(now_ms, "couldn't reach the login server");
		return;
	}
	case State::LoggingIn:
		PumpLogin(now_ms);
		return;
	case State::AtWorld:
		PumpWorld(now_ms);
		return;
	case State::Zoning:
		// Until the old zone's let us go it's still the zone's; then world's.
		if (m_world)
			PumpWorld(now_ms);
		else
			PumpZone(now_ms, events);
		return;
	case State::Entering:
	case State::InZone:
		PumpZone(now_ms, events);
		return;
	case State::Camping:
		if (m_camp_ms == 0)
			m_camp_ms = now_ms;
		PumpZone(now_ms, events);
		// The zone answers the logout at 30 s, unless it's dropped us without a word (HeadlessClientBots.md, 1b).
		if (m_state == State::Camping && now_ms - m_camp_ms > 40000) {
			m_log("the zone never answered the logout");
			m_zone.reset();
			To(State::Offline);
			m_retry_ms = now_ms;
		}
		return;
	}
}

void BotConnection::PumpLogin(uint64_t now_ms)
{
	std::vector<LoginSession::Event> events;
	m_login->Pump(0, events);
	for (const auto &event : events) {
		using Type = LoginSession::Event::Type;
		if (event.type == Type::Error) {
			// The login server makes a new account at its first login, which it still turns down.
			bool rejected = event.error == LoginSession::Event::Error::Rejected;
			if (rejected) {
				++m_rejections;
				m_no_character = m_account.create_class == 0;
			}
			Fail(now_ms, "login: " + event.text, !rejected || (m_account.create_class != 0 && m_rejections < 3));
			return;
		}
		if (event.type == Type::ServerList && !m_played) {
			if (m_login->Worlds().empty()) {
				Fail(now_ms, "login: no world is up");
				return;
			}
			m_played = m_login->Play(m_login->Worlds().front());
		}
		if (event.type == Type::PlayApproved) {
			m_login_result = m_login->Result();
			m_login.reset();
			m_rejections = 0;
			m_world = std::make_unique<WorldSession>();
			m_world->SetVerbose(m_verbose);
			if (m_verbose)
				m_world->SetLogger(m_log);
			m_delete_sent = false;
			To(State::AtWorld);
			if (!m_world->Begin(m_account.host, m_account.world_port, m_login_result.session_name, m_login_result.world_key))
				Fail(now_ms, "couldn't reach the world server");
			return;
		}
	}
}

NewCharacter MakeCharacter(const std::string &name, uint8_t class_id, uint16_t race, uint8_t gender, uint8_t face)
{
	CreationRules rules;
	rules.AllowPaineel();
	NewCharacter made;
	made.name = name;
	made.class_id = class_id;
	made.race = race;
	made.gender = gender;
	made.face = face; // the rest of the features stay 0: the model's defaults
	int deity = 0;
	while (deity < CreationRules::DeityCount && !rules.CanWorship(race, class_id, deity))
		++deity;
	int city = 0;
	while (city < CreationRules::CityCount && !rules.CityCanStart(city, race, deity, class_id))
		++city;
	made.deity = deity < CreationRules::DeityCount ? CreationRules::Deities[deity] : 396;
	made.start = CreationRules::Start(race, class_id, city, made.deity);
	using Stat = CreationRules::Stat;
	auto stat = [&](Stat s) { return static_cast<int16_t>(rules.RaceBase(race, s) + rules.ClassBonus(class_id, s)); };
	made.str = stat(Stat::Str);
	made.sta = stat(Stat::Sta);
	made.agi = stat(Stat::Agi);
	made.dex = stat(Stat::Dex);
	made.wis = stat(Stat::Wis);
	made.int_ = stat(Stat::Int);
	made.cha = stat(Stat::Cha);
	return made;
}

bool BotConnection::Create()
{
	if (m_account.create_class == 0 || m_created)
		return false;
	m_created = true;
	m_log("making " + m_account.character + ", a " + RaceName(m_account.create_race) + " " + ClassName(m_account.create_class));
	return m_world->CreateCharacter(MakeCharacter(m_account.character, m_account.create_class, m_account.create_race,
		m_account.create_gender, m_account.create_face));
}

void BotConnection::PumpWorld(uint64_t now_ms)
{
	std::vector<WorldSession::Event> events;
	m_world->Pump(0, events);
	for (const auto &event : events) {
		using Type = WorldSession::Event::Type;
		switch (event.type) {
		case Type::Error:
			Fail(now_ms, "world: " + event.text);
			return;
		case Type::ZoneUnavailable:
			Fail(now_ms, "world: the zone isn't available: " + event.text);
			return;
		case Type::CreateFailed:
			Fail(now_ms, "world: couldn't make " + m_account.character + ": " + event.text, false);
			return;
		case Type::Characters: {
			if (m_state == State::Zoning)
				break;
			bool have = false;
			for (const CharacterSlot &slot : m_world->Characters())
				have |= slot.name == m_account.character;
			if (m_delete) {
				// It answers with the list again.
				if (have && !m_delete_sent) {
					m_log("deleting " + m_account.character);
					m_delete_sent = m_world->DeleteCharacter(m_account.character);
				}
				else if (have) {
					Fail(now_ms, "the server didn't delete " + m_account.character, false);
					return;
				}
				else {
					m_deleted = true;
					m_wanted = false;
					m_world.reset();
					To(State::Offline);
					return;
				}
				break;
			}
			if (have)
				m_world->EnterWorld(m_account.character);
			else if (!m_created && !Create()) {
				m_no_character = true;
				Fail(now_ms, "the account has no " + m_account.character, false);
				return;
			}
			break;
		}
		case Type::ZoneServer: {
			auto zone = std::make_unique<ZoneSession>();
			zone->SetVerbose(m_verbose);
			if (m_verbose)
				zone->SetLogger(m_log);
			zone->SetSpellFile(m_spells);
			zone->SetStringTable(m_strings);
			zone->SetRecordDir(m_record_dir);
			zone->SetGuilds(m_world->Guilds(), m_world->GuildsPacket());
			std::string address = m_world->ZoneAddress();
			uint16_t port = m_world->ZonePort();
			m_world.reset();
			m_zone = std::move(zone);
			To(State::Entering);
			if (!m_zone->Begin(address, port, m_account.character))
				Fail(now_ms, "couldn't reach the zone server");
			return;
		}
		default:
			break;
		}
	}
}

void BotConnection::PumpZone(uint64_t now_ms, std::vector<ZoneSession::Event> &events)
{
	size_t first = events.size();
	m_zone->Pump(0, events);
	for (size_t i = first; i < events.size(); ++i) {
		using Type = ZoneSession::Event::Type;
		switch (events[i].type) {
		case Type::InZone:
			++m_zones_entered;
			m_dead = false;
			m_failures = 0;
			To(State::InZone);
			m_log("in " + m_zone->Info().long_name);
			if (!m_wanted || m_delete)
				Leave();
			break;
		case Type::ZoneApproved:
			To(State::Zoning);
			break;
		case Type::Departed: {
			m_zone.reset();
			events.resize(i); // the rest is about a zone that's gone
			m_world = std::make_unique<WorldSession>();
			m_world->SetVerbose(m_verbose);
			if (m_verbose)
				m_world->SetLogger(m_log);
			if (!m_world->BeginZoning(m_account.host, m_account.world_port, m_login_result.session_name,
					m_login_result.world_key, m_account.character))
				Fail(now_ms, "couldn't get back to the world server");
			return;
		}
		case Type::LoggedOut:
			events.resize(i);
			m_zone.reset();
			To(State::Offline);
			m_retry_ms = now_ms;
			return;
		case Type::Error: {
			std::string text = events[i].text;
			events.resize(i);
			if (m_state == State::Camping && m_camp_ms != 0 && now_ms - m_camp_ms > 25000) {
				// The zone's own camp timer ran out just before ours, and it let us go.
				m_log("camped (" + text + ")");
				m_zone.reset();
				To(State::Offline);
				m_retry_ms = now_ms;
				return;
			}
			Fail(now_ms, "zone: " + text);
			return;
		}
		default:
			break;
		}
	}
	WatchOurHealth(first, events);
}

int BotConnection::CurrentHp(const ZoneSession &zone)
{
	int hp = zone.BaseHp();
	for (const auto &[slot, item] : zone.Items())
		if (slot >= 1 && slot <= 21 && item.item_class == 0)
			hp += item.hp;
	return hp;
}

void BotConnection::WatchOurHealth(size_t first, std::vector<ZoneSession::Event> &events)
{
	// The client's part (GameLogic.md, Our own death): a hit on us comes off our hit points at once, and
	// under -10 we find our own death and tell the zone, which tells us itself only when an NPC did it.
	if (m_state != State::InZone)
		return;
	for (size_t i = first; i < events.size(); ++i) {
		if (events[i].cast.target != m_zone->MySpawnId())
			continue;
		if (events[i].type == ZoneSession::Event::Type::Damaged && events[i].cast.damage > 0)
			m_zone->ModifyHp(-events[i].cast.damage);
		else if (events[i].type == ZoneSession::Event::Type::Died)
			m_dead = true;
	}
	if (!m_dead && m_zone->MaxHp() > 0 && CurrentHp(*m_zone) < -10) {
		m_dead = true;
		events.push_back(m_zone->SendDeath(0, -1, 0x17, 0));
	}
}
