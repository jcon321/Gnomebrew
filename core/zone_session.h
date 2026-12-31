#pragma once

// One zone server connection, driven by Pump(). The handshake follows eqgame.exe:
//   ZoneAuthenticate (@0054c80d)       connect, OP_DataRate (float), then
//   GetZoneInfoFromNetwork (@0053d026) OP_ZoneEntry {crc32(name), name[64]}
//                                      <- OP_PlayerProfile (deflated + encrypted), OP_ZoneEntry, OP_ZoneSpawns...
//   CEverQuest_EnterZone (@0053d2c4)   OP_ReqNewZone (name)          <- OP_NewZone
//   CEverQuest::DoMainLoop (@0053df6e) OP_ReqClientSpawn             <- doors, objects, OP_SendExpZonein
//                                      OP_SendExpZonein              <- OP_SpawnAppearance (our id), OP_SendExpZonein
//                                      OP_ClientUpdate (our position) -> the server completes the connect
//   CEverQuest::MoveToZone_2 (@005460b5) leaving through a zone line: OP_ZoneChange {name, zone,
//                                      reason 0} and wait for its answer (IsZoneAvailable); on
//                                      success OP_DeleteSpawn (our id), and the zone answers
//                                      OP_LogoutReply and drops us. Then world again, zoning.
// Struct layouts are from EQMacEmu's common/patches/mac_structs.h and common/eq_packet_structs.h.

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class EqStr;
class PacketLogWriter;
class RdpSession;
class SpellFile;
struct PacketLog;
struct RdpStats;

// SpellBuff_Struct (10 bytes): a buff as eqgame keeps it (EQ_Character's Buff[15]).
struct ZoneBuff
{
	uint8_t type = 0;          // 0 none; 1 shown, for ever; 2 shown, counting down; 4 its effects turned round (a tap's, on its caster)
	uint8_t level = 0;         // the caster's
	uint8_t bard_modifier = 0; // a song's instrument (10 none)
	uint8_t activated = 0;     // the spell's Activated
	int16_t spell = -1;
	int16_t duration = 0;      // ticks left (6 s each); -1 for ever
	uint16_t counters = 0;     // a rune's left, or a poison's or disease's counters
};

struct ZoneProfile
{
	std::string name;
	std::string last_name;
	uint8_t level = 0;
	uint16_t race = 0;
	uint16_t class_id = 0;
	uint8_t gender = 0;
	uint16_t deity = 0;
	// EQ_Character's GuildId and GuildStatus (the profile @4946 and @4967): ours, kept apart from our
	// spawn's, as msg_stat_change, the guild's disbanding and the invites read and change them.
	int16_t guild_id = -1;
	uint8_t guild_rank = 0; // 0 member, 1 officer, 2 leader
	int16_t cur_hp = 0;
	int16_t mana = 0;
	uint32_t exp = 0;    // the profile's total, then OP_ExpUpdate's 0..330 of the way through the level
	int32_t aa_exp = 0;  // OP_AAExpUpdate's 0..330 of the way to the next AA point
	int16_t aa_unspent = 0;
	int8_t aa_percentage = 0; // how much of our experience goes to AAs
	// Our rank in each AA by its id (ActorInfo's AAAbilities): the profile's aa_array (with an
	// expansion past Velious, as EQPlayer::EQPlayer reads it), then OP_RespondAA's. [0] is
	// OP_RespondAA's points spent.
	uint8_t aa_ranks[227] = {};
	uint8_t gm = 0; // the profile's GM flag (EQ_Character+0x1362): the AA window shows ids
	// Our features as the profile came (EQ_Character+0xae and 0x152e..0x1533), what CFacePick's Cancel puts back.
	uint8_t face = 0, hair_color = 0xff, beard_color = 0xff, eye_color1 = 0xff, eye_color2 = 0xff, hair_style = 0xff,
		beard = 0xff;
	int16_t str = 0, sta = 0, cha = 0, dex = 0, int_ = 0, agi = 0, wis = 0; // base stats, without items or spells
	int8_t fatigue = 0; // 0 rested .. 100 exhausted (OP_Stamina keeps it up to date)
	int32_t hunger = 0, thirst = 0; // 0 .. 6000 eaten and drunk (the profile's, then OP_Stamina's)
	int16_t air_remaining = -1;     // the profile's AirSupply (5900; EQ_Character+0x1708); -1 not sent
	int16_t drunk = 0;  // Drunkness: 0 .. 200, the profile's intoxication, up with alcohol, down 1 every 6 s
	uint8_t languages[32] = {}; // skill in each language, 0..100
	float x = 0, y = 0, z = 0, heading = 0;
	uint32_t zone_id = 0;
	uint32_t bind_zone = 0; // the first bind point's zone (EQ_PC's ZoneBoundId): where we go when we die
	float bind_x = 0, bind_y = 0, bind_z = 0; // and where in it (ZoneBoundX, ZoneBoundY, ZoneBoundZ)
	int32_t platinum = 0, gold = 0, silver = 0, copper = 0;
	int32_t bank_platinum = 0, bank_gold = 0, bank_silver = 0, bank_copper = 0;
	int32_t cursor_platinum = 0, cursor_gold = 0, cursor_silver = 0, cursor_copper = 0; // coins on the cursor
	int32_t trade_coins[4] = {}; // ours in the trade window, platinum first (CTradeWnd's, not the profile's)
	uint32_t birthday = 0;       // when the character was made (a time_t)
	uint32_t minutes_played = 0; // as of the profile (ZoneSession::MinutesPlayed carries it on)
	// By skill id (50 is swimming): 255 the class never has it, 254 it does at a later level,
	// 0 it has it untrained.
	int16_t skills[100] = {};
	int16_t practice_points = 0; // PracticePoints (+0x98): training sessions to spend at a guildmaster
	// EQ_Character+0x1360 (the profile's level2 @4964): the highest level we've reached, raised by
	// OP_LevelUpdate (and LevelUpAffects offline). EQ_Character::Skill and HasSkill take a level
	// under it as up to two more, to it.
	uint8_t highest_level = 0;
	uint32_t expansions = 0;     // +0xd3c: the expansions the account has (bits; 0x1f the skill caps')
	// +0xd14, profile byte 3352 (in a block EQMacEmu leaves 0, so each zone's profile clears it):
	// we're an NPC to fight (OP_GMBecomeNPC sets it). Read by eqspa_change_form, CastSpell's mana
	// check and encum_factor.
	bool become_npc = false;
	// ActorInfo+0x420, our /becomenpc of ourselves: the highest level we can fight then (0 any).
	int32_t npc_max_level = 0;
	// +0xd00, profile int 3332 (in the block EQMacEmu leaves 0): EQPlayer::DoAttack refuses any
	// attack while it's set. Nothing in eqgame sets it but the profile (EQ_PC's constructor clears it).
	int32_t attack_block = 0;
	// EQ_Character+0x1a3c (the profile's LastModulated @6720, a time_t): when Modulation or Mystical
	// Transvergance was last cast. CastSpell checks it and sets it.
	uint32_t last_modulated = 0;
	bool autosplit = false;      // IsAutoSplitEnabled: our share of a corpse's coins split with the group
	// EQ_Character+0xcb4 (the profile @3256): the boat we're on, by its spawn name; empty none.
	// DoPassageOfTime keeps it (the boat under us, cleared two seconds off one), and zoning in with
	// it set DoMainLoop puts us back on that boat.
	std::string boat;
	// groupMembers (EQ_PC+0x1390 in eqgame): the group's names as the zone has them, ours among them.
	std::string group_members[6];
	// The spells scribed in the book's 256 slots (eight to a page) and memorized in the eight gems,
	// by id; -1 for none (the profile's 0xFFFF). The zone's answers to the spell requests keep them.
	static constexpr int BookSlots = 256, Gems = 8;
	int16_t spell_book[BookSlots] = {};
	int16_t mem_spells[Gems] = {};
	// The buffs on us as we come into the zone (frontend/buffs.h keeps them from there).
	static constexpr int BuffSlots = 15;
	ZoneBuff buffs[BuffSlots];
};

// One entry of OP_SendZonepoints: where a zone line with teleport index `index` goes.
struct ZonePoint
{
	uint32_t index = 0;
	float y = 0, x = 0, z = 0, heading = 0; // the server's coordinates; 999999 (or heading 513) keeps ours
	uint16_t zone = 0;
};

// OP_NewZone (NewZone_Struct, 572 bytes), with the fallbacks CEverQuest::HandleWorldMessage
// applies when it copies the header into instEQZoneInfo.
struct ZoneInfo
{
	std::string short_name;
	std::string long_name;
	uint8_t zone_type = 0;
	uint32_t fog_color = 0xc0c0c0; // 0x00RRGGBB
	float fog_start = 500, fog_end = 600;
	float min_clip = 50, max_clip = 2400;
	uint8_t sky = 0;                 // sky.s3d type; 0 = no sky
	uint8_t time_type = 0;           // 1, 2 and 5 follow the time of day (outdoors)
	float gravity = 0.4f;            // per 50 ms tick, squared
	float safe_x = 0, safe_y = 0, safe_z = 0;
	// NewZone_Struct's underworld (instEQZoneInfo+0x1f8, DAT_0079897c): CDisplay::CheckForUnderFloor
	// sends our feet under it back to the safe point. CEverQuest::CEverQuest's -40000 until a zone's.
	float underworld = -40000;
};

struct ZoneSpawn
{
	uint16_t id = 0;
	std::string name;        // raw spawn name, e.g. "a_rat003"
	std::string surname;
	uint8_t level = 0;
	uint8_t class_id = 0;
	uint16_t race = 0;
	uint8_t gender = 0;
	// EQPlayer's Type, the spawn's NPC byte as it comes: 0 player, 1 NPC, 2 and 3 corpses. EQMacEmu
	// spawns a player's corpse as 3 and an NPC's as 2 (Corpse::FillSpawnStruct, against its own
	// struct's comment); EQPlayer::IDied makes any spawn that dies here 2 (BecomeCorpse).
	uint8_t npc = 0;
	uint16_t pet_owner = 0;
	uint8_t temporary_pet = 0; // Spawn_Struct's temporaryPet (EQPlayer+0x15c: set when it's 1)
	// ActorInfo's PetID: its pet, 0xffff none. Set by OP_Charm (anyone's), and ours as our pet
	// spawns (EQPlayer::EQPlayer, not a temporary one); ours cleared as it goes (~EQPlayer).
	uint16_t pet_id = 0xffff;
	// EQPlayer+0x120: Spawn_Struct's summoned_pc (97), SpawnAppearance 27 (msg_stat_change's 0x1b).
	// CPetInfoWnd::Update takes a race 127 pet with it set as an animation (Animation Empathy).
	int32_t summoned = 0;
	int16_t hp = 0;          // percent for everything but ourselves
	float x = 0, y = 0, z = 0;
	float heading = 0;       // 0..512, counterclockwise from north (spawn packets send 256ths)
	uint8_t gm = 0;
	uint8_t anon = 0;        // 1 anonymous, 2 roleplaying
	uint8_t afk = 0;
	uint8_t linkdead = 0;
	uint8_t lfg = 0;         // OP_LFGCommand only; the spawn packets don't carry it
	uint8_t trader = 0;      // ActorInfo's IsTrader: OP_BecomeTrader's code, or SpawnAppearance 31
	uint8_t pvp = 0;
	uint8_t invis = 0;       // VisibilityState (SpawnAppearance 3): 1 invisible or hidden, 2 to the undead, 3 to animals
	uint32_t created = 0;    // the order its EQPlayer was made (msg_eq_netplayer): pinstSpawnList runs newest first
	uint8_t sneaking = 0;    // IsSneaking (SpawnAppearance 15)
	int16_t guild_id = -1;   // -1: none
	uint16_t guild_rank = 0; // GuildStatus (Spawn_Struct @122): 0 member, 1 officer, 2 leader
	int16_t deity = 0;       // Spawn_Struct's; not in our own (the profile has ours)
	uint8_t aa_title = 0;    // the AA title rank, 1..3 (CEverQuest_GetTitleDesc)
	float size = 0;          // model height; 0 = the race's default
	uint8_t face = 0;
	// The Luclin models' hair and beard style and color, and eye colors (0xFF none).
	uint8_t hair_style = 0xff, hair_color = 0xff, beard = 0xff, beard_color = 0xff, eye_color1 = 0xff, eye_color2 = 0xff;
	uint16_t equipment[9] = {}; // material per slot: head, chest, arms, wrists, hands, legs, feet, primary, secondary
	uint32_t colors[9] = {};    // 0xFFRRGGBB when tinted
	float walk_speed = 0.46f, run_speed = 0.7f; // EQPlayer's MovementBackward/ForwardSpeedMultiplier
	// Motion from the last update (unpack_physics): per 50 ms tick, for the client to carry on with.
	float dx = 0, dy = 0, dz = 0;
	float speed = 0;         // MovementSpeed (the update's animation byte / 10)
	float heading_speed = 0; // per tick
	uint8_t stance = 100;    // SpawnAppearance Animation: 100 standing, 110 sitting, 111 crouching, 115 lying
	uint64_t updated_ms = 0; // when the position came in
	// EQPlayer::Texture: 0xFF dresses each slot from `equipment` (players); anything else is an NPC's
	// body texture for every part, with `helm` choosing the head (CDisplay::SwapNPCMaterials).
	uint8_t body_texture = 0xff;
	uint8_t helm = 0;
	uint8_t fly_mode = 0;    // LevitationState: 0 on the ground, 1 flying, 2 levitating, 3 floats in water
	uint8_t light = 0;       // LightType, the light it carries (2 a torch, 4 a lantern...); 0 none
	int16_t body_type = 0;
	// OP_Illusion with no hair or beard: SetDefaultFacialFeaturesByFace(-1, 1, 0), the face's
	// defaults on a Luclin model whatever its eye colors.
	bool default_features = false;
	uint32_t look_serial = 0; // counts OP_WearChanges and OP_Illusions: the look changed
	// OP_Animation (attacks, casting, emotes): a client animation id, played once. `action_serial`
	// counts them; the last few are in `actions` by serial % ActionHistory (two swings can come in
	// one frame, and the client plays the second after the first).
	struct Action
	{
		uint32_t serial = 0;
		int32_t id = 0;
		float speed = 1;
	};
	static constexpr uint32_t ActionHistory = 4;
	uint32_t action_serial = 0;
	int32_t action = 0;
	float action_speed = 1;
	Action actions[ActionHistory];
	void PushAction(int32_t id, float speed)
	{
		action = id;
		action_speed = speed;
		++action_serial;
		actions[action_serial % ActionHistory] = {action_serial, id, speed};
	}

	std::string DisplayName() const; // "a rat", like the client's CleanName
};

// A spell's packets as the zone sends them, about anyone: OP_BeginCast (the caster starts),
// OP_Action of type 231 (it goes off: the caster's animation and its effect on the target; sent
// again with flag 4 to the caster and the target when it lands) and OP_Damage (what the chat says
// of it, and the target's animation; melee hits too, any other type).
struct ZoneCast
{
	uint16_t caster = 0, target = 0; // BeginCast has no target
	int spell = 0;
	int32_t cast_ms = 0;         // BeginCast: how long it takes
	int32_t damage = 0;          // Damage
	int32_t instrument_mod = 10; // Action: a bard's song's
	int level = 0;               // Action: the caster's level for a potion's (spells 1252..1266, 1..60)
	uint8_t type = 0;            // Action and Damage: 231 a spell
	uint8_t flags = 0;           // Action: 4 it landed
	float force = 0, heading = 0, pitch = 0; // Damage: the hit's push (IWasHit), heading in 512ths
};

// OP_Projectile (Arrow_Struct): a missile someone let go, an arrow, a thrown weapon or a bolt
// spell, as EQMissile::EQMissile takes it from the packet. Angles are 512ths of a turn.
struct ZoneMissile
{
	float x = 0, y = 0, z = 0;  // the server's: where it starts
	float heading = 0, pitch = 0; // which way it's going, and the model's tilt
	float speed = 0;            // pushed along its heading by this each 50 ms (before the drag)
	float velocity_y = 0, velocity_x = 0, velocity_z = 0; // its first push (the server's y, x, z)
	float heading_rate = 0, pitch_rate = 0; // a turn of each, each 50 ms
	float climb = 0;            // how steeply it rises along its heading (0 level)
	uint16_t source = 0, target = 0;
	uint32_t object = 0;        // a spell (kind 9) or an item
	uint8_t light = 0;          // a LightType it carries
	uint8_t aimed = 0;          // 0: dragged harder (a bolt; 0.85 a step rather than 0.625)
	uint8_t kind = 0;           // the item type (5 an arrow...), 9 a spell; the server's bolts are 28
	uint8_t skill = 0;
	std::string model;          // its actor, "IT68"
};

// A merchant's packets (Merchant_Click_Struct, Merchant_Sell_Struct, Merchant_Purchase_Struct):
// OP_ShopRequest's answer (whether the shop's open, and its rate), and what we bought or sold.
struct ZoneMerchant
{
	uint16_t npc = 0;
	uint8_t command = 0; // ShopRequest: 1 open, 0 not
	float rate = 1;      // ShopRequest: the merchant's greed (CalcPriceMod), what its prices are times
	int16_t slot = 0;    // ShopPlayerBuy: its slot (0..79; -1 none); ShopPlayerSell: ours
	int32_t quantity = 0, price = 0;
};

// A guildmaster's answer to OP_GMTraining (GMTrainee_Struct): whether it trains us, the most it
// teaches each skill (0 none, 253 and up none either) and whether each language, and its rate.
struct ZoneTrainer
{
	uint16_t npc = 0;
	uint8_t success = 0;
	float greed = 1;
	uint16_t skills[100] = {};
	uint8_t languages[32] = {};
};

// Something on the ground: OP_GroundSpawn's Object_Struct (224 bytes), an EQItemList entry. A
// dropped item, a ground spawn to pick up, or a tradeskill container (a forge) to open.
struct ZoneGroundItem
{
	uint32_t drop_id = 0;      // what a click on it asks for (OP_ClickObject)
	uint16_t item_id = 0;
	uint8_t charges = 0;
	float heading = 0;         // 0..512
	float x = 0, y = 0, z = 0; // the server's
	std::string model;         // its actor, "IT63_ACTORDEF"
	uint32_t object_type = 0;  // 1 a dropped item; a tradeskill container's bag type
	int16_t contents[10] = {}; // a dropped bag's items' ids (-1 none)
};

// OP_WhoAllResponse (WhoAllReturnStruct) as msg_who_response reads it: a heading (an eqstr id, -1
// none, and a line of dashes), the players, and the closing line's eqstr id with the four numbers
// at 0x28..0x34 it may take.
struct ZoneWhoPlayer
{
	uint16_t format = 0;    // its eqstr (5022 GM view, 5023 and 5024 anonymous, 5025 all; 5026 and 5027 a zone's state)
	uint16_t pid = 0xffff;  // pidstring (5003, 5004 for GMs)
	std::string name;
	uint16_t rank = 0xffff; // rankstring: an eqstr id (AFK, a GM's rank)
	std::string guild;      // " <name>" or empty
	uint32_t gm = 0;        // the four bytes after the guild (the GM level, then 0xFFFF)
	uint16_t flag = 0xffff; // an eqstr id (LFG)
	uint16_t zone_string = 0xffff;
	uint32_t zone = 0;
	uint16_t class_id = 0, level = 0, race = 0;
	std::string account;
	uint16_t ending = 0;
};

struct ZoneWho
{
	int16_t heading = -1;
	std::string line;
	int16_t closing = -1;
	int32_t numbers[4] = {}; // at 0x28, 0x2c, 0x30, 0x34
	std::vector<ZoneWhoPlayer> players;
};

// A group packet as it comes: OP_GroupInvite (invitee, inviter, the group's name after them),
// OP_GroupCancelInvite (inviter, invitee, why) and OP_GroupUpdate: its action, then yourname at 4
// and the member's name at 68 (GroupJoin_Struct); for action 3 a second name at 132; for 5 the
// eqstr id at 132 (GroupGeneric_Struct2's param); for 7 the five names from 68 and the leader's at
// 388 (GroupUpdate_Struct).
struct ZoneGroup
{
	uint32_t action = 0;
	std::string your_name;
	std::string names[5];   // names[0] the member (or the inviter)
	std::string second;     // the name at 132 (action 3), the inviter's group (OP_GroupInvite)
	int32_t param = 0;      // the int at 132 (action 5); OP_GroupCancelInvite's why
	std::string leader;     // at 388 (action 7)
};

// OP_ClickObjectAction (ClickObjectAction_Struct): a tradeskill container we clicked opens for us
// (msg_chest_lock), or the zone says someone else has it.
struct ZoneWorldContainer
{
	uint16_t player = 0;
	uint32_t drop_id = 0;
	uint8_t open = 0;
	uint8_t type = 0;  // its bag type (17 a forge...)
	uint8_t slots = 0;
	uint16_t icon = 0;
};

// A corpse's answer to our OP_LootRequest (moneyOnCorpseStruct): 1 (or 3) we may loot it, with its
// coins; 0 someone else is; 2 not now.
struct ZoneLoot
{
	uint8_t response = 0;
	int32_t platinum = 0, gold = 0, silver = 0, copper = 0;
	int16_t slot = 0; // LootItem's answer: the corpse slot looted (-1 not)
};

// OP_Consider's answer (Consider_Struct): what the zone thinks of us for a spawn we considered.
struct ZoneConsider
{
	uint16_t target = 0;
	uint32_t faction = 0; // 1 ally .. 9 scowls (FACTION_*)
	uint32_t color = 0;   // the con color (GetLevelCon: 2 green, 18 light blue, 4 blue, 20 white, 15 yellow, 13 red)
	uint8_t pvpcon = 0;   // the PvP rules it was judged by; 0 none
};

// The guilds' names by id: OP_GuildsList (GuildsList_Struct: 4 bytes, then 96-byte entries
// {u32 id, char name[64], ..., u16 exists @72}), from the world as we enter it and from the zone
// when they change.
using GuildNames = std::map<int16_t, std::string>;
GuildNames ParseGuildList(const std::vector<uint8_t> &data);
// A spawn's name as EQPlayer::IDied makes it its corpse's: a player's (Type 0, deity not 20000)
// "Name's corpse<id>", anyone else's MakeNPCCorpseName "a_rat's_corpse<id>" (its digits off).
std::string CorpseName(const std::string &name, bool player, uint16_t corpse_id);

// A door or other switch from OP_SpawnDoor (Door_Struct, 44 bytes), as
// EQSwitch_DoorLoadingCode reads it.
struct ZoneDoor
{
	uint8_t id = 0;
	std::string name;        // the model: "<name>_ACTORDEF" in the zone's _obj.s3d
	float y = 0, x = 0, z = 0; // the server's coordinates
	float heading = 0;       // 0..512
	int16_t incline = 0;     // 0..512, a tilt (trapdoors, drawbridges)
	int16_t size = 100;      // percent
	uint8_t type = 0;        // the open type: how it moves (EQSwitch_UpdateDoorStates)
	uint8_t open = 0;        // doorIsOpen
	uint8_t inverted = 0;    // open is its resting state
	uint8_t stays = 0;       // EQSwitch+0x4a (a _switches.dat's): a particle switch never goes back by itself
	int16_t param = 0;       // how far lifts move, a teleporter's destination...
	int16_t key = -1;        // EQSwitch+0x5e (a _switches.dat's): the key it takes, -1 none
};

// OP_RequestClientZoneChange (MSG_TELEPORT_PC): where the zone moves us, the server's coordinates;
// 999999 keeps a coordinate, a heading of 513 or more ours. `type` is MoveToZone's last argument
// (OP_ZoneChange's reason).
struct ZoneTeleport
{
	uint32_t zone = 0;
	float y = 0, x = 0, z = 0, heading = 0;
	uint32_t type = 0;
};

// Our position and motion as pack_physics puts them in OP_ClientUpdate: the server's
// coordinates (z is the model's center), heading 0..512, and the speeds per 50 ms tick.
struct ZoneMovement
{
	float y = 0, x = 0, z = 0, heading = 0;
	float speed = 0;         // MovementSpeed: forward (+) or back (-), sent as the animation byte
	float heading_speed = 0; // MovementSpeedHeading
	float dy = 0, dx = 0, dz = 0;
};

// An item we have, from OP_CharInventory or OP_ItemPacket (Mac::structs::Item_Struct, 360 bytes):
// what the windows need of it so far.
// Mac::structs::Item_Struct (360 bytes), as eqgame keeps it in memory; the fields from its union
// only for the kind of item they belong to.
struct ZoneItem
{
	int16_t slot = 0;        // equipSlot: 0 the cursor, 1..21 worn (21 ammo), 22..29 general, 250..329 in their bags
	uint16_t id = 0;         // the item's number: two of the same stack
	uint8_t item_class = 0;  // 0 common, 1 container, 2 book
	std::string name;
	std::string lore;        // its first character marks it: '*' lore, '~' pending lore; then '#' artifact, '&' summoned
	uint8_t weight = 0, no_rent = 0, no_drop = 0, size = 0; // no_rent, no_drop: 0 means it is
	uint16_t icon = 0;
	std::string idfile;      // its model when held or worn: "IT92" (CDisplay draws IT<n>)
	int32_t slots = 0;       // where it can be worn, a bit per slot
	int32_t cast_time = 0;   // ms; a food or drink's duration
	int32_t price = 0;       // in copper: a merchant's for one (its Price * SellRate), else the item's own
	float sell_rate = 1;     // SellRate: a merchant's markup (1 on a merchant's own items)
	uint16_t skill_mod_type = 0;
	int16_t skill_mod_value = 0;
	int16_t bane_race = 0, bane_body = 0;
	uint8_t bane_amount = 0;
	uint8_t rec_level = 0, rec_skill = 0;
	uint8_t elem_type = 0, elem_amount = 0; // 1 magic, 2 fire, 3 cold, 4 poison, 5 disease
	int16_t faction_mod[4] = {}, faction_amount[4] = {};
	int32_t deity = 0;       // a bit per deity, from bit 1 (201)
	int16_t req_level = 0;
	int16_t bard_type = 0;   // an instrument's
	int16_t bard_value = 0;  // BardValue: how much it helps, in tenths (18: +80%)
	int16_t focus_effect = 0;
	// Common items:
	int16_t hp = 0, mana = 0, ac = 0;
	int8_t str = 0, sta = 0, cha = 0, dex = 0, int_ = 0, agi = 0, wis = 0;
	int8_t mr = 0, fr = 0, cr = 0, dr = 0, pr = 0;
	uint8_t max_charges = 0, delay = 0, damage = 0, range = 0, item_type = 0, magic = 0;
	uint8_t light = 0;
	uint8_t material = 0;    // what it looks like worn (0 none, 1 leather, 2 chain, 3 plate, 10-16 robes...)
	uint32_t color = 0;      // its tint, 0x..RRGGBB (0: none)
	uint8_t effect_level = 0; // EffectLevel1: a clicky's casting level, which we must have from 51
	int8_t effect_type = 0;  // EffectType1: 0 combat, 1 click, 2 worn, 3 expendable, 4 must equip, 5 click, class checked
	int16_t effect1 = 0;     // Effect1: a scroll's spell
	uint8_t stackable = 0;   // IsStackable, @276
	int8_t charges = 0;
	// Its 10 bytes @276 (stackable, @277, charges, EffectType2, Effect2, @282, HouseLockID): what
	// SavePC copies of a common item into the profile's ItemProperties_Struct for its slot.
	uint8_t properties[10] = {};
	int8_t effect_type2 = 0; // EffectType2 (@279): the click's kind for CInvSlot_DoDrinkEatPoison (0 none, 2 worn)
	int16_t effect2 = 0;     // Effect2: the spell of its effect
	int16_t house_lock = 0;  // HouseLockID (@284): an item of type 39's skill with a door click
	int32_t classes = 0, races = 0; // a bit per class (WAR first) and per race (HUM first)
	// Containers:
	uint8_t bag_type = 0;    // 2 a quiver, 8 a bandolier...
	uint8_t bag_slots = 0, bag_open = 0, bag_size = 0, bag_wr = 0; // bag_wr: % weight reduction
	// Books (the first two bytes of the union): book or note, and open or not.
	uint8_t book_type = 0, book_open = 0;
	uint8_t book_language = 0; // @230 (EQMacEmu's Book): the language it's written in (HitBySpell's SPA 61)
	std::string book_file;   // Filename (@231): its text's name on the zone (OP_ReadBook)
};

struct ZoneChat
{
	uint16_t channel = 0;    // ChannelMessage_Struct chan_num: 0 guild, 2 group, 3 shout, 4 auction, 5 ooc, 7 tell, 8 say...
	uint16_t language = 0;
	uint16_t skill = 100;    // the speaker's skill in the language (+0x86)
	std::string sender;
	std::string target;
	std::string text;
};

// A raid packet as it comes (OP_RaidInvite, OP_RaidUpdate: CRaid::HandleC2SRaidMessage and
// HandleS2CRaidMessage): RaidGeneral_Struct {u32 action, name[64] at 4, name[64] at 0x44, i32 param
// at 0x84}, with RaidAddMember_Struct's class, level and group leader flag at 0x88..0x8a (action 0).
// Action 6 (InitializeRaid) is a list instead, its numbers big-endian (extractUInt32FromBytes): the
// leader's name, the raid's id, the members (group, name, class, level, a flag, group leader), the
// loot type, its looters and the leader's name again.
struct ZoneRaidMember
{
	std::string name;
	uint32_t group = 0xffffffff; // 0..9, or 0xffffffff in none
	uint8_t class_id = 0, level = 0;
	bool flag = false;           // the byte before group leader (always 0 from EQMacEmu)
	bool group_leader = false;
};

struct ZoneRaid
{
	uint32_t action = 0;
	std::string first;  // at 4 (the server's player_name)
	std::string name;   // at 0x44: who it's about (the server's leader_name)
	int32_t param = 0;  // at 0x84: a group, a loot type, an eqstr id
	std::string renamed; // at 0x84 as a name (action 2's new one)
	uint8_t class_id = 0, level = 0;
	bool group_leader = false;
	uint32_t raid_id = 0; // 8's at 0x44 (RaidCreate_Struct's leader_id); 6's after the leader's name
	// Action 6.
	std::vector<ZoneRaidMember> members;
	uint32_t loot_type = 1;
	std::vector<std::string> looters;
	std::string leader; // the name after the looters
};

// A guild packet from the zone (Event::Type::Guild*): who and which guild, as each one's handler
// reads them.
struct ZoneGuild
{
	std::string name;       // the asker (an invite's inviter, war's and peace's leader), the member
	std::string us;         // the name the packet's for (an invite's first)
	int32_t guild = -1;
	int32_t rank = 0;       // an invite's rank, a member's rank, a refusal's -2 or -5
	int32_t days = 0;       // war's days
	int32_t flag = 0;       // war's and peace's @136 (0: nothing to ask)
	// SpawnAppearance 22 and 23 (msg_stat_change): the spawn's old guild and rank, and ours (the
	// profile's) before it; the new value is the event's value.
	int16_t old_guild = -1;
	int32_t old_rank = 0;
	int16_t our_guild = -1;
	int32_t our_rank = 0;
	bool self = false;      // the spawn is us
};

class ZoneSession
{
public:
	// ZoneRequested: OP_ZoneChange is out. Departing: approved, waiting for the zone to let us go.
	// Camping: OP_Logout is out (a camp's timer run, or LogoutNow), waiting for the zone to close.
	enum class State { Idle, Entering, InZone, ZoneRequested, Departing, Camping, LoggedOut, Failed };

	struct Event
	{
		enum class Type
		{
			Profile,      // Profile() is set
			ZoneInfo,     // Info() is set (OP_NewZone)
			InZone,       // handshake complete
			SpawnAdded,   // id
			SpawnRemoved, // id; text: its name (it's out of Spawns() already)
			SpawnsMoved,
			SpawnChanged, // id: stance, corpse...
			Chat,         // chat
			Message,      // text: system/special message; value: its color (a chat color type, Chat::*); text2: a /random's roller
			Emote,        // text: "Name waves." (OP_Emote)
			// OP_SpellTextMessage, OP_SpellTextMessageStringID (expanded): id the spawn whose spell
			// it is (a fizzle, an interrupt, a regained concentration), text the line
			SpellText,
			// msg_stat_change's SpawnAppearance 0x12 (link dead) of 0 on us: our cast is interrupted
			OwnLinkdeadCleared,
			// msg_stat_change's SpawnAppearance 0x13 on us: value our LevitationState (Self().fly_mode)
			OwnFlyModeChanged,
			TargetChanged,// id: the zone set our target (OP_TargetCommand's answer); 0 none
			TimeOfDay,    // text: "hour:minute"
			Weather,      // OP_Weather: id the type (0 rain, 1 snow), value the intensity (0 stops it)
			SkillUp,      // OP_SkillUpdate: id the skill, value its new value (Profile() has it already)
			DoorsSpawned, // Doors() is set (none after OP_DespawnDoor)
			Yelled,       // id: who yelled for help near us (OP_YellForHelp)
			SpellWornOff, // MSG_SPELLWORNOFF: the particles of spell `value` on spawn `id` end
			SneakHideCancelled, // OP_CancelSneakHide: the zone ended our hide and sneak
			Stunned,      // OP_Stun: value the duration in ms (0 from Client::UnStun)
			// The zone taking control of us (a charm): value 0 frozen (OP_FreezeClientControl, our
			// stance 102 already), 1 let go (OP_UnfreezeClientControl, stance 100 already), 2
			// OP_ReturnClientControl, 3 frozen by 0x40be (as 0, with DAT_007cf1e4 set).
			ClientControl,
			// msg_stat_change's SpawnAppearance 20 (GM) and 21 (anonymous) on us: Profile()'s gm and
			// our anon set; value SavePC's why (2 and 3) for the save that follows.
			SaveAsked,
			BecameNpc, // OP_GMBecomeNPC: Profile().become_npc set
			// What the zone answers or does to a GM (frontend/gm_commands.cpp): id the opcode, data the
			// packet (OP_GMFind, OP_GMKick, OP_GMGoto, OP_GMSummon, OP_GMSearchCorpse,
			// OP_GMZoneRequest, the petition's text, and MSG_ABILITY_CHANGE and the level set, whose
			// values are in Profile() already).
			GmPacket,
			// OP_DeleteCharge from the zone with nothing in the slot to take from ("MOVE ITEM FAILED
			// IN CLIENT APPLICATION."); one that worked is in Items() already and makes no event.
			ChargeNotFound,
			// OP_Reward: id the giver's spawn, data the packet (its coins are in Profile() already).
			Rewarded,
			SkillReset,   // OP_ResetSkill (UpdateAbilityTimer): id the skill, value the seconds
			// OP_Disarm back from the zone (msg_disarm): id who we tried to disarm, value its status
			// (over 0 disarmed, 0 not).
			DisarmAnswered,
			LevelGained,  // OP_LevelUpdate to a level above ours (in Profile() and Self() already): value the level
			// OP_ControlBoat back from the zone: id the boat, value 1 when we have its helm (0 let go).
			BoatControl,
			VehicleReset, // MSG_VEHICLE_RESET
			VehicleFound, // 0x40a2: text the boat's name, value the zone it's in
			Illusion,     // OP_Illusion: id the spawn (us too), its look already changed in Spawns() / Self()
			// OP_Illusion into race 142 or 143 (value): not applied yet; ApplyIllusion(data) once the
			// zone object it takes is found.
			IllusionObject,
			Teleport,     // OP_RequestClientZoneChange: teleport
			// OP_ShopEndConfirm: the zone ended the merchant session (HandleWorldMessage's 0x4146:
			// with the new UI, CMerchantWnd::Deactivate)
			MerchantEnded,
			Consented,    // OP_ConsentResponse: text the grantee, text2 the owner, value the permission
			// Duels: id the challenger (OP_RequestDuel: msg_duel), or who answered and value how
			// (OP_DuelResponse: 0 declined, 1 dueling another, 2 considering another's).
			DuelRequested,
			DuelResponded,
			// The Bazaar: someone's trader mode changed (id; OP_BecomeTrader or SpawnAppearance 31, in
			// Spawns() already), OP_Trader and OP_BazaarSearch as they came (data), a trader's shop
			// answered (OP_TraderShop: id the trader, value the approval). A trader's sale to us
			// (OP_TraderBuy) comes as MerchantBought.
			TraderChanged,
			TraderMessage,
			BazaarMessage,
			TraderShopAnswered,
			// SpawnAppearance 0x10: our spawn id (msg_stat_change's 0x10, which asks for the Bazaar's
			// welcome there).
			SpawnIdAssigned,
			// Death's questions and answers (data the packet): OP_RezzRequest asking to resurrect us
			// (msg_resurrect), OP_RezzComplete (msg_resurrect_complete), OP_Sacrifice asking (id the
			// caster, value the target: msg_sacrifice), OP_Translocate asking (complete 0) or moving
			// us (complete 1: msg_translocate), and OP_GMKill (text the name: "struck down by the gods").
			RezzRequested,
			RezzCompleted,
			SacrificeAsked,
			PvpAsked,     // 0x41cf: the Book of Discord's question
			TranslocateAsked,
			Translocated,
			GMKilled,
			SoundPlayed,  // OP_PlaySound: id the spawn, value the sound
			DoorMoved,    // id: the door, value: its new state (OP_MoveDoor)
			ItemLink,     // LinkedItem() is the item of a link we clicked (OP_ItemLinkResponse)
			// The zone's answers to the spell requests (msg_launchspell_info, OP_SwapSpell and
			// OP_DeleteSpell), already in Profile(): id the book slot or gem, value the spell.
			SpellScribed,
			SpellMemorized,
			SpellForgotten, // value: the spell the gem had
			SpellBarUnlocked, // the zone turned a scribe or memorize down (its -1)
			SpellRecast,    // msg_launchspell_info's 3: a gem's cast went off; id the gem, value the spell
			// OP_ManaChange (SendSpellBarEnable): our mana (in Profile() already), and our cast is
			// over, gone off or not; value the spell, -1 when the packet doesn't say.
			ManaChanged,
			SpellsSwapped,  // id and value: the two book slots
			SpellDeleted,   // id: the book slot; value: 1 done, 0 not
			CastBegan,      // cast: OP_BeginCast
			SpellAction,    // cast: OP_Action
			Damaged,        // cast: OP_Damage
			// cast: OP_Death (CEverQuest::ReportDeath): target the spawn, caster the killer (0 none), type
			// the attack skill, spell and damage the killing blow's; value the corpseid (0 for our own
			// OP_Death, as eqgame's); text: the spawn's name. The spawn
			// is as it was until BecomeCorpse (ReportDeath's IDied, after the death is told).
			Died,
			// The zone's answers to UseSkill's: OP_Bind_Wound (value its type), OP_Begging and
			// OP_PickPocket (id the result: 0 failed, 1..4 platinum .. copper, 5 an item; value the
			// coins, already in Profile(); text a stolen item's name, in Items() at its slot, or
			// dropped when the slot's under 0).
			BindWoundAnswered,
			// OP_ApplyPoison's answer: value its success (0 failed).
			PoisonApplied,
			// OP_Surname's answer: value its success (0 rejected), text the surname.
			SurnameAnswered,
			// OP_InspectRequest for us (msg_req_inspect): id who asks. OP_InspectAnswer
			// (msg_inspect): id who it's of (+2), data the whole packet (InspectAnswer's layout).
			InspectRequested,
			Inspected,
			Begged,
			Stolen,
			OwnAnimation,   // value: OP_Animation for us (our own swings, as the zone has them), played once
			MissileLaunched, // missile: OP_Projectile
			BuffChanged,    // OP_Buff: buff, id its slot, value how (ZoneOp::Buff)
			Considered,     // consider: OP_Consider's answer
			Assisted,       // id: the target of whoever we assisted (OP_Assist's answer); not set yet
			CombineAnswered, // OP_TradeSkillCombine: the zone's done with a combine (its items come as their own packets)
			// A merchant (merchant): OP_ShopRequest's answer, what we bought (OP_ShopPlayerBuy) and sold
			// (OP_ShopPlayerSell), and one of its items gone (OP_ShopDelItem: slot); its items are in
			// Items() at 6000 + their slot (OP_ShopInventoryPacket).
			MerchantOpened,
			MerchantBought,
			MerchantSold,
			MerchantItemGone,
			TrainerAnswered, // trainer: OP_GMTraining's answer (msg_req_guildmaster)
			// A corpse (loot): OP_MoneyOnCorpse's answer to OP_LootRequest, a slot looted (OP_LootItem's
			// answer), and the looting over (OP_EndLootRequest or OP_LootComplete from the zone). Its
			// items are in Items() at 5000 + the order they came in (OP_LootItemPacket).
			LootOpened,
			LootTaken,
			LootEnded,
			// Trading (id the other side): asked by them (OP_TradeRequest), their or the zone's
			// go-ahead to ours (OP_TradeRequestAck), turned down (OP_TradeRefused: value the
			// reason), cancelled (OP_CancelTrade: id who cancelled), their accept (OP_TradeAcceptClick:
			// value 1 or 0), done (OP_FinishTrade), their coins (OP_TradeCoins: id 0 copper .. 3
			// platinum, value how many more) and their items changed (OP_TradeItemPacket; in Items() at
			// 3008 + their slot, and their bags' at BagSlot of those).
			TradeRequested,
			TradeBegan,
			TradeRefused,
			TradeCancelled,
			TradeReady,
			TradeFinished,
			TradeCoins,
			TradeItem,
			// The ground (id: the drop id): something there (OP_GroundSpawn; GroundItems() has it),
			// gone (OP_ClickObject: picked up or decayed; value 1 when it answers our own pickup, or
			// a pickup refused, drop id 0xffffffff), a tradeskill container opened for us
			// (OP_ClickObjectAction: world), its items cleared (OP_ClearObject; they're in Items()
			// at 4000 + their slot, OP_ObjectItemPacket).
			GroundItemAdded,
			GroundItemRemoved,
			WorldContainerOpened,
			WorldContainerCleared,
			// Groups (group): someone invites us (OP_GroupInvite; value the opcode it came as), our
			// invitation turned down or called off (OP_GroupCancelInvite), the zone's yes to one we
			// accepted, or its word on entering the zone that there's no invitation (OP_GroupFollow), and
			// the group changing (OP_GroupUpdate).
			WhoAnswered,  // who: OP_WhoAllResponse
			// Guilds (guild): an invitation, or a promotion, to us (OP_GuildInvite: msg_invite_guild),
			// a member's rank told us (0x411e: msg_guild_list), our guild gone (0x4127, already in
			// Profile(): CEverQuest_HandleWorldMessage_GuildDisband), another guild's leader asking
			// ours for war or peace (OP_GuildWar, OP_GuildPeace: msg_guild_war, msg_guild_peace), our
			// petition refused (OP_GuildWarAnswer, OP_GuildPeaceAnswer), and a spawn's guild (value
			// the new id) or rank (value the rank) changed (SpawnAppearance 22, 23: msg_stat_change;
			// id the spawn, its new values and ours in place already).
			GuildInvited,
			GuildMemberRank,
			GuildDisbanded,
			GuildWarAsked,
			GuildPeaceAsked,
			GuildWarRefused,
			GuildPeaceRefused,
			GuildChanged,
			GuildRankChanged,
			BookText,     // OP_ReadBook's answer: value the type (0 a note, 1 a book), text the text
			GroupInvited,
			GroupInviteCancelled,
			GroupFollowed,
			GroupUpdated,
			// Raids (raid): OP_RaidInvite (an invitation, or why ours was turned down) and OP_RaidUpdate.
			RaidInvited,
			RaidUpdated,
			// Alternate advancement: our ranks (OP_RespondAA), points and share of experience
			// (OP_AAExpUpdate), or an ability's timer (OP_AAAction: id the ability) changed; all in
			// Profile() and AltAdvLastUsed() already.
			AltAdvChanged,
			LoggedOut,    // camp finished; the zone closes the connection
			ZoneApproved, // value: the zone we're going to; OP_DeleteSpawn is sent
			ZoneDenied,   // value: the answer (ZoningMessage: 0 down, -1 not ready, -7 not experienced...)
			Departed,     // the zone let us go after ZoneApproved: on to world, zoning
			Error,        // the session is over
		};
		bool asked = false; // SpellScribed: MemorizeSpell's answer, and not a spell the zone put in the book by itself
		Event() = default;
		Event(Type t) : type(t) {} // implicit, so {Type::X} works

		Type type = Type::Message;
		uint16_t id = 0;
		int32_t value = 0;
		std::string text;
		std::string text2; // a second one (Consented's owner)
		ZoneChat chat;
		ZoneCast cast;
		ZoneMissile missile;
		ZoneBuff buff;
		ZoneConsider consider;
		ZoneMerchant merchant;
		ZoneTrainer trainer;
		ZoneLoot loot;
		ZoneWorldContainer world;
		ZoneGroup group;
		ZoneRaid raid;
		ZoneWho who;
		ZoneGuild guild;
		ZoneTeleport teleport;
		std::vector<uint8_t> data; // IllusionObject's packet
	};

	ZoneSession();
	~ZoneSession();

	// Ours (bots): the two trade characters, connection and all, without either of them noticing. What
	// belongs to whoever runs the session stays where it is: the logger, the string table and spell
	// file, the hooks (vehicle_frame, current_buffs), the record folder, the filters and ShowDynamicLights.
	void SwapCharacter(ZoneSession &other);

	void SetLogger(std::function<void(const std::string &)> logger) { m_log = std::move(logger); }
	void SetVerbose(bool verbose) { m_verbose = verbose; }
	// eqstr_en.txt, for OP_FormattedMessage. Optional; without it the ids are shown raw.
	void SetStringTable(const EqStr *strings) { m_eqstr = strings; }
	// spells_en.txt: how long a replay's zone takes to cast and what it costs. Optional.
	void SetSpellFile(const SpellFile *spells) { m_spells = spells; }

	bool Begin(const std::string &host, uint16_t port, const std::string &character);
	// Every zone session from Begin on is written to a packet log (.eqr) in `dir`; empty: none.
	void SetRecordDir(const std::string &dir) { m_record_dir = dir; }
	const std::string &RecordingPath() const; // the current session's log, or empty
	// Plays a packet log back instead of connecting: its incoming packets arrive when they did,
	// and what we send goes nowhere. When it runs out we stay in the zone. A camp logs out when
	// its timer runs; a zone line is turned down ("not ready"); a /target is taken.
	bool BeginReplay(const std::string &path, std::string &error);
	bool Replaying() const { return m_replay != nullptr; }
	// A replay's zone sends this packet next, as if it had answered something (the preview's tests:
	// a tell to us). False, and nothing, when we aren't replaying.
	bool InjectReplayPacket(uint16_t opcode, const void *body, size_t size)
	{
		if (!m_replay)
			return false;
		ReplayAnswer(opcode, body, size);
		return true;
	}
	void Pump(int timeout_ms, std::vector<Event> &events);

	bool Say(const std::string &text) { return SendChannel(8, "", text); }
	// CEverQuest::SendNewText: OP_ChannelMessage on a channel (0 guild, 2 group, 3 shout, 4 auction,
	// 5 ooc, 7 tell, 8 say), to `target` (a tell's recipient; for a say, the NPC we're talking to).
	// `drunk` false: our skill in the language whole, as msg_new_text's /afk answer sends it.
	// `sender`: who it's from, when not us (SendNewText's pet under Voice Graft).
	bool SendChannel(uint16_t channel, const std::string &target, const std::string &text, bool drunk = true,
		const std::string &sender = {});
	// The chat window's language (CChatWindow+0x188, /language): an index into the languages we
	// know (skill not 0), which SendChannel speaks in (CEverQuest_GetCurrentLanguage).
	void SetChatLanguage(int index) { m_chat_language = index; }
	int ChatLanguage() const { return m_chat_language; }
	// CEverQuest::Emote: OP_Emote; the zone puts our name in front, so it starts with a space.
	// `first` is Emote_Struct's u16 in front: 0 from /emote, 0xffff from a social (send_social).
	bool Emote(const std::string &text, uint16_t first = 0);
	// Our target: OP_TargetMouse (clicked) or OP_TargetCommand (/target), 0 for none. The zone
	// sends the target's HP and, for /target, which target it set (TargetChanged).
	void SetTarget(uint16_t id, bool command = false);
	// Our movement, every frame once we're in. Pump sends OP_ClientUpdate the way DoMainLoop
	// does: when the heading moved 2 or the speed 0.2 since the last flag, and every second
	// (DoPassageOfTime), at most every 150 ms, and not more than 6 identical updates in a row.
	// And (ours) when a turn we've told of is over, or the others would see us turn on for up to a second.
	void SetMovement(const ZoneMovement &movement);
	void FlagMovement() { m_movement_dirty = true; } // an update is due: ours, for the bots
	void Jump(); // OP_Jump
	// A spawn we steer (pinstCharSpawn not us: a boat at its helm), every frame while we do: DoMainLoop
	// sends its OP_ClientUpdate with its id, flagged as ProcessControls flags ours (the heading moved
	// 2 or the speed 0.2) and every second (DoPassageOfTime), at most every 300 ms. 0 stops.
	void SetSteeredMovement(uint16_t id, const ZoneMovement &movement);
	// The boats: OP_BoardBoat with the boat's name and OP_LeaveBoat (DoPassageOfTime), OP_ControlBoat
	// (taking or letting go of a boat's helm) and MSG_LOCATE_VEHICLE (IFoundMyVehicle).
	void BoardBoat(const std::string &name);
	void LeaveBoat();
	void ControlBoat(uint16_t boat, bool take);
	void LocateVehicle(const std::string &name);
	void SetBoat(const std::string &name) { m_profile.boat = name; } // EQ_Character+0xcb4
	void SetModulated(uint32_t when) { m_profile.last_modulated = when; } // EQ_Character+0x1a3c
	// IFoundMyVehicle's wait (DAT_007ce44d): SavePC and SavePCForce leave ZoneEnter as it came.
	void SetLocatingVehicle(bool on) { m_locating_vehicle = on; }
	// HitBySpell's Bind Affinity: ZoneBoundId and ZoneBoundX, Y and Z (the server's, our center).
	void SetBind(uint32_t zone, float x, float y, float z)
	{
		m_profile.bind_zone = zone;
		m_profile.bind_x = x;
		m_profile.bind_y = y;
		m_profile.bind_z = z;
	}
	// ChangeStance: OP_SpawnAppearance with our stance (100 standing, 110 sitting, 111 crouching...),
	// kept in Self().stance.
	void SetStance(uint8_t stance);
	// /afk and /anonymous: OP_SpawnAppearance 24 (AFK) and 21 (anonymous), kept in Self(); the zone
	// tells everyone else.
	void SetAfk(bool afk);
	void SetAnonymous(uint8_t anon);
	// A GM's SpawnAppearance of anyone (us too): 3 (invisible) and 21 (anonymous) are kept in
	// Spawns() or Self() as well; any other type is only sent.
	void SendAppearance(uint16_t id, uint16_t type, uint32_t value);
	// A GM's command (frontend/gm_commands.cpp): the packet as it's built there.
	bool SendGm(uint16_t opcode, const void *body, size_t size, const std::string &what);
	// CEverQuest_ToggleAutoSplit (@005376af): OP_SpawnAppearance 28 with the setting, kept in
	// Profile(); the zone keeps it in the profile.
	void SetAutoSplit(bool on);
	// OP_SetRunMode: running (1) or walking (0).
	void SetRunMode(bool run);
	// OP_Save (CEverQuest::SavePC @00535eca): the profile as eqgame keeps it now (CurrentProfile),
	// its crc32mem and `why` (the caller's: 0xf the 18-minute tick, 0x19 the bank, 0x14 a merchant,
	// 0x15 a loot, 0x10 a trade, 0xb /anonymous, 10 /roleplay, 0x12 the options, 0xe a bind, 2 and 3
	// msg_stat_change, 0x20 a zone refused). First OP_ClientError if an item number in it is under
	// 1000 (it never is: CurrentProfile writes only those over 999). EQMacEmu reads none of it and
	// saves the character.
	void SavePC(uint8_t why);
	// SavePC's copy (and SavePCForce's): the profile as the zone sent it, with what eqgame has
	// changed since written over it: level, experience, practices, HP, mana, where we are (ZoneEnter
	// and heading, from our movement), coins, skills, the book and gems, the buffs (current_buffs),
	// the zone, the bind, guild, hunger, thirst, drunkenness, air, fatigue, the AA points, anonymous
	// and GM, the boat, the armor's materials and tints (SetArmorType, ours), the primary's and
	// secondary's IT numbers (+0xcf4, +0xcf8), +0xd24 for a GM, and the item numbers and properties
	// of the worn and general slots, their bags', the cursor bag's and the bank's (each slot -1 and
	// its properties' bytes 0 and 2 cleared, then an item over 999 written, a common one's
	// properties too).
	std::vector<uint8_t> CurrentProfile() const;
	// SavePC's and SavePCForce's ZoneEnter on a boat (the profile's boat, EQ_Character+0xcb4, not
	// empty; CEverQuest_IHaveTicket always says yes): `movement` (where we are, the world's) put in
	// the frame of the spawn EQPlayer_get_player_partial_name finds for the boat's name with
	// CEverQuest_StripShipName's digits and '#' out (vehicle_premove: from its center, turned back by
	// its heading). False when there's no such spawn, which clears the profile's boat
	// ("Unable to find EQPlayer for vehicle"). Unset, ZoneEnter is the world's.
	std::function<bool(const std::string &boat, ZoneMovement &movement)> vehicle_frame;
	// The buffs as they are now (frontend/buffs.h keeps them past the profile): filled for
	// CurrentProfile; unset, the profile's are used.
	std::function<void(ZoneBuff *slots)> current_buffs;
	// DoMainLoop's OP_ClientUpdate for us, by how much control we have:
	//   - Normal: as SetMovement says.
	//   - Frozen (stance 102: a charm's OP_FreezeClientControl): only DoPassageOfTime's second flag,
	//     at most every 300 ms, with no limit on updates the same.
	//   - None (knocked out or dead, StunnedState over 2, or frozen by 0x40be, DAT_007cf1e4): none;
	//     the flag waits for control again.
	enum class UpdateMode { Normal, Frozen, None };
	void SetUpdateMode(UpdateMode mode) { m_update_mode = mode; }
	// Our own damage from the environment (EQ_Character::ApplyDamage), on us from no one, of `type`
	// (0xfc falling), no spell: OP_EnvDamage, before a rune takes its share, and OP_Damage after
	// (-6 all absorbed) unless it killed us.
	void ReportEnvDamage(uint8_t type, int32_t damage);
	void ReportDamage(uint8_t type, int32_t damage);
	// EQ_Character::SendDeathMessage (@004bfcfc): our own death as OP_Death (Death_Struct: us, the
	// killer, no corpse, our level, the spell, the attack skill, the damage, is_PC 1), and the
	// Died event CEverQuest::ReportDeath takes here as it would the zone's.
	Event SendDeath(uint16_t killer, int16_t spell, uint8_t skill, int32_t damage);
	void SafeFallSuccess(); // OP_SafeFallSuccess
	// OP_SafePoint: `id` (us, or the horse we ride) under the world at the server's y, x and z.
	void SafePoint(uint16_t id, float y, float x, float z);
	void TargetGroupBuff(uint32_t value); // OP_TGB
	// CEverQuest_DoSplit: OP_Split, the coins off ours.
	void Split(int32_t platinum, int32_t gold, int32_t silver, int32_t copper);
	void YellForHelp();                     // OP_YellForHelp
	void MoveLog();                         // MSG_MOVELOG (/movelog yes)
	// HitBySpell's SPA 81 on a corpse target: OP_RezzRequest (Resurrect_Struct, 228 bytes) with the
	// corpse's id, our zone, its place, the effect's value, our name as the rezzer, the spell and the
	// corpse's name (EQMacEmu only sends this one, it handles none from us).
	void RezzRequest(uint16_t corpse, float y, float x, float z, int32_t value, int16_t spell, const std::string &corpse_name);
	void PreserveCorpse(uint16_t corpse); // HitBySpell's SPA 72: MSG_PRESERVE_CORPSE
	void Surname(const std::string &surname); // OP_Surname (/surname)
	void Discipline(int32_t id);            // OP_Discipline (/discipline); 0 asks how long until the next
	// OP_Bug and OP_Feedback with their whole structs, OP_Petition and OP_Report with the text and its 0.
	bool SendBug(const std::vector<uint8_t> &body);
	bool SendFeedback(const std::vector<uint8_t> &body);
	bool Petition(const std::string &text);
	bool Report(const std::string &text);
	void Shield(uint16_t id);               // OP_Shielding (/shield)
	void Keys();                            // OP_Key (/keys)
	void FaceChange(const uint8_t (&body)[7]); // OP_FaceChange (CFacePick's Accept)
	void Consent(const std::string &name);  // OP_Consent
	// Duels: OP_RequestDuel {target, us} (and OP_DuelAccept after it when `accept`: /duel taking up
	// a challenge), OP_DuelResponse {to, us, type} and OP_DuelWon {loser, us}.
	void RequestDuel(uint16_t target, bool accept);
	void DuelResponse(uint16_t to, uint8_t type);
	void DuelWon(uint16_t loser);
	// The Bazaar: OP_Trader and OP_BazaarSearch as given (body: the whole struct), OP_TraderShop
	// {trader} (16 bytes), OP_TraderBuy (80 bytes: {0, trader, item, price, quantity, slot}), and
	// OP_ItemLinkResponse {id, name} with the whole name (CBazaarSearchWnd's item request).
	bool SendTrader(const std::vector<uint8_t> &body, const std::string &what);
	bool SendBazaarSearch(const std::vector<uint8_t> &body, const std::string &what);
	bool TraderShop(uint16_t trader);
	bool TraderBuy(uint16_t trader, int32_t item, int32_t price, uint16_t quantity, uint16_t slot);
	bool RequestItem(uint16_t id, const std::string &name);
	// EQPlayer::IDied: Type 2 whoever it was, still, and named as its corpse (CorpseName) with the
	// OP_Death's corpseid (the Died event's value). Ours is only renamed, once, until the next zone.
	void BecomeCorpse(uint16_t id, uint16_t corpse_id);
	// CEverQuest::ReportDeath's HpCurrent -11 for a group member who died.
	void SetSpawnHp(uint16_t id, int16_t hp);
	// The answers to death's questions: OP_RezzAnswer (the zone's request back, action 1 yes or 0
	// no), OP_Sacrifice ({0, our id, 1 or 0}) and OP_Translocate (complete 1 or -1).
	void RezzAnswer(const std::vector<uint8_t> &request, bool yes);
	void SacrificeAnswer(bool yes);
	void AcceptPvp(); // yes to PvpAsked: 0x41cf back, empty
	void TranslocateAnswer(bool yes);
	// /corpse: OP_GMSummon {the corpse, our name, our zone, where we stand truncated (y, x, z)}.
	void Summon(const std::string &name, float y, float x, float z);
	// MoveToZone_2's "Your Home Zone is unavailable": OP_Logout at once, no camp; the zone's
	// OP_LogoutReply ends it (LoggedOut) as a camp's does.
	void LogoutNow();
	// Guilds (GuildCommand_Struct, GuildInviteAccept_Struct and the war and peace struct: see
	// opcodes.h). Our name and guild in them are the profile's.
	void GuildInvite(const std::string &other, int32_t officer);       // OP_GuildInvite
	void GuildInviteAnswer(const std::string &inviter, uint32_t response, int16_t guild); // OP_GuildInviteAccept
	void GuildRemove(const std::string &other);                        // OP_GuildRemove, with our rank
	void GuildDelete();                                                // OP_GuildDelete: our guild
	void GuildLeader(const std::string &name);                         // OP_GuildLeader
	void GuildWar(const std::string &other, int32_t days);             // OP_GuildWar (peace: OP_GuildPeace,
	void GuildPeace(const std::string &other);                         //   0 days)
	// OP_GuildWarAnswer and OP_GuildPeaceAnswer: `us` the name to send as ours, `answer` 0 or -2.
	void GuildWarAnswer(bool peace, const std::string &asker, const std::string &us, int32_t guild, int32_t days,
		int32_t answer);
	// OP_SetGuildMOTD: as our spawn (name, guild); an empty `motd` asks for the guild's.
	void SetGuildMOTD(const std::string &motd);
	// OP_GetGuildsList (msg_eq_netplayer, msg_eq_netplayer_missingGuilds): a player's guild that
	// isn't in the list.
	void RequestGuild(int16_t guild);
	// /consider: OP_Consider about a spawn (OP_ConsiderCorpse a corpse). The zone answers a
	// spawn's with Considered.
	bool Consider(uint16_t id, bool corpse);
	// OP_Animation for us (Animation_Struct {u16 spawn, pad, i32 animation, float speed}): a social's,
	// played for everyone near.
	bool SendAnimation(int animation, float speed = 1.0f);
	// OP_SpawnAppearance of ours of any other type (3 VisibilityState, 15 IsSneaking...), kept in
	// Self() for those two.
	void SendAppearance(uint16_t type, uint32_t value);
	// DoPassageOfTime: our auto attack went on or off (EverQuestinfo's __Attack): OP_AutoAttack2 and
	// OP_AutoAttack, {u32 on} each.
	bool SendAutoAttack(bool on);
	// EQ_Character::UseSkill's packets: one of ZoneOp's ability opcodes with its body (none for most).
	bool SendSkill(uint16_t opcode, const void *body = nullptr, size_t size = 0);
	// The /filter switches (UpdateFilters_Struct): sent as OP_SetServerFilter as the zone gives us our
	// spawn id (msg_stat_change), and at once when they change in the zone.
	void SetServerFilters(const std::vector<uint8_t> &filters);
	// /random: OP_RandomReq {low, high}. Everyone near, us too, hears the roll (OP_RandomReply's
	// two lines as Message events).
	bool Random(uint32_t low, uint32_t high);
	// /assist: OP_Assist with who to assist. The zone answers with their target (Assisted).
	bool Assist(uint16_t id);
	// CEverQuest::IssuePetCommand: OP_PetCommands {command, target}. Commands as the zone's pets.h
	// (1 back off .. 17 feign; 7 attack takes the target).
	bool PetCommand(uint32_t command, uint16_t target);
	// /camp: OP_Camp, then OP_Logout once the 30 second camp timer has run (Handle_OP_Logout expects that).
	// We stay InZone while the timer runs (eqgame's CampingInProgress); Camping is the logout sent.
	// OP_Camp carries CampTo()'s u32 when it's set, else nothing. After OP_Logout, DoMainLoop's way
	// out (DAT_00799777) for us alive: SavePCForce's OP_SaveOnZoneReq from where we are, then
	// OP_DeleteSpawn.
	bool Camp();
	// The camp called off before its timer ran (/camp again, standing up): nothing sent, CampTo 0.
	void CancelCamp();
	// DAT_007f95bc: /camp's "desk..." (eqstr 13258, 4 letters) 1, "serv..." (13259) 2, else 0, set
	// before CEverQuest::Camp; 0 again as a camp's called off. 1 or 2 ends the game as the camp
	// ends (DoMainLoop's 0xca) in place of character select.
	void SetCampTo(uint32_t to) { m_camp_to = to; }
	uint32_t CampTo() const { return m_camp_to; }
	// Ask to leave for another zone (a zone line): our position, then OP_ZoneChange. The answer
	// comes as ZoneApproved (then Departed) or ZoneDenied.
	bool RequestZoneChange(uint32_t zone_id, int32_t reason = 0);
	// OP_Illusion's new look onto its spawn (us too), as do_change_form takes it; false for no such
	// spawn. IllusionObject's packet, once its object's found.
	bool ApplyIllusion(const std::vector<uint8_t> &data);
	// OP_SendZonepoints: the zone lines' teleport table.
	const std::vector<ZonePoint> &ZonePoints() const { return m_zone_points; }
	// DAT_007985f1: a GM has silenced us (MSG_SILENCE_SET), until MSG_SILENCE_CLEAR or we enter the
	// game again (SetDefaultGameValues). It outlasts zoning.
	bool Silenced() const { return m_silenced; }
	// DAT_007985f0: a GM has made us harmless (MSG_HARMLESS_SET), until MSG_HARMLESS_CLEAR or we enter
	// the game again: DoAttack does nothing.
	bool Harmless() const { return m_harmless; }
	void ClearGmHolds() { m_silenced = m_harmless = false; }
	// OP_SpawnDoor's doors and switches.
	const std::vector<ZoneDoor> &Doors() const { return m_doors; }
	// EQSwitch::UseSwitch: we used a door, holding `item` (0xffff none) with `skill` (disarm traps).
	// The zone answers everyone with OP_MoveDoor when it opens.
	// `spawn`: who's using it (UseSwitch's), -1 us.
	bool ClickDoor(uint8_t door, uint16_t item, int16_t skill, int spawn = -1);
	// CChatWindow::WndNotification's 0x1a: a link clicked in the chat, OP_ItemLinkResponse with its
	// id and the first word of its text. An item's comes back as ItemLink; the zone says a say
	// link's phrase for us.
	bool ClickItemLink(uint16_t id, const std::string &text);
	const ZoneItem &LinkedItem() const { return m_linked_item; }
	// OP_MemorizeSpell: what the spellbook asks once its timer runs (scribing 0, a scroll on the
	// cursor into a book slot; 1, a book spell into a gem) and what a gem's right click asks (2,
	// forget it). The zone answers with the same; scribing also takes the scroll off the cursor.
	bool MemorizeSpell(int slot, int spell, int scribing);
	bool SwapSpells(int from, int to);  // OP_SwapSpell: two book slots; done when the zone answers
	bool DeleteSpell(int slot);         // OP_DeleteSpell: a book slot; done when the zone answers
	// OP_CastSpell: a gem's spell at a spawn (0 none). The zone answers with OP_BeginCast, and once
	// it's over, gone off or not, OP_ManaChange; gone off, OP_MemorizeSpell 3 before that.
	// An item's click effect goes as gem 10 with the item's slot.
	bool CastSpell(int gem, int spell, uint16_t target, uint16_t inventory_slot = 0xffff);
	// CInvSlot_DoDrinkEatPoison: OP_Consume {slot, 999 (by hand), -1, 1 food or 2 drink}, or for
	// alcohol OP_DeleteCharge {slot, -1, -1}; one comes off the stack here, as eqgame takes it.
	// EQ_Character::AutoEat sends -1 in place of the 999 (by_hand false).
	bool Consume(int16_t slot, int type, bool by_hand = true);
	// EQ_Note::SendTextRequestMsg: OP_ReadBook {type, the item's file}.
	bool ReadBook(uint8_t type, const std::string &file);
	bool DeleteCharge(int16_t slot);
	// CEverQuest_doInspect: OP_InspectRequest {their id, ours}; the zone hands it to them.
	bool InspectRequest(uint16_t target);
	// msg_req_inspect's answer, OP_InspectAnswer (0x6d0 bytes) to the one who asked: {u16 them,
	// u16 us, char names[22][64], u16 icons[22], char text[256], char[32] (pinstPCData's
	// LastName + 0x20)}, the names and icons of what's in slots 0 (the cursor) .. 21.
	bool InspectAnswer(uint16_t to, const std::string &text);
	// DoPassageOfTime's poison applied (CEverQues_ApplyPoison's wait over): OP_ApplyPoison {slot, 0}.
	// The zone answers with its success (Event PoisonApplied) and takes the poison (OP_DeleteCharge).
	bool ApplyPoison(int16_t slot);
	bool StopCasting(); // an empty OP_ManaChange: a bard's song stops (StopSpellCast)
	// OP_SpellTextMessage from us: {our spawn id, text}, `size` bytes (0: strlen + 6, StopSpellCast's;
	// ReportSuccessfulHit's tap sends 0x202); the zone passes it to those within 200.
	bool SendSpellText(const std::string &text, size_t size = 0);
	// OP_MoveCoin (MoveCoin_Struct, 20 bytes: i32 from, to, from coin, to coin, amount): coins moved
	// between the cursor (0), our purse (1), the bank (2) and the trade window (3), the coins 0
	// copper .. 3 platinum. The zone doesn't answer one it agrees with.
	bool MoveCoin(int from, int to, int from_coin, int to_coin, int32_t amount);
	// A merchant (Merchant_Click_Struct and the others, 12 and 16 bytes): OP_ShopRequest to open its
	// shop, OP_ShopPlayerBuy for `quantity` of what's in its slot (0..79), OP_ShopPlayerSell for
	// that many of what's in our slot, OP_ShopEnd when we're done (its items go from Items()).
	bool ShopRequest(uint16_t npc);
	// A guildmaster (CEverQuest::RightClickedOnPlayer, CTrainWnd): OP_GMTraining {u16 it, u16 us,
	// the rest 0} asks to train, and the zone answers with the same struct (TrainerAnswered);
	// OP_GMTrainSkill {u16 it, u16 (eqgame leaves it unset), u32 bank, u32 skill} trains a skill
	// (bank 0) or language (1); OP_GMEndTraining {u16 it, u16 us} when we're done.
	bool GMTraining(uint16_t npc);
	bool GMTrainSkill(uint16_t npc, uint32_t bank, uint32_t skill);
	bool GMEndTraining(uint16_t npc);
	bool ShopBuy(uint16_t npc, int16_t slot, int32_t quantity);
	bool ShopSell(uint16_t npc, int16_t slot, int32_t quantity);
	bool ShopEnd(uint16_t npc);
	// CMerchantWnd::Deactivate with a trader: OP_Trader {u32 4, u32 trader, u32 us}; its items go.
	bool TraderEnd(uint16_t trader);
	// Looting (CEverQuest_LootCorpse, CLootWnd): OP_LootRequest (the corpse's id), OP_LootItem
	// for what's in a loot slot (0..29; `auto_loot` the right button's, into the inventory), and
	// OP_EndLootRequest when we're done (the zone answers with its own, LootEnded).
	bool LootRequest(uint16_t corpse);
	bool LootItem(uint16_t corpse, int index, bool auto_loot);
	bool EndLoot(uint16_t corpse);
	// The corpse slot of what's in loot slot `index` (AddEquipmentToLootArray's ItemSlotIndex); -1 none.
	int16_t LootSlot(int index) const { return index >= 0 && index < 30 ? m_loot_slots[index] : int16_t(-1); }
	void ClearLoot(); // fn_releaseloot: the loot slots empty
	// Trading (CTradeWnd; BeginTrade_Struct {u16 target, u16 us} and the others): OP_TradeRequest,
	// OP_TradeRequestAck (yes to theirs), OP_TradeRefused (no, with a reason: 'b' nobody, 'c' group
	// only, 1 busy), OP_TradeAcceptClick (we accept), OP_CancelTrade. ClearTrade forgets the
	// trade window's items, both sides', and our coins in it.
	bool TradeRequest(uint16_t target);
	bool TradeRequestAck(uint16_t target);
	bool TradeRefuse(uint16_t target, uint8_t reason);
	bool TradeAccept(uint16_t target);
	bool CancelTrade(uint16_t target);
	void ClearTrade();
	// Groups (CEverQuest_Invite, AcceptGroupInvite, CEverQuest_Disband): OP_GroupInvite (OP_GroupInvite2
	// as a group's leader) to invite someone, OP_GroupFollow to accept the inviter's,
	// OP_GroupCancelInvite to turn it down (why: 3 declined; 1 considering another, 2 in a group, 4
	// and 5 the raid's), OP_GroupDisband with a name twice (ours to leave, a member's to remove them).
	bool GroupInvite(const std::string &invitee, bool as_leader);
	// /who all (CEverQuest::Who): OP_WhoAllRequest, Who_All_Struct {whom[64], race, class, level
	// low, level high, GM, guild (-1 any, -3 LFG, -4 traders)}, -1 for each not asked about.
	bool FriendsWho(const std::string &names); // OP_FriendsWho
	bool WhoAll(const std::string &whom, int16_t race, int16_t class_id, int16_t level_low, int16_t level_high, int16_t gm,
		int16_t guild);
	bool GroupFollow(const std::string &inviter);
	bool GroupCancelInvite(const std::string &inviter, uint8_t why);
	bool GroupDisband(const std::string &name);
	// /makeleader: OP_GroupUpdate {8, us, the member} (GroupGeneric_Struct2, 136 bytes).
	bool GroupMakeLeader(const std::string &member);
	// After LoggedOut: the session closes (it stays open for eqgame's last sends as a camp ends,
	// OP_GroupDisband and OP_RaidInvite 5, which GroupDisband and RaidCommand still send). The next
	// Pump does it otherwise.
	void FinishLogout();
	// CRaid_RaidInvite (@0049e9b3): OP_RaidInvite, RaidGeneral_Struct (0x88 bytes) {action, first at
	// 4, second at 0x44, param at 0x84}.
	bool RaidCommand(uint32_t action, const std::string &first, const std::string &second, int32_t param);
	// /lfg: OP_LFGCommand {our name[64], u32 on}; our own flag with it.
	bool SendLfg(bool on);
	// The ground: what's on it, by drop id. PickUp is CEverQuest_LMouseUp's OP_ClickObject {drop id,
	// us}; the zone puts it on our cursor and tells everyone it's gone. DropCursorItem is
	// DropHeldItemOnGround: OP_GroundSpawn with the cursor's item where we stand, which goes from
	// the cursor (with what's in it); the zone puts it down for everyone. CloseWorldContainer is
	// CloseEQContainer's OP_ClickObjectAction {us, drop id, 0}.
	const std::map<uint32_t, ZoneGroundItem> &GroundItems() const { return m_ground; }
	bool PickUp(uint32_t drop_id);
	bool DropCursorItem();
	bool CloseWorldContainer(uint32_t drop_id);
	// CContainerWnd::HandleCombine: OP_TradeSkillCombine for the bag in a general slot (`slot`;
	// 1000 a world container) with its type and id and the ids in its ten slots (-1 none). The
	// zone answers with an empty one (CombineAnswered).
	bool TradeSkillCombine(uint8_t bag_type, int16_t slot, const int16_t ids[10], uint16_t bag_id);
	// OP_Buff about a buff slot of ours: what's there, and how (ZoneOp::Buff).
	bool SendBuff(int slot, const ZoneBuff &buff, uint32_t how);
	// OP_AAAction: /alternateadv's text, as the AA window and the command send it ("buy 12").
	bool SendAltAdv(const std::string &text);
	// updateAltAdvancementTimers: when each ability was last used, by id, a time_t of ours (the
	// zone's, moved by how far its clock is from ours); 0 never.
	int64_t AltAdvLastUsed(int id) const { return id >= 0 && id < 227 ? m_aa_last_used[id] : 0; }
	void Close();

	// One of the client's own one-shot animations on a spawn (a spell's caster and target, as
	// PlayAnimationTrack plays them), the way OP_Animation's are played.
	void PlayAnimation(uint16_t spawn, int animation, float speed = 1);

	State GetState() const { return m_state; }
	const ZoneProfile &Profile() const { return m_profile; }
	int StaminaFatigue() const { return m_stamina_fatigue; } // the last OP_Stamina's fatigue (-1 none yet), for the preview
	// Our coins, to change as eqgame does before it tells the zone (CEverQuest_MoveMoney).
	ZoneProfile &EditProfile() { return m_profile; }
	const ZoneInfo &Info() const { return m_info; }
	const std::map<uint16_t, ZoneSpawn> &Spawns() const { return m_spawns; }
	// EQPlayer_get_player_partial_name (@0050820e): the spawn (or us) whose trimName starts with
	// `name`'s (trimName'd too, case aside), the shortest such name, the first of equal ones; 0 none.
	uint16_t PlayerByPartialName(const std::string &name) const;
	std::map<uint16_t, ZoneSpawn> &EditSpawnsForTests() { return m_spawns; } // the preview's
	void EnterZoneForTests(uint16_t my_id) { m_my_id = my_id; m_state = State::InZone; } // no connection: Send logs and drops
	// Our own spawn from OP_ZoneEntry (ServerZoneEntry_Struct): appearance, size, position.
	// Set before the ZoneInfo event.
	const ZoneSpawn &Self() const { return m_self; }
	// OP_BerserkStart and OP_BerserkEnd (ActorInfo+0x42c): berserk until the zone says otherwise
	// or we leave the zone.
	bool Berserk() const { return m_berserk; }
	// OP_DisciplineChange (ActorInfo+0x31c): the discipline active (30 Resistant), 0 none, until
	// the zone says otherwise or we leave the zone.
	int32_t ActiveDiscipline() const { return m_discipline; }
	ZoneSpawn &EditSelf() { return m_self; } // what the client sets of itself without telling the zone
	uint16_t MySpawnId() const { return m_my_id; }
	uint16_t MyPetId() const { return m_self.pet_id; } // our ActorInfo's PetID; 0xffff none
	// CDisplay::PlayerDistance(spawn, us, 1): how far a spawn is from where we last moved, up and
	// down too; a big negative number for a spawn that isn't there (as eqgame's -1e27).
	float SpawnDistance(uint16_t id) const;
	// Our hit points as OP_HPUpdate gives them: `hp` leaves out what worn items add (the client
	// adds that), `max_hp` is the total. Both 0 until the zone has sent them.
	int32_t BaseHp() const { return m_hp; }
	// EQ_Character::ModifyCurHP: a hit on us takes its damage at once (msg_successful_hit); the
	// zone's OP_HPUpdate sets it again.
	void ModifyHp(int32_t delta) { m_hp += delta; }
	int32_t MaxHp() const { return m_max_hp; }
	// The items we have (OP_CharInventory, then each OP_ItemPacket), by slot.
	const std::map<int16_t, ZoneItem> &Items() const { return m_items; }
	// The items to change as eqgame changes its own before it tells the zone (an item picked up,
	// put down or split, core/inventory.h): the zone doesn't answer a move it agrees with.
	std::map<int16_t, ZoneItem> &EditItems() { return m_items; }
	// OP_MoveItem: we moved `qty` of a stack (0: the whole item) from one slot to another (0 the cursor).
	// Then UpdateAppearance.
	bool MoveItem(int16_t from, int16_t to, int32_t qty);
	// CEverQuest_UpdatePlayerAppearance and UpdateLight (@004f0c7b), after our items move: our look
	// (CDisplay::HandleMaterial per armor slot, UpdateEquipmentDisplay's weapons) where what's on
	// changed since, and the light we carry from what we have on, into Self() (its look_serial
	// counting the looks); each change goes to the zone, OP_WearChange and OP_SpawnAppearance, as
	// eqgame tells it.
	void UpdateAppearance();
	// Our body in water (ActorInfo+0xa1, SwimmingWaterType). bodyEnvironmentChange (@0050baed): going
	// in puts a flame (light types 1, 2, 4, 6) out, told to the zone, and a lit torch (IT36) in the
	// secondary hand becomes the unlit one (IT13). Out of the water it stays out till UpdateLight
	// next runs, which is as our items move or in the next zone (DoMainLoop's is before its loop).
	// ShowDynamicLights (DAT_007cf25c, /dynamiclights): off, a change of our light isn't told the zone
	// (CDisplay::ChangeLight does nothing).
	void SetDynamicLights(bool on) { m_dynamic_lights = on; }
	void SetBodyInWater(bool in_water);
	bool TorchOut() const { return m_torch_out; } // the secondary hand's torch drawn as IT13
	// The guild names, from the world (SetGuilds, before Begin) and then the zone. `packet` is the
	// world's OP_GuildsList as it came: a recording starts with it, as if the zone had sent it (the
	// zone's own is the same opcode), so a replay has the names.
	void SetGuilds(const GuildNames &guilds, const std::vector<uint8_t> &packet = {})
	{
		m_guilds = guilds;
		m_guilds_packet = packet;
	}
	const GuildNames &Guilds() const { return m_guilds; }
	// get_player_guild_name: the guild's name, "Unknown Guild" when it isn't in the list or has none.
	std::string GuildName(int16_t guild) const;
	// __Guilds by id: the name, empty for a guild not in the list (msg_stat_change, msg_guild_war).
	std::string GuildSlotName(int16_t guild) const;
	// What's left of a camp's 30 seconds; 0 when we aren't camping.
	uint64_t CampRemainingMs() const;
	// Norrath's time: OP_TimeOfDay's hour (1..24) and minute, carried on at 20 game seconds a
	// second as EQWorldData::AdvanceTime does. False until the zone has sent it.
	bool GameTime(int &hour, float &minute) const;
	// The same with the date (AdvanceTime carries it on too): day 1..28, month 1..12, the year.
	bool GameDate(int &hour, int &minute, int &day, int &month, int &year) const;
	// /played: the profile's minutes played, and one more for each minute since (DoPassageOfTime).
	uint32_t MinutesPlayed() const;
	// The zone connection's round trip and traffic; false when there's no connection.
	bool NetworkStats(RdpStats &out) const;

	// For the debug menu. The packets sent and received lately, newest last; a run of the same
	// opcode the same way is one record with a count.
	struct PacketRecord
	{
		uint64_t ms = 0; // NowMs() of the latest
		bool outgoing = false;
		uint16_t opcode = 0;
		size_t size = 0; // of the latest
		uint32_t count = 1;
	};
	const std::deque<PacketRecord> &RecentPackets() const { return m_recent_packets; }
	// Our position as the server last heard it: the latest OP_ClientUpdate, decoded the way the
	// zone reads it (whole units across, tenths up, heading in 256ths).
	struct SentPosition
	{
		uint64_t ms = 0; // 0: none yet
		float y = 0, x = 0, z = 0, heading = 0;
		uint32_t count = 0; // updates sent this zone
	};
	const SentPosition &LastSent() const { return m_last_sent; }
	void SendMovementForTests(uint64_t now_ms) { SendMovement(now_ms); }
	static uint64_t Now(); // the clock behind PacketRecord::ms, SentPosition::ms and ZoneSpawn::updated_ms

private:
	ZoneSession(ZoneSession &&) noexcept; // SwapCharacter's
	ZoneSession &operator=(ZoneSession &&) noexcept;
	int64_t m_aa_last_used[227] = {};
	void TakeOne(int16_t slot); // an item's charges (or a stack) less one
	void Reset(const std::string &character);
	void Log(const std::string &line);
	// The session is over: an Error event, value 1 when a wait ran out (Respond.bmp).
	void Fail(std::vector<Event> &events, const std::string &text, bool not_responding = false);
	bool Send(uint16_t opcode, const void *body, size_t size, const std::string &what, bool reliable = true);
	bool MissingGuild(const ZoneSpawn &spawn) const; // a player's guild the list doesn't have
	void SendPosition();
	bool NextReplayed(uint16_t &opcode, std::vector<uint8_t> &data); // the next recorded packet that's due
	void SendMovement(uint64_t now_ms);
	void HandlePacket(uint16_t opcode, std::vector<uint8_t> &data, std::vector<Event> &events);
	void RecordPacket(bool outgoing, uint16_t opcode, size_t size);
	void RecordSent(const uint8_t *update); // a 15-byte SpawnPositionUpdate_Struct

	std::unique_ptr<RdpSession> m_session;
	int m_scribe_slot = -1, m_scribe_spell = -1; // the scribe MemorizeSpell asked for, until it's answered
	bool m_logout_pending = false; // OP_LogoutReply came; the session's open until FinishLogout
	std::string m_record_dir;
	std::unique_ptr<PacketLogWriter> m_recorder;
	std::vector<uint8_t> m_guilds_packet; // SetGuilds'
	std::unique_ptr<PacketLog> m_replay;
	size_t m_replay_next = 0;
	bool m_replay_finished = false;
	uint16_t m_replay_target = 0; // a /target to answer
	// What the zone would answer to what we sent, while replaying (the spell requests).
	std::deque<std::pair<uint16_t, std::vector<uint8_t>>> m_replay_answers;
	struct LaterAnswer
	{
		uint64_t due_ms;
		uint16_t opcode;
		std::vector<uint8_t> body;
	};
	std::deque<LaterAnswer> m_replay_later; // answers that take their time (a cast's end), in order
	void ReplayAnswer(uint16_t opcode, const void *body, size_t size, uint64_t delay_ms = 0);
	State m_state = State::Idle;
	std::string m_character;
	ZoneProfile m_profile;
	int m_stamina_fatigue = -1;
	std::vector<uint8_t> m_profile_bytes; // as the zone sent it (decrypted), for OP_Save
	uint32_t m_spawns_made = 0;           // ZoneSpawn::created's count
	ZoneInfo m_info;
	std::map<uint16_t, ZoneSpawn> m_spawns;
	ZoneSpawn m_self;
	bool m_self_corpse = false; // BecomeCorpse renamed us already
	uint16_t m_my_id = 0;
	bool m_body_in_water = false; // SetBodyInWater
	bool m_torch_out = false;
	void TellLight(); // CEverQuest_SendLightInfo
	bool m_dynamic_lights = true; // SetDynamicLights
	bool m_berserk = false;
	int m_chat_language = 0;
	// CheckDupLoreItems (@004f13d2) after items arrive (the inventory, OP_MerchantItemPacket, a
	// theft): no lore item twice; DelLoreItemDup for one of them at keep_slot (keep_bag in its bag,
	// -1 the slot itself).
	void CheckDupLoreItems();
	void DelLoreItemDup(int16_t keep_slot, int keep_bag, const ZoneItem &item);
	int32_t m_discipline = 0;
	// What we had on as UpdateAppearance last saw it (from OP_CharInventory on): the slots it tells.
	void WornLook(uint16_t material[9], uint32_t color[9]) const;
	uint16_t m_worn_material[9] = {};
	uint32_t m_worn_color[9] = {};
	bool m_worn_known = false;
	int32_t m_hp = 0, m_max_hp = 0;
	std::vector<uint8_t> m_server_filters;
	std::map<int16_t, ZoneItem> m_items;
	ZoneItem m_linked_item;
	int16_t m_loot_slots[30] = {}; // -1 empty (ClearLoot, from Reset on)
	std::map<uint32_t, ZoneGroundItem> m_ground;
	GuildNames m_guilds;
	bool m_have_profile = false;
	bool m_have_zone_entry = false;
	bool m_sent_req_new_zone = false;
	bool m_sent_exp_zonein = false;
	uint64_t m_started_ms = 0;
	uint64_t m_camp_started_ms = 0;
	uint32_t m_camp_to = 0;      // DAT_007f95bc
	bool m_logout_dead = false;  // LogoutNow's: DoMainLoop's way out saves nothing (a DeathTimer)
	std::vector<ZonePoint> m_zone_points;
	bool m_silenced = false, m_harmless = false;
	std::vector<ZoneDoor> m_doors;
	uint32_t m_zone_target = 0;
	uint64_t m_zone_state_ms = 0; // when ZoneRequested or Departing began
	int m_time_hour = 0, m_time_minute = 0, m_time_day = 1, m_time_month = 1, m_time_year = 0;
	uint64_t m_time_received_ms = 0;
	uint64_t m_profile_ms = 0; // when the profile came
	// OP_ClientUpdate pacing (DoMainLoop / ProcessControls)
	ZoneMovement m_movement;
	bool m_have_movement = false;
	// SavePC's ZoneEnter for the CurrentProfile being written (PrepareSave), the boat's frame on one.
	std::optional<ZoneMovement> m_save_enter;
	bool m_locating_vehicle = false;
	void PrepareSave();
	UpdateMode m_update_mode = UpdateMode::Normal;
	int32_t m_zone_reason = 0; // RequestZoneChange's reason: 10 going home dead (MoveToZone's 1)
	bool m_movement_dirty = false;
	float m_flagged_heading = 0, m_flagged_speed = 0;
	uint64_t m_last_update_ms = 0, m_last_tick_ms = 0;
	uint8_t m_last_update[13] = {};
	int m_identical_updates = 0;
	std::deque<PacketRecord> m_recent_packets;
	SentPosition m_last_sent;
	// SetSteeredMovement's: the spawn we steer and its update's pacing (DAT_00799774, DAT_00798688).
	uint16_t m_steered_id = 0;
	ZoneMovement m_steered;
	bool m_steered_dirty = false;
	float m_steered_heading = 0, m_steered_speed = 0;
	uint64_t m_steered_sent_ms = 0, m_steered_tick_ms = 0;
	void SendSteered(uint64_t now_ms);
	std::function<void(const std::string &)> m_log;
	bool m_verbose = false;
	const EqStr *m_eqstr = nullptr;
	const SpellFile *m_spells = nullptr;
};

namespace ZoneCrypto
{
	// Inverses of EncryptProfilePacket / EncryptZoneSpawnPacket in EQMacEmu common/packet_functions.cpp.
	void DecryptProfile(uint8_t *data, size_t size);
	void DecryptZoneSpawns(uint8_t *data, size_t size);
	// Decrypt then inflate. Returns false if the result isn't a zlib stream.
	bool Unpack(std::vector<uint8_t> &data, bool profile);
}
