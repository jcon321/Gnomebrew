// Ours, where there are bots (single player): while auto attack's on, our own character uses its combat abilities
// by itself, as its bots do, whoever of them we're playing. The best of those on the one timer (strikes.h), and as
// a warrior, paladin or shadow knight, who's the group's tank, Taunt when our target's on somebody else. Through
// UseSkill, as a click on its button would; the button still works. Never Mend.

#include "frontend.h"
#include "inventory.h"
#include "skills.h"
#include "strikes.h"

#include <cmath>

void FrontEnd::AutoAbilities()
{
	constexpr uint8_t Standing = 100;
	constexpr int Taunt = 73;
	constexpr uint64_t StabWaitMs = 5000; // for its back to turn to us: from in front it's only one more swing
	constexpr uint64_t HittingMs = 4000;  // what it hit last is whom it's on
	const bool strike = m_abilities.Ready(Strikes::Kick); // any of them: they've one timer
	if (!strike)
		m_strike_ready_ms = m_now_ms;
	if (!m_config.auto_abilities || !BotsAllowed() || !m_attack || m_dead || m_stunned || !m_safelock.empty() ||
		m_zone.Self().stance != Standing || m_spell_cast.Casting())
		return;
	const uint16_t id = Target();
	auto it = m_zone.Spawns().find(id);
	if (it == m_zone.Spawns().end() || it->second.npc != 1)
		return;
	const ZoneProfile &me = m_zone.Profile();
	const bool tank = me.class_id == 1 || me.class_id == 3 || me.class_id == 5;
	const bool taunt = tank && Skills::HasSkill(me, Taunt) > 0 && m_abilities.Ready(Taunt) && m_foe == id &&
		m_foe_on != 0 && m_foe_on != m_zone.MySpawnId() && m_now_ms - m_foe_ms < HittingMs;
	if ((!strike && !taunt) || !CanIHitTarget(id, 0, true))
		return;
	if (taunt)
		m_abilities.Use(Taunt, m_now_ms);
	if (!strike)
		return;
	const Strike best = Strikes::Best(Strikes::StrikerOf(me, m_zone.Items(), me.race)); // DoAttack goes by our own race
	if (best.skill == 0)
		return;
	if ((m_mounts.Mounted() || m_buffs.HasAffect(113)) && best.skill != Strikes::Kick && best.skill != Strikes::Bash)
		return; // UseSkill's refusal on horse back
	if (best.skill == Strikes::Backstab && m_now_ms - m_strike_ready_ms < StabWaitMs) {
		const ZoneSpawn &enemy = it->second;
		const float angle = enemy.heading * 2 * 3.14159265f / 512;
		if ((me.x - enemy.x) * std::sin(angle) + (me.y - enemy.y) * std::cos(angle) > 0)
			return; // in front of it
	}
	m_abilities.Use(best.skill, m_now_ms);
}
