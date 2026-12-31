#include "bot.h"

#include "chat_text.h"
#include "curing.h"
#include "inventory.h"
#include "opcodes.h"
#include "skills.h"
#include "spell_file.h"
#include "strikes.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

namespace
{
	constexpr float RestSlack = 14; // more that the leader may stray before one that rests gets up
	constexpr float RunSpeed = 0.7f;                   // a player's, each 50 ms
	constexpr float MeleeReach = 10;
	constexpr float OnTrail = 8; // this near the way the leader walked, we walk it too
	constexpr uint64_t TauntMs = 6200;                 // its reuse
	constexpr int TauntSkill = 73;
	constexpr uint64_t ComingMs = 4000; // one on the move may come into sight by itself
	constexpr uint64_t BlindMs = 15000; // before another try at one we couldn't get to see
	constexpr float LookWalk = 150;     // the most we walk to see one
	constexpr uint64_t HitWindowMs = 6000;             // damage per second is measured over this
	constexpr uint8_t Standing = 100, Sitting = 110;

	Place PlaceOf(const ZoneSpawn &spawn) { return {spawn.x, spawn.y, spawn.z}; }

	// Where an item would go in the bags as they are, or -1.
	int16_t PlaceFor(const std::map<int16_t, ZoneItem> &items, const ZoneItem &item)
	{
		if (Inventory::Stacks(item))
			for (const auto &[slot, there] : items)
				if (((slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral) || (slot >= 250 && slot <= 329)) && there.id == item.id &&
					there.charges + item.charges <= Inventory::MaxStack)
					return slot;
		std::vector<int16_t> free;
		for (int16_t slot = Inventory::FirstGeneral; slot <= Inventory::LastGeneral; ++slot) {
			auto it = items.find(slot);
			if (it == items.end())
				free.push_back(slot);
			else if (it->second.item_class == 1 && Inventory::BagRefusal(item, it->second) == 0)
				for (int n = 0; n < it->second.bag_slots; ++n)
					if (!items.count(Inventory::BagSlot(slot, n)))
						free.insert(free.begin(), Inventory::BagSlot(slot, n)); // a bag's before one a bag could go in
		}
		return free.empty() ? int16_t(-1) : free.front();
	}

	// For one of us, not at an enemy.
	bool Friendly(SpellUse use)
	{
		return use == SpellUse::Heal || use == SpellUse::Buff || use == SpellUse::Cure || use == SpellUse::Raise;
	}

	// The zone takes a spell for just cast as it's memorized (Client::MemSpell), in whole seconds, and looks as a cast ends.
	uint64_t ReadyOnceMemorized(const SpellInfo &spell, uint64_t now_ms)
	{
		return now_ms + static_cast<uint64_t>(std::max(5000, static_cast<int>(spell.recast_ms) - static_cast<int>(spell.cast_ms) + 1500));
	}

	bool WisdomCaster(int class_id)
	{
		return class_id == 2 || class_id == 3 || class_id == 4 || class_id == 6 || class_id == 10 || class_id == 15;
	}
}

int GuessMaxHp(int class_id, int level)
{
	int each = class_id == 1 ? 25 : class_id == 3 || class_id == 5 ? 22 : class_id >= 11 && class_id <= 14 ? 12
	           : class_id == 2 || class_id == 6 || class_id == 10 ? 15 : 19;
	return std::max(20, level * each * 4 / 3);
}

Bot::Bot(BotAccount account, const SpellFile *spells, BotConnection::Log log)
	: m_connection(std::move(account), spells, log), m_spells(spells), m_log(log)
{
	m_kept.hired = true;
}

void Bot::Do(const std::string &what, const std::string &why)
{
	if (what == m_doing)
		return;
	m_doing = what;
	m_log(why.empty() ? what : what + ": " + why);
	if (on_doing)
		on_doing(what, why);
}

void Bot::Camp()
{
	if (m_connection.InZone()) {
		SetAttacking(false);
		Sit();
	}
	m_connection.Camp();
}

// ---- What the zone tells us

void Bot::Pump(uint64_t now_ms, bool may_login, const PartyView &party)
{
	m_events.clear();
	m_connection.Pump(now_ms, may_login, m_events);
	if (m_connection.GetState() == BotConnection::State::LoggingIn) { // from the start: the zone says what's left of them
		m_kept.group_leader.clear();
		m_kept.raid = RaidState();
	}
	for (const ZoneSession::Event &event : m_events)
		Handle(event, now_ms, party);
}

void Bot::EnterZone(uint64_t now_ms)
{
	ZoneSession &zone = m_connection.Zone();
	m_buffs.Attach(zone, m_spells, nullptr, [](const std::string &, int) {});
	m_buffs.Reset(now_ms);
	m_kept.target = m_kept.toggle_target = 0;
	m_home = m_dead;
	if (!m_following_out)
		m_with.clear();
	m_following_out = false;
	if (m_come_if_made && m_connection.Made())
		Come();
	m_come_if_made = false;
	m_post = Here();
	Settle(now_ms);
	m_recovery.step_ms = now_ms; // Find's wait for the corpse from here
}

void Bot::SetOrders(const BotOrders &orders)
{
	if (orders.stay && !m_orders.stay && m_connection.InZone())
		m_post = Here();
	if (orders.stance != m_orders.stance)
		m_job.kind = Job::Kind::None; // the brain has another for us soon
	m_orders = orders;
}

void Bot::Settle(uint64_t now_ms)
{
	m_connection.Zone().current_buffs = [this](ZoneBuff *slots) {
		for (int i = 0; i < Buffs::Slots; ++i)
			slots[i] = m_buffs.Slot(i);
	};
	m_trail.Clear();
	m_leader.Clear();
	m_routes = nullptr;
	m_route.Clear();
	m_walk = Walker();
	m_hits.clear();
	m_cast = Cast();
	std::fill(std::begin(m_gem_ready_ms), std::end(m_gem_ready_ms), uint64_t(0));
	m_next_cast_ms = now_ms + 2000;
	m_next_memorize_ms = now_ms + 2000;
	m_enemy = m_targeted = 0;
	m_job = Job();
	m_went_off.reset();
	m_attacking = m_following = m_moving = m_dead = m_frozen = false;
	m_helpless_until_ms = 0;
	m_step_ms = m_stopped_ms = now_ms;
	m_leader_seen_ms = 0;
	m_next_who_ms = now_ms + 5000;
	m_next_zone_ms = 0;
	m_zone_refusals = 0;
	m_failed_casts = 0;
	m_sight = Sighting();
	m_blind = 0;
	m_flank.Clear();
	m_strike = m_strikes_lost = 0;
	m_strike_ms = m_mend_ms = 0;
	m_scribing = m_scribe_tries = 0;
	m_asked = Crossing();
	m_accept_ms = m_raid_accept_ms = 0;
	m_trade_with = m_pet = m_pet_on = 0;
	m_pet_told_ms = 0;
	m_pet_taunts.reset();
	m_doing.clear();
	// The zone hears where we are from the start.
	Stop(now_ms);
}

// ---- A switch

std::string Bot::CantSwitch() const
{
	if (!m_connection.InZone() || m_connection.Zone().GetState() != ZoneSession::State::InZone)
		return Name() + " isn't in a zone just now (" + BotConnection::StateName(m_connection.GetState()) + ").";
	if (m_dead)
		return Name() + " is dead.";
	return {};
}

CharacterState Bot::Save(uint64_t now_ms) const
{
	const ZoneSession &zone = m_connection.Zone();
	CharacterState state = m_kept;
	state.buffs = m_buffs.Save();
	// The cast, as SpellCast has it from asking for it to the zone's last word (OP_ManaChange).
	state.cast = SpellCast::State();
	state.cast.ability_ms = m_kept.cast.ability_ms;
	std::copy(std::begin(m_gem_ready_ms), std::end(m_gem_ready_ms), state.cast.recast_ms);
	state.cast.fizzle_ms = m_next_cast_ms;
	if (m_cast.spell != 0) {
		const SpellInfo *spell = m_spells->Find(m_cast.spell);
		state.cast.spell = m_cast.spell;
		state.cast.cast_ms = m_cast.began || !spell ? static_cast<int>(m_cast.ends_ms - std::min(m_cast.asked_ms, m_cast.ends_ms))
		                                            : spell->cast_ms;
		state.cast.timeout = m_cast.began ? m_cast.ends_ms : m_cast.asked_ms + static_cast<uint64_t>(state.cast.cast_ms);
		state.cast.waiting = state.cast.casts = 1;
		if (m_cast.went_off) {
			state.cast.gem = SpellCast::GoneOffGem;
			state.cast.fizzle_ms = now_ms + static_cast<uint64_t>(spell ? spell->recovery_ms : 1500);
		}
		else {
			state.cast.gem = m_cast.gem;
			state.cast.fizzle_ms = m_cast.asked_ms + SpellCast::AnswerWaitMs;
			if (m_cast.gem >= 0 && m_cast.gem < ZoneProfile::Gems)
				state.cast.recast_ms[m_cast.gem] = state.cast.fizzle_ms;
		}
	}
	state.abilities.combat_last_ms = m_strike_ms;
	state.abilities.combat_reuse_ms = m_strike_reuse_ms;
	state.abilities.mend_ready_ms = m_mend_ready_ms;
	if (now_ms < m_mend_ready_ms) {
		state.abilities.available[Strikes::Mend] = false;
		state.abilities.last_use[Strikes::Mend] = m_mend_ready_ms - Skills::Get(Strikes::Mend).reuse_ms;
	}
	state.attack = state.attack_sent = m_attacking;
	// Ours, or else whom the player had when they left.
	state.target = m_enemy != 0 ? m_enemy : m_cast.target != 0 ? m_cast.target : m_kept.target;
	state.attack_timer_ms = state.secondary_timer_ms = now_ms;
	state.frozen = m_frozen;
	state.frozen_silent = m_frozen && m_kept.frozen_silent;
	state.stunned = !m_frozen && now_ms < m_helpless_until_ms;
	state.stun_until_ms = state.stunned ? m_helpless_until_ms : 0;
	state.knocked_out = zone.MaxHp() > 0 && BotConnection::CurrentHp(zone) < 1;
	if (zone.Self().stance == Sitting)
		state.sat_ms = m_stopped_ms;
	state.hunger_ms = m_eat_ms;
	return state;
}

void Bot::TakeOver(CharacterState state, uint64_t now_ms)
{
	ZoneSession &zone = m_connection.Zone();
	m_kept = std::move(state);
	m_dead = m_home = false;
	m_recovery = Recovery(); // the player loots it, if they want to
	m_buffs.Attach(zone, m_spells, nullptr, [](const std::string &, int) {});
	m_buffs.Restore(m_kept.buffs);
	Settle(now_ms);
	const SpellCast::State &cast = m_kept.cast;
	std::copy(std::begin(cast.recast_ms), std::end(cast.recast_ms), m_gem_ready_ms);
	m_next_cast_ms = std::max(cast.fizzle_ms, now_ms);
	if (cast.spell > 0) {
		m_cast.spell = cast.spell;
		const SpellInfo *spell = m_spells->Find(cast.spell);
		m_cast.use = spell ? UseOf(*spell, zone.Profile().level) : SpellUse::None;
		m_cast.gem = cast.gem;
		m_cast.target = m_kept.target;
		m_cast.began = m_cast.players = true;
		m_cast.went_off = cast.gem == SpellCast::GoneOffGem;
		m_cast.asked_ms = now_ms;
		m_cast.ends_ms = std::max(cast.timeout, now_ms);
	}
	m_eat_ms = m_kept.hunger_ms;
	m_strike_ms = m_kept.abilities.combat_last_ms;
	m_strike_reuse_ms = m_kept.abilities.combat_reuse_ms;
	m_strike_ready_ms = m_strike_ms + Hastened(m_strike_reuse_ms);
	m_mend_ready_ms = m_kept.abilities.mend_ready_ms;
	m_pet = OurPet(); // it may have been told anything
	m_frozen = m_kept.frozen;
	m_helpless_until_ms = m_kept.stunned ? m_kept.stun_until_ms : 0;
	zone.SetUpdateMode(m_frozen ? ZoneSession::UpdateMode::Frozen : ZoneSession::UpdateMode::Normal);
	zone.SetSteeredMovement(0, {});
	// The zone holds back the blows and spells the player's chat filters hide, and we fight by those: all
	// shown. ChatFilters::Packet's 17 ints; from guild chat to being missed (5 to 14) 1 shows, else 0.
	std::vector<uint8_t> filters(17 * 4);
	for (size_t i = 5; i <= 14; ++i)
		filters[i * 4] = 1;
	zone.SetServerFilters(filters);
	// Their fight is ours now.
	m_attacking = m_kept.attack_sent;
	auto enemy = zone.Spawns().find(m_kept.target);
	if (m_attacking && enemy != zone.Spawns().end() && enemy->second.npc == 1) {
		m_enemy = m_targeted = m_kept.target;
		m_job.kind = Job::Kind::Attack; // until the brain says
		m_job.target = m_enemy;
		m_job.fighting = true;
	}
	else
		SetAttacking(false);
	if (!m_kept.rez_request.empty()) {
		m_log("accepting a resurrection");
		zone.RezzAnswer(m_kept.rez_request, true);
		m_rez_request = std::exchange(m_kept.rez_request, {});
	}
}

void Bot::SwapCharacter(ZoneSession &zone, CharacterState &state, uint64_t now_ms)
{
	if (m_trade_with != 0) {
		m_connection.Zone().CancelTrade(m_trade_with);
		EndTrade();
	}
	if (m_accept_ms != 0) // an invitation we were about to take
		m_connection.Zone().GroupFollow(m_inviter);
	if (m_raid_accept_ms != 0)
		JoinRaid();
	CharacterState ours = Save(now_ms);
	std::string was = Name();
	m_connection.SwapCharacter(zone, state);
	// The account's halves are swapped; ours goes back with them.
	std::swap(ours.user, state.user);
	std::swap(ours.password, state.password);
	std::swap(ours.login, state.login);
	std::swap(ours, state);
	m_log("the player has " + was + " now, and I have " + Name());
	m_come = m_come_if_made = m_following_out = false;
	m_sync_ms = 0;
	m_with.clear();
	m_post = Here();
	TakeOver(std::move(ours), now_ms);
}

void Bot::Handle(const ZoneSession::Event &event, uint64_t now_ms, const PartyView &party)
{
	using Type = ZoneSession::Event::Type;
	// The zone's gone when the connection was lost or left in this pump; then there's nothing to answer.
	if (!m_connection.InZone())
		return;
	ZoneSession &zone = m_connection.Zone();
	const uint16_t me = zone.MySpawnId();
	switch (event.type) {
	case Type::InZone:
		EnterZone(now_ms);
		break;
	case Type::SpellAction:
	case Type::BuffChanged:
		m_buffs.ZoneEvent(event);
		break;
	case Type::CastBegan:
		if (event.cast.caster == me && m_cast.spell != 0) {
			if (!m_cast.began)
				m_record.answer_ms.push_back(static_cast<int>(now_ms - m_cast.asked_ms));
			m_cast.began = true;
			m_cast.ends_ms = now_ms + static_cast<uint64_t>(std::max(event.cast.cast_ms, 0));
		}
		break;
	case Type::SpellRecast:
		if (event.id < ZoneProfile::Gems)
			if (const SpellInfo *spell = m_spells->Find(event.value))
				m_gem_ready_ms[event.id] = now_ms + static_cast<uint64_t>(spell->recast_ms);
		if (m_cast.spell == event.value)
			m_cast.went_off = true;
		break;
	case Type::ManaChanged:
		if (m_cast.spell != 0) {
			const SpellInfo *spell = m_spells->Find(m_cast.spell);
			if (m_cast.went_off) {
				if (m_cast.use == SpellUse::Heal) {
					++m_heals_landed;
					++m_record.landed;
				}
				else if (Friendly(m_cast.use))
					m_friendly_done = {m_cast.target, m_cast.spell, true, m_cast.use};
				else if (m_cast.use != SpellUse::None && m_cast.use != SpellUse::Nuke)
					m_went_off = {m_cast.target, m_cast.spell, true, m_cast.use};
				m_failed_casts = 0;
				m_next_cast_ms = now_ms + static_cast<uint64_t>(spell ? spell->recovery_ms : 1500);
			}
			else {
				if (!m_cast.stopped) {
					m_log("the cast failed");
					++m_record.failed;
					CastLost();
					// Never begun: out of reach or sight. Begun and lost is a fizzle or a blow.
					if (!m_cast.began && m_cast.use != SpellUse::Buff)
						++m_failed_casts;
				}
				m_next_cast_ms = now_ms + 500;
			}
			m_cast = Cast();
		}
		break;
	case Type::Damaged: {
		const ZoneCast &hit = event.cast;
		if (hit.damage > 0)
			m_hits[hit.target].push_back({now_ms, hit.damage});
		if (m_strike != 0 && hit.caster == me && hit.type == Strikes::ShownAs(m_strike))
			m_strike = m_strikes_lost = 0; // it was made, whatever came of it
		break;
	}
	case Type::Died:
		zone.BecomeCorpse(event.cast.target, static_cast<uint16_t>(event.value));
		m_hits.erase(event.cast.target);
		if (event.cast.target == m_enemy) {
			m_enemy = 0;
			SetAttacking(false);
		}
		if (event.cast.target == me && !m_dead) {
			m_dead = true;
			// What we wore, for when we're raised: the zone moves it to the corpse without a word to us. Dead with
			// nothing on, it's still on the corpse before.
			std::map<int16_t, uint32_t> gear;
			for (const auto &[slot, item] : zone.Items())
				if (slot >= Inventory::FirstWorn && slot <= Inventory::Ammo)
					gear[slot] = item.id;
			if (!gear.empty() && !m_recovery.on) // not halfway into what we had on before
				m_gear = std::move(gear);
			m_recovery = Recovery();
			m_attacking = false;
			m_cast = Cast();
			++m_deaths;
			m_next_home_ms = now_ms + 5000;
			Do("dead", "killed by spawn " + std::to_string(event.cast.caster));
		}
		break;
	case Type::SpawnRemoved:
		m_hits.erase(event.id);
		if (event.id == m_enemy) {
			m_enemy = 0;
			SetAttacking(false);
		}
		if (event.id == m_trade_with && m_trade_with != 0)
			EndTrade();
		break;
	case Type::TradeRequested: {
		// The player's giving us something: yes, and once they've pressed Trade so do we. Nobody else.
		auto who = zone.Spawns().find(event.id);
		if (who == zone.Spawns().end())
			break;
		if (who->second.name != party.leader || m_dead || m_come) {
			zone.TradeRefuse(event.id, who->second.name == party.leader ? 1 : 'b'); // TradeWindow's: busy, or with no one
			break;
		}
		EndTrade();
		m_trade_with = event.id;
		zone.TradeRequestAck(event.id);
		break;
	}
	case Type::TradeReady:
		if (m_trade_with == 0 || event.value == 0)
			break;
		if (TradeFits()) {
			zone.TradeAccept(m_trade_with);
			break;
		}
		m_news = Name() + " has no room for that.";
		zone.CancelTrade(m_trade_with);
		EndTrade();
		break;
	case Type::TradeCancelled:
		EndTrade();
		break;
	case Type::TradeFinished: {
		std::string got;
		for (int16_t slot = Inventory::FirstHisTrade; slot <= Inventory::LastHisTrade; ++slot)
			if (auto it = zone.Items().find(slot); it != zone.Items().end())
				got += (got.empty() ? "" : ", ") + it->second.name + (Inventory::Stacks(it->second) ? " x" + std::to_string(it->second.charges) : "");
		m_log("the trade's done" + (got.empty() ? "" : ": I have " + got));
		m_scribe_tries = 0; // it may be a scroll
		EndTrade();
		break;
	}
	case Type::Stunned:
		m_helpless_until_ms = event.value > 0 ? now_ms + static_cast<uint64_t>(event.value) : 0;
		break;
	case Type::ClientControl:
		m_frozen = event.value == 0 || event.value == 3;
		zone.SetUpdateMode(m_frozen ? ZoneSession::UpdateMode::Frozen : ZoneSession::UpdateMode::Normal);
		break;
	case Type::Teleport: {
		const ZoneTeleport &t = event.teleport;
		if (t.zone != zone.Profile().zone_id) {
			m_log("moved to zone " + std::to_string(t.zone));
			zone.RequestZoneChange(t.zone, static_cast<int32_t>(t.type));
			break;
		}
		const ZoneProfile &p = zone.Profile();
		auto keep = [](float value, float ours) { return std::fabs(value) >= 999999 ? ours : value; };
		ZoneMovement m;
		m.x = keep(t.x, p.x);
		m.y = keep(t.y, p.y);
		m.z = keep(t.z, p.z);
		m.heading = t.heading >= 513 ? p.heading : t.heading;
		zone.SetMovement(m);
		m_trail.Clear();
		m_route.Clear();
		m_come_moved = true;
		break;
	}
	case Type::GroupUpdated:
		// Who leads it, for the player's group window if they take us over (Group::ZoneEvent).
		switch (event.group.action) {
		case 1:
			if (event.group.names[0] == zone.Profile().name)
				m_kept.group_leader.clear();
			break;
		case 5:
		case 6:
			m_kept.group_leader.clear();
			break;
		case 7:
			m_kept.group_leader = event.group.leader;
			break;
		case 8:
		case 9:
			m_kept.group_leader = event.group.names[0];
			break;
		default:
			break;
		}
		break;
	case Type::RaidUpdated:
		m_kept.raid.Apply(event.raid, zone.Profile().name);
		break;
	case Type::ZoneDenied:
		m_following_out = false;
		++m_zone_refusals;
		// Longer each time, 2 s to 32: the next zone may still be starting.
		m_next_zone_ms = now_ms + (2000ull << std::min(m_zone_refusals - 1, 4));
		m_log("the zone line refused us (" + std::to_string(event.value) + "), " + std::to_string(m_zone_refusals) +
			(m_zone_refusals == 1 ? " time" : " times"));
		break;
	case Type::GroupInvited:
		if (event.group.names[0] == party.leader) {
			m_inviter = event.group.names[0];
			m_accept_ms = now_ms + 1000;
		}
		else
			zone.GroupCancelInvite(event.group.names[0], 3);
		break;
	case Type::RaidInvited:
		if (event.raid.action != 0 && event.raid.action != 3)
			break;
		if (event.raid.name == party.leader && !m_kept.raid.InRaid()) {
			m_raid_inviter = event.raid.name;
			m_raid_new = event.raid.action == 3;
			m_raid_accept_ms = now_ms + 1000;
		}
		else // Raid::InviteArrived's "already in a raid", Raid::Respond's no
			zone.RaidCommand(0x15, event.raid.name, zone.Profile().name, m_kept.raid.InRaid() ? 5060 : 5081);
		break;
	case Type::RezzRequested:
		m_log("accepting a resurrection");
		m_rez_request = event.data;
		zone.RezzAnswer(event.data, true);
		break;
	case Type::RezzCompleted:
		Raised(event.data, now_ms);
		break;
	case Type::LootOpened:
		if (!m_recovery.on || m_recovery.step != Recovery::Step::Open)
			break;
		if (event.loot.response == 1 || event.loot.response == 3) {
			// LootWindow's: the zone has put the coins in our purse already, and doesn't say so again.
			ZoneProfile &me = zone.EditProfile();
			me.platinum += event.loot.platinum;
			me.gold += event.loot.gold;
			me.silver += event.loot.silver;
			me.copper += event.loot.copper;
			m_recovery.step = Recovery::Step::Loot;
			m_recovery.next_ms = now_ms + 500; // its items come after
		}
		else {
			m_log(event.loot.response == 0 ? "someone else is looting my corpse" : "my corpse can't be looted just now");
			m_recovery.step = Recovery::Step::Find;
			m_recovery.next_ms = now_ms + 3000;
		}
		m_recovery.step_ms = now_ms;
		break;
	case Type::LootTaken:
		if (m_recovery.on && m_recovery.step == Recovery::Step::Loot && m_recovery.asked) {
			m_recovery.asked = false;
			m_recovery.step_ms = now_ms;
			m_recovery.next_ms = now_ms + 250; // the item itself comes after
			++m_recovery.taken;
		}
		break;
	case Type::LootEnded:
		if (!m_recovery.on)
			break;
		if (m_recovery.step == Recovery::Step::Loot) { // the zone stopped it (a lore item we have, full bags): open it again
			m_log("the zone closed my corpse");
			if (m_recovery.asked_id != 0) { // what it said no to, after its answer to the ask
				m_recovery.refused.insert(m_recovery.asked_id);
				m_recovery.taken -= !m_recovery.asked;
			}
			m_recovery.step = Recovery::Step::Find;
			m_recovery.asked = false;
			m_recovery.next_ms = now_ms + 1000;
		}
		else if (m_recovery.step == Recovery::Step::Close) {
			// All 30 shown: there may be more in it (Corpse::MakeLootRequestPackets), so again.
			m_recovery.step = m_recovery.shown >= 30 ? Recovery::Step::Find : Recovery::Step::Dress;
			m_recovery.next_ms = now_ms + 1000;
		}
		m_recovery.step_ms = now_ms;
		break;
	case Type::TranslocateAsked:
		zone.TranslocateAnswer(true);
		break;
	case Type::SacrificeAsked:
		zone.SacrificeAnswer(false);
		break;
	case Type::WhoAnswered:
		for (const ZoneWhoPlayer &player : event.who.players)
			if (player.name == party.leader && player.zone != 0 && player.zone != zone.Profile().zone_id) {
				Do("waiting for " + party.leader, "they're in zone " + std::to_string(player.zone));
				if (m_leader_seen_ms != 0) // never seen here, we don't know the way they took
					m_asked = {zone.Profile().zone_id, player.zone, m_leader_seen};
			}
		break;
	case Type::SpellScribed:
		if (event.value == m_scribing)
			m_scribing = m_scribe_tries = 0;
		break;
	case Type::LevelGained:
		m_log("level " + std::to_string(event.value));
		break;
	case Type::Message:
		if (constexpr std::string_view Synced = "botsync: "; m_sync_ms != 0 && event.text.rfind(Synced, 0) == 0) {
			m_sync_ms = 0;
			m_news = Name() + ": " + event.text.substr(Synced.size()) + ".";
			m_log(event.text);
		}
		if (m_mend_ms != 0 && now_ms - m_mend_ms < 2000 && event.text == "Ability recovery time not yet met.")
			m_mend_ready_ms = now_ms + 30000; // from before we came into the zone
		// Why a cast or a blow didn't work: worth having in the log while we're at it.
		if (m_cast.spell != 0)
			m_log("(" + event.text + ")");
		break;
	default:
		break;
	}
}

void Bot::Raised(const std::vector<uint8_t> &answer, uint64_t now_ms)
{
	// FrontEnd::ResurrectComplete's: the zone has done its half, and leaves the rest, the way there too, to us.
	auto number = [](const std::vector<uint8_t> &from, size_t at) {
		uint32_t value = 0;
		std::memcpy(&value, &from[at], sizeof(value));
		return value;
	};
	auto real = [](const std::vector<uint8_t> &from, size_t at) {
		float value = 0;
		std::memcpy(&value, &from[at], sizeof(value));
		return value;
	};
	const std::vector<uint8_t> request = std::exchange(m_rez_request, {});
	if (answer.size() < 228 || number(answer, 224) != 1) {
		m_log("the resurrection failed");
		return;
	}
	ZoneSession &zone = m_connection.Zone();
	ZoneProfile &me = zone.EditProfile();
	m_buffs.Clear();
	if (static_cast<int32_t>(number(answer, 20)) < 100) {
		me.mana = 0;
		zone.ModifyHp(zone.MaxHp() / 3 - zone.BaseHp());
		ZoneBuff sickness;
		sickness.type = 2;
		sickness.level = 52;
		sickness.spell = me.race == 10 || me.race == 9 || me.race == 2 || me.race == 8 ? 757 : 756;
		sickness.duration = 40;
		m_buffs.Put(0, sickness);
	}
	else {
		me.mana = static_cast<int16_t>(MaxMana());
		zone.ModifyHp(zone.MaxHp() - zone.BaseHp());
	}
	const std::vector<uint8_t> &at = request.size() >= 228 ? request : answer;
	const uint32_t there = number(at, 4);
	m_home = false;
	m_cast = Cast();
	Do("resurrected", there == me.zone_id ? "back at my corpse" : "going back to zone " + std::to_string(there));
	m_recovery = Recovery();
	m_recovery.on = true;
	m_recovery.zone = there;
	m_recovery.at = {real(at, 12), real(at, 8), real(at, 16)};
	m_recovery.until_ms = now_ms + 180000;
	m_recovery.step_ms = now_ms;
	if (there != me.zone_id) {
		zone.RequestZoneChange(there, 9);
		return;
	}
	ZoneMovement m;
	m.y = real(at, 8);
	m.x = real(at, 12);
	m.z = real(at, 16);
	m.heading = me.heading;
	zone.SetMovement(m);
	m_trail.Clear();
	m_route.Clear();
	m_stopped_ms = now_ms;
}

// ---- Our gear back

void Bot::EndRecovery(const std::string &why)
{
	ZoneSession &zone = m_connection.Zone();
	if (m_recovery.step == Recovery::Step::Loot || m_recovery.step == Recovery::Step::Close || m_recovery.step == Recovery::Step::Open)
		zone.EndLoot(m_recovery.corpse);
	int worn = 0, back = 0;
	for (const auto &[slot, id] : m_gear) {
		++worn;
		auto it = zone.Items().find(slot);
		back += it != zone.Items().end() && it->second.id == id;
	}
	m_log(why + " (" + std::to_string(m_recovery.taken) + " items looted, " + std::to_string(back) + " of " +
		std::to_string(worn) + " worn again)");
	if (back == worn)
		m_gear.clear();
	m_recovery = Recovery();
}

bool Bot::Recover(uint64_t now_ms)
{
	constexpr float Reach = 20;            // the zone loots from 33 across (Client::Handle_OP_LootRequest)
	constexpr float FarthestCorpse = 200;  // from where the resurrection put us
	constexpr uint64_t AnswerMs = 5000;
	constexpr int MostOpens = 6;
	constexpr int MostMoves = 60;
	if (!Recovering())
		return false;
	Recovery &r = m_recovery;
	ZoneSession &zone = m_connection.Zone();
	if (now_ms >= r.until_ms) {
		EndRecovery("gave up on my corpse");
		return false;
	}
	if (now_ms < r.next_ms)
		return true;
	switch (r.step) {
	case Recovery::Step::Find: {
		// Ours by its name, the one nearest where we were raised.
		const ZoneSpawn *corpse = nullptr;
		uint16_t id = 0;
		float nearest = FarthestCorpse;
		for (const auto &[spawn_id, spawn] : zone.Spawns())
			if (spawn.npc >= 2 && CorpseOwner(spawn.name) == Name())
				if (const float d = Distance(PlaceOf(spawn), r.at); d < nearest) {
					nearest = d;
					corpse = &spawn;
					id = spawn_id;
				}
		if (!corpse) {
			if (r.corpse != 0) { // gone: emptied, and the zone took it away
				Stop(now_ms);
				r.step = Recovery::Step::Dress;
				return true;
			}
			if (now_ms - r.step_ms > 15000) {
				EndRecovery("found no corpse of mine here");
				return false;
			}
			Do("looking for my corpse");
			return true;
		}
		r.corpse = id;
		const Place there = PlaceOf(*corpse);
		if (FlatDistance(Here(), there) > Reach) {
			Do("going to my corpse");
			Walk(WayTo(there, "my corpse", now_ms), now_ms, Easing(there));
			return true;
		}
		Stop(now_ms);
		StowCursor(); // the zone won't loot with something on it (Character:CheckCursorEmptyWhenLooting)
		if (zone.Items().count(Inventory::Cursor) != 0) {
			Do("can't loot my corpse", "nowhere to put what's on my cursor");
			return true;
		}
		if (r.opens >= MostOpens) {
			EndRecovery("couldn't loot my corpse");
			return false;
		}
		++r.opens;
		Do("looting my corpse");
		Target(id);
		zone.LootRequest(id);
		r.step = Recovery::Step::Open;
		r.step_ms = now_ms;
		r.shown = 0;
		r.asked_id = 0;
		return true;
	}
	case Recovery::Step::Open:
		if (now_ms - r.step_ms > AnswerMs) {
			r.step = Recovery::Step::Find;
			r.step_ms = now_ms;
		}
		return true;
	case Recovery::Step::Loot: {
		if (r.asked) {
			if (now_ms - r.step_ms > AnswerMs) { // no answer: open it again
				zone.EndLoot(r.corpse);
				r.asked = false;
				r.step = Recovery::Step::Find;
				r.step_ms = now_ms;
			}
			return true;
		}
		// What we wore first, so it gets its own slots back before anything else takes them.
		int index = -1, shown = 0;
		bool worn = false;
		for (int i = 0; i < 30; ++i) {
			auto it = zone.Items().find(static_cast<int16_t>(Inventory::FirstLoot + i));
			if (it == zone.Items().end())
				continue;
			++shown;
			if (r.refused.count(it->second.id) != 0)
				continue;
			const bool was_worn = std::any_of(m_gear.begin(), m_gear.end(), [&](const auto &g) { return g.second == it->second.id; });
			if (index < 0 || (was_worn && !worn)) {
				index = i;
				worn = was_worn;
			}
		}
		if (r.shown == 0)
			r.shown = shown; // as it opened
		if (index < 0) {
			zone.EndLoot(r.corpse);
			r.step = Recovery::Step::Close;
			r.step_ms = now_ms;
			return true;
		}
		if (zone.Items().count(Inventory::Cursor) != 0) { // the last one found no room
			StowCursor();
			if (zone.Items().count(Inventory::Cursor) != 0) {
				EndRecovery("my bags are full");
				return false;
			}
			return true;
		}
		r.asked_id = zone.Items().at(static_cast<int16_t>(Inventory::FirstLoot + index)).id;
		zone.LootItem(r.corpse, index, true);
		r.asked = true;
		r.step_ms = now_ms;
		return true;
	}
	case Recovery::Step::Close:
		if (now_ms - r.step_ms > AnswerMs) {
			r.step = r.shown >= 30 ? Recovery::Step::Find : Recovery::Step::Dress;
			r.step_ms = now_ms;
		}
		return true;
	case Recovery::Step::Dress:
		Do("putting my gear back on");
		StowCursor();
		if (r.moves < MostMoves && Dress()) {
			++r.moves;
			r.next_ms = now_ms + 100;
			return true;
		}
		EndRecovery("back in my gear");
		return false;
	}
	return false;
}

bool Bot::Dress()
{
	ZoneSession &zone = m_connection.Zone();
	const std::map<int16_t, ZoneItem> &items = zone.Items();
	auto holds = [&](int16_t slot, uint32_t id) {
		auto it = items.find(slot);
		return it != items.end() && it->second.id == id;
	};
	auto settled = [&](int16_t slot) {
		auto g = m_gear.find(slot);
		return g != m_gear.end() && holds(slot, g->second);
	};
	uint32_t message = 0;
	// Each worn slot its own item, from wherever the zone put it: a swap, so what was there goes where that was.
	for (const auto &[slot, id] : m_gear) {
		if (holds(slot, id))
			continue;
		for (const auto &[from, item] : items)
			if (item.id == id && from != slot && from != Inventory::Cursor && from < Inventory::FirstBank && !settled(from)) {
				if (Inventory::Move(zone, from, slot, message))
					return true;
				break;
			}
	}
	// What the zone put on us that we didn't wear: back in the bags.
	for (const auto &[slot, item] : items) {
		if (slot < Inventory::FirstWorn || slot > Inventory::Ammo || m_gear.count(slot) != 0)
			continue;
		if (const int16_t to = PlaceFor(items, item); to >= 0 && Inventory::Move(zone, slot, to, message))
			return true;
	}
	return false;
}

// ---- What we do

void Bot::Act(uint64_t now_ms, const PartyView &party)
{
	if (!m_connection.InZone() || m_connection.Zone().GetState() != ZoneSession::State::InZone)
		return;
	ZoneSession &zone = m_connection.Zone();
	m_buffs.Frame(now_ms);
	if (const ZoneSpawn *leader = Leader(party)) {
		// The zone tells of someone walking straight on once a second: from our own program we know better, and
		// else they've gone on as they were.
		ZoneSpawn at = *leader;
		if (party.leader_zone == zone.Profile().zone_id) {
			at.x = party.leader_at.x;
			at.y = party.leader_at.y;
			at.z = party.leader_at.z;
		}
		else if (at.speed != 0) {
			float ticks = static_cast<float>(std::min<uint64_t>(now_ms - std::min(at.updated_ms, now_ms), 1000)) / 50;
			at.x += at.dx * ticks;
			at.y += at.dy * ticks;
		}
		m_leader_seen = Level(at);
		m_leader_seen_ms = now_ms;
		m_leader.Add(m_leader_seen, now_ms);
		m_trail.Add(m_leader_seen);
		m_asked = Crossing();
		m_home = false;
		m_with = party.leader;
	}
	if (m_accept_ms != 0 && now_ms >= m_accept_ms) {
		m_accept_ms = 0;
		m_log("joining " + m_inviter + "'s group");
		zone.GroupFollow(m_inviter);
	}

	if (m_raid_accept_ms != 0 && now_ms >= m_raid_accept_ms)
		JoinRaid();

	if (m_sync_ms != 0 && now_ms - m_sync_ms > 10000) {
		m_sync_ms = 0;
		m_news = Name() + " got no answer from the server.  It may be too old for that (pick a newer one in SINGLE PLAYER).";
		m_log("the server didn't answer #botsync");
	}

	if (BeDead(now_ms))
		return;
	if (zone.MaxHp() > 0 && BotConnection::CurrentHp(zone) < 1) {
		SetAttacking(false);
		Do("knocked out");
		return;
	}
	if (m_frozen || now_ms < m_helpless_until_ms) {
		Do("helpless");
		return;
	}
	if (ComeToLeader(now_ms, party) || Recover(now_ms))
		return;
	Eat(now_ms);
	Mend(now_ms);
	LeadPet(now_ms);
	StowCursor();
	if (m_job.kind == Job::Kind::None && m_job.watch != 0 && m_connection.Zone().Spawns().count(m_job.watch) != 0)
		Target(m_job.watch);
	if (KeepCasting(now_ms, party) || CastJob(now_ms, party) || FollowOut(now_ms, party) || Fight(now_ms) ||
		Follow(now_ms, party) || Drill(now_ms, party) || Scribe(now_ms) || Memorize(now_ms) || Buff(now_ms))
		return;
	Rest(now_ms);
}

void Bot::EndTrade()
{
	m_trade_with = 0;
	m_connection.Zone().ClearTrade();
}

bool Bot::TradeFits() const
{
	std::map<int16_t, ZoneItem> items = m_connection.Zone().Items();
	for (int16_t offered = Inventory::FirstHisTrade; offered <= Inventory::LastHisTrade; ++offered) {
		auto it = items.find(offered);
		if (it == items.end())
			continue;
		const ZoneItem item = it->second;
		const int16_t slot = PlaceFor(items, item);
		if (slot < 0)
			return false;
		const int stacked = items.count(slot) != 0 ? items[slot].charges : 0;
		items[slot] = item;
		items[slot].charges = static_cast<int8_t>(item.charges + stacked);
	}
	return true;
}

void Bot::StowCursor()
{
	// What the zone gave us with no other place for it, or somebody left there.
	ZoneSession &zone = m_connection.Zone();
	auto held = zone.Items().find(Inventory::Cursor);
	if (held == zone.Items().end() || m_scribing != 0)
		return;
	uint32_t message = 0;
	if (int16_t slot = PlaceFor(zone.Items(), held->second); slot >= 0)
		Inventory::Move(zone, Inventory::Cursor, slot, message);
}

uint16_t Bot::OurPet() const
{
	const ZoneSession &zone = m_connection.Zone();
	const uint16_t me = zone.MySpawnId();
	for (const auto &[id, spawn] : zone.Spawns())
		if (me != 0 && spawn.pet_owner == me && spawn.npc == 1 && !spawn.temporary_pet)
			return id;
	return 0;
}

void Bot::LeadPet(uint64_t now_ms)
{
	enum : uint32_t { BackOff = 1, Attack = 7, Taunt = 11, NoTaunt = 14 }; // the zone's pets.h; Taunt turns it on or off
	constexpr uint64_t AgainMs = 8000; // it was too far away, or turned to somebody else
	ZoneSession &zone = m_connection.Zone();
	if (const uint16_t pet = OurPet(); pet != m_pet) {
		m_pet = pet;
		m_pet_on = 0;
		m_pet_taunts = true; // as they come
		if (pet != 0)
			m_log("my pet is " + zone.Spawns().at(pet).DisplayName());
	}
	if (m_pet == 0)
		return;
	if (m_pet_taunts != m_job.pet_taunts) {
		if (!m_job.pet_taunts || !m_pet_taunts)
			zone.PetCommand(NoTaunt, m_pet);
		if (m_job.pet_taunts)
			zone.PetCommand(Taunt, m_pet);
		m_pet_taunts = m_job.pet_taunts;
	}
	auto living = [&](uint16_t id) {
		auto it = zone.Spawns().find(id);
		return it != zone.Spawns().end() && it->second.npc == 1;
	};
	const uint16_t on = living(m_job.pet_on) ? m_job.pet_on : uint16_t(0);
	if (on != m_pet_on) {
		if (living(m_pet_on))
			zone.PetCommand(BackOff, m_pet);
		m_pet_on = on;
		m_pet_told_ms = 0;
		if (on != 0)
			m_log("sending my pet at " + zone.Spawns().at(on).DisplayName());
	}
	if (on != 0 && now_ms - m_pet_told_ms >= AgainMs) {
		m_pet_told_ms = now_ms;
		zone.PetCommand(Attack, on);
	}
}

void Bot::JoinRaid()
{
	m_raid_accept_ms = 0;
	m_log("joining " + m_raid_inviter + "'s raid");
	m_connection.Zone().RaidCommand(m_raid_new ? 4 : 1, m_raid_inviter, Name(), 0); // Raid::Respond's
}

bool Bot::BeDead(uint64_t now_ms)
{
	if (!m_dead)
		return false;
	// MoveToZone home, reason 10. A resurrection finds us there.
	if (now_ms >= m_next_home_ms) {
		ZoneSession &zone = m_connection.Zone();
		m_next_home_ms = now_ms + 10000;
		Do("going home", "zone " + std::to_string(zone.Profile().bind_zone));
		zone.RequestZoneChange(zone.Profile().bind_zone, 10);
	}
	return true;
}

void Bot::Sync(int level, const std::string &leader, uint64_t now_ms)
{
	m_sync_ms = now_ms;
	m_connection.Zone().Say("#botsync " + std::to_string(level) + " " + leader);
}

bool Bot::ComeToLeader(uint64_t now_ms, const PartyView &party)
{
	constexpr float Near = 200;          // of where they were: else the zone put us somewhere else
	constexpr uint64_t AnswerMs = 10000; // a move begins at once
	if (!m_come)
		return false;
	ZoneSession &zone = m_connection.Zone();
	const uint32_t here = zone.Profile().zone_id;
	if (m_come_ms == 0) {
		if (party.leader_zone == 0)
			return false; // between zones: once they're somewhere
		m_come_ms = now_ms; // however near they are: a wall may be between us
		m_come_moved = here != party.leader_zone;
		m_come_zone = party.leader_zone;
		m_come_to = party.leader_at;
		Do("coming to " + party.leader);
		Stop(now_ms);
		char text[96];
		snprintf(text, sizeof(text), "#botcome %u %.1f %.1f %.1f", m_come_zone, m_come_to.x, m_come_to.y, m_come_to.z);
		zone.Say(text);
		return true;
	}
	if (m_come_moved && here == m_come_zone && Distance(Here(), m_come_to) < Near) {
		m_come = m_home = false;
		m_news = Name() + " has come to you.";
		return false;
	}
	if (now_ms - m_come_ms > AnswerMs) {
		m_come = false;
		m_doing.clear();
		m_news = Name() + " can't come to you: the server didn't move them. It may be too old for that (pick a newer "
			"one in SINGLE PLAYER), or the zone doesn't let them in.";
		m_log("the server didn't answer #botcome");
		return false;
	}
	return true;
}

const ZoneSpawn *Bot::Leader(const PartyView &party) const
{
	for (const auto &[id, spawn] : m_connection.Zone().Spawns())
		if (spawn.npc == 0 && spawn.name == party.leader)
			return &spawn;
	return nullptr;
}

float Bot::DamageRate(uint16_t id, uint64_t now_ms) const
{
	auto it = m_hits.find(id);
	if (it == m_hits.end())
		return 0;
	int total = 0;
	for (const Hit &hit : it->second)
		if (now_ms - hit.ms <= HitWindowMs)
			total += hit.damage;
	return static_cast<float>(total) * 1000.0f / static_cast<float>(HitWindowMs);
}

Patient Bot::PatientOf(uint16_t id, uint64_t now_ms, const PartyView &party) const
{
	const ZoneSession &zone = m_connection.Zone();
	Patient patient;
	patient.id = id;
	patient.damage_per_s = DamageRate(id, now_ms);
	std::string name = zone.Profile().name;
	if (id != zone.MySpawnId()) {
		auto it = zone.Spawns().find(id);
		if (it == zone.Spawns().end() || it->second.npc != 0)
			return patient;
		name = it->second.name;
		patient.max_hp = GuessMaxHp(it->second.class_id, it->second.level);
		patient.hp = patient.max_hp * it->second.hp / 100;
	}
	patient.name = name;
	patient.priority = name == party.leader;
	// One of ours: its own session has the hit points.
	for (const PartyView::Member &member : party.members)
		if (member.name == name && member.max_hp > 0) {
			patient.max_hp = member.max_hp;
			patient.hp = std::min(member.hp, member.max_hp);
		}
	return patient;
}

BrainMember Bot::Describe(uint64_t now_ms) const
{
	const ZoneSession &zone = m_connection.Zone();
	const ZoneProfile &me = zone.Profile();
	BrainMember m;
	m.ours = true;
	m.id = zone.MySpawnId();
	m.name = Name();
	m.class_id = me.class_id;
	m.level = me.level;
	m.hp = BotConnection::CurrentHp(zone);
	m.max_hp = zone.MaxHp();
	m.damage_per_s = DamageRate(m.id, now_ms);
	m.mana = me.mana;
	m.max_mana = MaxMana();
	m.at = Here();
	m.up = !m_dead && m.hp >= 1 && !m_come;
	m.stance = m_orders.stance;
	m.stays = m_orders.stay;
	m.post = m_post;
	if (auto it = zone.Spawns().find(m_blind); now_ms < m_blind_until_ms && it != zone.Spawns().end() && !Sees(Here(), PlaceOf(it->second)))
		m.blind = m_blind;
	m.able = m.up && !m_frozen && now_ms >= m_helpless_until_ms && !Recovering(); // not at our corpse, naked
	m.casting = m_cast.spell != 0 && !m_cast.stopped;
	m.cast_use = m_cast.use;
	m.cast_target = m_cast.target;
	if (const SpellInfo *spell = m_spells->Find(m_cast.spell)) {
		m.cast_power = PowerOf(*spell, me.level);
		m.cast_spell = spell->id;
		m.cast_buff = BuffKindOf(*spell, me.level);
		m.cast_group = spell->target_type == 3 || spell->target_type == 41;
	}
	m.taunt_ready = Skills::HasSkill(me, TauntSkill) > 0 && now_ms - m_taunt_ms > TauntMs;
	auto describe = [&](const SpellInfo &spell, int gem) {
		BrainSpell s;
		s.use = UseOf(spell, me.level);
		s.spell = spell.id;
		s.gem = gem;
		s.power = PowerOf(spell, me.level);
		s.ticks = s.use == SpellUse::Dot ? Buffs::Duration(spell, me.level) : 0;
		s.cast_ms = spell.cast_ms;
		s.mana = spell.mana;
		s.range = spell.range;
		s.ready = gem >= 0 && now_ms >= m_gem_ready_ms[gem];
		s.taps = Taps(spell);
		s.name = spell.name;
		return s;
	};
	for (int gem = 0; gem < ZoneProfile::Gems; ++gem) {
		const SpellInfo *spell = m_spells->Find(me.mem_spells[gem]);
		if (spell && spell->ClassLevel(me.class_id) <= me.level && UseOf(*spell, me.level) != SpellUse::None)
			m.spells.push_back(describe(*spell, gem));
	}
	m.buffs_known = true;
	m.pet = OurPet();
	for (int i = 0; i < Buffs::Slots; ++i)
		m.buffs[i] = m_buffs.Slot(i);
	m.ailments = AilmentsOf(*m_spells, m.buffs);
	m.buff_choices = m_orders.buffs;
	for (const std::string &name : me.group_members)
		if (!name.empty())
			m.group.insert(name);
	// The buffs it knows; a character of the player's own keeps the gems it has.
	std::vector<const SpellInfo *> known;
	auto add = [&](int id) {
		if (const SpellInfo *spell = m_spells->Find(id))
			known.push_back(spell);
	};
	if (m_kept.hired)
		std::for_each(std::begin(me.spell_book), std::end(me.spell_book), add);
	else
		std::for_each(std::begin(me.mem_spells), std::end(me.mem_spells), add);
	const auto why_not = WhyNot(now_ms);
	auto can = [&](const SpellInfo &spell) { return why_not(spell).empty(); };
	m.buff_spells = ChooseBuffs(known, me.class_id, me.level, can);
	auto gem_of = [&](int spell) {
		auto it = std::find(std::begin(me.mem_spells), std::end(me.mem_spells), spell);
		return it != std::end(me.mem_spells) ? static_cast<int>(it - std::begin(me.mem_spells)) : -1;
	};
	for (const SpellInfo *spell : known) {
		if (spell->ClassLevel(me.class_id) > me.level)
			continue;
		const SpellUse use = UseOf(*spell, me.level);
		if ((use != SpellUse::Cure && use != SpellUse::Raise) || !can(*spell))
			continue;
		const BrainSpell s = describe(*spell, gem_of(spell->id));
		if (use == SpellUse::Cure)
			m.cures.push_back(s);
		else if (m.raises.empty() || s.power > m.raises[0].power)
			m.raises = {s};
	}
	for (BuffSpell &b : m.buff_spells)
		for (int gem = 0; gem < ZoneProfile::Gems; ++gem)
			if (me.mem_spells[gem] == b.spell) {
				b.gem = gem;
				b.ready = now_ms >= m_gem_ready_ms[gem];
			}
	return m;
}

void Bot::SetJob(const Job &job)
{
	m_job = job;
}

std::vector<HealSpell> Bot::ReadyHeals(uint64_t now_ms) const
{
	const ZoneProfile &me = m_connection.Zone().Profile();
	std::vector<HealSpell> heals;
	for (int gem = 0; gem < ZoneProfile::Gems; ++gem) {
		const SpellInfo *spell = m_spells->Find(me.mem_spells[gem]);
		if (!spell || spell->ClassLevel(me.class_id) > me.level || now_ms < m_gem_ready_ms[gem])
			continue;
		int amount = HealAmount(*spell, me.level);
		if (amount > 0)
			heals.push_back({spell->id, gem, amount, spell->cast_ms, spell->mana, spell->range});
	}
	return heals;
}

bool Bot::KeepCasting(uint64_t now_ms, const PartyView &party)
{
	if (m_cast.spell == 0)
		return false;
	ZoneSession &zone = m_connection.Zone();
	if (!m_cast.began) {
		if (now_ms - m_cast.asked_ms > 3000) {
			m_log("no answer to the cast");
			CastLost();
			++m_record.unanswered;
			if (m_cast.use != SpellUse::Buff)
				++m_failed_casts;
			m_cast = Cast();
			return false;
		}
		return true;
	}
	if (now_ms > m_cast.ends_ms + 5000) { // its end got lost
		m_cast = Cast();
		return false;
	}
	// Told since to keep out of it.
	const bool heals = Friendly(m_cast.use);
	if ((heals ? m_orders.stance == BotStance::Passive : m_orders.stance != BotStance::Active) && !m_cast.drill && !m_cast.players && !m_cast.stopped &&
		now_ms + 300 < m_cast.ends_ms) {
		m_cast.stopped = true;
		m_log("stopping the cast: told to");
		zone.StopCasting();
	}
	// A fight's no time for one.
	if (((m_cast.use == SpellUse::Buff && !m_cast.for_fight) || m_cast.use == SpellUse::Raise) && m_job.fighting && !m_cast.players && !m_cast.stopped &&
		now_ms + 1000 < m_cast.ends_ms) {
		m_cast.stopped = true;
		m_log(std::string("stopping the ") + SpellUseName(m_cast.use) + ": there's a fight");
		zone.StopCasting();
	}
	// Someone else healed them, or they're gone: keep the mana.
	const SpellInfo *spell = m_spells->Find(m_cast.spell);
	Patient patient = PatientOf(m_cast.target, now_ms, party);
	HealSpell heal;
	heal.amount = spell ? HealAmount(*spell, zone.Profile().level) : 0;
	if (m_cast.use == SpellUse::Heal && !m_cast.drill && !m_cast.players && !m_cast.stopped && now_ms + 300 < m_cast.ends_ms && (patient.max_hp <= 0 || HealWasted(patient, heal))) {
		m_cast.stopped = true;
		m_log("stopping the heal: it isn't needed any more");
		zone.StopCasting();
	}
	return true;
}

bool Bot::CastJob(uint64_t now_ms, const PartyView &party)
{
	// Out of a fight, what's out of the book waits until we've nothing better to do (Buff).
	if (m_job.kind != Job::Kind::Cast || (!m_job.fighting && (m_job.use == SpellUse::Buff || (m_job.use == SpellUse::Cure && m_job.gem < 0))))
		return false;
	ZoneSession &zone = m_connection.Zone();
	const bool heal = Friendly(m_job.use), raise = m_job.use == SpellUse::Raise;
	if (m_job.fighting && (raise || m_job.gem < 0)) { // for when it's over
		m_job.kind = Job::Kind::None;
		return false;
	}
	if (raise)
		if (const GemState state = GetInGem("to raise " + m_job.target_name, now_ms); state != GemState::Ready)
			return state == GemState::Busy;
	if (m_job.target != zone.MySpawnId()) {
		auto it = zone.Spawns().find(m_job.target);
		if (it == zone.Spawns().end() || (raise ? it->second.npc < 2 : it->second.npc != (heal ? 0 : 1))) {
			m_job.kind = Job::Kind::None;
			return false;
		}
		Place there = PlaceOf(it->second);
		// Well inside its range, and closer after a cast that never began.
		float reach = std::max(8.0f, m_job.range * 0.8f - 25.0f * static_cast<float>(m_failed_casts));
		const bool far = Distance(Here(), there) > reach;
		// The zone wants a clear line for what harms, as the cast begins; a heal goes through walls.
		const bool unseen = !heal && !InSight(it->second, now_ms);
		if (!far && unseen && !m_sight.going && it->second.speed != 0 && m_sight.LostFor(now_ms) < ComingMs) {
			SetAttacking(false);
			Do("waiting to see " + m_job.target_name, "it's on the move");
			Stop(now_ms);
			return true;
		}
		if (far || unseen) {
			SetAttacking(false);
			const Place next = m_job.target_name == party.leader ? AlongTrail(Level(it->second), m_job.target_name, now_ms)
			                                                     : WayTo(Level(it->second), m_job.target_name, now_ms);
			if (!heal && !Sees(Here(), there)) {
				// Not the long way round for a spell, nor away from where we stay: it may come to us.
				auto allowed = [&](const Place &at) { return !m_orders.stay || Distance(m_post, at) <= BrainMember::Leash; };
				auto good = [&](const Place &at) { return Sees(at, there); };
				if (m_route.Kind() == RoutePlan::Kind::None ? !allowed(there) : !m_route.Over() && !m_route.Leads(Here(), LookWalk, allowed, good)) {
					const std::string leaving = "leaving out " + m_job.target_name, why = "I can't get to see it from near here";
					m_log(leaving + ": " + why);
					if (on_doing)
						on_doing(leaving, why);
					m_blind = m_job.target;
					m_blind_until_ms = now_ms + BlindMs;
					m_job.kind = Job::Kind::None;
					return false;
				}
			}
			if (far)
				Do("going to cast on " + m_job.target_name, m_job.why);
			else
				Do("going to where I see " + m_job.target_name, m_job.why);
			m_sight.going = unseen;
			Walk(next, now_ms);
			return true;
		}
		Face(there);
	}
	Stop(now_ms);
	Stand();
	if (!heal) {
		SetAttacking(false);
		Target(m_job.target); // so that we hear how it does
	}
	// The zone drops a cast that starts before it's heard we stopped.
	if (now_ms < m_next_cast_ms || now_ms - m_stopped_ms < 400)
		return true;
	m_doing.clear(); // each cast is a decision of its own in the log
	const char *doing = m_job.use == SpellUse::Heal ? "healing " : m_job.use == SpellUse::Buff ? "buffing " : m_job.use == SpellUse::Cure ? "curing "
	                  : raise ? "resurrecting " : m_job.use == SpellUse::Dot ? "a damage over time on " : m_job.use == SpellUse::Mez ? "mezzing " : m_job.use == SpellUse::Slow ? "slowing "
	                  : m_job.use == SpellUse::Root ? "rooting " : "nuking ";
	Do(doing + m_job.target_name, m_job.why);
	if (m_job.gem >= 0 && m_job.gem < ZoneProfile::Gems)
		m_gem_used_ms[m_job.gem] = now_ms;
	BeginCast(now_ms);
	if (m_cast.use == SpellUse::Heal)
		++m_record.asked;
	return true;
}

bool Bot::InSight(const ZoneSpawn &target, uint64_t now_ms)
{
	if (!m_routes || Distance(Here(), PlaceOf(target)) <= 8) // no nearer than that
		return true;
	return m_sight.Look(target.id, Sees(Here(), PlaceOf(target)), now_ms);
}

bool Bot::Sees(const Place &from, const Place &target) const
{
	// Mob::CheckLosFN's line, from body to body.
	Place eyes = from;
	const int race = m_connection.Zone().Profile().race;
	if (race == 8 || race == 11 || race == 12) // dwarves, halflings and gnomes
		eyes.z += 1;
	return !m_routes || m_routes->Sees(eyes, target);
}

void Bot::BeginCast(uint64_t now_ms)
{
	m_cast = Cast();
	m_cast.spell = m_job.spell;
	m_cast.use = m_job.use;
	m_cast.gem = m_job.gem;
	m_cast.target = m_job.target;
	m_cast.for_fight = m_job.fighting;
	m_cast.asked_ms = now_ms;
	m_connection.Zone().CastSpell(m_job.gem, m_job.spell, m_job.target);
	m_job.kind = Job::Kind::None; // the brain gives the next as this one's done
}

void Bot::CastLost()
{
	if (Friendly(m_cast.use) && m_cast.use != SpellUse::Heal && !m_cast.players && !m_cast.stopped)
		m_friendly_done = {m_cast.target, m_cast.spell, false, m_cast.use};
}

std::function<std::string(const SpellInfo &)> Bot::WhyNot(uint64_t now_ms) const
{
	const uint8_t time = m_connection.Zone().Info().time_type;
	return [this, now_ms, outdoors = time == 1 || time == 2 || time == 5, most = MaxMana()](const SpellInfo &spell) -> std::string {
		const auto &gems = m_connection.Zone().Profile().mem_spells;
		if (!m_kept.hired && std::find(std::begin(gems), std::end(gems), spell.id) == std::end(gems))
			return "not memorized"; // the player's own gems are left as they are
		if (auto refused = m_refused.find(spell.id); refused != m_refused.end() && now_ms < refused->second.until_ms)
			return "the server refuses it";
		if ((spell.zone_type == 1 && !outdoors) || (spell.zone_type == 2 && outdoors))
			return outdoors ? "indoors only" : "outdoors only";
		if (spell.mana > most)
			return "needs " + std::to_string(spell.mana) + " mana";
		const int item = Lacks(spell);
		return item != 0 ? "needs " + ReagentName(item) : "";
	};
}

std::vector<BotHooks::Buff> Bot::KnownBuffs(uint64_t now_ms) const
{
	const ZoneProfile &me = m_connection.Zone().Profile();
	std::vector<const SpellInfo *> known;
	for (int id : me.spell_book)
		if (const SpellInfo *spell = m_spells->Find(id))
			known.push_back(spell);
	return ListBuffs(known, me.class_id, me.level, WhyNot(now_ms));
}

int Bot::Lacks(const SpellInfo &spell) const
{
	auto have = [&](int id) {
		int count = 0;
		for (const auto &[slot, item] : m_connection.Zone().Items())
			if (item.id == id && ((slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral) || (slot >= 250 && slot <= 329)))
				count += item.stackable ? std::max<int>(item.charges, 1) : 1;
		return count;
	};
	for (int i = 0; i < 4; ++i) {
		if (spell.components[i] > 0 && have(spell.components[i]) < std::max(spell.component_counts[i], 1))
			return spell.components[i];
		if (spell.focus_items[i] > 0 && !OnlyHelpsAPet(spell.focus_items[i]) && have(spell.focus_items[i]) < 1)
			return spell.focus_items[i];
	}
	return 0;
}

Bot::GemState Bot::GetInGem(const std::string &what_for, uint64_t now_ms)
{
	ZoneSession &zone = m_connection.Zone();
	const ZoneProfile &me = zone.Profile();
	const SpellInfo *spell = m_spells->Find(m_job.spell);
	if (!spell) {
		m_job.kind = Job::Kind::None;
		return GemState::Never;
	}
	auto in_gem = std::find(std::begin(me.mem_spells), std::end(me.mem_spells), m_job.spell);
	if (in_gem == std::end(me.mem_spells)) {
		if (!m_kept.hired)
			return GemState::Never;
		Stop(now_ms);
		Sit();
		if (now_ms < m_next_memorize_ms)
			return GemState::Busy;
		if (Refused &refused = m_refused[m_job.spell]; ++refused.tries > 3) {
			refused = {0, now_ms + 300000};
			m_log("the zone won't let me memorize " + spell->name);
			m_job.kind = Job::Kind::None;
			return GemState::Never;
		}
		// An empty gem, or else the one that a fight has no use for and that's gone unused the longest.
		const std::vector<int> wanted = WantedSpells();
		int gem = -1;
		for (int i = 0; i < ZoneProfile::Gems; ++i) {
			if (me.mem_spells[i] != -1 && std::find(wanted.begin(), wanted.end(), me.mem_spells[i]) != wanted.end())
				continue;
			auto rank = [&](int g) { return std::make_pair(me.mem_spells[g] != -1, m_gem_used_ms[g]); };
			if (gem < 0 || rank(i) < rank(gem))
				gem = i;
		}
		if (gem < 0)
			return GemState::Never;
		m_doing.clear();
		Do("memorizing " + spell->name, what_for);
		if (me.mem_spells[gem] != -1)
			zone.MemorizeSpell(gem, me.mem_spells[gem], 2);
		zone.MemorizeSpell(gem, m_job.spell, 1);
		m_gem_used_ms[gem] = now_ms;
		m_next_memorize_ms = now_ms + 5000; // about a player's time at the book
		m_gem_ready_ms[gem] = ReadyOnceMemorized(*spell, now_ms);
		return GemState::Busy;
	}
	m_refused.erase(m_job.spell);
	m_job.gem = static_cast<int>(in_gem - std::begin(me.mem_spells));
	if (now_ms < m_gem_ready_ms[m_job.gem] || now_ms < m_next_memorize_ms) {
		Stop(now_ms);
		Sit();
		return GemState::Busy;
	}
	return GemState::Ready;
}

bool Bot::Buff(uint64_t now_ms)
{
	if (m_job.kind != Job::Kind::Cast || (m_job.use != SpellUse::Buff && m_job.use != SpellUse::Cure) || m_job.fighting)
		return false;
	ZoneSession &zone = m_connection.Zone();
	const bool cure = m_job.use == SpellUse::Cure;
	const SpellInfo *spell = m_spells->Find(m_job.spell);
	const bool pet = spell && BuffKindOf(*spell, zone.Profile().level) == BuffKind::Pet;
	if (const GemState state = GetInGem(pet ? "for a pet" : (cure ? "to cure " : "to buff ") + m_job.target_name, now_ms); state != GemState::Ready)
		return state == GemState::Busy;
	Stop(now_ms);
	if (m_job.target != zone.MySpawnId()) {
		auto it = zone.Spawns().find(m_job.target);
		if (it == zone.Spawns().end() || it->second.npc != 0) {
			m_job.kind = Job::Kind::None;
			return false;
		}
		Face(PlaceOf(it->second));
	}
	Stand();
	// The zone drops a cast that starts before it's heard we stopped.
	if (now_ms < m_next_cast_ms || now_ms - m_stopped_ms < 400)
		return true;
	m_doing.clear();
	Do(pet ? "summoning a pet" : (cure ? "curing " : "buffing ") + m_job.target_name, m_job.why);
	m_gem_used_ms[m_job.gem] = now_ms;
	BeginCast(now_ms);
	return true;
}

bool Bot::Drill(uint64_t now_ms, const PartyView &party)
{
	const ZoneSpawn *leader = m_drill ? Leader(party) : nullptr;
	if (!leader)
		return false;
	ZoneSession &zone = m_connection.Zone();
	std::vector<HealSpell> heals = ReadyHeals(now_ms);
	auto cheapest = std::min_element(heals.begin(), heals.end(), [](const HealSpell &a, const HealSpell &b) { return a.mana < b.mana; });
	if (cheapest == heals.end() || cheapest->mana > zone.Profile().mana)
		return false;
	Face(PlaceOf(*leader));
	Stand();
	if (now_ms < m_next_cast_ms || now_ms - m_stopped_ms < 400)
		return true;
	Do("drilling");
	m_cast = Cast();
	m_cast.spell = cheapest->spell;
	m_cast.gem = cheapest->gem;
	m_cast.target = leader->id;
	m_cast.asked_ms = now_ms;
	m_cast.drill = true;
	m_cast.use = SpellUse::Heal;
	zone.CastSpell(cheapest->gem, cheapest->spell, leader->id);
	++m_record.asked;
	return true;
}

std::vector<int> Bot::WantedSpells() const
{
	const ZoneProfile &me = m_connection.Zone().Profile();
	std::vector<const SpellInfo *> known;
	for (int16_t id : me.spell_book)
		if (const SpellInfo *spell = m_spells->Find(id))
			known.push_back(spell);
	return ChooseGems(known, me.class_id, me.level, [this](const SpellInfo &spell) { return HasReagents(spell); });
}

bool Bot::Scribe(uint64_t now_ms)
{
	// As a player does (SpellBook::StartScribe): a scroll we can learn onto the cursor, then into a free
	// page of the book, sitting. The zone takes the scroll as it answers.
	if (m_job.fighting || !m_kept.hired) // the player's own spells are theirs to choose
		return false;
	ZoneSession &zone = m_connection.Zone();
	const ZoneProfile &me = zone.Profile();
	auto learnable = [&](const ZoneItem &item) {
		if (item.item_class != 0 || item.item_type != 20 || !Inventory::CanUse(me, item))
			return false;
		const SpellInfo *spell = m_spells->Find(item.effect1);
		return spell && spell->ClassLevel(me.class_id) <= me.level &&
		       std::find(std::begin(me.spell_book), std::end(me.spell_book), item.effect1) == std::end(me.spell_book);
	};
	auto held = zone.Items().find(Inventory::Cursor);
	if (held == zone.Items().end()) {
		if (m_scribe_tries >= 3)
			return false;
		for (const auto &[slot, item] : zone.Items()) {
			// The general slots and their bags.
			if (!((slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral) || (slot >= 250 && slot <= 329)) ||
				!learnable(item))
				continue;
			if (now_ms < m_next_memorize_ms) {
				Stop(now_ms);
				Sit();
				return true;
			}
			int spell = item.effect1;
			uint32_t message = 0;
			++m_scribe_tries;
			if (!Inventory::Move(zone, slot, Inventory::Cursor, message))
				return false;
			m_scribing = spell;
			m_next_memorize_ms = now_ms + 5000; // about a player's time at the book
			Stop(now_ms);
			Sit();
			const SpellInfo *info = m_spells->Find(spell);
			Do("scribing " + (info ? info->name : std::to_string(spell)));
			return true;
		}
		return false;
	}
	if (m_scribing == 0 || held->second.effect1 != m_scribing)
		return false; // something else in hand
	if (now_ms < m_next_memorize_ms)
		return true;
	auto page = std::find(std::begin(me.spell_book), std::end(me.spell_book), int16_t(-1));
	if (page == std::end(me.spell_book) || m_scribe_tries >= 3) {
		// No room, or the zone won't: back in the bags.
		uint32_t message = 0;
		m_log("couldn't scribe it");
		for (int16_t slot = Inventory::FirstGeneral; slot <= Inventory::LastGeneral; ++slot)
			if (!zone.Items().count(slot) && Inventory::Move(zone, Inventory::Cursor, slot, message))
				break;
		m_scribing = 0;
		m_scribe_tries = 3;
		return false;
	}
	++m_scribe_tries;
	m_next_memorize_ms = now_ms + 5000;
	zone.MemorizeSpell(static_cast<int>(page - std::begin(me.spell_book)), m_scribing, 0);
	return true;
}

bool Bot::Memorize(uint64_t now_ms)
{
	if (m_job.fighting || !m_kept.hired)
		return false;
	ZoneSession &zone = m_connection.Zone();
	const ZoneProfile &me = zone.Profile();
	std::vector<int> wanted = WantedSpells();
	auto in_gem = [&](int spell) { return std::find(std::begin(me.mem_spells), std::end(me.mem_spells), spell) != std::end(me.mem_spells); };
	for (int spell : wanted) {
		if (in_gem(spell))
			continue;
		if (now_ms < m_next_memorize_ms) {
			Sit();
			return true;
		}
		// An empty gem, or else one with nothing we want in it.
		int gem = -1;
		for (int i = 0; i < ZoneProfile::Gems && gem < 0; ++i)
			if (me.mem_spells[i] == -1)
				gem = i;
		for (int i = 0; i < ZoneProfile::Gems && gem < 0; ++i)
			if (std::find(wanted.begin(), wanted.end(), me.mem_spells[i]) == wanted.end())
				gem = i;
		if (gem < 0)
			return false;
		Stop(now_ms);
		Sit();
		m_doing.clear();
		const SpellInfo *info = m_spells->Find(spell);
		Do("memorizing " + (info ? info->name : std::to_string(spell)));
		if (me.mem_spells[gem] != -1)
			zone.MemorizeSpell(gem, me.mem_spells[gem], 2);
		zone.MemorizeSpell(gem, spell, 1);
		m_next_memorize_ms = now_ms + 5000; // about a player's time at the book
		if (info)
			m_gem_ready_ms[gem] = ReadyOnceMemorized(*info, now_ms);
		return true;
	}
	return false;
}

bool Bot::FollowOut(uint64_t now_ms, const PartyView &party)
{
	ZoneSession &zone = m_connection.Zone();
	const uint32_t here = zone.Profile().zone_id;
	if (m_orders.stay || m_leader_seen_ms == now_ms || m_home || m_with.empty() || m_with != party.leader)
		return false; // they're here, or we aren't to run after them on our own
	Crossing crossing = m_asked;
	if (party.crossings) {
		auto it = party.crossings->find(here);
		bool gone = party.leader_zone != here;
		if (it != party.crossings->end() && gone)
			crossing = it->second;
	}
	if (crossing.to == 0 || crossing.from != here) {
		// Somebody else's program runs the leader: ask the server where they went.
		if (party.leader_zone == 0 && !party.crossings && now_ms >= m_next_who_ms && now_ms - m_leader_seen_ms > 3000) {
			m_next_who_ms = now_ms + 10000;
			zone.WhoAll(party.leader, -1, -1, -1, -1, -1, -1);
		}
		return false;
	}
	if (m_enemy != 0)
		SetAttacking(false);
	Place spot = crossing.place;
	if (FlatDistance(Here(), spot) > 3) {
		Do("following " + party.leader + " to zone " + std::to_string(crossing.to));
		Walk(AlongTrail(spot, "the way out", now_ms), now_ms, FlatDistance(Here(), spot) < 6 ? Easing(spot) : 0);
		return true;
	}
	Stop(now_ms);
	if (now_ms >= m_next_zone_ms) {
		m_next_zone_ms = now_ms + 10000;
		m_following_out = zone.RequestZoneChange(crossing.to);
	}
	return true;
}

bool Bot::Fight(uint64_t now_ms)
{
	if (m_job.kind != Job::Kind::Attack && m_job.kind != Job::Kind::Taunt) {
		m_enemy = 0;
		SetAttacking(false);
		return false;
	}
	ZoneSession &zone = m_connection.Zone();
	auto it = zone.Spawns().find(m_job.target);
	if (it == zone.Spawns().end() || it->second.npc != 1) {
		m_job.kind = Job::Kind::None;
		m_enemy = 0;
		SetAttacking(false);
		return false;
	}
	const bool taunt = m_job.kind == Job::Kind::Taunt;
	m_enemy = m_job.target;
	Target(m_enemy);
	std::string what = (taunt ? "taunting " : "attacking ") + it->second.DisplayName();
	if (!taunt && what == m_attack_doing && m_doing.rfind("taunting ", 0) == 0)
		m_doing = what; // back to it: no news
	else
		Do(what, m_job.why);
	if (!taunt)
		m_attack_doing = what;
	const Place level = Level(it->second); // the zone allows for the difference in height, and so do we
	// Near enough, but not through a wall, unless there's no more to go round.
	const bool walled = m_routes && !m_routes->Sees(Here(), level) && !(m_route.Over() && Distance(Here(), level) < MeleeReach / 2);
	const bool going = m_flank.Going();
	std::optional<Flank::Step> round;
	auto can_walk = [&](const Place &from, const Place &to) { return !m_routes || m_routes->CanWalk(from, to, BodyHeight()); };
	if (m_job.behind && !taunt)
		round = m_flank.Next({m_enemy, level, it->second.heading, it->second.speed != 0}, Here(), can_walk, now_ms);
	else
		m_flank.Clear();
	if (round) {
		if (!going)
			m_log("going behind " + it->second.DisplayName());
		const bool straight = FlatDistance(Here(), round->to) < 20 && can_walk(Here(), round->to);
		Walk(straight ? round->to : WayTo(round->to, it->second.DisplayName(), now_ms), now_ms, round->last ? Easing(round->to) : 0);
	}
	else if (Distance(Here(), level) > MeleeReach || walled)
		Walk(WayTo(level, it->second.DisplayName(), now_ms), now_ms);
	else {
		Stop(now_ms);
		Stand();
		Face(level);
		if (taunt && now_ms - m_taunt_ms > TauntMs) {
			m_taunt_ms = now_ms;
			zone.SendSkill(ZoneOp::Taunt, &m_enemy, sizeof(m_enemy)); // Abilities' Taunt
		}
		UseStrike(level, it->second.heading, now_ms);
	}
	SetAttacking(true);
	return true;
}

void Bot::UseStrike(const Place &enemy, float heading, uint64_t now_ms)
{
	constexpr uint64_t AnswerMs = 1000;
	constexpr uint64_t StabWaitMs = 5000; // for its back to turn to us
	ZoneSession &zone = m_connection.Zone();
	const ZoneProfile &me = zone.Profile();
	if (m_strike != 0 && now_ms - m_strike_ms > AnswerMs) {
		// The zone's timer wasn't out, or it was out of reach: once more, but not for ever.
		m_strike = 0;
		if (++m_strikes_lost < 3)
			m_strike_ready_ms = now_ms;
	}
	if (m_strike != 0 || now_ms < m_strike_ready_ms)
		return;
	const int race = zone.Self().race; // an illusion's too, as the zone goes by
	const Strike best = Strikes::Best(Strikes::StrikerOf(me, zone.Items(), race));
	if (best.skill == 0)
		return;
	const bool behind = OffFront(enemy, heading, Here()) > 90;
	if (best.skill == Strikes::Backstab) {
		// The zone has to have heard where we are. From in front it's only one more swing.
		if (now_ms - m_stopped_ms < 400 || (!behind && now_ms - m_strike_ready_ms < StabWaitMs))
			return;
	}
	const uint32_t target = m_enemy; // Abilities::UseCombatSkill's CombatAbility_Struct
	const uint32_t body[3] = {target, 100, static_cast<uint32_t>(best.skill)};
	zone.SendSkill(ZoneOp::CombatAbility, body, sizeof(body));
	m_strike = best.skill == Strikes::Backstab && !behind ? 0 : best.skill; // that swing doesn't say what it was
	m_strike_ms = now_ms;
	m_strike_reuse_ms = best.reuse_ms;
	m_strike_ready_ms = now_ms + Hastened(best.reuse_ms);
	m_log(Strikes::Name(best.skill, race));
}

uint64_t Bot::Hastened(uint32_t reuse_ms) const
{
	const int speed = m_buffs.AttackSpeed(); // percent; 0 nothing changes it
	return speed > 0 ? static_cast<uint64_t>(reuse_ms) * 100 / static_cast<uint64_t>(speed) : reuse_ms;
}

void Bot::Mend(uint64_t now_ms)
{
	constexpr int Hurt = 50;  // percent of our hit points left; it gives a quarter
	constexpr int Knows = 50; // under this it can do harm
	ZoneSession &zone = m_connection.Zone();
	if (zone.Profile().class_id != 7 || now_ms < m_mend_ready_ms || Skills::HasSkill(zone.Profile(), Strikes::Mend) <= Knows ||
		zone.MaxHp() <= 0 || BotConnection::CurrentHp(zone) * 100 >= zone.MaxHp() * Hurt)
		return;
	m_log("mending: hp " + std::to_string(BotConnection::CurrentHp(zone)) + "/" + std::to_string(zone.MaxHp()));
	zone.SendSkill(ZoneOp::Mend);
	m_mend_ms = now_ms;
	m_mend_ready_ms = now_ms + Skills::Get(Strikes::Mend).reuse_ms;
}

void Bot::Target(uint16_t id)
{
	if (id == m_targeted)
		return;
	m_targeted = id;
	m_connection.Zone().SetTarget(id);
}

bool Bot::KeepPost(uint64_t now_ms)
{
	// Back from a fight or a heal.
	if (FlatDistance(Here(), m_post) > (m_moving ? 2.0f : 8.0f)) {
		Do("going back to where I stay");
		Walk(WayTo(m_post, "where I stay", now_ms), now_ms, Easing(m_post));
		return true;
	}
	Stop(now_ms);
	return false;
}

bool Bot::Follow(uint64_t now_ms, const PartyView &party)
{
	if (m_orders.stay) {
		m_following = false;
		return KeepPost(now_ms);
	}
	if (m_leader_seen_ms != now_ms) {
		m_following = false;
		Stop(now_ms);
		return false;
	}
	const bool resting = m_connection.Zone().Self().stance == Sitting;
	const bool strayed = m_routes && m_trail.Away(Here(), m_leader.At()) > OnTrail;
	FollowStep step = PlanFollow(Here(), m_leader, m_trail, MostSpeed(), m_following ? m_walk.speed : 0, resting ? RestSlack : 0);
	if (!step.go) {
		if (m_following && m_leader.HasDirection() && m_leader.Speed() < 0.15f) { // there: we look their way
			Place here = Here();
			Face({here.x + m_leader.DirectionX() * 10, here.y + m_leader.DirectionY() * 10, here.z});
		}
		m_following = false;
		Stop(now_ms);
		return false;
	}
	m_following = true;
	Do("following " + party.leader);
	if (strayed) // back from a fight, or they were moved: round the walls, and fast
		Walk(WayTo(m_leader.At(), party.leader, now_ms), now_ms, std::max(step.speed, Easing(m_leader.At())));
	else
		Walk(step.towards, now_ms, step.speed);
	return true;
}

void Bot::Rest(uint64_t now_ms)
{
	const ZoneSession &zone = m_connection.Zone();
	int most = MaxMana();
	bool tired = most > 0 && zone.Profile().mana * 100 < most * 98;
	bool hurt = zone.MaxHp() > 0 && BotConnection::CurrentHp(zone) * 100 < zone.MaxHp() * 95;
	if ((tired || hurt) && !m_job.hunted && now_ms - m_stopped_ms > 1000) {
		Do("resting", (tired ? "mana " + std::to_string(zone.Profile().mana) + "/" + std::to_string(most)
		                     : "hp " + std::to_string(BotConnection::CurrentHp(zone)) + "/" + std::to_string(zone.MaxHp())));
		Sit();
	}
	else if (m_job.hunted)
		Stand(); // sitting, every blow lands, and it draws them
	else if (!tired && !hurt)
		Do(m_orders.stay ? "staying here" : "waiting");
}

void Bot::Eat(uint64_t now_ms)
{
	// EQ_Character::AutoEat every 46 s: the first drink and food in the general slots and their bags.
	if (now_ms - m_eat_ms <= 46000)
		return;
	m_eat_ms = now_ms;
	ZoneSession &zone = m_connection.Zone();
	auto have = [&](int type) -> int16_t {
		auto is = [&](int16_t slot) {
			auto it = zone.Items().find(slot);
			return it != zone.Items().end() && it->second.item_class == 0 && it->second.item_type == type;
		};
		for (int16_t s = Inventory::FirstGeneral; s <= Inventory::LastGeneral; ++s) {
			if (is(s))
				return s;
			auto it = zone.Items().find(s);
			if (it == zone.Items().end() || it->second.item_class != 1)
				continue;
			for (int n = 0; n < it->second.bag_slots; ++n)
				if (is(Inventory::BagSlot(s, n)))
					return Inventory::BagSlot(s, n);
		}
		return -1;
	};
	if (zone.Profile().thirst < 3000)
		if (int16_t slot = have(15); slot >= 0)
			zone.Consume(slot, 2, false);
	if (zone.Profile().hunger < 3000)
		if (int16_t slot = have(14); slot >= 0)
			zone.Consume(slot, 1, false);
}

int Bot::MaxMana() const
{
	// GameValues::MaxMana's sum, without the alternate abilities and the cut for items over our level.
	const ZoneSession &zone = m_connection.Zone();
	const ZoneProfile &me = zone.Profile();
	if (me.class_id == 1 || me.class_id == 7 || me.class_id == 9)
		return 0;
	// Paladins, rangers, shadow knights and beastlords have none of their own before level 9.
	const bool hybrid = me.class_id == 3 || me.class_id == 4 || me.class_id == 5 || me.class_id == 15;
	const int level = hybrid && me.level < 9 ? 0 : me.level;
	bool wisdom = WisdomCaster(me.class_id);
	int stat = wisdom ? me.wis : me.int_;
	int item_mana = 0;
	for (const auto &[slot, item] : zone.Items())
		if (slot >= 1 && slot <= 21 && item.item_class == 0) {
			stat += wisdom ? item.wis : item.int_;
			item_mana += item.mana;
		}
	stat = std::clamp(stat + m_buffs.Total(wisdom ? 9 : 8, false), 0, 255);
	if (stat > 200)
		stat = (stat - 200) / 2 + 200;
	if (stat > 100)
		stat += (stat - 100) * 3 / 2;
	return level * 15 + level * 15 * stat / 200 + item_mana + std::min(m_buffs.Total(97, false), 500);
}

// ---- Moving

Place Bot::Here() const
{
	const ZoneProfile &me = m_connection.Zone().Profile();
	return {me.x, me.y, me.z};
}

Place Bot::Level(const ZoneSpawn &spawn) const
{
	// The server's z is the middle of the body (ModelHeightOffset): 5/8 of its height over the feet.
	auto height = [](const ZoneSpawn &s) { return s.size > 0 ? s.size : 6.0f; };
	// Not of all of them (Mob::GetZOffset has its exceptions), and for a giant that's much: by the floor it's on.
	if (float z = 0; spawn.npc == 1 && m_routes && m_routes->Walls().Floor(PlaceOf(spawn), 1, height(spawn) + 2, z))
		return {spawn.x, spawn.y, z + BodyHeight()};
	return {spawn.x, spawn.y, spawn.z + (height(m_connection.Zone().Self()) - height(spawn)) * 0.625f};
}

float Bot::MostSpeed() const
{
	return WholeTenths(RunSpeed + m_buffs.SpeedModifier(RunSpeed, true));
}

float Bot::BodyHeight() const
{
	const float size = m_connection.Zone().Self().size;
	return (size > 0 ? size : 6.0f) * 0.625f;
}

float Bot::Easing(const Place &goal) const
{
	return std::max(FlatDistance(Here(), goal) * 0.08f, 0.2f);
}

Place Bot::WayTo(const Place &goal, const std::string &whose, uint64_t now_ms)
{
	constexpr uint64_t SayMs = 15000;
	Place next = m_route.Next(m_routes, Here(), goal, BodyHeight(), now_ms);
	if (m_routes && m_route.Kind() == RoutePlan::Kind::None && now_ms - m_no_way_ms > SayMs) {
		m_no_way_ms = now_ms;
		m_log("no way to " + whose + " on the map: straight there");
		if (on_doing)
			on_doing("going straight to " + whose, "the map shows no way there");
	}
	return next;
}

Place Bot::AlongTrail(const Place &goal, const std::string &whose, uint64_t now_ms)
{
	if (m_routes && m_trail.Away(Here(), goal) > OnTrail)
		return WayTo(goal, whose, now_ms);
	return m_trail.Next(Here(), goal);
}

void Bot::Walk(const Place &to, uint64_t now_ms, float speed)
{
	Stand();
	const float most = MostSpeed();
	if (most < 0.1f) { // rooted
		Stop(now_ms);
		return;
	}
	speed = speed > 0 ? std::min(speed, most) : most;
	const float before = m_walk.speed;
	m_walk.at = Here();
	m_walk.Step(to, speed, static_cast<float>(m_moving ? now_ms - m_step_ms : 50));
	KeepAboveGround();
	m_step_ms = now_ms;
	m_moving = true;
	SendWalk();
	if (m_walk.speed != before) // a tenth is less than SetMovement tells of by itself
		m_connection.Zone().FlagMovement();
}

void Bot::Stop(uint64_t now_ms)
{
	// Slowing down as everyone sees it, a step or two.
	m_walk.at = Here();
	m_walk.heading = m_connection.Zone().Profile().heading;
	m_walk.Coast(static_cast<float>(now_ms - m_step_ms));
	if (m_moving)
		KeepAboveGround();
	m_step_ms = now_ms;
	SendWalk();
	if (!m_moving)
		return;
	m_stopped_ms = now_ms;
	if (m_walk.Still()) {
		m_moving = false;
		m_connection.Zone().FlagMovement();
	}
}

// Its height goes evenly to where it's going, and between here and there the ground may be higher: a hill's. Under it
// others see the bot black, or not at all.
void Bot::KeepAboveGround()
{
	if (!m_routes)
		return;
	constexpr float Climb = 4;
	const float body = BodyHeight();
	Place feet = {m_walk.at.x, m_walk.at.y, m_walk.at.z - body};
	m_routes->Walls().Raise(feet, std::max(Climb, FlatDistance(Here(), m_walk.at) * 1.2f));
	m_walk.at.z = feet.z + body;
}

void Bot::SendWalk()
{
	ZoneMovement m;
	m.x = m_walk.at.x;
	m.y = m_walk.at.y;
	m.z = m_walk.at.z;
	m.heading = m_walk.heading;
	m.speed = m_walk.speed > 0 ? m_walk.speed + 0.01f : 0; // sent in tenths, cut
	m.dx = m_walk.vx;
	m.dy = m_walk.vy;
	m_connection.Zone().SetMovement(m);
}

void Bot::Face(const Place &at)
{
	const ZoneProfile &me = m_connection.Zone().Profile();
	if (FlatDistance(Here(), at) < 0.5f)
		return;
	ZoneMovement m;
	m.x = me.x;
	m.y = me.y;
	m.z = me.z;
	m.heading = HeadingTo(Here(), at);
	m.dx = m_walk.vx;
	m.dy = m_walk.vy;
	m_connection.Zone().SetMovement(m);
}

void Bot::Stand()
{
	if (m_connection.Zone().Self().stance != Standing)
		m_connection.Zone().SetStance(Standing);
}

void Bot::Sit()
{
	if (m_connection.Zone().Self().stance != Sitting)
		m_connection.Zone().SetStance(Sitting);
}

void Bot::SetAttacking(bool on)
{
	if (on == m_attacking || !m_connection.InZone())
		return;
	ZoneSession &zone = m_connection.Zone();
	if (on)
		Target(m_enemy);
	zone.SendAutoAttack(on);
	m_attacking = on;
}
