#include "party.h"

#include "spell_file.h"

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
	(*bot)->on_doing = [this, bot](const std::string &what, const std::string &why) {
		if (on_note)
			on_note((*bot)->Name(), what, why);
	};
	if (auto orders = m_orders.find(name); orders != m_orders.end())
		(*bot)->SetOrders(orders->second);
	return *m_bots.back();
}

void Party::Order(Bot &bot, const BotOrders &orders)
{
	m_orders[bot.Name()] = orders;
	bot.SetOrders(orders);
}

void Party::TopUp(const Bot &bot, uint64_t now_ms)
{
	if (bot.Connection().InZone())
		m_minds[bot.Connection().Zone().Profile().zone_id].brain.TopUp(bot.Connection().Zone().MySpawnId(), now_ms);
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
	auto orders = m_orders.find(bot->Name()); // the other character's, now
	bot->SetOrders(orders != m_orders.end() ? orders->second : BotOrders());
	if (bot->Fighting() != 0 && bot->Connection().InZone())
		m_minds[bot->Connection().Zone().Profile().zone_id].watch.PlayerOn(bot->Fighting(), now_ms);
	const ZoneProfile &me = zone.Profile();
	BotHooks::You you;
	you.name = me.name;
	you.in_game = true;
	you.zone = me.zone_id;
	you.x = me.x, you.y = me.y, you.z = me.z;
	you.hp = BotConnection::CurrentHp(zone);
	you.max_hp = zone.MaxHp();
	std::copy(std::begin(state.buffs.slots), std::end(state.buffs.slots), you.buffs);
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

std::set<uint16_t> Party::SpawnsIn(uint32_t zone) const
{
	std::set<uint16_t> spawns;
	for (const auto &bot : m_bots) {
		if (!bot->Connection().InZone() || bot->Connection().Zone().Profile().zone_id != zone)
			continue;
		const ZoneSession &session = bot->Connection().Zone();
		spawns.insert(session.MySpawnId());
		for (const auto &[id, spawn] : session.Spawns())
			if (spawn.npc == 0 && spawn.name == m_leader_name)
				spawns.insert(id);
	}
	return spawns;
}

void Party::Watch(const Bot &bot, uint64_t now_ms)
{
	if (!m_spells || !bot.Connection().InZone() || bot.Events().empty())
		return;
	const ZoneSession &session = bot.Connection().Zone();
	const uint32_t zone = session.Profile().zone_id;
	std::set<uint16_t> members = SpawnsIn(zone);
	uint16_t player = 0;
	for (uint16_t id : members)
		if (auto it = session.Spawns().find(id); it != session.Spawns().end() && it->second.name == m_leader_name)
			player = id;
	Mind &mind = m_minds[zone];
	for (const ZoneSession::Event &event : bot.Events()) {
		mind.watch.Event(event, session, members, player, *m_spells, now_ms);
		// Not at the next round: these change what everyone should do.
		using Type = ZoneSession::Event::Type;
		if (event.type == Type::Died) {
			// The bot has made a corpse of it by now (Bot::Handle).
			auto it = session.Spawns().find(event.cast.target);
			const std::string who = event.cast.target == session.MySpawnId() ? bot.Name() : it != session.Spawns().end() ? CorpseOwner(it->second.name) : "";
			if (!who.empty() && (who == m_leader_name || Find(who)))
				m_fallen[who] = {zone, event.cast.target, now_ms};
		}
		if (event.type == Type::Died || event.type == Type::ManaChanged)
			mind.next_ms = now_ms;
	}
}

void Party::Think(uint64_t now_ms)
{
	constexpr uint64_t RoundMs = 250;
	std::map<uint32_t, std::vector<Bot *>> by_zone;
	for (auto &bot : m_bots)
		if (bot->Connection().InZone() && bot->Connection().Zone().GetState() == ZoneSession::State::InZone)
			by_zone[bot->Connection().Zone().Profile().zone_id].push_back(bot.get());
	for (auto it = m_minds.begin(); it != m_minds.end();)
		it = by_zone.count(it->first) == 0 ? m_minds.erase(it) : std::next(it);

	for (auto &[zone, bots] : by_zone) {
		Mind &mind = m_minds[zone];
		for (Bot *bot : bots) {
			if (auto went_off = bot->TakeWentOff())
				mind.watch.WentOff(went_off->target, went_off->use, went_off->spell, now_ms);
			if (auto done = bot->TakeFriendlyDone()) {
				if (done->use == SpellUse::Cure)
					mind.brain.CureCast(done->target, done->spell, done->went_off, now_ms);
				else if (done->use == SpellUse::Raise) {
					mind.brain.RaiseCast(done->target, done->went_off, now_ms);
					if (done->went_off)
						mind.raised.insert(done->target);
				}
				else
					mind.brain.BuffCast(done->target, done->spell, done->went_off, now_ms);
			}
		}
		if (now_ms < mind.next_ms)
			continue;
		mind.next_ms = now_ms + RoundMs;
		mind.brain.note = [this](const std::string &what, const std::string &why) {
			m_log("the brain", what + ": " + why);
			if (on_note)
				on_note("", what, why);
		};

		if (m_spells) {
			mind.brain.fit = [this](const BrainMember &on, const BuffSpell &buff, const BrainMember &caster) {
				return FitBuff(*m_spells, on.buffs, buff, caster.level, caster.class_id);
			};
			mind.brain.stacks = [this](const std::vector<EnemyDot> &there, int spell, uint16_t caster) {
				const SpellInfo *another = m_spells->Find(spell);
				return another && std::all_of(there.begin(), there.end(), [&](const EnemyDot &dot) {
					const SpellInfo *old = m_spells->Find(dot.spell);
					return !old || DotsStack(*old, *another, dot.caster == caster);
				});
			};
			mind.brain.casts_to_cure = [this](int cure, const Ailment &ailment) {
				const SpellInfo *with = m_spells->Find(cure), *what = m_spells->Find(ailment.spell);
				return with && what ? CastsToCure(*with, *what, ailment.level) : 0;
			};
		}

		Picture picture;
		picture.now_ms = now_ms;
		std::vector<const ZoneSession *> sessions;
		for (Bot *bot : bots) {
			sessions.push_back(&bot->Connection().Zone());
			picture.members.push_back(bot->Describe(now_ms));
			// The best of each kind is first (ChooseBuffs), and one for a group says so.
			BuffKinds &kinds = m_buff_kinds[bot->Name()];
			kinds.clear();
			for (int k = 1; k <= static_cast<int>(LastBuffKind); ++k)
				for (const BuffSpell &s : picture.members.back().buff_spells)
					if (static_cast<int>(s.kind) == k) {
						kinds.push_back({BuffKindName(s.kind), s.name + (s.group ? " (group)" : "")});
						break;
					}
		}
		// The player, or a script's leader: their hit points are their own session's, the rest is as we see them.
		const ZoneSpawn *seen = nullptr;
		for (const auto &[id, spawn] : sessions.front()->Spawns())
			if (spawn.npc == 0 && spawn.name == m_leader_name)
				seen = &spawn;
		if (seen) {
			BrainMember m;
			m.id = seen->id;
			m.name = seen->name;
			m.class_id = seen->class_id;
			m.level = seen->level;
			m.at = {seen->x, seen->y, seen->z};
			if (m_leader && m_leader->InZone()) {
				m.hp = BotConnection::CurrentHp(m_leader->Zone());
				m.max_hp = m_leader->Zone().MaxHp();
				m.buffs_known = true;
				for (int i = 0; i < Buffs::Slots; ++i)
					m.buffs[i] = m_leader_buffs.Slot(i);
			}
			else if (m_have_you && m_you.max_hp > 0) {
				m.hp = m_you.hp;
				m.max_hp = m_you.max_hp;
				m.buffs_known = true;
				std::copy(std::begin(m_you.buffs), std::end(m_you.buffs), m.buffs);
			}
			else { // somebody else's client: a percentage, and a guess at the rest
				m.max_hp = GuessMaxHp(m.class_id, m.level);
				m.hp = m.max_hp * seen->hp / 100;
			}
			m.up = m.able = m.hp > 0;
			if (m_spells && m.buffs_known)
				m.ailments = AilmentsOf(*m_spells, m.buffs);
			for (Bot *bot : bots)
				m.damage_per_s = std::max(m.damage_per_s, bot->DamageRate(m.id, now_ms));
			picture.members.push_back(m);
		}
		picture.enemies = mind.watch.Enemies(sessions, now_ms);
		picture.thrown = mind.watch.Thrown(now_ms);
		picture.corpses = CorpsesIn(zone, sessions, mind, now_ms);
		std::map<uint16_t, Job> jobs = mind.brain.Decide(picture);
		for (Bot *bot : bots)
			bot->SetJob(jobs[bot->Connection().Zone().MySpawnId()]);
	}
}

std::vector<BrainCorpse> Party::CorpsesIn(uint32_t zone, const std::vector<const ZoneSession *> &sessions, Mind &mind, uint64_t now_ms)
{
	constexpr float Beside = 60;
	constexpr uint64_t GoneHomeMs = 5000; // by then what's said of them is from after the death
	std::vector<BrainCorpse> corpses;
	const bool all = now_ms < mind.raise_all_until;
	for (const ZoneSession *session : sessions)
		for (const auto &[id, spawn] : session->Spawns()) {
			const std::string owner = spawn.npc >= 2 ? CorpseOwner(spawn.name) : "";
			if (owner.empty() || std::any_of(corpses.begin(), corpses.end(), [id = id](const BrainCorpse &c) { return c.id == id; }))
				continue;
			const Bot *bot = Find(owner);
			const bool player = !bot && owner == m_leader_name;
			auto fallen = m_fallen.find(owner);
			const bool lately = fallen != m_fallen.end() && fallen->second.zone == zone && fallen->second.corpse == id;
			if ((!bot && !player) || (!lately && (!all || mind.raised.count(id) != 0)))
				continue;
			BrainCorpse corpse;
			corpse.id = id;
			corpse.name = owner;
			corpse.players = player;
			corpse.at = {spawn.x, spawn.y, spawn.z};
			// Where they are now, when they're alive.
			uint32_t in = 0;
			Place at;
			if (bot) {
				if (bot->Connection().InZone() && bot->Connection().Zone().GetState() == ZoneSession::State::InZone && !bot->Dead()) {
					const ZoneProfile &me = bot->Connection().Zone().Profile();
					in = me.zone_id;
					at = {me.x, me.y, me.z};
					corpse.class_id = me.class_id;
				}
			}
			else if (m_leader && m_leader->InZone() && !m_leader_dead) {
				const ZoneProfile &me = m_leader->Zone().Profile();
				in = me.zone_id;
				at = {me.x, me.y, me.z};
			}
			else if (!m_leader && m_have_you && m_you.hp > 0) {
				in = m_you.zone;
				at = {m_you.x, m_you.y, m_you.z};
			}
			if (lately && now_ms - fallen->second.ms < GoneHomeMs)
				continue;
			if (lately && in == zone && Distance(at, corpse.at) < Beside) { // they've been raised, or walked back
				m_fallen.erase(fallen);
				if (!all || mind.raised.count(id) != 0)
					continue;
			}
			corpse.ready = in != 0;
			corpse.here = in == zone;
			corpses.push_back(corpse);
		}
	return corpses;
}

std::string Party::RaiseAll(uint64_t now_ms)
{
	constexpr uint64_t AskedMs = 180000;
	bool any = false;
	for (const auto &bot : m_bots) {
		if (!bot->Connection().InZone() || bot->Dead() || bot->Describe(now_ms).raises.empty())
			continue;
		Mind &mind = m_minds[bot->Connection().Zone().Profile().zone_id];
		mind.raise_all_until = now_ms + AskedMs;
		mind.brain.RaiseAgain();
		any = true;
	}
	return any ? "" : "None of your bots in the game can resurrect.";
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
			if (m_leader->InZone() && m_spells) {
				if (event.type == Type::InZone) {
					m_leader_buffs.Attach(m_leader->Zone(), m_spells, nullptr, {});
					m_leader_buffs.Reset(now_ms);
				}
				else if (event.type == Type::SpellAction || event.type == Type::BuffChanged)
					m_leader_buffs.ZoneEvent(event);
			}
			if (event.type == Type::InZone)
				m_leader_dead = false;
			else if (event.type == Type::Died && m_leader->InZone() && event.cast.target == m_leader->Zone().MySpawnId())
				m_leader_dead = true;
			else if (event.type == Type::ZoneApproved && out.from != 0 && !m_leader_dead) {
				out.to = static_cast<uint32_t>(event.value);
				m_crossings[out.from] = out;
			}
		}
		if (m_leader->InZone())
			m_leader_buffs.Frame(now_ms);
	}
	// The view's sessions are looked up again after each pump: a pump can end one.
	for (auto &bot : m_bots) {
		bot->Pump(now_ms, !busy, View());
		Watch(*bot, now_ms);
		busy |= bot->Connection().LoggingIn();
	}
	Think(now_ms);
	std::set<uint32_t> zones;
	for (const auto &bot : m_bots)
		if (bot->Connection().InZone())
			zones.insert(bot->Connection().Zone().Profile().zone_id);
	m_maps.Use(zones, now_ms);
	PartyView view = View();
	for (auto &bot : m_bots) {
		bot->SetRoutes(bot->Connection().InZone() ? m_maps.In(bot->Connection().Zone().Profile().zone_id) : nullptr);
		bot->Act(now_ms, view);
	}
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

std::vector<std::pair<std::string, std::string>> Party::BuffsOnUs() const
{
	std::vector<std::pair<std::string, std::string>> all;
	auto add = [&](const std::string &name, const Buffs &buffs) {
		std::string text;
		for (int i = 0; i < Buffs::Slots; ++i)
			if (const SpellInfo *spell = buffs.SlotSpell(i))
				text += (text.empty() ? "" : ", ") + spell->name + " (" + std::to_string(buffs.Slot(i).duration / 10) + ")";
		all.emplace_back(name, text);
	};
	if (m_leader && m_leader->InZone())
		add(m_leader_name, m_leader_buffs);
	for (const auto &bot : m_bots)
		if (bot->Connection().InZone())
			add(bot->Name(), bot->OnUs());
	return all;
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
