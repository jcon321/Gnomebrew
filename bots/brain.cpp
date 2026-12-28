#include "brain.h"

#include "buffs.h"
#include "healing.h"
#include "spell_file.h"

#include <algorithm>
#include <tuple>

namespace
{
	constexpr uint64_t FightMs = 10000;      // a fight with one is over this long after the last blow
	constexpr uint64_t PlayersMs = 6000;     // the player's still on whom they hit this long ago
	constexpr uint64_t SettledMs = 2000;     // it's the tank's once it's gone for them this long
	constexpr uint64_t PickUpMs = 8000;      // the tank has had its chance by then
	constexpr int WellBegun = 90;            // percent of its health left: whoever's on it has its eye by now
	constexpr int Hurt = 75;                 // percent of a caster's own health: a lifetap's worth more to it
	constexpr uint64_t RenewMs = 6000;       // a mez is cast again this long before it ends
	constexpr float TooFar = 250;            // from the player: left behind
	constexpr float PetRange = 100;          // one that stays sends its pet this far past its leash
	constexpr int GiveUp = 3;                // resists in a row
	constexpr int HealerMelee = 40;          // percent mana a healer keeps before it swings
	constexpr int BuffReserve = 40;          // percent mana kept from buffs, for the next fight
	constexpr int RenewTicks = 10;           // a buff's cast again with this left: a minute
	constexpr uint64_t ShowsMs = 2500;       // a buff that went off shows by then
	constexpr uint64_t GiveUpBuffMs = 300000;
	constexpr uint64_t TopUpMs = 180000;
	constexpr uint64_t StandsMs = 2000;      // the player's stopped, and not for a step
	constexpr int LowMana = 20, FineMana = 50;
	constexpr uint64_t HealthMs = 15000, HealthLeastMs = 4000; // how fast an enemy loses its health is measured over this
	constexpr uint64_t ThrownMs = 1800000;   // what's been cast on us in this zone counts for so long
	constexpr size_t ThrownLeast = 3;        // and from this many on
	constexpr uint64_t CuredMs = 1500;       // a cure shows by then
	constexpr uint64_t AnswerMs = 60000;     // someone asked whether they'd be resurrected answers by then
	constexpr float RaiseWalk = 400;         // the furthest one goes to a corpse
	constexpr int RegrowthBelow = 90;        // percent of the tank's health
	constexpr int FightBuffMana = 40;        // percent kept from buffs in a fight, but for the heals over time

	template <class T>
	const T *Find(const std::vector<T> &list, uint16_t id)
	{
		auto it = std::find_if(list.begin(), list.end(), [&](const T &one) { return one.id == id; });
		return it != list.end() ? &*it : nullptr;
	}

	int Resisted(const BrainEnemy &e, SpellUse use)
	{
		auto it = e.resisted.find(use);
		return it != e.resisted.end() ? it->second : 0;
	}

	std::string Percent(int part, int whole)
	{
		return std::to_string(whole > 0 ? part * 100 / whole : 100) + "%";
	}

	Job CastJob(const BrainSpell &spell, uint16_t target, const std::string &name, const std::string &why)
	{
		Job job;
		job.kind = Job::Kind::Cast;
		job.target = target;
		job.target_name = name;
		job.use = spell.use;
		job.spell = spell.spell;
		job.gem = spell.gem;
		job.range = spell.range;
		job.why = spell.name + ", " + why;
		return job;
	}

	// The percent of its mana each role keeps back from nukes.
	int NukeReserve(int class_id)
	{
		switch (RoleOf(class_id)) {
		case Role::Caster: return 15;
		case Role::Control: return 50; // its mez comes first
		case Role::Healer: return 75;
		default: return 50;
		}
	}
}

// ---- What the zone tells

BrainEnemy &ZoneWatch::At(uint16_t id, uint64_t now_ms)
{
	BrainEnemy &e = m_enemies[id];
	if (e.first_ms == 0) {
		e.id = id;
		e.first_ms = now_ms;
	}
	e.last_ms = now_ms;
	return e;
}

void ZoneWatch::Event(const ZoneSession::Event &event, const ZoneSession &zone, const std::set<uint16_t> &members, uint16_t player,
	const SpellFile &spells, uint64_t now_ms)
{
	using Type = ZoneSession::Event::Type;
	const ZoneCast &cast = event.cast;
	// Whose blow it is: a pet's is its owner's. 0 none of ours.
	auto ours = [&](uint16_t id) -> uint16_t {
		if (members.count(id) != 0)
			return id;
		auto it = zone.Spawns().find(id);
		return it != zone.Spawns().end() && it->second.npc == 1 && members.count(it->second.pet_owner) != 0 ? it->second.pet_owner : uint16_t(0);
	};
	auto enemy = [&](uint16_t id) {
		auto it = zone.Spawns().find(id);
		return it != zone.Spawns().end() && it->second.npc == 1 && it->second.pet_owner == 0 && members.count(id) == 0;
	};
	switch (event.type) {
	case Type::Damaged:
		if (ours(cast.target) != 0 && enemy(cast.caster)) {
			BrainEnemy &e = At(cast.caster, now_ms);
			if (e.hitting != cast.target) {
				e.hitting_since = now_ms;
				e.before = e.hitting;
			}
			e.hitting = cast.target;
			e.hitting_ms = now_ms;
			if (cast.type != 231) // it's swinging: awake
				e.mezzed_until = 0;
		}
		else if (uint16_t by = ours(cast.caster); by != 0 && enemy(cast.target)) {
			BrainEnemy &e = At(cast.target, now_ms);
			if (by == player)
				e.by_player_ms = now_ms;
			if (cast.damage > 0)
				e.mezzed_until = 0;
		}
		break;
	case Type::SpellAction: {
		const SpellInfo *spell = spells.Find(cast.spell);
		if (!spell || spell->good_effect)
			break;
		// It's told once as it comes and again, flagged, if it lands: one we resist is thrown at us too. And several of us
		// see the same one.
		if (members.count(cast.target) != 0 && enemy(cast.caster) && spell->resist_type >= 1 && spell->resist_type <= 5 &&
			std::none_of(m_throws.begin(), m_throws.end(), [&](const Throw &t) {
				return t.caster == cast.caster && t.target == cast.target && t.spell == cast.spell && now_ms - t.ms < 1000;
			}))
			m_throws.push_back({now_ms, cast.caster, cast.target, cast.spell, spell->resist_type});
		if ((cast.flags & 4) == 0)
			break;
		if (members.count(cast.target) != 0 && enemy(cast.caster)) {
			BrainEnemy &e = At(cast.caster, now_ms);
			if (e.hitting == 0)
				e.hitting = cast.target;
		}
		else if (members.count(cast.caster) != 0 && enemy(cast.target)) {
			auto from = zone.Spawns().find(cast.caster);
			int level = cast.level > 0 ? cast.level : from != zone.Spawns().end() ? from->second.level : 1;
			BrainEnemy &e = At(cast.target, now_ms);
			SpellUse use = UseOf(*spell, level);
			uint64_t until = now_ms + static_cast<uint64_t>(std::max(Buffs::Duration(*spell, level), 0)) * 6000;
			if (cast.caster == player)
				e.by_player_ms = use == SpellUse::Mez || use == SpellUse::Root ? e.by_player_ms : now_ms;
			if (use == SpellUse::Mez)
				e.mezzed_until = e.Dotted(now_ms) ? 0 : until; // it wakes at the next tick
			else if (use == SpellUse::Dot) {
				e.dots.erase(std::remove_if(e.dots.begin(), e.dots.end(), [&](const EnemyDot &d) { return d.spell == cast.spell && d.caster == cast.caster; }),
					e.dots.end());
				e.dots.push_back({cast.spell, cast.caster, until});
				e.resisted_dots[cast.spell] = 0;
			}
			else if (use == SpellUse::Root)
				e.rooted_until = until;
			else if (use == SpellUse::Slow)
				e.slowed_until = until;
			e.landed[use] = now_ms;
			e.resisted[use] = 0;
		}
		break;
	}
	case Type::Died:
		m_enemies.erase(cast.target);
		m_health.erase(cast.target);
		break;
	case Type::SpawnRemoved:
		m_enemies.erase(event.id);
		m_health.erase(event.id);
		break;
	default:
		break;
	}
}

void ZoneWatch::WentOff(uint16_t target, SpellUse use, int spell, uint64_t now_ms)
{
	m_shots.push_back({target, use, spell, now_ms});
}

std::array<bool, 5> ZoneWatch::Thrown(uint64_t now_ms) const
{
	std::array<size_t, 5> count{};
	for (const Throw &t : m_throws)
		if (now_ms - t.ms <= ThrownMs)
			++count[static_cast<size_t>(t.resist - 1)];
	std::array<bool, 5> thrown{};
	for (size_t i = 0; i < thrown.size(); ++i)
		thrown[i] = count[i] >= ThrownLeast;
	return thrown;
}

std::vector<BrainEnemy> ZoneWatch::Enemies(const std::vector<const ZoneSession *> &zones, uint64_t now_ms)
{
	for (auto shot = m_shots.begin(); shot != m_shots.end();) {
		if (now_ms - shot->ms < 1000) {
			++shot;
			continue;
		}
		if (auto it = m_enemies.find(shot->target); it != m_enemies.end()) {
			BrainEnemy &e = it->second;
			auto landed = e.landed.find(shot->use);
			if (shot->use == SpellUse::Dot) { // each by itself: they're resisted in different ways
				if (std::none_of(e.dots.begin(), e.dots.end(), [&](const EnemyDot &d) { return d.spell == shot->spell; }))
					++e.resisted_dots[shot->spell];
			}
			else if (landed == e.landed.end() || landed->second + 2000 < shot->ms)
				++e.resisted[shot->use];
		}
		shot = m_shots.erase(shot);
	}

	while (!m_throws.empty() && now_ms - m_throws.front().ms > ThrownMs)
		m_throws.pop_front();

	std::vector<BrainEnemy> enemies;
	for (auto it = m_enemies.begin(); it != m_enemies.end();) {
		BrainEnemy &e = it->second;
		uint64_t until = std::max({e.last_ms, e.mezzed_until, e.rooted_until}) + FightMs;
		bool seen = false;
		for (const ZoneSession *zone : zones) {
			auto spawn = zone->Spawns().find(it->first);
			if (spawn == zone->Spawns().end() || spawn->second.npc != 1)
				continue;
			// Only those who have it targeted hear how it does: the lowest is the latest.
			e.hp = seen ? std::min<int>(e.hp, spawn->second.hp) : spawn->second.hp;
			e.name = spawn->second.DisplayName();
			e.level = spawn->second.level;
			e.at = {spawn->second.x, spawn->second.y, spawn->second.z};
			seen = true;
		}
		if (!seen || now_ms > until) {
			m_health.erase(it->first);
			it = m_enemies.erase(it);
			continue;
		}
		e.dots.erase(std::remove_if(e.dots.begin(), e.dots.end(), [&](const EnemyDot &d) { return d.until <= now_ms; }), e.dots.end());
		// Before it's hurt there's no telling, however long that takes: we wait for the tank.
		e.lost_per_s = -1;
		if (std::deque<Health> &health = m_health[it->first]; e.hp >= 100)
			health.clear();
		else {
			if (health.empty() || now_ms - health.back().ms >= 500)
				health.push_back({now_ms, e.hp});
			while (health.size() > 2 && now_ms - health[1].ms >= HealthMs)
				health.pop_front();
			if (const uint64_t over = now_ms - health.front().ms; over >= HealthLeastMs)
				e.lost_per_s = std::max(static_cast<float>(health.front().hp - e.hp) * 1000 / static_cast<float>(over), 0.0f);
		}
		enemies.push_back(e);
		++it;
	}
	return enemies;
}

// ---- What to do about it

const BrainMember *Brain::PickTank(const Picture &p) const
{
	// A class made for it, the player before a bot; then anyone who fights hand to hand.
	for (Role role : {Role::Tank, Role::Melee}) {
		const BrainMember *best = nullptr;
		for (const BrainMember &m : p.members) {
			if (!m.up || !m.Fights() || RoleOf(m.class_id) != role)
				continue;
			if (!p.enemies.empty() && std::none_of(p.enemies.begin(), p.enemies.end(), [&](const BrainEnemy &e) { return m.Reaches(e.at); }))
				continue; // told to stay, and the fight's elsewhere
			if (!best || (!m.ours && best->ours) || (m.ours == best->ours && m.level > best->level))
				best = &m;
		}
		if (best)
			return best;
	}
	return nullptr;
}

const BrainEnemy *Brain::PickMain(const Picture &p) const
{
	const BrainEnemy *now = Find(p.enemies, m_main);
	auto players = [&](const BrainEnemy &e) { return e.by_player_ms != 0 && p.now_ms - e.by_player_ms <= PlayersMs; };
	// The player's choice, before ours. Not each blow of theirs: a damage shield's count too.
	if (now && players(*now))
		return now;
	const BrainEnemy *best = nullptr;
	for (const BrainEnemy &e : p.enemies)
		if (players(e) && (!best || e.by_player_ms > best->by_player_ms))
			best = &e;
	if (best)
		return best;
	if (now && now->mezzed_until <= p.now_ms)
		return now;
	// One that's awake: on the tank already, then the weakest. With all of them mezzed, whoever wakes first.
	auto rank = [&](const BrainEnemy &e) {
		bool awake = e.mezzed_until <= p.now_ms;
		return std::make_tuple(!awake, awake ? uint64_t(0) : e.mezzed_until, e.hitting != m_tank, e.hp, e.id);
	};
	for (const BrainEnemy &e : p.enemies)
		if (!best || rank(e) < rank(*best))
			best = &e;
	return best;
}

void Brain::Heal(const Picture &p, std::map<uint16_t, Job> &jobs) const
{
	std::vector<Patient> patients;
	bool players_job = false; // the player's the healer: bots only help when it's bad
	for (const BrainMember &m : p.members) {
		Patient patient;
		patient.id = m.id;
		patient.name = m.name;
		patient.hp = m.hp;
		patient.max_hp = m.max_hp;
		patient.damage_per_s = m.damage_per_s;
		patient.priority = m.id == m_tank || !m.ours;
		patients.push_back(patient);
		players_job |= !m.ours && m.able && RoleOf(m.class_id) == Role::Healer;
	}
	auto coming = [&](uint16_t id, int amount) {
		for (Patient &patient : patients)
			if (patient.id == id)
				patient.hp = std::min(patient.hp + amount, patient.max_hp);
	};
	for (const BrainMember &m : p.members)
		if (m.casting && m.cast_use == SpellUse::Heal)
			coming(m.cast_target, m.cast_power);

	// Whoever's here for it first, then whoever has the most mana left.
	std::vector<const BrainMember *> healers;
	for (const BrainMember &m : p.members)
		if (m.Heals() && m.able && !m.casting)
			healers.push_back(&m);
	std::stable_sort(healers.begin(), healers.end(), [](const BrainMember *a, const BrainMember *b) {
		bool ha = RoleOf(a->class_id) == Role::Healer, hb = RoleOf(b->class_id) == Role::Healer;
		return ha != hb ? ha : a->ManaPercent() > b->ManaPercent();
	});
	for (const BrainMember *healer : healers) {
		std::vector<HealSpell> heals;
		std::vector<const BrainSpell *> from;
		for (const BrainSpell &s : healer->spells)
			if (s.use == SpellUse::Heal && s.ready) {
				heals.push_back({s.spell, s.gem, s.power, s.cast_ms, s.mana, s.range});
				from.push_back(&s);
			}
		// One that stays where it is heals whom it can from there.
		std::vector<Patient> near;
		std::vector<size_t> which;
		for (size_t i = 0; i < patients.size(); ++i) { // as p.members
			float range = 0;
			for (const HealSpell &heal : heals)
				range = std::max(range, heal.range);
			if (healer->Reaches(p.members[i].at, range)) {
				near.push_back(patients[i]);
				which.push_back(i);
			}
		}
		HealChoice choice = ChooseHeal(near, heals, healer->mana, players_job ? 35 : healer->ManaPercent() < LowMana ? 50 : 0);
		if (!choice)
			continue;
		const Patient patient = patients[which[static_cast<size_t>(choice.patient)]];
		const BrainSpell &spell = *from[static_cast<size_t>(choice.spell)];
		jobs[healer->id] = CastJob(spell, patient.id, patient.name, (patient.id == healer->id ? "I'm at " : "they're at ") + Percent(patient.hp, patient.max_hp) +
			" and expected at " + std::to_string(choice.expected) + "%, my mana " + std::to_string(healer->ManaPercent()) + "%");
		coming(patient.id, spell.power);
	}
}

void Brain::Control(const Picture &p, const BrainEnemy &main, std::map<uint16_t, Job> &jobs) const
{
	auto free_with = [&](SpellUse use, const auto &fits) {
		std::pair<const BrainMember *, const BrainSpell *> best{nullptr, nullptr};
		for (const BrainMember &m : p.members) {
			if (!m.ours || !m.Fights() || !m.able || m.casting || jobs.count(m.id))
				continue;
			for (const BrainSpell &s : m.spells)
				if (s.use == use && s.ready && s.mana <= m.mana && fits(m, s) &&
					(!best.first || (RoleOf(m.class_id) == Role::Control && RoleOf(best.first->class_id) != Role::Control)))
					best = {&m, &s};
		}
		return best;
	};
	auto under_way = [&](uint16_t target, SpellUse use) {
		for (const BrainMember &m : p.members)
			if (m.casting && m.cast_use == use && m.cast_target == target)
				return true;
		for (const auto &[id, job] : jobs)
			if (job.kind == Job::Kind::Cast && job.use == use && job.target == target)
				return true;
		return false;
	};

	// The adds: whoever's on somebody other than the tank first.
	std::vector<const BrainEnemy *> adds;
	for (const BrainEnemy &e : p.enemies)
		if (e.id != main.id && e.mezzed_until < p.now_ms + RenewMs)
			adds.push_back(&e);
	std::stable_sort(adds.begin(), adds.end(), [&](const BrainEnemy *a, const BrainEnemy *b) {
		return (a->hitting != m_tank) > (b->hitting != m_tank);
	});
	for (const BrainEnemy *add : adds) {
		std::string left = add->mezzed_until > p.now_ms ? "it wakes in " + std::to_string((add->mezzed_until - p.now_ms) / 1000) + " s"
		                                               : "we're on " + main.name;
		if (Resisted(*add, SpellUse::Mez) < GiveUp && !add->Dotted(p.now_ms) && !under_way(add->id, SpellUse::Mez)) {
			auto [who, spell] = free_with(SpellUse::Mez, [&](const BrainMember &m, const BrainSpell &s) { return s.power >= add->level && m.CastsOn(*add, s.range); });
			if (who) {
				jobs[who->id] = CastJob(*spell, add->id, add->name, left);
				continue;
			}
		}
		if (add->mezzed_until > p.now_ms || under_way(add->id, SpellUse::Mez))
			continue;
		// Nobody to mez it: held where it is, while it's still on its way to someone.
		const BrainMember *victim = Find(p.members, add->hitting);
		if (add->rooted_until > p.now_ms || !victim || victim->id == m_tank || Distance(add->at, victim->at) < 25 || Resisted(*add, SpellUse::Root) >= GiveUp ||
			under_way(add->id, SpellUse::Root))
			continue;
		auto [who, spell] = free_with(SpellUse::Root, [&](const BrainMember &m, const BrainSpell &s) { return m.CastsOn(*add, s.range); });
		if (who)
			jobs[who->id] = CastJob(*spell, add->id, add->name, "nobody can mez it");
	}

	// One slow on whom we fight.
	if (main.slowed_until <= p.now_ms && main.hp > 30 && Resisted(main, SpellUse::Slow) < GiveUp && !under_way(main.id, SpellUse::Slow)) {
		auto [who, spell] = free_with(SpellUse::Slow, [&](const BrainMember &m, const BrainSpell &s) { return m.CastsOn(main, s.range); });
		if (who)
			jobs[who->id] = CastJob(*spell, main.id, main.name, "it isn't slowed");
	}
}

void Brain::BuffInFight(const Picture &p, const BrainEnemy &main, std::map<uint16_t, Job> &jobs) const
{
	// From the gems only. On the tank, but for what makes blows harder: that's for everyone who fights hand to hand.
	if (!fit || main.hp <= 15)
		return;
	std::vector<const BrainMember *> targets;
	bool players_job = false;
	for (const BrainMember &m : p.members) {
		if (m.up && m.buffs_known)
			targets.push_back(&m);
		players_job |= !m.ours && m.able && RoleOf(m.class_id) == Role::Healer;
	}
	std::stable_sort(targets.begin(), targets.end(), [&](const BrainMember *a, const BrainMember *b) { return (a->id == m_tank) > (b->id == m_tank); });
	for (const BrainMember &caster : p.members) {
		if (!caster.Heals() || !caster.able || caster.casting || jobs.count(caster.id) != 0)
			continue;
		const BuffSpell *best = nullptr;
		const BrainMember *best_on = nullptr;
		std::string why;
		for (const BrainMember *on : targets)
			for (const BuffSpell &s : caster.buff_spells) {
				if ((s.kind != BuffKind::Regrowth && s.kind != BuffKind::Rune && s.kind != BuffKind::Battle) || s.gem < 0 || !s.ready || s.mana > caster.mana ||
					(best && best->kind == BuffKind::Regrowth) || !BuffFor(s.kind, on->class_id, on->id == m_tank) || on->level < s.least_level ||
					Distance(caster.at, on->at) > s.range * 0.8f || !caster.Reaches(on->at, s.range) || GivenUpOn(on->id, s.spell, p.now_ms))
					continue;
				if (const auto choice = caster.buff_choices.find(BuffKindName(s.kind)); choice != caster.buff_choices.end() && !choice->second)
					continue;
				if (LeavesItTo(p, caster, s.kind, *on, true))
					continue;
				const bool heals = s.kind == BuffKind::Regrowth;
				if (caster.ManaPercent() < (heals ? LowMana : FightBuffMana))
					continue;
				// It's to be used up: half of it at the least.
				if (heals && (players_job || on->hp * 100 >= on->max_hp * RegrowthBelow || on->damage_per_s * 12 < static_cast<float>(s.amount)))
					continue;
				if (s.kind == BuffKind::Rune && on->damage_per_s <= 0)
					continue;
				if (s.kind == BuffKind::Battle && main.hp < 40)
					continue;
				if (!heals && best)
					continue;
				if (std::any_of(p.members.begin(), p.members.end(), [&](const BrainMember &m) { return m.casting && m.cast_buff == s.kind && m.cast_target == on->id; }) ||
					std::any_of(jobs.begin(), jobs.end(), [&](const auto &job) { return job.second.use == SpellUse::Buff && job.second.target == on->id; }))
					continue;
				if (const BuffFit f = fit(*on, s, caster); !f.lands || f.have > 0)
					continue;
				best = &s;
				best_on = on;
				why = heals ? "they're at " + Percent(on->hp, on->max_hp) : "no " + std::string(BuffKindName(s.kind));
			}
		if (!best)
			continue;
		Job job;
		job.kind = Job::Kind::Cast;
		job.use = SpellUse::Buff;
		job.target = best_on->id;
		job.target_name = best_on->name;
		job.spell = best->spell;
		job.gem = best->gem;
		job.range = best->range;
		job.why = best->name + ", " + why;
		jobs[caster.id] = job;
	}
}

void Brain::CureCast(uint16_t target, int spell, bool went_off, uint64_t now_ms)
{
	m_cured.push_back({target, spell, went_off, now_ms});
}

void Brain::Cure(const Picture &p, bool fighting, std::map<uint16_t, Job> &jobs)
{
	if (!casts_to_cure)
		return;
	for (auto it = m_treatments.begin(); it != m_treatments.end();) { // those that are gone
		const BrainMember *on = Find(p.members, it->first.first);
		it = on && std::any_of(on->ailments.begin(), on->ailments.end(), [&](const Ailment &a) { return a.spell == it->first.second; }) ? std::next(it)
		                                                                                                                             : m_treatments.erase(it);
	}
	for (const Cast &cast : m_cured)
		if (const BrainMember *on = cast.went_off ? Find(p.members, cast.target) : nullptr)
			for (const Ailment &a : on->ailments)
				if (casts_to_cure(cast.spell, a) > 0) {
					Treatment &t = m_treatments[{on->id, a.spell}];
					++t.casts;
					t.ms = cast.ms;
				}
	m_cured.clear();

	// Whoever it hurts most first.
	struct Case
	{
		const BrainMember *on;
		const Ailment *ailment;
	};
	std::vector<Case> cases;
	for (const BrainMember &m : p.members) {
		if (!m.up)
			continue;
		for (const Ailment &a : m.ailments) {
			if (a.ticks >= 0 && a.ticks < 2)
				continue; // it's as good as over
			const int left = a.damage * (a.ticks < 0 ? 100 : a.ticks);
			if (fighting && !a.hinders && left * 10 < m.max_hp)
				continue;
			cases.push_back({&m, &a});
		}
	}
	std::stable_sort(cases.begin(), cases.end(), [&](const Case &a, const Case &b) {
		return std::make_tuple(a.ailment->damage, a.ailment->hinders, a.on->id == m_tank) > std::make_tuple(b.ailment->damage, b.ailment->hinders, b.on->id == m_tank);
	});
	std::set<uint16_t> seen_to; // one cure at a time: it may take off more than one thing
	for (const BrainMember &m : p.members)
		if (m.casting && m.cast_use == SpellUse::Cure)
			seen_to.insert(m.cast_target);
	for (const Case &c : cases) {
		auto treated = m_treatments.find({c.on->id, c.ailment->spell});
		if (seen_to.count(c.on->id) != 0 || (treated != m_treatments.end() && (treated->second.given_up || p.now_ms - treated->second.ms < CuredMs)))
			continue;
		const BrainMember *by = nullptr;
		const BrainSpell *with = nullptr;
		int needs = 0;
		for (const BrainMember &m : p.members) {
			if (!m.Heals() || !m.able || m.casting || jobs.count(m.id) != 0 || !m.Reaches(c.on->at, 100) || (fighting && m.ManaPercent() < LowMana))
				continue;
			for (const BrainSpell &s : m.cures) {
				if (s.mana > m.mana || (fighting && (s.gem < 0 || !s.ready)) || (s.gem < 0 && m.id != c.on->id && Distance(m.at, c.on->at) > s.range * 0.8f))
					continue;
				const int casts = casts_to_cure(s.spell, *c.ailment);
				if (casts <= 0)
					continue;
				// In a gem before the book, then the fewest casts, then the least mana.
				auto rank = [](const BrainSpell &spell, int n) { return std::make_tuple(spell.gem < 0, n, n * spell.mana); };
				if (!by || rank(s, casts) < rank(*with, needs)) {
					by = &m;
					with = &s;
					needs = casts;
				}
			}
		}
		if (!by)
			continue;
		if (treated != m_treatments.end() && treated->second.casts >= needs + 2) {
			treated->second.given_up = true;
			if (note)
				note("no cure for " + c.on->name + "'s " + c.ailment->name, "it's still there after " + std::to_string(treated->second.casts) + " casts");
			continue;
		}
		seen_to.insert(c.on->id);
		jobs[by->id] = CastJob(*with, c.on->id, c.on->name, "against " + c.ailment->name + (needs > 1 ? ", it takes " + std::to_string(needs) : ""));
	}
}

void Brain::RaiseCast(uint16_t corpse, bool went_off, uint64_t now_ms)
{
	Raising &r = m_raisings[corpse];
	r.failures += went_off ? 2 : 1;
	r.next_ms = now_ms + (went_off ? AnswerMs : 1000);
}

void Brain::Raise(const Picture &p, std::map<uint16_t, Job> &jobs)
{
	for (auto it = m_raisings.begin(); it != m_raisings.end();)
		it = Find(p.corpses, it->first) ? std::next(it) : m_raisings.erase(it);
	// Who can help with the others first, then the player; those who are here already after everyone who isn't.
	std::vector<const BrainCorpse *> corpses;
	for (const BrainCorpse &c : p.corpses)
		corpses.push_back(&c);
	std::stable_sort(corpses.begin(), corpses.end(), [](const BrainCorpse *a, const BrainCorpse *b) {
		auto rank = [](const BrainCorpse *c) { return (c->here ? 3 : 0) + (c->class_id != 0 && RoleOf(c->class_id) == Role::Healer ? 0 : c->players ? 1 : 2); };
		return rank(a) < rank(b);
	});
	for (const BrainCorpse *corpse : corpses) {
		Raising &r = m_raisings[corpse->id];
		if (r.failures >= 4) {
			if (r.next_ms != 0 && p.now_ms >= r.next_ms) {
				r.next_ms = 0;
				if (note)
					note("leaving " + corpse->name + "'s corpse", "nobody came of it");
			}
			continue;
		}
		if (!corpse->ready || p.now_ms < r.next_ms)
			continue;
		if (std::any_of(p.members.begin(), p.members.end(), [&](const BrainMember &m) { return m.casting && m.cast_use == SpellUse::Raise && m.cast_target == corpse->id; }))
			continue;
		const BrainMember *by = nullptr;
		for (const BrainMember &m : p.members)
			if (m.Heals() && m.able && !m.casting && !m.raises.empty() && jobs.count(m.id) == 0 && Distance(m.at, corpse->at) <= RaiseWalk &&
				m.Reaches(corpse->at, m.raises[0].range) &&
				(!by || m.raises[0].power > by->raises[0].power || (m.raises[0].power == by->raises[0].power && m.mana > by->mana)))
				by = &m;
		if (!by)
			continue;
		const BrainSpell &spell = by->raises[0];
		// Until it has the mana it rests, and buffs nobody.
		jobs[by->id] = by->mana >= spell.mana ? CastJob(spell, corpse->id, corpse->name, std::to_string(spell.power) + "% of the experience back") : Job();
	}
}

bool Brain::GivenUpOn(uint16_t target, int buff, uint64_t now_ms) const
{
	auto it = m_attempts.find({target, buff});
	return it != m_attempts.end() && (it->second.pending || it->second.given_up_until > now_ms);
}

void Brain::BuffCast(uint16_t target, int spell, bool went_off, uint64_t now_ms)
{
	Attempt &a = m_attempts[{target, spell}];
	a.ms = now_ms;
	a.pending = went_off;
	if (!went_off)
		++a.failures;
}

void Brain::TopUp(uint16_t caster, uint64_t now_ms)
{
	m_top_up[caster] = now_ms + TopUpMs;
	for (auto &[key, attempt] : m_attempts) // the player's asked: all worth another try
		attempt.given_up_until = 0;
}

void Brain::SeeBuffsLand(const Picture &p)
{
	for (auto it = m_attempts.begin(); it != m_attempts.end();) {
		Attempt &a = it->second;
		const BrainMember *on = Find(p.members, it->first.first);
		if (!on) {
			it = m_attempts.erase(it);
			continue;
		}
		if (a.pending && p.now_ms - a.ms >= ShowsMs) {
			a.pending = false;
			const bool pet = on->pet != 0 && std::any_of(on->buff_spells.begin(), on->buff_spells.end(), [&](const BuffSpell &s) {
				return s.kind == BuffKind::Pet && s.spell == it->first.second;
			});
			if (pet || std::any_of(std::begin(on->buffs), std::end(on->buffs), [&](const ZoneBuff &b) { return b.type != 0 && b.spell == it->first.second; })) {
				it = m_attempts.erase(it);
				continue;
			}
			a.failures += 2;
		}
		if (a.failures >= 4) {
			a.failures = 0;
			a.given_up_until = p.now_ms + GiveUpBuffMs;
			std::string name = "a buff";
			for (const BrainMember &m : p.members)
				for (const BuffSpell &s : m.buff_spells)
					if (s.spell == it->first.second)
						name = s.name;
			if (note)
				note("no " + name + " for " + on->name, "it didn't take; trying again in 5 minutes");
		}
		++it;
	}
}

bool Brain::LeavesItTo(const Picture &p, const BrainMember &caster, BuffKind kind, const BrainMember &on, bool fighting)
{
	auto told = [&](const BrainMember &m) {
		auto it = m.buff_choices.find(BuffKindName(kind));
		return it != m.buff_choices.end() && it->second;
	};
	return !told(caster) && std::any_of(p.members.begin(), p.members.end(), [&](const BrainMember &m) {
		return m.id != caster.id && told(m) && m.Heals() && m.able && std::any_of(m.buff_spells.begin(), m.buff_spells.end(), [&](const BuffSpell &s) {
			return s.kind == kind && !s.self && on.level >= s.least_level && Distance(m.at, on.at) <= s.range * 0.8f &&
				(!s.group || &m == &on || m.group.count(on.name) != 0) && (!fighting || (s.gem >= 0 && s.ready));
		});
	});
}

void Brain::Buff(const Picture &p, std::map<uint16_t, Job> &jobs)
{
	struct Offer
	{
		const BuffSpell *spell;
		const BrainMember *on;
		std::string why;
		int order; // whose turn it is
	};
	std::map<uint16_t, std::vector<Offer>> offers; // by caster

	std::vector<const BrainMember *> targets, casters;
	for (const BrainMember &m : p.members) {
		if (m.up && m.buffs_known)
			targets.push_back(&m);
		if (m.Heals() && m.able) // the permissive too
			casters.push_back(&m);
	}
	// The tank, the player, then the others.
	std::stable_sort(targets.begin(), targets.end(), [&](const BrainMember *a, const BrainMember *b) {
		auto rank = [&](const BrainMember *m) { return m->id == m_tank ? 0 : !m->ours ? 1 : 2; };
		return rank(a) < rank(b);
	});
	// "" when they've no need of it from them, else why.
	auto need = [&](const BrainMember &on, const BuffSpell &s, const BrainMember &caster) -> std::string {
		// The player's choice for this caster first: never, or always, before anyone else does (and resists and runes for
		// everyone, not only when they're called for).
		const auto choice = caster.buff_choices.find(BuffKindName(s.kind));
		const bool always = choice != caster.buff_choices.end() && choice->second;
		if ((choice != caster.buff_choices.end() && !always) || on.level < s.least_level || LeavesItTo(p, caster, s.kind, on, false))
			return {};
		// Resists only against what's cast here, and one by one only for the tank.
		const bool meant = IsResist(s.kind) ? p.thrown[static_cast<size_t>(s.kind) - static_cast<size_t>(BuffKind::ResistMagic)] && (s.group || on.id == m_tank)
		                                    : BuffFor(s.kind, on.class_id, on.id == m_tank);
		if (!meant && !(always && (IsResist(s.kind) || s.kind == BuffKind::Rune)))
			return {};
		if (GivenUpOn(s.group ? caster.id : on.id, s.spell, p.now_ms))
			return {};
		if (s.kind == BuffKind::Pet)
			return on.pet == 0 ? "I have none" : "";
		const BuffFit f = fit(on, s, caster);
		if (!f.lands)
			return {};
		if (f.have == 0)
			return "no " + std::string(BuffKindName(s.kind));
		if (s.amount * 5 > f.have * 6)
			return "better than what's there";
		if (f.left < 0)
			return {};
		if (f.left <= std::min(RenewTicks, s.ticks / 4))
			return "it's wearing off";
		return f.same && m_top_up.count(caster.id) != 0 && f.left * 4 < s.ticks * 3 ? "topping up" : "";
	};
	auto in_reach = [](const BrainMember &caster, const BrainMember &on, const BuffSpell &s) {
		return caster.id == on.id || Distance(caster.at, on.at) <= s.range * 0.8f;
	};
	auto under_way = [&](const BrainMember &on, BuffKind kind) {
		return std::any_of(p.members.begin(), p.members.end(), [&](const BrainMember &m) {
			return m.casting && m.cast_buff == kind && (m.cast_target == on.id || (m.cast_group && (m.id == on.id || m.group.count(on.name) != 0)));
		});
	};

	std::set<std::pair<uint16_t, BuffKind>> covered;
	// One cast for the group, when three or more need it and it isn't much worse than one for each.
	for (const BrainMember *caster : casters)
		for (const BuffSpell &s : caster->buff_spells) {
			if (!s.group || ForAFight(s.kind))
				continue;
			std::vector<const BrainMember *> on;
			int best_single = 0;
			for (const BrainMember *t : targets) {
				if ((t != caster && caster->group.count(t->name) == 0) || !in_reach(*caster, *t, s) || covered.count({t->id, s.kind}) != 0 ||
					under_way(*t, s.kind) || need(*t, s, *caster).empty())
					continue;
				on.push_back(t);
				for (const BrainMember *c : casters)
					for (const BuffSpell &o : c->buff_spells)
						if (auto told = c->buff_choices.find(BuffKindName(o.kind)); o.kind == s.kind && !o.group && !o.self && t->level >= o.least_level &&
							(told == c->buff_choices.end() || told->second) && !LeavesItTo(p, *c, o.kind, *t, false))
							best_single = std::max(best_single, o.amount);
			}
			if (on.size() < 3 || s.amount * 6 < best_single * 5)
				continue;
			for (const BrainMember *t : on)
				covered.insert({t->id, s.kind});
			offers[caster->id].push_back({&s, caster, std::to_string(on.size()) + " of us need it", 0});
		}
	// Then one by one, each from whoever does it best.
	int order = 0;
	for (const BrainMember *t : targets) {
		++order;
		for (BuffKind kind = BuffKind::Pet; kind <= LastQuietKind; kind = static_cast<BuffKind>(static_cast<int>(kind) + 1)) {
			if (covered.count({t->id, kind}) != 0 || under_way(*t, kind))
				continue;
			const BrainMember *by = nullptr;
			const BuffSpell *best = nullptr;
			std::string why;
			for (const BrainMember *c : casters)
				for (const BuffSpell &s : c->buff_spells) {
					if (s.kind != kind || s.group || (s.self && c != t) || !in_reach(*c, *t, s))
						continue;
					// Of two as good, whoever has less to do.
					if (best && (s.amount < best->amount || (s.amount == best->amount && offers[c->id].size() >= offers[by->id].size())))
						continue;
					if (std::string reason = need(*t, s, *c); !reason.empty()) {
						by = c;
						best = &s;
						why = reason;
					}
				}
			if (by)
				offers[by->id].push_back({best, t, why, order});
		}
	}

	for (const BrainMember *caster : casters) {
		if (caster->casting || jobs.count(caster->id) != 0)
			continue;
		const std::vector<Offer> &mine = offers[caster->id];
		if (mine.empty()) {
			m_top_up.erase(caster->id);
			continue;
		}
		// What's in the gems first, for everyone, so that one is changed as seldom as can be.
		auto rank = [](const Offer &o) { return std::make_tuple(o.spell->gem < 0 ? 2 : o.spell->ready ? 0 : 1, o.spell->kind, o.order); };
		const Offer &next = *std::min_element(mine.begin(), mine.end(), [&](const Offer &a, const Offer &b) { return rank(a) < rank(b); });
		// It rests until it has the mana, and some left for a fight; or all it can have.
		const int keep = m_top_up.count(caster->id) != 0 ? 10 : BuffReserve;
		if (caster->mana < next.spell->mana ||
			((caster->mana - next.spell->mana) * 100 < caster->max_mana * keep && caster->ManaPercent() < 98))
			continue;
		Job job;
		job.kind = Job::Kind::Cast;
		job.use = SpellUse::Buff;
		job.target = next.on->id;
		job.target_name = next.on->name;
		job.spell = next.spell->spell;
		job.gem = next.spell->gem;
		job.range = next.spell->range;
		job.why = next.spell->name + ", " + next.why;
		jobs[caster->id] = job;
	}
}

std::map<uint16_t, Job> Brain::Decide(const Picture &all)
{
	std::map<uint16_t, Job> jobs;
	auto say = [&](const std::string &what, const std::string &why) {
		if (note)
			note(what, why);
	};

	// Those the player has run from aren't our fight, unless they came along.
	Picture p = all;
	const BrainMember *player = nullptr;
	for (const BrainMember &m : p.members)
		if (!m.ours)
			player = &m;
	if (player)
		p.enemies.erase(std::remove_if(p.enemies.begin(), p.enemies.end(), [&](const BrainEnemy &e) {
			bool after_us = e.hitting_ms != 0 && p.now_ms - e.hitting_ms < 4000;
			return !after_us && Distance(e.at, player->at) > TooFar;
		}), p.enemies.end());

	const BrainMember *tank = PickTank(p);
	if (uint16_t id = tank ? tank->id : 0; id != m_tank) {
		m_tank = id;
		say(tank ? tank->name + " tanks" : "nobody can tank",
			!tank ? "there's no one who fights hand to hand" : RoleOf(tank->class_id) != Role::Tank ? "nobody here is made for it" : tank->ours ? "the best of who's here" : "the player's class does");
	}
	Heal(p, jobs);
	for (const BrainMember &m : p.members) {
		if (RoleOf(m.class_id) != Role::Healer || !m.Heals() || !m.up)
			continue;
		if (m.ManaPercent() < LowMana && m_low.insert(m.id).second)
			say(m.name + " is low on mana", std::to_string(m.ManaPercent()) + "% left");
		else if (m.ManaPercent() > FineMana && m_low.erase(m.id) != 0)
			say(m.name + " has mana again", std::to_string(m.ManaPercent()) + "%");
	}

	for (auto it = m_begun.begin(); it != m_begun.end();)
		it = Find(p.enemies, *it) ? std::next(it) : m_begun.erase(it);
	std::map<uint16_t, uint16_t> pets; // whose is to fight whom
	const BrainEnemy *main = PickMain(p);
	if (uint16_t id = main ? main->id : 0; id != m_main) {
		m_main = id;
		if (main)
			say("fighting " + main->name, main->by_player_ms != 0 && p.now_ms - main->by_player_ms <= PlayersMs ? "the player's on it"
				: main->mezzed_until > p.now_ms ? "the rest are done, and it wakes next" : std::to_string(p.enemies.size()) + " to fight");
		else
			say("the fight's over", "nothing left on us");
	}
	if (main) {
		// Something's loose: the tank takes it off whoever is worst off.
		if (tank && tank->ours && tank->taunt_ready && !tank->casting && !jobs.count(tank->id)) {
			const BrainEnemy *loose = nullptr;
			const BrainMember *victim = nullptr;
			for (const BrainEnemy &e : p.enemies) {
				const BrainMember *on = Find(p.members, e.hitting);
				if (!on || on == tank || e.mezzed_until > p.now_ms || p.now_ms - e.hitting_ms > 4000 || !tank->Reaches(e.at))
					continue;
				if (!loose || on->hp * victim->max_hp < victim->hp * on->max_hp) {
					loose = &e;
					victim = on;
				}
			}
			if (loose) {
				Job job;
				job.kind = Job::Kind::Taunt;
				job.target = loose->id;
				job.target_name = loose->name;
				job.why = "it's on " + victim->name;
				jobs[tank->id] = job;
			}
		}
		Control(p, *main, jobs);
		Cure(p, true, jobs);
		BuffInFight(p, *main, jobs);

		// Damage waits for the tank, but not for ever.
		const bool main_held = m_begun.count(main->id) != 0 || !tank || (main->hitting == tank->id && p.now_ms - main->hitting_since >= SettledMs) ||
			(main->hitting != tank->id && p.now_ms - main->first_ms > PickUpMs) || main->hp <= WellBegun;
		if (main_held)
			m_begun.insert(main->id);
		// One that stays where it is, away from the fight, sees to what comes to it.
		auto come_to = [&](const BrainMember &m) {
			const BrainEnemy *foe = nullptr;
			for (const BrainEnemy &e : p.enemies)
				if (e.mezzed_until <= p.now_ms && m.Reaches(e.at) && (!foe || (e.hitting == m.id && foe->hitting != m.id)))
					foe = &e;
			return foe;
		};
		for (const BrainMember &m : p.members) {
			if (!m.ours || m.pet == 0 || !m.up || !m.Fights())
				continue;
			const BrainEnemy *foe = m.Reaches(main->at, PetRange) ? (main_held ? main : nullptr) : come_to(m);
			if (foe && foe->mezzed_until <= p.now_ms)
				pets[m.id] = foe->id;
		}
		for (const BrainMember &m : p.members) {
			if (!m.ours || !m.Fights() || !m.able || m.casting || jobs.count(m.id))
				continue;
			const Role role = RoleOf(m.class_id);
			const BrainEnemy *foe = main;
			bool alone = false;
			float range = 0;
			for (const BrainSpell &s : m.spells)
				if ((s.use == SpellUse::Nuke || s.use == SpellUse::Dot) && role != Role::Tank)
					range = std::max(range, s.range);
			if (!m.Reaches(main->at, main->id == m.blind ? 0 : range)) {
				foe = come_to(m);
				if (!foe)
					continue;
				alone = true;
			}
			const bool held = alone || main_held;
			// Nukes: the most damage for the mana. Not from whoever it's on, nor for its last breath.
			const bool just_lost = foe->before == m.id && p.now_ms - foe->hitting_since < SettledMs; // taunted off us: let it settle
			if (held && !just_lost && role != Role::Tank && foe->id != m.blind && foe->hp > 8 && (foe->hitting != m.id || !tank || alone)) {
				const BrainSpell *best = nullptr;
				// A tap heals too, which is worth as much again to one that's hurt.
				auto worth = [&](const BrainSpell &s) { return s.taps && m.hp * 100 < m.max_hp * Hurt ? s.power * 2 : s.power; };
				int most = 0; // little ones, when that's all it has mana for, only keep it from resting
				for (const BrainSpell &s : m.spells)
					if (s.use == SpellUse::Nuke)
						most = std::max(most, s.power);
				// What's on it from us, and on its way.
				std::vector<EnemyDot> dots = foe->dots;
				for (const BrainMember &other : p.members)
					if (other.casting && other.cast_use == SpellUse::Dot && other.cast_target == foe->id)
						dots.push_back({other.cast_spell, other.id, 0});
				for (const auto &[id, job] : jobs)
					if (job.kind == Job::Kind::Cast && job.use == SpellUse::Dot && job.target == foe->id)
						dots.push_back({job.spell, id, 0});
				const float left = foe->SecondsLeft();
				// How much of a damage over time it'll live to take; 0 when that isn't half of it, or it's no use.
				auto dot_ticks = [&](const BrainSpell &s) {
					const int ticks = std::min(static_cast<int>((left - static_cast<float>(s.cast_ms) / 1000) / 6), s.ticks);
					auto resisted = foe->resisted_dots.find(s.spell);
					if (ticks <= 0 || ticks * 2 < s.ticks || (resisted != foe->resisted_dots.end() && resisted->second >= GiveUp))
						return 0;
					if (stacks ? !stacks(dots, s.spell, m.id)
					           : std::any_of(dots.begin(), dots.end(), [&](const EnemyDot &d) { return d.spell == s.spell && d.caster == m.id; }))
						return 0;
					return ticks;
				};
				int best_worth = 0;
				for (const BrainSpell &s : m.spells) {
					if ((s.use != SpellUse::Nuke && s.use != SpellUse::Dot) || !s.ready || (m.mana - s.mana) * 100 < m.max_mana * NukeReserve(m.class_id) ||
						(s.use == SpellUse::Nuke && s.power * 3 < most))
						continue;
					const int does = s.use == SpellUse::Dot ? s.power * dot_ticks(s) : worth(s);
					if (does > 0 && (!best || does * std::max(best->mana, 1) > best_worth * std::max(s.mana, 1))) {
						best = &s;
						best_worth = does;
					}
				}
				if (best) {
					jobs[m.id] = CastJob(*best, foe->id, foe->name, "it's at " + std::to_string(foe->hp) + "%, " +
						(best->use == SpellUse::Dot ? "with about " + std::to_string(static_cast<int>(left)) + " s left, " : "") + "my mana " +
						std::to_string(m.ManaPercent()) + "%");
					continue;
				}
			}
			bool fights = role == Role::Tank || role == Role::Melee;
			if (role == Role::Healer) // with only the player to help, every blow counts
				fights = p.members.size() <= 2 && m.ManaPercent() >= HealerMelee;
			if (!fights || (!held && tank != &m) || !m.Reaches(foe->at))
				continue;
			Job job;
			job.kind = Job::Kind::Attack;
			job.target = foe->id;
			job.target_name = foe->name;
			// Not the tank, nor whoever it's on: it would only turn with them.
			job.behind = tank != &m && foe->hitting != m.id;
			job.why = alone ? "it's come to where I stay" : tank == &m ? "I'm the tank" : tank ? tank->name + " has it" : "nobody tanks";
			jobs[m.id] = job;
		}
	}
	if (player && (m_player_moved_ms == 0 || Distance(player->at, m_player_at) > 1)) {
		m_player_at = player->at;
		m_player_moved_ms = p.now_ms;
	}
	for (auto it = m_top_up.begin(); it != m_top_up.end();)
		it = it->second <= p.now_ms ? m_top_up.erase(it) : std::next(it);
	SeeBuffsLand(p);
	if (!main && p.enemies.empty()) {
		Cure(p, false, jobs);
		Raise(p, jobs);
	}
	if (fit && !main && p.enemies.empty() && (!player || p.now_ms - m_player_moved_ms >= StandsMs))
		Buff(p, jobs);
	for (const BrainMember &m : p.members) {
		if (!m.ours)
			continue;
		Job &job = jobs[m.id];
		job.fighting = main != nullptr;
		job.pet_on = pets.count(m.id) != 0 ? pets[m.id] : uint16_t(0);
		job.pet_taunts = !tank || RoleOf(tank->class_id) != Role::Tank; // nobody's made for it: better the pet than us
		if (main && m.Fights() && job.kind == Job::Kind::None)
			job.watch = main->id;
		for (const BrainEnemy &e : p.enemies)
			job.hunted |= e.hitting == m.id && e.mezzed_until <= p.now_ms && p.now_ms - e.hitting_ms < 4000;
	}
	return jobs;
}
