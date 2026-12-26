#pragma once

// What the in-game windows' gauges and labels show (eqgame's fn_GetGaugeLabelFromEQ @0043600d and
// fn_GetLabelFromEQ @00436680), from the zone session and our target. The EQTypes so far:
//   gauges  1 HP (with our name), 2 mana, 3 stamina, 4 and 5 experience and AA experience (the
//           zone's 0..330, OP_ExpUpdate and OP_AAExpUpdate, * 3.03031), 6 the target's HP (with its name), 7 our
//           cast's time left, 9 and 10 the spellbook's memorizing and scribing, 16 our pet's
//   labels  1 our name, 2 our level, 3 our class (its title from 51), 4 our deity, 5..11 STR, STA,
//           DEX, AGI, WIS, INT, CHA (base and worn items), 12..16 the poison, disease, fire, cold
//           and magic resists, 17 and 18 our HP and max HP, 22 AC, 23 ATK, 24 and 25 our weight
//           and how much we can carry, 28 the target's name, 29 the target's HP percent, 45..59
//           our buffs' names
// Others draw an empty gauge and keep a label's own text.
// Our buffs and the worn items' effects count (TotalSpellAffects with the items) in the stats, the
// resists, AC, max HP and max mana, as eqgame adds them, and our AAs (core/alt_adv.h) in the stats,
// the resists, their caps, max HP and max mana. Being berserk (OP_BerserkStart) counts in STR and
// ATK; being drunk in STR, STA, DEX, WIS, INT, to-hit and defense; the Resistant Discipline in the
// resists. What none of these count yet: the skill caps (GetSkillLimit: the zone keeps our skills
// to them, and Skill holds them as EQ_Character::Skill does).

#include "../core/alt_adv.h"
#include "sidl.h"
#include "zone_session.h"

#include <cstdint>
#include <functional>
#include <map>

class Buffs;
class Group;
class EqStr;
class SpellBook;
class SpellCast;
class SpellFile;
class ZoneSession;
struct ZoneItem;
struct ZoneProfile;
struct ZoneSpawn;

class GameValues : public SidlValues
{
public:
	const ZoneSession *zone = nullptr;
	const EqStr *eqstr = nullptr; // for the class and deity names; null: English
	const SpellFile *spells = nullptr; // for the item display's spells; null: none known
	int air_supply = 100, max_air_supply = 100; // EQ_PC's AirSupply and MaxAirSupply, for the breath gauge
	const SpellBook *spell_book = nullptr; // for its gauges
	const SpellCast *spell_cast = nullptr; // for the casting gauge
	const Buffs *buffs = nullptr; // the spells on us; null: none
	const Group *group = nullptr; // the group's members (the group window's gauges)
	bool player_pets = true;      // CPlayerWnd+0x144, its menu's Pet Display: PetHP shown with a pet
	uint64_t now_ms = 0;          // the frame's (pinstCDisplay->GameTimeMs: a buff blinks by it)
	bool buff_timers = true;      // ours: the time left on each buff's icon (BuffTimers)
	bool quest_items = false;        // ours, SINGLE PLAYER only: QUEST ITEM in the item display (QuestJournal, quest_journal.h)
	bool enhanced_item_info = false; // ours, SINGLE PLAYER only: the item display's additions (EnhancedItemInfo, item_info.h)
	uint16_t target = 0; // spawn id; 0 none
	bool running = true; // run mode (eqgame's @0079856d), not walking
	bool attacking = false; // auto attack (__Attack)
	bool range_ready = false; // __RangeAttackReady
	float heading = 0;   // ours, 0..512 (a compass item points by it)
	bool fv_rules = false, auto_identify = false; // OP_LogServer's (WorldSession)
	std::function<bool(int16_t slot)> bag_open; // the bag in a slot has its window open (EQ_Container::Open)

	int Gauge(int eq_type, std::string &text) override;
	bool Label(int eq_type, std::string &text, uint32_t &color) override;

	// Null without one. Ourselves (F1) as the target window shows us: our name, and our HP in percent.
	const ZoneSpawn *Target() const;
	const ZoneSpawn *Pet() const;    // our pet: our ActorInfo's PetID (ZoneSession::MyPetId), if it's here

	// EQ_Character::Max_Mana (@004b9483): level and INT or WIS (EQ_Character::Int and Wis, as Stat
	// has them), plus the worn items' mana (AntiTwinkAdj) and the buffs' and worn effects' (97, to
	// 500).
	int MaxMana() const;
	// Our AltAdvManager character: class, level, expansions, points and ranks.
	AltAdv::Character AltAdvCharacter() const;
	// The hit points worn items add (slots 1..20, Client::CalcItemBonuses), which the zone leaves
	// out of our current hit points.
	static int WornHp(const std::map<int16_t, ZoneItem> &items);
	// EQ_Character::Max_HP (@004b92ec), worked out as eqgame does rather than the zone's (which it
	// sends only when our HP changes, so not when a buff fades at full health): our level times
	// the class's HP a level (by level), STA's bonus on that (CalculateStaminaHPBonus @004b92bf:
	// STA over 255 counts half, / 300), the worn items' HP (CalculateBaseHP @004b917d,
	// AntiTwinkAdj), our buffs' (69) and 5, to 32767. Without `buffs`, as it would be without them.
	// Not the AAs' (CalculateMaxHPAA), nor the HP of the food we'd eat next (CalculateBaseHP's).
	int MaxHp(bool buffs = true) const;
	// EQ_Character::Cur_HP (@004b912f): the zone's, with the worn items', no more than MaxHp.
	int CurHp() const;

	// EQPlayer_SkillUsed (@0050ba7e): the skill an ItemType is used with; 28 (hand to hand) for
	// what isn't a weapon.
	static int SkillUsed(int item_type);
	// EQ_Equipment::IsWeapon (@004cd9c2): not arrows or throwing items (27, 28), nor 43 and 44,
	// and with damage.
	static bool IsWeapon(const ZoneItem &item);

	// The rest are ours, from the zone session (0 without one).
	// EQ_Character::Skill (@004b8efd): ours, held (but for a GM) to GetSkillLimit at our level, or up
	// to two past it to the highest reached (Skills::LevelLimit; a 254 or 255 is held to it too), and
	// to our race's own level at the least; a buff's SPA 122 on that skill takes its percent off; then,
	// under 252, the most a worn item's skill mod adds, in percent, and for pick lock the lockpicks on
	// the cursor's, to 252.
	int Skill(int skill) const;
	// EQ_Character::AntiTwinkAdj (@004bdbab): an item's value, scaled down by our level below its
	// recommended level, or else by our skill (its SkillUsed) below its recommended skill; never
	// under 1.
	int AntiTwinkAdj(const ZoneItem &item, int value) const;
	// A stat (5..11, as the labels number them) with what worn items add (AntiTwinkAdj), the
	// food and drink we'd eat next (FoodAndDrink) and our buffs (EQ_Character::Str @004bafcb...:
	// TotalSpellAffects 4..10), the innate AAs' 2 a rank, to its cap (CalculateMaxStatAA2: 1..255,
	// past 255 from level 61), and its base. STR has berserk's level / 10 + 9 under 56 drunk, or
	// from there (Drunkness - 40) / 16. AGI (EQ_Character::Agi @004bb5d8) is then brought down by
	// encum_factor.
	int Stat(int eq_type, int &base) const;
	// EQ_Character::save_poison, save_disease, save_fire, save_cold and save_magic (@004bae34,
	// @004bac4f, @004ba8c1, @004baa95, @004ba710): a resist (12..16, as the labels number them),
	// to 500, and its base (basesave_*: by race, and a monk's disease and poison by level from 51).
	// What worn items add (AntiTwinkAdj), the food and drink we'd eat next, the innate AAs' 2 a
	// rank, our buffs (that resist's effect, 46..50, and 111 all of them), a warrior's half level
	// to magic, and the classes' bonuses: a monk's fire, a ranger's fire and cold, a beastlord's
	// cold and disease, a paladin's and a shadow knight's disease, a rogue's and a shadow knight's
	// poison, more each level from 50, and the Resistant Discipline's (OP_DisciplineChange's 30).
	int Resist(int eq_type, int &base) const;
	// EQ_Character::cur_encumbrance (@004bbb78): what the cursor, worn and general slots and the
	// bags in them weigh (less a bag's weight reduction), and the coins, a fortieth of a pound
	// each (less what the best of items 17201..17230 in a general slot takes off them).
	int Weight() const;
	// EQ_Character::encum_factor (@004bb9c7): what AGI is multiplied by. A half under 20% of our
	// HP and 50 HP, three quarters under 33% and 100 (from level 4); less half of what we carry
	// over our STR, over our STR; never under 0, and all of it in the Bazaar (zone 151).
	double EncumFactor() const;
	// EQ_Main_CalcDefense (@004712bc): the inventory window's AC, (EQ_Character::ac + compute_defense)
	// * 1000 / 847. ac (old_ac @004b98a7, without the soft caps): the worn items' AC (AntiTwinkAdj),
	// four thirds of it for all but the casters (11..14), with the class's bonus (GetClassACBonus
	// @004b961b: a monk's by weight, a rogue's and a beastlord's by AGI, an iksar's by level), a
	// third of defense (half for the casters), our buffs' AC (1) over 4 (3 for the casters) and AGI
	// over 70 / 20. compute_defense (@004b9d19): defense * 400 / 225 and AGI's bonus
	// (defense_agility_bonus @004b9c7d), at least 1. Without `buffs`, as it would be without them.
	int Ac(bool buffs = true) const;
	// CalcATKValue (@0043655a): the inventory window's ATK, (offense + compute_tohit) * 1000 / 744,
	// with the primary's skill (hand to hand without a weapon there). compute_tohit (@004b9b96):
	// offense (the skill) + 7 and the weapon's skill, and berserk's level * 2 / 5 while Drunkness /
	// 2 is 20 or under (past it, an unknown value of the drunkenness instead: not ours). offense (@004b9dda): the weapon's skill,
	// (STR * 2 - 150) / 3 for STR over 74 (DEX for archery and throwing), and a ranger's level * 4
	// - 216 above 54.
	int Atk() const;

	// EQ_Character::TotalSpellAffects(spa, 1): our buffs' total of an effect and the worn items'
	// effects' (a type 2 effect on a worn item), as a short; 0 without buffs.
	int SpellTotal(int spa) const;
	// compute_tohit's and compute_defense's drunkenness: past 20 (Drunkness / 2) the value times
	// (110 - that) / 100, no more than itself.
	int DrunkFactor(int value) const;

	// EQ_Character::KunarkClass (@004bc06a): a class's name, or its title from level 51.
	static std::string ClassTitle(const EqStr *eqstr, int class_id, int level);
	// CEverQuest_GetClassDesc (@0052d5f1): a class's name, whatever the level; UNKNOWN CLASS
	// outside 1..32.
	static std::string ClassDesc(const EqStr *eqstr, int class_id);
	// CEverQuest's deity description (@0052ea51): Agnostic for anything but 201..216.
	static std::string DeityName(const EqStr *eqstr, int deity);

private:
	mutable ZoneSpawn m_me; // Target()'s when it's us
};
