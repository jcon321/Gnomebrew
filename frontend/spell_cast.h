#pragma once

// Our own casting from the spell gems: eqgame's EQ_Character::CastSpell (@004c483b) for a gem,
// StopSpellCast (@004cb510), what the zone's answers do (msg_launchspell_info's 3 @004dd19d, the
// OP_ManaChange handler @004e4509, CEverQuest_StartCasting @0052cbe7 for us) and the casting
// window (CCastingWnd @0040a10f, its gauge GetSpellCastingTime @00435f28). The state is the local
// player's ActorInfo's (CastingSpellId, CastingSpellGemNumber, CastingTimeout, CastingSpellCastTime,
// RecastTimeout[8], FizzleTimeout) and the spell bar's two counters: the zone's answers it waits for
// (DAT_007d0254, which the book's requests share) and the casts (DAT_007d0258).
//   - A gem's left click (CCastSpellWnd::HandleSpellLeftClick @0040a4f5, /cast n): with its recast
//     and the last spell's recovery past, and nothing being cast, CastSpell if the bar isn't waiting;
//     otherwise a bard's song stops (StopSpellCast2), or "You haven't recovered yet..." (12029).
//   - CastSpell's checks, each with its message: CEverQuest_IsOkToTransact (12440; nothing said for
//     an item): not on a ship, nor with a merchant, bank, trade, loot... window up; standing
//     (12441), not casting already (12442), the
//     level (12443), seeing the target for a detrimental spell or a dispel (108, CastRay), on the deity
//     teams' server no beneficial spell on a player of another team (210, not for a GM), standing
//     again (213, a bard's song: conscious, 212), a recourse spell not on ourselves (210), the mana
//     (199), then by the target type: a target (214), in range (100; spell range, 2D), within 40 of
//     our height for a targeted AE, and of the body type the spell needs (216..226); a pet spell
//     targets our pet (214 without one), an enchantment needs an item held (233).
//   - Then: CastingTimeout = now + the cast time, the spell and the gem; OP_CastSpell with the
//     target; every gem's recast and the recovery 10 seconds off (until the zone answers), and the
//     bar waits (both counters, not for a bard's song).
//   - The zone's answers: OP_BeginCast starts nothing of ours (it's already going) unless we
//     weren't casting; OP_MemorizeSpell 3 (it went off) sets the gem's recast (the spell's recast
//     time) and the recovery (the spell's recovery time, none for a bard), and takes the gem off the
//     cast; OP_ManaChange ends the cast (StopSpellCast 3: the counters down, the spell, gem and timeout
//     cleared), and if the gem is still on it (an interrupt or a fizzle), that gem and the recovery
//     are ready at once. The zone's OP_TokenText says why.
//   - A bard's song keeps going until a gem click stops it (StopSpellCast 0: an empty
//     OP_ManaChange, "Your song ends."), and gems without a recast time come back at once.
//   - The casting window shows while GetSpellCastingTime has something: the time left of the cast,
//     0..1000, emptying (EQType 7).
// The cast time has the AAs' and the focus's modifiers (GetAACastingTimeModifier,
// GetFocusCastingTimeModifier, spell_focus.h), the range the focus's (GetFocusRangeModifier).
// Past the standing, divine aura and stun checks our invisibility, hiding and sneaking end, whether
// or not the cast gets any further (Abilities::CastEndsInvisibility).
// Not done: Modulation and Mystical Transvergance's checks (items and abilities, not gems), and
// the spell_crc (the zone ignores it).
//   - Our own interrupt (StopSpellCast 1, only from msg_stat_change's SpawnAppearance 0x12 clearing
//     our link death): a spell, not a song, says "Your spell is interrupted." (439, 0x121) and
//     sends OP_SpellTextMessage "%1's casting is interrupted!" (12478) for the zone to pass on, with
//     no OP_ManaChange; a song ends "Your song ends abruptly." (12686). ApplyDamage's stun branch
//     also calls it, but only falls, the environment and drowning reach ApplyDamage, with no
//     attacker, so it never runs.
//   - An item's click effect (gem 10): not while something's cast (but a bard's song); a
//     must-equip effect only worn (179), a class-checked one only by those who can use it (181),
//     either from its EffectLevel1 (136); a stackable item (IsStackable 1) never; out of charges
//     (182). No mana; a potion's targeted spell lands on us; no cast time of ours (the zone's
//     OP_BeginCast starts it); OP_CastSpell with the item's slot.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class Buffs;
class EqStr;
class SpellFile;
class WindowManager;
class ZoneSession;
struct SpellInfo;
struct ZoneCast;
struct ZoneItem;
struct ZoneSpawn;

class SpellCast
{
public:
	struct Host
	{
		std::function<uint16_t()> target;           // our target's spawn id; 0 none
		std::function<void(uint16_t)> set_target;   // a pet spell targets our pet (pinstTarget)
		std::function<bool(uint16_t)> can_see;      // CastRay from us to a spawn
		std::function<void(const std::string &, int)> chat;
		std::function<int(int)> total;              // TotalSpellAffects of an SPA (divine aura, 40)
		std::function<bool()> stunned;              // StunnedState 1
		std::function<uint32_t()> ruleset;          // the server's (DAT_006ec740): 4 the deity teams
		const Buffs *buffs = nullptr;               // for the focus effects (GetFocusEffect)
		std::function<int(const SpellInfo &)> aa_cast_modifier; // GetAACastingTimeModifier
		// The other windows' waits for the zone (a combine, a merchant's, the loot window's, the
		// trainer's, the ground's, a poison's, an ability's): DAT_007d0254's and DAT_007d0258's.
		std::function<bool()> others_busy;
		std::function<bool()> others_waiting;
		std::function<bool()> ok_to_transact; // CEverQuest_IsOkToTransact
		std::function<void()> end_invisibility; // Abilities::CastEndsInvisibility
	};
	static constexpr int AbilityGem = 9; // CastSpell's gem for Lay on Hands and Harm Touch

	void Attach(WindowManager &windows, ZoneSession &zone, const SpellFile *spells, const EqStr *eqstr, Host host);
	void Reset(); // a new zone: nothing cast, nothing waited for
	// Ours (bots): the cast going and the timers, for whoever runs the character next.
	struct State
	{
		int spell = -1, gem = 0;
		uint64_t timeout = 0;
		int cast_ms = 0;
		uint64_t recast_ms[8] = {};
		uint64_t fizzle_ms = 0, ability_ms = 0;
		int waiting = 0, casts = 0;
	};
	static constexpr int GoneOffGem = 0xff; // State::gem once the zone says the spell went off
	static constexpr uint64_t AnswerWaitMs = 10000; // a gem's recast while the zone hasn't answered
	State Save() const;
	void Restore(const State &state);

	// HandleSpellLeftClick, without a book spell on the cursor.
	void GemClicked(int gem, uint64_t now_ms);
	// /stopsong (@004f5c74): a bard's StopSpellCast2 (StopSpellCast 0 of whatever's cast, a song
	// or not, or nothing); anyone else, nothing.
	void StopSong();
	// msg_stat_change's SpawnAppearance 0x12 of 0 on us: StopSpellCast2(1), an interrupt of ours.
	void Interrupted();
	// CastSpell(9, spell) for UseSkill's Lay on Hands (87) and Harm Touch (88); AbilityReady is its
	// timer (ActorInfo's RecastTimeout[9]: 10 s while the zone answers, then the spell's recast).
	bool CastAbility(int spell, uint64_t now_ms);
	bool AbilityReady(uint64_t now_ms) const;
	// CastSpell for an item's click effect (gem 10, CInvSlot_DoDrinkEatPoison): from the slot it's in.
	bool CastItem(const ZoneItem &item, int16_t slot, uint64_t now_ms);
	// The zone's: ZoneSession::Event's SpellMemorized, SpellForgotten, SpellRecast, ManaChanged.
	void ZoneEvent(int type, int id, int value, uint64_t now_ms);
	void CastBegan(const ZoneCast &cast, uint64_t now_ms); // OP_BeginCast, anyone's
	void Frame(uint64_t now_ms); // CCastingWnd::OnProcessFrame: the casting window up while casting

	bool Casting() const; // IsValidSpellIndex(CastingSpellId)
	// Casting anything but a bard's own song (EQ_Character_BardCastBard): CInvSlot::HandleLButtonUp
	// does nothing then.
	bool CastingNonSong() const { return Casting() && !BardSong(Spell(m_spell)); }
	// RefreshSpellGemButtons: the gem can be cast (its spell's there, its recast and the recovery
	// past, nothing being cast).
	bool GemReady(int gem, uint64_t now_ms) const;
	int Gauge() const; // GetSpellCastingTime, at the last Frame: 0..1000 left, -1 not casting

	// The spell bar's answers to wait for (DAT_007d0254): the book's requests count too.
	bool Waiting() const { return m_waiting != 0; }
	// DAT_007d0254 as a whole, ours and the other windows': no memorizing, scribing or forgetting.
	bool Busy() const { return m_waiting != 0 || (m_host.others_busy && m_host.others_busy()); }
	// DAT_007d0254 or DAT_007d0258 not 0, ours or the other windows': no gem cast, no transaction.
	bool AnyWait() const { return Busy() || m_casts != 0 || (m_host.others_waiting && m_host.others_waiting()); }
	void Wait() { ++m_waiting; }
	void Answered() { m_waiting = m_waiting > 0 ? m_waiting - 1 : 0; }
	void ReleaseWaits() { m_waiting = m_casts = 0; } // OP_ReturnClientControl: both at 0

private:
	const SpellInfo *Spell(int id) const;
	void Say(uint32_t id, const std::string &fallback, int type);
	bool BardSong(const SpellInfo *spell) const; // EQ_Character_BardCastBard: ours, a bard's
	bool CastSpell(int gem, uint64_t now_ms);
	// CastSpell's first check, CEverQuest_IsOkToTransact: "You are too distracted to cast a spell
	// now!" (12440), an item's cast without a word. True when it stops the cast.
	bool Distracted(bool item);
	// CastSpell's checks after standing, for a gem and an item alike: divine aura (SPA 40, 174) and
	// stunned (175), in 0x121. True when one stops the cast.
	bool Incapacitated();
	// CastSpell's check of Modulation and Mystical Transvergance: 263 when the first effect's base
	// would take all our HpMax, 236 within 300 s of the last (by the clock, kept in the profile);
	// else now is the last, whether or not the cast gets any further. True when it stops the cast.
	bool Modulated(int spell, const SpellInfo &info);
	// What CastSpell does for a gem and an item alike, from that check on; `item` null for a gem.
	bool Cast(int gem, int spell, const SpellInfo &info, const ZoneItem *item, int16_t slot, uint64_t now_ms);
	// What's in the way at `target` for target types that need one (LAB_004c50ba, LAB_004c5141):
	// 0 nothing, or the message.
	uint32_t CheckTarget(const SpellInfo &spell, uint16_t target, bool area) const;
	void StopSpellCast(int how, int spell);

	WindowManager *m_windows = nullptr;
	ZoneSession *m_zone = nullptr;
	const SpellFile *m_spells = nullptr;
	const EqStr *m_eqstr = nullptr;
	Host m_host;

	int m_spell = -1;       // CastingSpellId
	int m_gem = 0;          // CastingSpellGemNumber; 0xff once the zone says it went off
	uint64_t m_timeout = 0; // CastingTimeout: when the cast time runs out; 0 none
	int m_cast_ms = 0;      // CastingSpellCastTime: 0, the spell's own
	uint64_t m_recast_ms[8] = {}; // RecastTimeout
	uint64_t m_fizzle_ms = 0;     // FizzleTimeout: the recovery
	uint64_t m_ability_ms = 0;    // RecastTimeout[9] (ActorInfo+0xfc): Lay on Hands and Harm Touch
	int m_waiting = 0;      // DAT_007d0254
	int m_casts = 0;        // DAT_007d0258
	uint64_t m_now_ms = 0;  // the last Frame's
};
