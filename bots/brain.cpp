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
		if ((cast.flags & 4) == 0 || !spell || spell->good_effect)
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
				e.mezzed_until = until;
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
		break;
	case Type::SpawnRemoved:
		m_enemies.erase(event.id);
		break;
	default:
		break;
	}
}

void ZoneWatch::WentOff(uint16_t target, SpellUse use, uint64_t now_ms)
{
	m_shots.push_back({target, use, now_ms});
}

std::vector<BrainEnemy> ZoneWatch::Enemies(const std::vector<const ZoneSession *> &zones, uint64_t now_ms)
{
	for (auto shot = m_shots.begin(); shot != m_shots.end();) {
		if (now_ms - shot->ms < 1000) {
			++shot;
			continue;
		}
		if (auto it = m_enemies.find(shot->target); it != m_enemies.end()) {
			auto landed = it->second.landed.find(shot->use);
			if (landed == it->second.landed.end() || landed->second + 2000 < shot->ms)
				++it->second.resisted[shot->use];
		}
		shot = m_shots.erase(shot);
	}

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
			it = m_enemies.erase(it);
			continue;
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
		if (Resisted(*add, SpellUse::Mez) < GiveUp && !under_way(add->id, SpellUse::Mez)) {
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
	auto attempt = [&](uint16_t on, int spell) -> const Attempt * {
		auto it = m_attempts.find({on, spell});
		return it != m_attempts.end() ? &it->second : nullptr;
	};
	// "" when they've no need of it from them, else why.
	auto need = [&](const BrainMember &on, const BuffSpell &s, const BrainMember &caster) -> std::string {
		if (!BuffFor(s.kind, on.class_id, on.id == m_tank) || on.level < s.least_level)
			return {};
		if (const Attempt *a = attempt(s.group ? caster.id : on.id, s.spell); a && (a->pending || a->given_up_until > p.now_ms))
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
			if (!s.group)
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
						if (o.kind == s.kind && !o.group && !o.self && t->level >= o.least_level)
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
		for (BuffKind kind = BuffKind::Pet; kind <= BuffKind::Speed; kind = static_cast<BuffKind>(static_cast<int>(kind) + 1)) {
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
				if (s.use == SpellUse::Nuke && role != Role::Tank)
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
				for (const BrainSpell &s : m.spells)
					if (s.use == SpellUse::Nuke && s.ready && s.power * 3 >= most && (m.mana - s.mana) * 100 >= m.max_mana * NukeReserve(m.class_id) &&
						(!best || worth(s) * std::max(best->mana, 1) > worth(*best) * std::max(s.mana, 1)))
						best = &s;
				if (best) {
					jobs[m.id] = CastJob(*best, foe->id, foe->name, "it's at " + std::to_string(foe->hp) + "%, my mana " +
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
