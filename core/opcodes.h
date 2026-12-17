#pragma once

// Wire opcodes. Login: server/loginserver/login_util/login_opcodes_oldver.conf.
// World: server/utils/patches/patch_Mac.conf, cross-checked with
// WorldAuthenticate (eqgame.exe @0054c9ac).

#include <cstdint>

namespace LoginOp
{
	constexpr uint16_t SessionReady = 0x0059;
	constexpr uint16_t LoginPC = 0x0001;        // 40 bytes DES-CBC {user[20], pass[20]}
	constexpr uint16_t ClientError = 0x0002;    // server -> client, text
	constexpr uint16_t LoginDisconnect = 0x0005;
	constexpr uint16_t LoginAccepted = 0x0004;  // SessionId_Struct, "LS#<id>"
	constexpr uint16_t ServerListRequest = 0x0046; // request and response share the opcode
	constexpr uint16_t PlayEverquest = 0x0047;  // request: world IP string. response: [0]=?, [1..10]=key
	constexpr uint16_t LoginUnknown1 = 0x0048;
	constexpr uint16_t LoginUnknown2 = 0x004a;
	constexpr uint16_t ServerName = 0x0049;
	constexpr uint16_t LoginBanner = 0x0052;
	constexpr uint16_t LoginComplete = 0x0088;
}

namespace WorldOp
{
	constexpr uint16_t SendLoginInfo = 0x1858;  // 200 bytes, "LS#id\0key\0", zoning @188
	constexpr uint16_t ApproveWorld = 0x1007;   // client treats this as "access granted"
	constexpr uint16_t BadLogin = 0x1005;       // client: "Invalid Login or Password"
	constexpr uint16_t LogServer = 0x41c3;
	constexpr uint16_t EncryptKey = 0x41e5;
	constexpr uint16_t MOTD = 0x41dd;
	constexpr uint16_t ExpansionInfo = 0x41d8;
	constexpr uint16_t SendCharInfo = 0x4047;   // CharacterSelect_Struct, 1620 bytes
	constexpr uint16_t EnterWorld = 0x8001;     // name\0, both directions
	constexpr uint16_t ZoneServerInfo = 0x8004; // ip[128], uint16 port
	constexpr uint16_t ZoneUnavail = 0x8005;
	constexpr uint16_t SetChatServer = 0x8009;
	constexpr uint16_t GuildsList = 0x4192;
	constexpr uint16_t WorldLogout = 0x4023;
	constexpr uint16_t DeleteCharacter = 0x405a; // name\0, server replies with OP_SendCharInfo
	constexpr uint16_t ApproveName = 0x408b;     // name[64], race, class, deity (76 bytes) -> 1 byte approval
	constexpr uint16_t CharacterCreate = 0x4049; // CharCreate_Struct (8452 bytes) -> OP_SendCharInfo, or OP_ApproveName 0
}

namespace ZoneOp
{
	// utils/patches/patch_Mac.conf
	constexpr uint16_t DataRate = 0x41e8; // float; ZoneAuthenticate sends it first
	constexpr uint16_t ZoneEntry = 0x4028; // client: {crc32(name), name[64]}; server: ServerZoneEntry_Struct
	constexpr uint16_t PlayerProfile = 0x4036; // deflated + EncryptProfilePacket
	constexpr uint16_t ReqNewZone = 0x405d; // name\\0
	constexpr uint16_t NewZone = 0x405b; // Mac::structs::NewZone_Struct, 572 bytes
	constexpr uint16_t ReqClientSpawn = 0x400a;
	constexpr uint16_t SendExpZonein = 0x40d8; // both directions, twice
	constexpr uint16_t ClientUpdate = 0x40f3; // SpawnPositionUpdate_Struct, 15 bytes
	constexpr uint16_t ZoneSpawns = 0x415f; // Spawn_Structs, deflated + EncryptZoneSpawnPacket; also carries new spawns
	constexpr uint16_t NewSpawn = 0x426b;
	constexpr uint16_t DeleteSpawn = 0x4029; // u16 spawn id
	constexpr uint16_t MobUpdate = 0x409f; // u32 count + SpawnPositionUpdate_Structs
	constexpr uint16_t HPUpdate = 0x40b2; // SpawnHPUpdate_Struct
	constexpr uint16_t ManaChange = 0x417f;
	constexpr uint16_t SpawnAppearance = 0x40f5; // SpawnAppearance_Struct; type 0x10 = our spawn id
	constexpr uint16_t TimeOfDay = 0x40f2;
	constexpr uint16_t Weather = 0x4136;
	constexpr uint16_t ChannelMessage = 0x4107; // ChannelMessage_Struct + text
	constexpr uint16_t SpecialMesg = 0x4180; // u32 type + text
	constexpr uint16_t FormattedMessage = 0x4236; // eqstr id + args
	constexpr uint16_t SpellTextMessage = 0x41d3;         // {u16 spawn, text}: someone's spell, told near them
	constexpr uint16_t SpellTextMessageStringID = 0x4241; // {u16 spawn, u32 eqstr id, NUL-separated args}
	constexpr uint16_t Camp = 0x4207;
	constexpr uint16_t Jump = 0x4020;          // no body; DoMainLoop sends it as the jump starts
	constexpr uint16_t Logout = 0x4150;
	constexpr uint16_t LogoutReply = 0x4159;
	constexpr uint16_t ZoneInAvatarSet = 0x406f;
	constexpr uint16_t ExpUpdate = 0x4199;   // {u32 exp}: how far into the level, 0..330
	constexpr uint16_t AAExpUpdate = 0x4223; // AltAdvStats_Struct {i32 exp (0..330), i16 unspent, i8 percentage, i8}
	// AA_Skills: 227 bytes, our rank in each ability by its id (the first, the points spent):
	// AltAdvManager_UpdateTrainableAbilities.
	constexpr uint16_t RespondAA = 0x4215;
	// Ours: 256 bytes of text, "buy <id>", "on <percent>", "off", "activate <id> <target>" (/alternateadv's
	// words). The zone's: UseAA_Struct {i32 begin, i16 ability, i16, i32 end}, an ability's last use
	// (its time_t then, and the zone's now): updateAltAdvancementTimers.
	constexpr uint16_t AAAction = 0x4214;
	constexpr uint16_t CharInventory = 0x41f6;
	constexpr uint16_t ItemPacket = 0x4164;
	constexpr uint16_t SpawnDoor = 0x41f7;     // u16 count, then the Door_Structs (44 bytes each) deflated
	constexpr uint16_t MoveDoor = 0x408e;      // {u8 door id, u8 action}: EQSwitch::ChangeState's state
	constexpr uint16_t ClickDoor = 0x408d;     // ClickDoor_Struct, 8 bytes (EQSwitch::UseSwitch)
	constexpr uint16_t GroundSpawn = 0x402c;       // Object_Struct (224 bytes): something on the ground; ours, a drop
	constexpr uint16_t ClickObject = 0x402b;       // ClickObject_Struct {u32 drop id, u32 who}: a pickup; the zone's, it's gone
	constexpr uint16_t ClickObjectAction = 0x40d7; // ClickObjectAction_Struct: a tradeskill container opened; ours, closed
	constexpr uint16_t ObjectItemPacket = 0x40fb;  // Item_Struct: one in an open tradeskill container (slot 0..9)
	constexpr uint16_t ClearObject = 0x4205;       // the open tradeskill container's items gone
	constexpr uint16_t SendZonepoints = 0x40b4; // u32 count + ZonePoint_Entry (24 bytes) each: the teleport table
	constexpr uint16_t ZoneChange = 0x40a3;     // ZoneChange_Struct, 76 bytes, both directions
	constexpr uint16_t Stamina = 0x4157;
	constexpr uint16_t MoneyUpdate = 0x4008;
	constexpr uint16_t TradeMoneyUpdate = 0x413d; // TradeMoney_Struct {u16, u8 type (0 copper .. 3 platinum), u8, i32 amount}: coins added
	constexpr uint16_t Emote = 0x4015;
	constexpr uint16_t RandomReq = 0x41e7;   // {u32 low, u32 high}: /random
	constexpr uint16_t RandomReply = 0x4016; // RandomReply_Struct {u32 low, u32 high, u32 result, char name[64]}
	// Death_Struct (20 bytes): {u16 spawn, u16 killer, u16 corpse, u8 level, u8, i16 spell @8, u8 attack
	// skill @10, u8, i32 damage @12, u8 is_pc, u8[3]}: CEverQuest::ReportDeath
	constexpr uint16_t Death = 0x404a;
	// {u32 on}: our auto attack (EverQuestinfo's __Attack) changed; DoPassageOfTime sends both, 2 first.
	constexpr uint16_t AutoAttack = 0x4151;
	constexpr uint16_t AutoAttack2 = 0x4161;
	// EQ_Character::UseSkill's: CombatAbility_Struct {u16 target, u16, u32 attack (100), u32 skill}
	// (DoMissileHit); Taunt {u16 target}; Disarm_Struct {i16 us, i16 target, i16 skill, u8 0xff, u8};
	// the rest empty.
	constexpr uint16_t CombatAbility = 0x4160;
	// UpdateFilters_Struct (68 bytes, 17 i32s): the /filter switches (CEverQuest_send_update_filters).
	constexpr uint16_t SetServerFilter = 0x41ff;
	constexpr uint16_t Taunt = 0x413b;
	constexpr uint16_t Disarm = 0x40aa;
	constexpr uint16_t Forage = 0x4094;
	constexpr uint16_t Mend = 0x419d;
	constexpr uint16_t SenseHeading = 0x4187;
	constexpr uint16_t SenseTraps = 0x4188;
	constexpr uint16_t DisarmTraps = 0x41f3;
	constexpr uint16_t InstillDoubt = 0x419c; // intimidation
	// UseSkill's others: BindWound_Struct {u16 target, u8 type, u8} (the zone answers with its type:
	// 0 and 1 done, 3 under way, 4..7 why it stopped); FeignDeath {u16 us, u16, u8}; PickPocket_Struct
	// and Begging_Struct (18 bytes: {u16 target, u16 us, i16 skill, i8 result (0xff asking), u8, u32
	// coins, 6}), answered with the result (PickPocket's item after its 12 bytes); Track, Sneak, Hide
	// and Fishing empty.
	constexpr uint16_t BindWound = 0x4093;
	constexpr uint16_t FeignDeath = 0x40ac;
	constexpr uint16_t PickPocket = 0x40ad;
	constexpr uint16_t Begging = 0x4125;
	constexpr uint16_t Track = 0x4184;
	constexpr uint16_t Sneak = 0x4185;
	constexpr uint16_t Hide = 0x4186;
	constexpr uint16_t Fishing = 0x418f;
	constexpr uint16_t Animation = 0x40a1;
	constexpr uint16_t WearChange = 0x4092;
	constexpr uint16_t LevelUpdate = 0x4198;
	constexpr uint16_t SkillUpdate = 0x4189;  // SkillUpdate_Struct {u32 skill, u32 value}: "You have become better at..."
	constexpr uint16_t SkillUpdate2 = 0x41be; // SkillUpdate2_Struct {u16 spawn, u16, i32 skill, i32 value}: the same, silently
	constexpr uint16_t BookPacket = 0x4165;      // Item_Struct: a book or note we now have, in its equipSlot
	constexpr uint16_t ContainerPacket = 0x4166; // Item_Struct: a bag
	constexpr uint16_t SummonedItem = 0x4178;    // Item_Struct: an item on the cursor
	constexpr uint16_t MoveItem = 0x412c;        // MoveItem_Struct {i32 from, to, qty}: to -1 deletes it
	// Trading: see ZoneSession::TradeRequest.
	constexpr uint16_t TradeRequest = 0x40d1;     // BeginTrade_Struct {u16 target, u16 source}
	constexpr uint16_t TradeRequestAck = 0x40e6;  // the same: yes to a trade
	constexpr uint16_t TradeRefused = 0x40d6;     // RefuseTrade_Struct {u16 target, u16 source, u8 reason, u8}
	constexpr uint16_t TradeAcceptClick = 0x40da; // ReadyTrade_Struct {u16 the other side, u8 flag, u8}
	constexpr uint16_t CancelTrade = 0x40db;      // CancelTrade_Struct {u16 target, u16 source}
	constexpr uint16_t FinishTrade = 0x40dc;      // empty: the trade's done
	constexpr uint16_t TradeCoins = 0x40e4;       // TradeMoney_Struct: the other side's coins
	constexpr uint16_t TradeItemPacket = 0x40df;  // TradeItemHeader_Struct {u16 from, i16 slot, u8 type, item}
	constexpr uint16_t TradeReset = 0x4010;       // empty
	// Books and notes: see ZoneSession::ReadBook.
	constexpr uint16_t ReadBook = 0x40ce;      // ours BookRequest_Struct {u8 type, the item's file\0}; the zone's {u8 type, its text}
	// Eating, drinking and alcohol: see ZoneSession::Consume.
	constexpr uint16_t Consume = 0x4156;       // Consume_Struct {i32 slot, i32 auto (999 by hand, -1 the client's own), i32 -1, i32 1 food or 2 drink}
	// Inspecting: see ZoneSession::InspectRequest and InspectAnswer.
	constexpr uint16_t InspectRequest = 0x40b5; // Inspect_Struct {u16 target, u16 player}: ours to the zone, and someone's for us
	constexpr uint16_t InspectAnswer = 0x40b6;  // InspectResponse_Struct, 0x6d0 bytes: see ZoneSession::InspectAnswer
	// Applying a poison: see ZoneSession::ApplyPoison.
	constexpr uint16_t ApplyPoison = 0x41ba;   // ApplyPoison_Struct {i32 slot, i32 success}: ours with 0, the zone's answer its result
	// MoveItem_Struct {i32 slot, i32 -1, i32 -count}: a charge (or some of a stack) used up. Ours as
	// we use one, the zone's when it takes one (Client::DeleteItemInInventory: always -1).
	constexpr uint16_t DeleteCharge = 0x4147;
	// QuestReward_Struct {u16 giver, u16 us, i32 exp, i32 faction, i32 faction mod, i32 copper,
	// i32 silver, i32 gold, i32 platinum, i16 items[10]}: a quest's coins (HandleWorldMessage's 0x4080).
	constexpr uint16_t Reward = 0x4080;
	// ResetSkill_Struct {i16 skill, i16, i32 seconds}: UpdateAbilityTimer (@004e2550).
	constexpr uint16_t ResetSkill = 0x423d;
	// A charmed player (mob_ai.cpp): a name[64] frozen (0x406a) or let go (0x406b), and no body for
	// "You have control of yourself again." (0x40b0).
	constexpr uint16_t FreezeClientControl = 0x406a;
	constexpr uint16_t UnfreezeClientControl = 0x406b;
	constexpr uint16_t ReturnClientControl = 0x40b0;
	// 0x40be (no OP_ name; EQMacEmu never sends it): 0x406a's freeze, with DAT_007cf1e4 set, so
	// DoMainLoop sends none of our position while it lasts.
	constexpr uint16_t FreezeClientControlSilent = 0x40be;
	// BecomeNPC_Struct {u32 id, u32 maxlevel}: a GM's /becomenpc on us, handed on by the zone
	// (HandleWorldMessage's 0x418c: eqstr 1382, color 0xd, and PCData+0xd14 set; the id isn't read).
	constexpr uint16_t GMBecomeNPC = 0x418c;
	// /who all: see ZoneSession::WhoAll.
	constexpr uint16_t WhoAllRequest = 0x40f4;  // Who_All_Struct, 140 bytes
	// The friends' names, ',' between them, and a NUL: /who all friend (CEverQuest::Who); answered
	// as /who all is (OP_WhoAllResponse).
	constexpr uint16_t FriendsWho = 0x41c5;
	constexpr uint16_t WhoAllResponse = 0x200b; // WhoAllReturnStruct: a header, then variable-length WhoAllPlayers
	// Groups: see ZoneSession::GroupInvite.
	constexpr uint16_t GroupInvite = 0x203e;       // GroupInvite_Struct {invitee[64], inviter[64], group[64], u8 pvp}: both ways
	constexpr uint16_t GroupInvite2 = 0x4040;      // the same, from a group's leader (the zone hands it on as 0x203e)
	constexpr uint16_t GroupFollow = 0x203d;       // GroupGeneric_Struct {inviter[64], invitee[64]}: yes; the zone's, to the inviter
	constexpr uint16_t GroupCancelInvite = 0x4041; // GroupCancel_Struct {inviter[64], invitee[64], u8 why}
	constexpr uint16_t GroupUpdate = 0x2026;       // GroupJoin_Struct, GroupUpdate_Struct or GroupGeneric_Struct2 by its action
	constexpr uint16_t GroupDisband = 0x4044;      // GroupGeneric_Struct {name[64], name[64]}
	// Raids: see ZoneSession::RaidCommand.
	constexpr uint16_t RaidInvite = 0x425f; // RaidGeneral_Struct: ours, and an invitation or its answer to us
	constexpr uint16_t RaidUpdate = 0x4260; // RaidGeneral_Struct (+ class, level, group leader), or 6's member list
	// Looting: see ZoneSession::LootRequest.
	constexpr uint16_t LootRequest = 0x404e;    // ours: {u16 corpse}
	constexpr uint16_t MoneyOnCorpse = 0x4050;  // moneyOnCorpseStruct {u8 response, u8[3], u32 platinum, gold, silver, copper}
	constexpr uint16_t LootItemPacket = 0x4052; // Item_Struct: one of the corpse's, its equipSlot the corpse slot
	constexpr uint16_t LootItem = 0x40a0;       // LootingItem_Struct {u16 corpse, u16 us, u16 slot, u16, u32 auto}: both ways
	constexpr uint16_t EndLootRequest = 0x404f; // {u16 corpse}: ours, done; the zone's, the looting's over
	constexpr uint16_t LootComplete = 0x4145;   // empty: the looting's over
	// Merchants (Merchant_Click_Struct, Merchant_Sell_Struct, Merchant_Purchase_Struct): see ZoneSession::ShopRequest.
	constexpr uint16_t ShopRequest = 0x400b;
	constexpr uint16_t ShopInventoryPacket = 0x400c; // a count, a byte, deflated {u16 item class, Item_Struct} records
	// Item_Struct: an item put in one of our slots (the zone's ItemPacketTrade: bought, traded for,
	// given); eqgame's msg_snd_ieq, as OP_ItemPacket.
	constexpr uint16_t MerchantItemPacket = 0x4031;
	constexpr uint16_t ShopPlayerBuy = 0x4035;
	constexpr uint16_t ShopPlayerSell = 0x4027;
	constexpr uint16_t ShopEnd = 0x4037;             // ours: {u16 merchant, u16 us}
	constexpr uint16_t ShopEndConfirm = 0x4146;
	constexpr uint16_t ShopDelItem = 0x4038;         // Merchant_DelItem_Struct {u16 npc, u16, u8 slot, u8 type}
	// A guildmaster's training (GMTrainee_Struct, GMSkillChange_Struct, GMTrainEnd_Struct): see
	// ZoneSession::GMTraining.
	constexpr uint16_t GMTraining = 0x409c;    // GMTrainee_Struct (244 bytes): ours asks, the zone's answers
	constexpr uint16_t GMEndTraining = 0x409d; // ours: {u16 guildmaster, u16 us}
	constexpr uint16_t GMTrainSkill = 0x4140;  // ours: {u16 guildmaster, u16, u32 bank (1 a language), u32 skill}
	constexpr uint16_t MoveCoin = 0x412d;          // MoveCoin_Struct {i32 from, to, from coin, to coin, amount}: ours
	constexpr uint16_t TradeSkillCombine = 0x4105; // Combine_Struct (32 bytes) ours; the zone's empty, done
	constexpr uint16_t ItemLinkResponse = 0x4264; // ours: ItemViewRequest_Struct {u16 id, char name[64]}, a link clicked; the zone's: its Item_Struct
	constexpr uint16_t TargetMouse = 0x4162;   // ClientTarget_Struct {u16 id}: we clicked a spawn (0 clears it)
	constexpr uint16_t TargetCommand = 0x41fe; // ClientTarget_Struct: /target asks; the zone answers with the target it set
	constexpr uint16_t GuildsList = 0x4192;    // GuildsList_Struct, as the world sends it: the guilds changed
	constexpr uint16_t LFGCommand = 0x41f0;    // LFG_Appearance_Struct {i16 spawn, i16, i32 on}: someone's LFG flag
	// MemorizeSpell_Struct {u32 slot, u32 spell, u32 scribing}: 0 scribed into a book slot, 1 memorized
	// into a gem, 2 forgotten from one; both ways. The zone's -1 only unlocks the spell bar.
	constexpr uint16_t MemorizeSpell = 0x4182;
	constexpr uint16_t SwapSpell = 0x41ce;   // SwapSpell_Struct {u32 from, to}: two book slots; the zone sends it back
	constexpr uint16_t DeleteSpell = 0x424a; // DeleteSpell_Struct {i16 slot, u16, u8 success, u8[3]}: both ways
	constexpr uint16_t BeginCast = 0x40a9;   // BeginCast_Struct {u16 caster, u16 spell, u32 cast time ms}: CEverQuest_StartCasting
	// Action_Struct (36 bytes): {u16 target, u16 source, u16 level, u16, i32 instrument_mod, float force,
	// heading, pitch, u8 type (231 a spell), ..., u16 spell @30, u8, u8 flags @33 (4: it landed)}: EQPlayer::IWasHit
	constexpr uint16_t Action = 0x4046;
	// Damage_Struct (24 bytes): {u16 target, u16 source, u8 type @4 (231 a spell), u8, i16 spell @6,
	// i32 damage @8, float force, heading, pitch}: msg_successful_hit's messages
	constexpr uint16_t Damage = 0x4058;
	// What the client sends of its own (EQ_Character::ApplyDamage @004c0150): our own damage from the
	// environment (types 0xf4, 0xf6, 0xfa..0xfd), the 0x24-byte struct Damage_Struct starts
	// (u8 type @0x18, i16 spell @0x1e); EQMacEmu reads OP_Damage instead and ignores this one.
	constexpr uint16_t EnvDamage = 0x401e;
	// SetRunMode_Struct {u8 mode, u8[3]}: EQ_Character::DoPassageOfTime as __RunWalkState changes.
	constexpr uint16_t SetRunMode = 0x401f;
	// CEverQuest::SavePC (@00535eca): {u32 crc32mem of the next 0x2104, EQ_Character's first 0x2104
	// bytes (the profile from its byte 4), u8 why, u8[3]}, 0x210c bytes; the zone saves the character.
	constexpr uint16_t Save = 0x402e;
	// CEverQuest::SavePCForce (@0052b089), as MoveToZone_2 leaves for another zone: EQ_Character's
	// first 0x2104 bytes alone (no crc, no why); EQMacEmu saves the character as for OP_Save.
	constexpr uint16_t SaveOnZoneReq = 0x4155;
	// MSG_EXCEPTION, 0x5c bytes {i32 -1, i32 -1, i32 what, the rest left as the stack had it}:
	// SavePC's check of the profile's item numbers it has just written (1 the worn and general, 2
	// the bags', 3 the bank's, 4 the bank bags'). EQMacEmu logs it.
	constexpr uint16_t ClientError = 0x4148;
	// No body: EQ_Character::TakeFallDamage with the safe fall skill (the zone's skill up).
	constexpr uint16_t SafeFallSuccess = 0x41ab;
	// 0x10 bytes {u16 spawn id, 2 unset, f32 y, x, z (its center)}: CDisplay::CheckForUnderFloor,
	// our feet (our horse's) under the zone's underworld, before the safe point. EQMacEmu's
	// Handle_OP_SafePoint does nothing.
	constexpr uint16_t SafePoint = 0x4024;
	// u32: /targetgroupbuff 0 off, 1 on, 2 ask (the zone says which), and DoMainLoop's setting.
	constexpr uint16_t TargetGroupBuff = 0x4220;
	// {i32 platinum, gold, silver, copper}: CEverQuest_DoSplit, our coins for the group.
	constexpr uint16_t Split = 0x4131;
	// No body to the zone (/yell); from it, {u32 spawn id}: someone near yelled (msg_yell).
	constexpr uint16_t YellForHelp = 0x41da;
	// A name and its NUL (/consent).
	constexpr uint16_t Consent = 0x40b7;
	// ConsentResponse_Struct {char grantee[64], char owner[64] @64, u8 permission @128, char zone[32]}:
	// msg_consent_verify.
	constexpr uint16_t ConsentResponse = 0x40d5;
	// Resurrect_Struct (228 bytes): {i16 corpse id, u32 zone @4, float y @8, x @12, z @16, i32
	// effect value @20, char your_name[64] @24, char rezzer_name[64] @92, i16 spell @156, char
	// corpse_name[64] @158, u32 action @224}. The zone asks (msg_resurrect); our answer is the same
	// packet back with action 1 (yes) or 0 (no); the zone's done (msg_resurrect_complete) with it
	// again, action 1 when it worked.
	constexpr uint16_t RezzRequest = 0x412a;
	constexpr uint16_t RezzAnswer = 0x419b;
	constexpr uint16_t RezzComplete = 0x41ec;
	// MSG_QUEST_PKILL, no body: the zone asks whether we'd be PvP (the Book of Discord), and it goes
	// back for a yes. EQMacEmu has no name for it and neither sends nor takes it.
	constexpr uint16_t QuestPkill = 0x41cf;
	// Sacrifice_Struct {u32 caster id, u32 target id @4, u32 confirm @8}: the zone asks (msg_sacrifice),
	// and we answer {0, our id, 1 yes or 0 no}.
	constexpr uint16_t Sacrifice = 0x41ea;
	// Translocate_Struct (92 bytes): {u32 zone, i32 spell @4, i32 response @8, char caster[64] @12,
	// float y @76, x @80, z @84, i32 complete @88}. Complete 0 asks (msg_translocate), our answer
	// sends 1 or -1, and the zone sends it back with 1 to move us.
	constexpr uint16_t Translocate = 0x4206;
	// GMSummon_Struct (152 bytes): {char name[64], char gm_name[64] @64, u32 success @128, u32 zone
	// @132, i32 y @136, x @140, z @144, u32 @148}: /corpse asks for the corpse named to be dragged to us.
	constexpr uint16_t GMSummon = 0x40c5;
	// GMKill_Struct {char name[64], char gm_name[64] @64, u8}: the zone's #kill of the one named
	// (HandleWorldMessage's 0x406c: "struck down by the gods").
	constexpr uint16_t GMKill = 0x406c;
	// ManaUpdate_Struct {u16 spawn id, u16 mana}: our mana (HandleWorldMessage's 0x4219).
	constexpr uint16_t ManaUpdate = 0x4219;
	// No body: every door and switch goes (HandleWorldMessage's 0x409b deletes the EQSwitches).
	constexpr uint16_t DespawnDoor = 0x409b;
	// Sound_Struct {u16 spawn id, u16 sound}: the wave played at the spawn, 100 out (WavePlay).
	constexpr uint16_t PlaySound = 0x4048;
	// No body: the zone ends our hide and sneak (HandleWorldMessage's 0x415a, CEverQuest_CancelSneakHide).
	constexpr uint16_t CancelSneakHide = 0x415a;
	constexpr uint16_t Stun = 0x415b; // Stun_Struct {u32 duration ms}: HandleWorldMessage's StunMe (0: Client::UnStun)
	// No body: we're berserk, or no longer (0x41a9, 0x41aa: ActorInfo+0x42c, which EQ_Character::Str
	// and compute_tohit read).
	constexpr uint16_t BerserkStart = 0x41a9;
	constexpr uint16_t BerserkEnd = 0x41aa;
	// ClientDiscipline_Struct {u32 discipline}: the discipline now active, 0 none
	// (HandleWorldMessage's 0x41f2, setActorMovementParameters: ActorInfo's +0x31c).
	constexpr uint16_t DisciplineChange = 0x41f2;
	// The same struct from us (/discipline): the one to use, 0 to ask how long until we can.
	constexpr uint16_t Discipline = 0x41e6;
	// Surname_Struct (100 bytes) {char name[64], u32 success @64, char surname[32] @68}: /surname, and
	// the zone's answer (HandleWorldMessage's 0x41c4, surnamePassedOrRejected @004e46d5).
	constexpr uint16_t Surname = 0x41c4;
	// GMLastName_Struct {char name[64], char gm[64] @64, char surname[64] @128, u16 @192, i16
	// response @194}: someone's surname changed (HandleWorldMessage's 0x416e, CDisplay_UpdateNameSprite
	// @004e4651), when the response isn't 0.
	constexpr uint16_t GMLastName = 0x416e;
	// GMName_Struct {char old[64], char gm[64] @64, char new[64] @128, u8 badname @192, u8[3]}:
	// someone's name changed (HandleWorldMessage's 0x40cb), when the u16 at 194 isn't 0.
	constexpr uint16_t GMNameChange = 0x40cb;
	// A GM's commands (frontend/gm_commands.cpp). GMSummon_Struct's for /find and /goto (only its two
	// names set), and /find's answer (success @128, the zone and where); /goto's, 0x406e, EQMacEmu
	// answers with a teleport.
	constexpr uint16_t GMFind = 0x4069;
	// MSG_SILENCE_SET and MSG_SILENCE_CLEAR ({char name[]}): naming us, nothing we say goes out
	// (DAT_007985f1). EQMacEmu has no name for them and never sends them.
	constexpr uint16_t SilenceSet = 0x4079;
	constexpr uint16_t SilenceClear = 0x40c7;
	// MSG_HARMLESS_SET and MSG_HARMLESS_CLEAR, the same: naming us, we can't attack (DAT_007985f0).
	constexpr uint16_t HarmlessSet = 0x4078;
	constexpr uint16_t HarmlessClear = 0x40c9;
	// MSG_SPELLWORNOFF {i16 spawn, i16 spell}: that spell's particle emitters on that spawn end.
	// EQMacEmu never sends it, nor the two after it.
	constexpr uint16_t SpellWornOff = 0x4265;
	// MSG_SPELLACTIVATEPARTICLES and its array, one and size / 4 of {u16 spawn, i16 spell}:
	// DoParticleEffectNew starts the emitters of the spell's "stage 3" that never end (a definition's
	// duration 999990 or more). SpellsNew.eff's records have stages 0 to 2 only, so that's read out of
	// the next record's name, and no definition in spellsnew.edd is ever that long (14 s is the most):
	// nothing can show.
	constexpr uint16_t SpellActivateParticles = 0x4266;
	constexpr uint16_t SpellActivateParticlesArray = 0x4267;
	constexpr uint16_t GMGoto = 0x406e;
	// GMKill_Struct's: /kick (and from the zone, us kicked: the game ends) and /delcorpse.
	constexpr uint16_t GMKick = 0x406d;
	constexpr uint16_t GMDelCorpse = 0x41e9;
	// GMSearchCorpse_Struct {u8[64], char name[64] @64, u32 zone @128}: /searchcorpse, and its answer
	// (EQMacEmu looks but never sends one).
	constexpr uint16_t GMSearchCorpse = 0x41a7;
	constexpr uint16_t GMServers = 0x40a8;   // {u16 our spawn id}: /servers, answered as messages
	constexpr uint16_t GMHideMe = 0x41d4;    // a SpawnAppearance_Struct: /hideme of ourselves
	constexpr uint16_t GMToggle = 0x41de;    // {u8[64], u32 1 on or 0 off @64}: /toggletell
	constexpr uint16_t GMEmoteZone = 0x41e3; // char text[512]: /emotezone
	// GMZoneRequest_Struct (88 bytes) {char name[64], u32 zone @64, float y @68, x @72, z @76, heading
	// @80, i32 result @84}: /zone asks for a zone's safe place and the zone answers (1, or why not);
	// then we ask to go with the second, {u32 zone}.
	constexpr uint16_t GMZoneRequest = 0x414f;
	constexpr uint16_t GMZoneRequest2 = 0x4208;
	// {char name[64], u32 0 on or 1 off @64}: /approval. EQMacEmu has no name for it.
	constexpr uint16_t GMApproval = 0x41ef;
	// Our name with its 0: /viewpetition and /deletepetition (EQMacEmu handles neither), and
	// {name\0 text\0}, our petition's text (CEverQuest_HandleWorldMessage_PetitionText @004e43f7).
	constexpr uint16_t PetitionView = 0x4261;
	constexpr uint16_t PetitionDeleteMine = 0x4262;
	constexpr uint16_t PetitionText = 0x4263;
	// {u16 spawn id, u8 level}: a GM set our level (LevelUpAffects @004eff2d). EQMacEmu has no name for it.
	constexpr uint16_t LevelSet = 0x40d2;
	// MSG_ABILITY_CHANGE {u16 spawn id, i32 stat @4, i32 value @8} (msg_ability_change @004e1a0c): a
	// base stat set. EQMacEmu has no name for it.
	constexpr uint16_t AbilityChange = 0x41bf;
	// CorpsePosition_Struct {u16 spawn id, u16, float y @4, x @8, z @12}: a corpse put somewhere
	// (HandleWorldMessage's 0x4021, CEverQuest_HandleWorldMessage_FloorRelated_ @004dcdd1).
	constexpr uint16_t CorpsePosition = 0x4021;
	// No body (/movelog yes): MSG_MOVELOG, a move to a less crowded server. EQMacEmu has no handler.
	constexpr uint16_t MoveLog = 0x41e4;
	// MSG_PRESERVE_CORPSE {u16 the corpse's spawn id} (HitBySpell's SPA 72 on our corpse target).
	// EQMacEmu has no name or handler for it.
	constexpr uint16_t PreserveCorpse = 0x4106;
	// BugReport_Struct (3340 bytes): CBugReportWnd's Send (frontend/bug_report.h).
	constexpr uint16_t Bug = 0x40b3;
	// Feedback_Struct {char name[64], u8[43], char message[1024] @107} (1131 bytes): CFeedbackWnd's Send.
	constexpr uint16_t Feedback = 0x413c;
	// The petition's text and its 0 (UserPetitions: under 1024 characters): /petition.
	constexpr uint16_t Petition = 0x400e;
	// "name|our name|" and the chat windows' text, with its 0 (0x2004 bytes at most): /report.
	constexpr uint16_t Report = 0x425a;
	// Shielding_Struct {u16 spawn id}: a warrior's /shield of them.
	constexpr uint16_t Shielding = 0x424b;
	// Duels (frontend/duel.h). DuelChallenge_Struct {u16 target, u16 challenger}: /duel's challenge
	// (and its acceptance) both ways, msg_duel's from the zone; the zone hands it on to the other.
	constexpr uint16_t RequestDuel = 0x40cf;
	// DuelResponse_Struct {u16 recipient, u16 sender, u8 type, u8}: 0 declined, 1 already dueling,
	// 2 considering another's challenge; both ways.
	constexpr uint16_t DuelResponse = 0x40d0;
	// DuelChallenge_Struct: /duel accepting a challenge, after OP_RequestDuel (the zone starts the duel).
	constexpr uint16_t DuelAccept = 0x415d;
	// {u16 loser, u16 us}: we won (ReportDeath, or the other despawned mid-duel: HandleWorldMessage's
	// 0x4029). No name in patch_Mac.conf; EQMacEmu has no handler.
	constexpr uint16_t DuelWon = 0x415e;
	// The Bazaar (frontend/bazaar_window.h, bazaar_search.h). OP_BazaarSearch both ways: {u16 action,
	// ...}: 7 a search (BazaarSearch_Struct, 88 bytes) and each result back ({u16 7, u16 count, u16
	// item, u16 seller, u32 cost, char name[64]}), 9 the welcome asked (20 bytes, zeros) and told
	// ({u16 9, u16, u32 traders, u32 items}), 12 the results done.
	constexpr uint16_t BazaarSearch = 0x4211;
	// OP_Trader both ways, {u16 code, ...}: ours 1 start (Trader_Struct: u16 1, u16, u32 items[80],
	// u32 costs[80]), 2 end, 3 a price (TraderPriceUpdate_Struct {u16 3, u16, i32 item, u32 price}),
	// 4 a customer done (u32 4, u32 trader, u32 us), 11 show our list; the zone's 1 started
	// ({u16 1, u16, u32 ok}), 2 ended, 3 a price's answer ({u16 3, u16, u32 how}), 10 a customer
	// bought (TraderBuy_Struct), 11 our list (Trader_Struct), 13 a customer browsing ({u16 13, u16,
	// u16 who}).
	constexpr uint16_t Trader = 0x4212;
	// TraderClick_Struct {u16 trader, u16, u32, u32, u32 approval @12}: a trader's shop asked
	// (CEverQuest::RightClickedOnPlayer, 16 bytes) and the zone's answer (CMerchantWnd_Activate2).
	constexpr uint16_t TraderShop = 0x4216;
	// BecomeTrader_Struct {u16 spawn, u16, u32 code}: someone's trader mode on (1) or off (0)
	// (CEverQuest_HandleWorldMessage_UpdateEntityBazaarStatus).
	constexpr uint16_t BecomeTrader = 0x4218;
	// TraderBuy_Struct {u16 action, u16 trader, u32 item, u32 price, u16 quantity, u16 slot, char
	// name[64]} (80 bytes): buying from a trader (CMerchantWnd::RequestBuyItem) and the zone's
	// answer (slot 0xffff turned down: CMerchantWnd_FinishBuyingItem_processMerchantPurchase).
	constexpr uint16_t TraderBuy = 0x4224;
	// The boats (frontend/vehicle.h). DoPassageOfTime, once a second: the name of the boat we stand on
	// (strlen + 4 bytes) as we get on, and no body once we've been off one for two seconds.
	constexpr uint16_t BoardBoat = 0x41bb;
	constexpr uint16_t LeaveBoat = 0x41bc;
	// ControlBoat_Struct {u16 boat id, u8 take, u8}: taking (1) or letting go of (0) a race 141 boat's
	// helm (RightClickedOnPlayer, EQ_3DView_MouseUp, ProcessControls); the zone sends it back when we
	// may (HandleWorldMessage's 0x4126: pinstCharSpawn the boat).
	constexpr uint16_t ControlBoat = 0x4126;
	// MSG_VEHICLE_RESET, no body: on a boat, back to the zone's safe point (msg_vehicle_reset
	// @004de593). EQMacEmu doesn't send it.
	constexpr uint16_t VehicleReset = 0x414a;
	// MSG_LOCATE_VEHICLE: our boat's name, NUL included (IFoundMyVehicle @0053dcc5: zoning in with a
	// boat that isn't in the zone). EQMacEmu has no handler.
	constexpr uint16_t LocateVehicle = 0x200e;
	// The answer to it (HandleWorldMessage's 0x40a2): {char boat[64], u32 zone @0x40}. The boat's
	// name stripped (CEverQuest_StripShipName) the same as ours: CEverQuest_IHaveTicket (always yes)
	// and MoveToZone(zone, "vehicle_xfr", 0, 2), which ends IFoundMyVehicle's wait. EQMacEmu never
	// sends it.
	constexpr uint16_t VehicleFound = 0x40a2;
	// Illusion_Struct {u16 spawn, i16 race @2, u8 gender @4, i8 texture @5, i8 helm @6, u8 @7,
	// i16 face @8, u8 hair style @10, hair color @11, beard @12, beard color @13, i16 @14, i32 size
	// @16}: a spawn's new form (HandleWorldMessage's 0x4091, EQPlayer::do_change_form @005074fa).
	constexpr uint16_t Illusion = 0x4091;
	// RequestClientZoneChange_Struct {u32 zone, float y @4, x @8, z @12, heading @16, u32 type @20}:
	// MSG_TELEPORT_PC, the zone moving us (HandleWorldMessage's 0x414d, CDisplay::DoTeleportB).
	constexpr uint16_t RequestClientZoneChange = 0x414d;
	// 7 bytes: our hair color, beard color, eye colors (left, right), hair style, beard and face, as
	// /facepick's Accept has them. The zone keeps them and passes it on, but eqgame takes no 0x4225.
	constexpr uint16_t FaceChange = 0x4225;
	// 4 bytes, "KEY\0" (/keys): the zone answers with our key ring's items (KeyRingList).
	constexpr uint16_t Key = 0x425d;
	// Guilds. GuildCommand_Struct (136 bytes) {char other[64], char me[64] @64, i16 guild @128, u16,
	// u32 rank @132}: ours to invite or promote (CEverQuest::GuildInvite) and remove
	// (CEverQuest_GuildRemove); the zone's invite to us (msg_invite_guild: us, then the inviter).
	constexpr uint16_t GuildInvite = 0x4117;
	constexpr uint16_t GuildRemove = 0x4119;
	// GuildInviteAccept_Struct (136 bytes) {char inviter[64], char us[64] @64, u32 response @128,
	// i16 guild @132, u16}: the answer, the rank taken, or 3 (in another guild), 4 (busy), 5 (no),
	// rank + 10 (the rank we have).
	constexpr uint16_t GuildInviteAccept = 0x4118;
	constexpr uint16_t GuildDelete = 0x411a;       // {i16 guild}: CConfirmationDialog::ProcessYes's 0x17
	constexpr uint16_t GuildLeader = 0x4195;       // {char name[64]}: /guildleader
	constexpr uint16_t GetGuildsList = 0x4128;     // {i32 guild}: a guild a spawn has that we don't know
	// GuildUpdate_Struct {u32 slot, a GuildsList_Struct entry (96 bytes)}: one guild of the list
	// (CEverQuest_HandleWorldMessage_save_guilds2).
	constexpr uint16_t GuildAdded = 0x417b;
	// GuildMOTD_Struct (580 bytes) {char name[64], u32 guild @64, char motd[512] @68}: ours sets it
	// (/guildmotd) or asks for it (an empty one); the zone's is printed (HandleWorldMessage's 0x4204).
	constexpr uint16_t SetGuildMOTD = 0x4203;
	constexpr uint16_t GuildMOTD = 0x4204;
	// {char other[64], char me[64] @64, i32 guild @128, i32 days @132, i32 flag @136} (140 bytes):
	// ours petitions another guild (CEverQuest_GuildWar, _GuildPeace; flag 1); the zone's asks our
	// leader (msg_guild_war, msg_guild_peace: the asker @64); the answer back (0 yes, -2 no), and
	// from the zone a refusal (-2) or a failure (-5) (handleRequestDenial, HandleWorldMessage's 0x4194).
	constexpr uint16_t GuildWar = 0x416f;
	constexpr uint16_t GuildPeace = 0x4191;
	constexpr uint16_t GuildWarAnswer = 0x4193;
	constexpr uint16_t GuildPeaceAnswer = 0x4194;
	// {char us[64], char name[64] @64, i32 rank @128}: someone's rank in our guild (msg_guild_list).
	constexpr uint16_t GuildMemberRank = 0x411e;
	// {i32 guild, i32}: a guild gone (CEverQuest_HandleWorldMessage_GuildDisband: ours when the
	// second is 0).
	constexpr uint16_t GuildDisband = 0x4127;
	// Arrow_Struct (112 bytes): a missile, EQMissile's own first 0x70 bytes (EQMissile::EQMissile from a
	// packet): {u32 type, u32, u32, float y @12, x, z, heading @24, pitch, speed @32, velocity y, x, z,
	// heading rate @48, pitch rate, climb @56, u32, u16 source @64, u16 target, u16 level, u16 offense,
	// u32 object @72 (a spell when the kind's 9), u8 light @76, u8, u8 aimed @78, u8 kind @79 (an item
	// type, 9 a spell), u8 skill, char model[16] @81}. Ours goes out as an archer's or thrower's shot.
	constexpr uint16_t Projectile = 0x4045;
	// CastSpell_Struct (12 bytes): {u16 gem (or 10, an item), u16 spell, u16 inventory slot (0xffff
	// none), u16 target, u32 spell_crc (the zone doesn't look at it)}: EQ_Character::CastSpell. Empty,
	// to the zone: stop the cast (StopSpellCast).
	constexpr uint16_t CastSpell = 0x417e;
	// SpellBuffFade_Struct (20 bytes): {u16 spawn, SpellBuff_Struct (10), u16 slot, u16 0, u32 how}.
	// The zone's: a buff of ours changed (how 0: the one with its spell and type takes it; 3: the
	// one in its slot does) or gone (1: the one with its spell and type, as if it wore off). Ours:
	// one we took off (RemovePCAffectex, NotifyPCAffectChange); the zone takes off its spell.
	constexpr uint16_t Buff = 0x4132;
	constexpr uint16_t TokenText = 0x4235; // TokenText_Struct {i16 eqstr id, i16 color, i16 from world}
	// Consider_Struct (24 bytes): {u16 us, u16 target, u32 faction (1 ally .. 9 scowls), u32 level
	// (its con color), i32 hp, i32 max hp, u8 pvpcon, u8[3]}. Ours has the two ids; the zone fills it in.
	constexpr uint16_t Consider = 0x4137;
	constexpr uint16_t ConsiderCorpse = 0x4234; // the same, about a corpse; the zone answers in text
	constexpr uint16_t Assist = 0x4200; // EntityId_Struct {i16 id}: ours who to assist; the zone's their target
	// Charm_Struct {u16 owner, u16 pet, u16 command}: 1 the owner has the pet now, else not
	// (updatePetTargetInfo: the owner's ActorInfo PetID).
	constexpr uint16_t Charm = 0x4244;
	// PetCommand_Struct {u32 command, u16 target, u16}: CEverQuest::IssuePetCommand's.
	constexpr uint16_t PetCommands = 0x4245;
}

struct OpcodeEntry
{
	uint16_t value;
	const char *name;
};

inline const OpcodeEntry LoginOpcodes[] = {
	{LoginOp::SessionReady, "OP_SessionReady"},
	{LoginOp::LoginPC, "OP_LoginPC"},
	{LoginOp::ClientError, "OP_ClientError"},
	{LoginOp::LoginDisconnect, "OP_LoginDisconnect"},
	{LoginOp::LoginAccepted, "OP_LoginAccepted"},
	{LoginOp::ServerListRequest, "OP_ServerList"},
	{LoginOp::PlayEverquest, "OP_PlayEverquest"},
	{LoginOp::LoginUnknown1, "OP_LoginUnknown1"},
	{LoginOp::LoginUnknown2, "OP_LoginUnknown2"},
	{LoginOp::ServerName, "OP_ServerName"},
	{LoginOp::LoginBanner, "OP_LoginBanner"},
	{LoginOp::LoginComplete, "OP_LoginComplete"},
	{0, nullptr},
};

inline const OpcodeEntry WorldOpcodes[] = {
	{WorldOp::SendLoginInfo, "OP_SendLoginInfo"},
	{WorldOp::ApproveWorld, "OP_ApproveWorld"},
	{WorldOp::BadLogin, "OP_BadLogin"},
	{WorldOp::LogServer, "OP_LogServer"},
	{WorldOp::EncryptKey, "OP_EncryptKey"},
	{WorldOp::MOTD, "OP_MOTD"},
	{WorldOp::ExpansionInfo, "OP_ExpansionInfo"},
	{WorldOp::SendCharInfo, "OP_SendCharInfo"},
	{WorldOp::EnterWorld, "OP_EnterWorld"},
	{WorldOp::ZoneServerInfo, "OP_ZoneServerInfo"},
	{WorldOp::ZoneUnavail, "OP_ZoneUnavail"},
	{WorldOp::SetChatServer, "OP_SetChatServer"},
	{WorldOp::GuildsList, "OP_GuildsList"},
	{WorldOp::WorldLogout, "OP_WorldLogout"},
	{WorldOp::DeleteCharacter, "OP_DeleteCharacter"},
	{WorldOp::ApproveName, "OP_ApproveName"},
	{WorldOp::CharacterCreate, "OP_CharacterCreate"},
	{0, nullptr},
};

inline const OpcodeEntry ZoneOpcodes[] = {
	{ZoneOp::DataRate, "OP_DataRate"},
	{ZoneOp::ZoneEntry, "OP_ZoneEntry"},
	{ZoneOp::PlayerProfile, "OP_PlayerProfile"},
	{ZoneOp::ReqNewZone, "OP_ReqNewZone"},
	{ZoneOp::NewZone, "OP_NewZone"},
	{ZoneOp::ReqClientSpawn, "OP_ReqClientSpawn"},
	{ZoneOp::SendExpZonein, "OP_SendExpZonein"},
	{ZoneOp::ClientUpdate, "OP_ClientUpdate"},
	{ZoneOp::ZoneSpawns, "OP_ZoneSpawns"},
	{ZoneOp::NewSpawn, "OP_NewSpawn"},
	{ZoneOp::DeleteSpawn, "OP_DeleteSpawn"},
	{ZoneOp::MobUpdate, "OP_MobUpdate"},
	{ZoneOp::HPUpdate, "OP_HPUpdate"},
	{ZoneOp::ManaChange, "OP_ManaChange"},
	{ZoneOp::SpawnAppearance, "OP_SpawnAppearance"},
	{ZoneOp::TimeOfDay, "OP_TimeOfDay"},
	{ZoneOp::Weather, "OP_Weather"},
	{ZoneOp::ChannelMessage, "OP_ChannelMessage"},
	{ZoneOp::SpecialMesg, "OP_SpecialMesg"},
	{ZoneOp::FormattedMessage, "OP_FormattedMessage"},
	{ZoneOp::SpellTextMessage, "OP_SpellTextMessage"},
	{ZoneOp::SpellTextMessageStringID, "OP_SpellTextMessageStringID"},
	{ZoneOp::Camp, "OP_Camp"},
	{ZoneOp::Jump, "OP_Jump"},
	{ZoneOp::Logout, "OP_Logout"},
	{ZoneOp::LogoutReply, "OP_LogoutReply"},
	{ZoneOp::ZoneInAvatarSet, "OP_ZoneInAvatarSet"},
	{ZoneOp::ExpUpdate, "OP_ExpUpdate"},
	{ZoneOp::AAExpUpdate, "OP_AAExpUpdate"},
	{ZoneOp::RespondAA, "OP_RespondAA"},
	{ZoneOp::AAAction, "OP_AAAction"},
	{ZoneOp::CharInventory, "OP_CharInventory"},
	{ZoneOp::ItemPacket, "OP_ItemPacket"},
	{ZoneOp::SpawnDoor, "OP_SpawnDoor"},
	{ZoneOp::MoveDoor, "OP_MoveDoor"},
	{ZoneOp::ClickDoor, "OP_ClickDoor"},
	{ZoneOp::GroundSpawn, "OP_GroundSpawn"},
	{ZoneOp::ClickObject, "OP_ClickObject"},
	{ZoneOp::ClickObjectAction, "OP_ClickObjectAction"},
	{ZoneOp::ObjectItemPacket, "OP_ObjectItemPacket"},
	{ZoneOp::ClearObject, "OP_ClearObject"},
	{ZoneOp::SendZonepoints, "OP_SendZonepoints"},
	{ZoneOp::ZoneChange, "OP_ZoneChange"},
	{ZoneOp::Stamina, "OP_Stamina"},
	{ZoneOp::MoneyUpdate, "OP_MoneyUpdate"},
	{ZoneOp::TradeMoneyUpdate, "OP_TradeMoneyUpdate"},
	{ZoneOp::Emote, "OP_Emote"},
	{ZoneOp::RandomReq, "OP_RandomReq"},
	{ZoneOp::RandomReply, "OP_RandomReply"},
	{ZoneOp::Death, "OP_Death"},
	{ZoneOp::AutoAttack, "OP_AutoAttack"},
	{ZoneOp::AutoAttack2, "OP_AutoAttack2"},
	{ZoneOp::CombatAbility, "OP_CombatAbility"},
	{ZoneOp::SetServerFilter, "OP_SetServerFilter"},
	{ZoneOp::Taunt, "OP_Taunt"},
	{ZoneOp::BindWound, "OP_Bind_Wound"},
	{ZoneOp::FeignDeath, "OP_FeignDeath"},
	{ZoneOp::PickPocket, "OP_PickPocket"},
	{ZoneOp::Begging, "OP_Begging"},
	{ZoneOp::Track, "OP_Track"},
	{ZoneOp::Sneak, "OP_Sneak"},
	{ZoneOp::Hide, "OP_Hide"},
	{ZoneOp::Fishing, "OP_Fishing"},
	{ZoneOp::Disarm, "OP_Disarm"},
	{ZoneOp::Forage, "OP_Forage"},
	{ZoneOp::Mend, "OP_Mend"},
	{ZoneOp::SenseHeading, "OP_SenseHeading"},
	{ZoneOp::SenseTraps, "OP_SenseTraps"},
	{ZoneOp::DisarmTraps, "OP_DisarmTraps"},
	{ZoneOp::InstillDoubt, "OP_InstillDoubt"},
	{ZoneOp::Animation, "OP_Animation"},
	{ZoneOp::WearChange, "OP_WearChange"},
	{ZoneOp::LevelUpdate, "OP_LevelUpdate"},
	{ZoneOp::SkillUpdate, "OP_SkillUpdate"},
	{ZoneOp::SkillUpdate2, "OP_SkillUpdate2"},
	{ZoneOp::BookPacket, "OP_BookPacket"},
	{ZoneOp::ContainerPacket, "OP_ContainerPacket"},
	{ZoneOp::SummonedItem, "OP_SummonedItem"},
	{ZoneOp::ItemLinkResponse, "OP_ItemLinkResponse"},
	{ZoneOp::MoveItem, "OP_MoveItem"},
	{ZoneOp::TradeSkillCombine, "OP_TradeSkillCombine"},
	{ZoneOp::MoveCoin, "OP_MoveCoin"},
	{ZoneOp::TradeRequest, "OP_TradeRequest"},
	{ZoneOp::TradeRequestAck, "OP_TradeRequestAck"},
	{ZoneOp::TradeRefused, "OP_TradeRefused"},
	{ZoneOp::TradeAcceptClick, "OP_TradeAcceptClick"},
	{ZoneOp::CancelTrade, "OP_CancelTrade"},
	{ZoneOp::FinishTrade, "OP_FinishTrade"},
	{ZoneOp::TradeCoins, "OP_TradeCoins"},
	{ZoneOp::TradeItemPacket, "OP_TradeItemPacket"},
	{ZoneOp::TradeReset, "OP_TradeReset"},
	{ZoneOp::ReadBook, "OP_ReadBook"},
	{ZoneOp::Consume, "OP_Consume"},
	{ZoneOp::ApplyPoison, "OP_ApplyPoison"},
	{ZoneOp::InspectRequest, "OP_InspectRequest"},
	{ZoneOp::InspectAnswer, "OP_InspectAnswer"},
	{ZoneOp::DeleteCharge, "OP_DeleteCharge"},
	{ZoneOp::Reward, "OP_Reward"},
	{ZoneOp::ResetSkill, "OP_ResetSkill"},
	{ZoneOp::FreezeClientControl, "OP_FreezeClientControl"},
	{ZoneOp::UnfreezeClientControl, "OP_UnfreezeClientControl"},
	{ZoneOp::ReturnClientControl, "OP_ReturnClientControl"},
	{ZoneOp::FreezeClientControlSilent, "0x40be (freeze, silent)"},
	{ZoneOp::GMBecomeNPC, "OP_GMBecomeNPC"},
	{ZoneOp::WhoAllRequest, "OP_WhoAllRequest"},
	{ZoneOp::FriendsWho, "OP_FriendsWho"},
	{ZoneOp::WhoAllResponse, "OP_WhoAllResponse"},
	{ZoneOp::GroupInvite, "OP_GroupInvite"},
	{ZoneOp::GroupInvite2, "OP_GroupInvite2"},
	{ZoneOp::GroupFollow, "OP_GroupFollow"},
	{ZoneOp::GroupCancelInvite, "OP_GroupCancelInvite"},
	{ZoneOp::GroupUpdate, "OP_GroupUpdate"},
	{ZoneOp::GroupDisband, "OP_GroupDisband"},
	{ZoneOp::RaidInvite, "OP_RaidInvite"},
	{ZoneOp::RaidUpdate, "OP_RaidUpdate"},
	{ZoneOp::LootRequest, "OP_LootRequest"},
	{ZoneOp::MoneyOnCorpse, "OP_MoneyOnCorpse"},
	{ZoneOp::LootItemPacket, "OP_LootItemPacket"},
	{ZoneOp::LootItem, "OP_LootItem"},
	{ZoneOp::EndLootRequest, "OP_EndLootRequest"},
	{ZoneOp::LootComplete, "OP_LootComplete"},
	{ZoneOp::ShopRequest, "OP_ShopRequest"},
	{ZoneOp::GMTraining, "OP_GMTraining"},
	{ZoneOp::GMEndTraining, "OP_GMEndTraining"},
	{ZoneOp::GMTrainSkill, "OP_GMTrainSkill"},
	{ZoneOp::ShopInventoryPacket, "OP_ShopInventoryPacket"},
	{ZoneOp::MerchantItemPacket, "OP_MerchantItemPacket"},
	{ZoneOp::ShopPlayerBuy, "OP_ShopPlayerBuy"},
	{ZoneOp::ShopPlayerSell, "OP_ShopPlayerSell"},
	{ZoneOp::ShopEnd, "OP_ShopEnd"},
	{ZoneOp::ShopEndConfirm, "OP_ShopEndConfirm"},
	{ZoneOp::ShopDelItem, "OP_ShopDelItem"},
	{ZoneOp::TargetMouse, "OP_TargetMouse"},
	{ZoneOp::TargetCommand, "OP_TargetCommand"},
	{ZoneOp::GuildsList, "OP_GuildsList"},
	{ZoneOp::LFGCommand, "OP_LFGCommand"},
	{ZoneOp::MemorizeSpell, "OP_MemorizeSpell"},
	{ZoneOp::SwapSpell, "OP_SwapSpell"},
	{ZoneOp::DeleteSpell, "OP_DeleteSpell"},
	{ZoneOp::BeginCast, "OP_BeginCast"},
	{ZoneOp::Action, "OP_Action"},
	{ZoneOp::Damage, "OP_Damage"},
	{ZoneOp::EnvDamage, "OP_EnvDamage"},
	{ZoneOp::SetRunMode, "OP_SetRunMode"},
	{ZoneOp::Save, "OP_Save"},
	{ZoneOp::SaveOnZoneReq, "OP_SaveOnZoneReq"},
	{ZoneOp::ClientError, "OP_ClientError"},
	{ZoneOp::SafeFallSuccess, "OP_SafeFallSuccess"},
	{ZoneOp::SafePoint, "OP_SafePoint"},
	{ZoneOp::TargetGroupBuff, "OP_TGB"},
	{ZoneOp::Split, "OP_Split"},
	{ZoneOp::YellForHelp, "OP_YellForHelp"},
	{ZoneOp::Consent, "OP_Consent"},
	{ZoneOp::ConsentResponse, "OP_ConsentResponse"},
	{ZoneOp::RezzRequest, "OP_RezzRequest"},
	{ZoneOp::RezzAnswer, "OP_RezzAnswer"},
	{ZoneOp::RezzComplete, "OP_RezzComplete"},
	{ZoneOp::QuestPkill, "MSG_QUEST_PKILL"},
	{ZoneOp::Sacrifice, "OP_Sacrifice"},
	{ZoneOp::Translocate, "OP_Translocate"},
	{ZoneOp::GMSummon, "OP_GMSummon"},
	{ZoneOp::GMKill, "OP_GMKill"},
	{ZoneOp::ManaUpdate, "OP_ManaUpdate"},
	{ZoneOp::DespawnDoor, "OP_DespawnDoor"},
	{ZoneOp::PlaySound, "OP_PlaySound"},
	{ZoneOp::CancelSneakHide, "OP_CancelSneakHide"},
	{ZoneOp::Stun, "OP_Stun"},
	{ZoneOp::BerserkStart, "OP_BerserkStart"},
	{ZoneOp::BerserkEnd, "OP_BerserkEnd"},
	{ZoneOp::DisciplineChange, "OP_DisciplineChange"},
	{ZoneOp::Discipline, "OP_Discipline"},
	{ZoneOp::Surname, "OP_Surname"},
	{ZoneOp::GMLastName, "OP_GMLastName"},
	{ZoneOp::GMNameChange, "OP_GMNameChange"},
	{ZoneOp::GMFind, "OP_GMFind"},
	{ZoneOp::SilenceSet, "0x4079 (silence set)"},
	{ZoneOp::SilenceClear, "0x40c7 (silence clear)"},
	{ZoneOp::HarmlessSet, "0x4078 (harmless set)"},
	{ZoneOp::HarmlessClear, "0x40c9 (harmless clear)"},
	{ZoneOp::SpellWornOff, "0x4265 (spell worn off)"},
	{ZoneOp::SpellActivateParticles, "0x4266 (spell particles)"},
	{ZoneOp::SpellActivateParticlesArray, "0x4267 (spell particles)"},
	{ZoneOp::GMGoto, "OP_GMGoto"},
	{ZoneOp::GMKick, "OP_GMKick"},
	{ZoneOp::GMDelCorpse, "OP_GMDelCorpse"},
	{ZoneOp::GMSearchCorpse, "OP_GMSearchCorpse"},
	{ZoneOp::GMServers, "OP_GMServers"},
	{ZoneOp::GMHideMe, "OP_GMHideMe"},
	{ZoneOp::GMToggle, "OP_GMToggle"},
	{ZoneOp::GMEmoteZone, "OP_GMEmoteZone"},
	{ZoneOp::GMZoneRequest, "OP_GMZoneRequest"},
	{ZoneOp::GMZoneRequest2, "OP_GMZoneRequest2"},
	{ZoneOp::GMApproval, "MSG_APPROVAL"},
	{ZoneOp::PetitionView, "OP_PetitionViewPetition"},
	{ZoneOp::PetitionDeleteMine, "MSG_DELETE_MY_PETITION"},
	{ZoneOp::PetitionText, "MSG_PETITION_TEXT"},
	{ZoneOp::LevelSet, "MSG_LEVEL_SET"},
	{ZoneOp::AbilityChange, "MSG_ABILITY_CHANGE"},
	{ZoneOp::CorpsePosition, "OP_CorpsePosition"},
	{ZoneOp::MoveLog, "OP_MoveLog"},
	{ZoneOp::Bug, "OP_Bug"},
	{ZoneOp::Feedback, "OP_Feedback"},
	{ZoneOp::Petition, "OP_Petition"},
	{ZoneOp::Report, "OP_Report"},
	{ZoneOp::Shielding, "OP_Shielding"},
	{ZoneOp::RequestDuel, "OP_RequestDuel"},
	{ZoneOp::DuelResponse, "OP_DuelResponse"},
	{ZoneOp::DuelAccept, "OP_DuelAccept"},
	{ZoneOp::DuelWon, "OP_DuelWon"},
	{ZoneOp::BazaarSearch, "OP_BazaarSearch"},
	{ZoneOp::Trader, "OP_Trader"},
	{ZoneOp::TraderShop, "OP_TraderShop"},
	{ZoneOp::BecomeTrader, "OP_BecomeTrader"},
	{ZoneOp::TraderBuy, "OP_TraderBuy"},
	{ZoneOp::BoardBoat, "OP_BoardBoat"},
	{ZoneOp::LeaveBoat, "OP_LeaveBoat"},
	{ZoneOp::ControlBoat, "OP_ControlBoat"},
	{ZoneOp::VehicleReset, "MSG_VEHICLE_RESET"},
	{ZoneOp::PreserveCorpse, "MSG_PRESERVE_CORPSE"},
	{ZoneOp::LocateVehicle, "MSG_LOCATE_VEHICLE"},
	{ZoneOp::VehicleFound, "0x40a2 (vehicle found)"},
	{ZoneOp::Illusion, "OP_Illusion"},
	{ZoneOp::RequestClientZoneChange, "OP_RequestClientZoneChange"},
	{ZoneOp::Key, "OP_Key"},
	{ZoneOp::FaceChange, "OP_FaceChange"},
	{ZoneOp::GuildInvite, "OP_GuildInvite"},
	{ZoneOp::GuildRemove, "OP_GuildRemove"},
	{ZoneOp::GuildInviteAccept, "OP_GuildInviteAccept"},
	{ZoneOp::GuildDelete, "OP_GuildDelete"},
	{ZoneOp::GuildLeader, "OP_GuildLeader"},
	{ZoneOp::GetGuildsList, "OP_GetGuildsList"},
	{ZoneOp::GuildAdded, "OP_GuildAdded"},
	{ZoneOp::SetGuildMOTD, "OP_SetGuildMOTD"},
	{ZoneOp::GuildMOTD, "OP_GuildMOTD"},
	{ZoneOp::GuildWar, "OP_GuildWar"},
	{ZoneOp::GuildPeace, "OP_GuildPeace"},
	{ZoneOp::GuildWarAnswer, "OP_GuildWarAnswer"},
	{ZoneOp::GuildPeaceAnswer, "OP_GuildPeaceAnswer"},
	{ZoneOp::GuildMemberRank, "OP_GuildMemberRank"},
	{ZoneOp::GuildDisband, "OP_GuildDisband"},
	{ZoneOp::Projectile, "OP_Projectile"},
	{ZoneOp::CastSpell, "OP_CastSpell"},
	{ZoneOp::Buff, "OP_Buff"},
	{ZoneOp::TokenText, "OP_TokenText"},
	{ZoneOp::Consider, "OP_Consider"},
	{ZoneOp::ConsiderCorpse, "OP_ConsiderCorpse"},
	{ZoneOp::Assist, "OP_Assist"},
	{ZoneOp::Charm, "OP_Charm"},
	{ZoneOp::PetCommands, "OP_PetCommands"},
	{0, nullptr},
};
