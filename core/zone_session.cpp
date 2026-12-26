#include "zone_session.h"

#include "alt_adv.h"
#include "eqstr.h"
#include "inflate.h"
#include "inventory.h"
#include "opcodes.h"
#include "packet_log.h"
#include "rdp_session.h"
#include "spell_file.h"
#include "spawn_names.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace
{
	// CEverQuest::GetZoneInfoFromNetwork: 180 s for the profile and our spawn, then Respond.bmp
	// ("TIMED OUT WAITING FOR MY EQPlayer"). DoMainLoop's waits after that have no time limit.
	constexpr uint64_t ZoneInfoTimeoutMs = 180000;
	constexpr uint64_t CampMs = 30000;          // the client logs out after 30s; the server's timer goes stale at 35s
	constexpr uint16_t AppearanceSpawnId = 0x10; // SpawnAppearance type that tells the client its spawn id
	constexpr uint16_t AppearanceAnimation = 14; // SpawnAppearance: standing, sitting, lying...
	constexpr uint16_t AppearanceLight = 5;      // SpawnAppearance: the light it carries (LightType)
	// SpawnAppearance types for what the name over a head shows (AppearanceType in eq_constants.h)
	constexpr uint16_t AppearanceInvis = 3, AppearancePvp = 4, AppearanceLinkdead = 18, AppearanceGm = 20,
	                   AppearanceAnonymous = 21, AppearanceGuild = 22, AppearanceAfk = 24;
	constexpr uint16_t AppearanceGuildRank = 23; // msg_stat_change's GuildStatus
	constexpr uint16_t AppearanceAutoSplit = 28; // CEverQuest_ToggleAutoSplit's 0x1c
	constexpr uint16_t AppearanceSneak = 15;     // msg_stat_change's IsSneaking
	constexpr uint16_t AppearancePet = 25;       // msg_stat_change's PetOwnerSpawnId
	constexpr uint16_t AppearanceHeight = 29;    // msg_stat_change's 0x1d (EQPlayer::ChangeHeight)
	constexpr uint16_t AppearanceSummoned = 27;  // msg_stat_change's 0x1b (EQPlayer+0x120)
	constexpr uint16_t AppearanceTrader = 31;    // msg_stat_change's 0x1f: IsTrader (EQMacEmu's NPCName)
	constexpr uint16_t AppearanceFlyMode = 19;   // msg_stat_change's 0x13: EQPlayer::SetNoGrav (LevitationState)
	constexpr size_t SpawnSize = 224;            // Mac::structs::Spawn_Struct
	constexpr size_t ProfileSize = 8460;         // Mac::structs::PlayerProfile_Struct
	constexpr size_t ZoneEntrySize = 356;        // ServerZoneEntry_Struct
	constexpr size_t ItemSize = 360;             // Mac::structs::Item_Struct
	constexpr int MaxGuilds = 0x200;             // __Guilds' slots

	// strcpy into a fixed field: up to its size less the NUL.
	void PutString(uint8_t *at, size_t size, const std::string &text)
	{
		memcpy(at, text.data(), std::min(text.size(), size - 1));
	}

	// stricmp, as EQPlayer_get_player compares names.
	bool SameName(const std::string &a, const std::string &b)
	{
		return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
			return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
		});
	}

	uint64_t NowMs()
	{
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	template <typename T>
	T Read(const std::vector<uint8_t> &data, size_t offset)
	{
		T value{};
		if (offset + sizeof(T) <= data.size())
			memcpy(&value, &data[offset], sizeof(T));
		return value;
	}

	// SpellBuff_Struct (10 bytes).
	ZoneBuff ReadBuff(const std::vector<uint8_t> &data, size_t offset)
	{
		ZoneBuff buff;
		buff.type = Read<uint8_t>(data, offset);
		buff.level = Read<uint8_t>(data, offset + 1);
		buff.bard_modifier = Read<uint8_t>(data, offset + 2);
		buff.activated = Read<uint8_t>(data, offset + 3);
		buff.spell = Read<int16_t>(data, offset + 4);
		buff.duration = Read<int16_t>(data, offset + 6);
		buff.counters = Read<uint16_t>(data, offset + 8);
		return buff;
	}

	std::string CString(const std::vector<uint8_t> &data, size_t offset, size_t max)
	{
		std::string s;
		for (size_t i = offset; i < data.size() && s.size() < max && data[i]; ++i)
			s.push_back(static_cast<char>(data[i]));
		return s;
	}

	uint64_t Rotl(uint64_t v, int n) { return (v << n) | (v >> (64 - n)); }
	uint64_t Rotr(uint64_t v, int n) { return (v >> n) | (v << (64 - n)); }

	uint32_t Crc32(const uint8_t *data, size_t size)
	{
		uint32_t crc = 0xffffffff;
		for (size_t i = 0; i < size; ++i) {
			crc ^= data[i];
			for (int k = 0; k < 8; ++k)
				crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
		}
		return ~crc;
	}

	// The packed velocities in Spawn_Struct and SpawnPositionUpdate_Struct: y in bits 0-10,
	// z in 11-21, x in 22-31, each signed and 16ths of a unit per tick (pack_physics).
	void UnpackDeltas(uint32_t value, float &dy, float &dz, float &dx)
	{
		auto field = [](uint32_t bits, int width) {
			int32_t v = static_cast<int32_t>(bits);
			if (bits & (1u << (width - 1)))
				v -= 1 << width;
			return static_cast<float>(v) * 0.0625f;
		};
		dy = field(value & 0x7ff, 11);
		dz = field((value >> 11) & 0x7ff, 11);
		dx = field(value >> 22, 10);
	}

	// Mac::structs::Spawn_Struct, 224 bytes.
	ZoneSpawn ParseSpawn(const std::vector<uint8_t> &d, size_t o)
	{
		ZoneSpawn s;
		s.heading_speed = static_cast<float>(static_cast<int8_t>(d[o + 6]));
		UnpackDeltas(Read<uint32_t>(d, o + 13), s.dy, s.dz, s.dx);
		s.heading = d[o + 5] * 2.0f;
		s.y = static_cast<float>(Read<int16_t>(d, o + 7));
		s.x = static_cast<float>(Read<int16_t>(d, o + 9));
		s.z = static_cast<float>(Read<int16_t>(d, o + 11)) / 10.0f;
		s.pet_owner = Read<uint16_t>(d, o + 18);
		s.size = Read<float>(d, o + 28);
		s.walk_speed = Read<float>(d, o + 32);
		s.run_speed = Read<float>(d, o + 36);
		for (int k = 0; k < 9; ++k)
			s.colors[k] = Read<uint32_t>(d, o + 40 + k * 4);
		s.id = Read<uint16_t>(d, o + 76);
		s.body_type = Read<int16_t>(d, o + 78);
		s.hp = Read<int16_t>(d, o + 80);
		s.race = Read<uint16_t>(d, o + 84);
		s.npc = d[o + 86];
		s.class_id = d[o + 87];
		s.gender = d[o + 88];
		s.level = d[o + 89];
		s.stance = d[o + 93];
		s.light = d[o + 94];
		s.aa_title = d[o + 27];
		s.guild_id = Read<int16_t>(d, o + 82);
		s.guild_rank = Read<uint16_t>(d, o + 122);
		s.deity = Read<int16_t>(d, o + 124);
		s.temporary_pet = d[o + 126] == 1 ? 1 : 0;
		s.invis = d[o + 90];
		s.pvp = d[o + 92];
		s.anon = d[o + 95];
		s.afk = d[o + 96];
		s.summoned = static_cast<int8_t>(d[o + 97]);
		s.linkdead = d[o + 98];
		s.gm = d[o + 99];
		s.fly_mode = d[o + 100];
		s.body_texture = d[o + 101];
		s.helm = d[o + 102];
		s.face = d[o + 103];
		s.hair_color = d[o + 21];
		s.beard_color = d[o + 22];
		s.eye_color1 = d[o + 23];
		s.eye_color2 = d[o + 24];
		s.hair_style = d[o + 25];
		s.beard = d[o + 26];
		for (int k = 0; k < 9; ++k)
			s.equipment[k] = Read<uint16_t>(d, o + 104 + k * 2);
		s.name = CString(d, o + 127, 64);
		s.surname = CString(d, o + 191, 32);
		return s;
	}

	// Mac::structs::Item_Struct at `o`: the fields ZoneItem keeps.
	ZoneItem ParseItem(const std::vector<uint8_t> &d, size_t o)
	{
		ZoneItem item;
		item.name = CString(d, o, 64);
		item.lore = CString(d, o + 64, 80);
		item.weight = d[o + 174];
		item.no_rent = d[o + 175];
		item.no_drop = d[o + 176];
		item.size = d[o + 177];
		item.item_class = static_cast<uint8_t>(Read<int16_t>(d, o + 178));
		item.id = Read<uint16_t>(d, o + 180);
		item.icon = Read<uint16_t>(d, o + 182);
		item.slot = Read<int16_t>(d, o + 184);
		item.idfile = CString(d, o + 144, 30);
		item.slots = Read<int32_t>(d, o + 188);
		item.price = Read<int32_t>(d, o + 192);
		item.sell_rate = Read<float>(d, o + 288);
		if (item.item_class == 0) {
			item.str = Read<int8_t>(d, o + 228);
			item.sta = Read<int8_t>(d, o + 229);
			item.cha = Read<int8_t>(d, o + 230);
			item.dex = Read<int8_t>(d, o + 231);
			item.int_ = Read<int8_t>(d, o + 232);
			item.agi = Read<int8_t>(d, o + 233);
			item.wis = Read<int8_t>(d, o + 234);
			item.mr = Read<int8_t>(d, o + 235);
			item.fr = Read<int8_t>(d, o + 236);
			item.cr = Read<int8_t>(d, o + 237);
			item.dr = Read<int8_t>(d, o + 238);
			item.pr = Read<int8_t>(d, o + 239);
			item.hp = Read<int16_t>(d, o + 240);
			item.mana = Read<int16_t>(d, o + 242);
			item.ac = Read<int16_t>(d, o + 244);
			item.max_charges = d[o + 246];
			item.light = d[o + 248];
			item.delay = d[o + 249];
			item.damage = d[o + 250];
			item.effect_type = Read<int8_t>(d, o + 251);
			item.range = d[o + 252];
			item.item_type = d[o + 253];
			item.magic = d[o + 254];
			item.effect_level = d[o + 255];
			item.material = d[o + 256];
			item.color = Read<uint32_t>(d, o + 260);
			item.effect1 = Read<int16_t>(d, o + 266);
			item.classes = Read<int32_t>(d, o + 268);
			item.races = Read<int32_t>(d, o + 272);
			item.stackable = d[o + 276];
		}
		else if (item.item_class == 1) {
			item.bag_type = d[o + 268];
			item.bag_slots = d[o + 269];
			item.bag_open = d[o + 270];
			item.bag_size = d[o + 271];
			item.bag_wr = d[o + 272];
		}
		else if (item.item_class == 2) {
			item.book_type = d[o + 228];
			item.book_open = d[o + 229];
			item.book_language = d[o + 230];
			item.book_file = CString(d, o + 231, 30);
		}
		item.charges = Read<int8_t>(d, o + 278);
		for (int i = 0; i < 10; ++i)
			item.properties[i] = d[o + 276 + i];
		item.effect_type2 = Read<int8_t>(d, o + 279);
		item.effect2 = Read<int16_t>(d, o + 280);
		item.house_lock = Read<int16_t>(d, o + 284);
		item.cast_time = Read<int32_t>(d, o + 292);
		item.skill_mod_type = Read<uint16_t>(d, o + 312);
		item.skill_mod_value = Read<int16_t>(d, o + 314);
		item.bane_race = Read<int16_t>(d, o + 316);
		item.bane_body = Read<int16_t>(d, o + 318);
		item.bane_amount = d[o + 320];
		item.rec_level = Read<uint8_t>(d, o + 324);
		item.rec_skill = Read<uint8_t>(d, o + 325);
		item.elem_type = d[o + 328];
		item.elem_amount = d[o + 329];
		for (int i = 0; i < 4; ++i) {
			item.faction_mod[i] = Read<int16_t>(d, o + 330 + i * 2);
			item.faction_amount[i] = Read<int16_t>(d, o + 338 + i * 2);
		}
		item.deity = Read<int32_t>(d, o + 348);
		item.req_level = Read<int16_t>(d, o + 352);
		item.bard_type = Read<int16_t>(d, o + 354);
		item.bard_value = Read<int16_t>(d, o + 356);
		item.focus_effect = Read<int16_t>(d, o + 358);
		return item;
	}

	// ServerZoneEntry_Struct (eq_packet_structs.h), 356 bytes: our own spawn, sent as is.
	ZoneSpawn ParseZoneEntry(const std::vector<uint8_t> &d)
	{
		ZoneSpawn s;
		s.name = CString(d, 5, 64);
		s.y = Read<float>(d, 76);
		s.x = Read<float>(d, 80);
		s.z = Read<float>(d, 84);
		s.heading = Read<float>(d, 88);
		s.pet_owner = Read<uint16_t>(d, 154);
		s.npc = d[172];
		s.class_id = d[173];
		s.race = Read<uint16_t>(d, 174);
		s.gender = d[176];
		s.level = d[177];
		s.light = d[182];
		s.face = d[183];
		s.hair_color = d[341];
		s.beard_color = d[342];
		s.eye_color1 = d[343];
		s.eye_color2 = d[344];
		s.hair_style = d[345];
		s.beard = d[346];
		for (int k = 0; k < 9; ++k) {
			s.equipment[k] = Read<uint16_t>(d, 184 + k * 2);
			s.colors[k] = Read<uint32_t>(d, 204 + k * 4);
		}
		s.size = Read<float>(d, 244);
		s.walk_speed = Read<float>(d, 260);
		s.run_speed = Read<float>(d, 264);
		s.guild_id = Read<int16_t>(d, 164);
		s.guild_rank = Read<uint16_t>(d, 336);
		s.invis = d[178];
		s.pvp = d[180];
		s.linkdead = d[268];
		s.gm = d[269];
		s.fly_mode = d[270]; // ServerZoneEntry_Struct's flymode: #flymode's, or 2 under a levitation
		s.anon = d[280];
		s.afk = d[283];
		s.aa_title = d[285];
		s.surname = CString(d, 304, 32);
		s.hp = 100;
		return s;
	}

	// EQPlayer::SetToRandomRace (@005200da), which CDisplay::CreatePlayerActor runs for a race 20
	// spawn in zone 163 (Grieg's End) as its model's made: as the spawn arrives and when an illusion
	// changes it (do_change_form). RandNbr % 46 picks the race: 0..11 the player race one more, 12
	// Iksar, 13 Vah Shir, those with their race's height (Height -1) and a gender of RandNbr % 2;
	// the rest keep their size and take this table's gender, 3 meaning RandNbr % 3 and 4 % 2. It
	// changes the spawn's race itself, not only its look.
	void SetToRandomRace(ZoneSpawn &spawn)
	{
		struct Pick
		{
			uint16_t race;
			uint8_t gender;
		};
		static constexpr Pick Others[] = {
			{85, 2}, {75, 2}, {42, 2}, {43, 2}, {91, 2}, {89, 2}, {60, 2}, {230, 0}, {218, 2}, {228, 2},
			{202, 3}, {205, 2}, {223, 2}, {229, 2}, {206, 2}, {237, 0}, {207, 2}, {200, 2}, {221, 2},
			{224, 4}, {199, 2}, {217, 2}, {227, 2}, {232, 2}, {235, 2}, {220, 2}, {225, 2}, {215, 2},
			{214, 2}, {201, 2}, {208, 0}, {222, 2},
		};
		int pick = std::rand() % 46;
		if (pick < 14) {
			spawn.race = pick < 12 ? static_cast<uint16_t>(pick + 1) : pick == 12 ? 128 : 130;
			spawn.size = 0;
			spawn.gender = static_cast<uint8_t>(std::rand() % 2);
		} else {
			const Pick &other = Others[pick - 14];
			spawn.race = other.race;
			spawn.gender = other.gender == 3 ? static_cast<uint8_t>(std::rand() % 3)
			             : other.gender == 4 ? static_cast<uint8_t>(std::rand() % 2)
			                                 : other.gender;
		}
	}
}

void ZoneSession::PlayAnimation(uint16_t spawn, int animation, float speed)
{
	auto it = m_spawns.find(spawn);
	if (it == m_spawns.end())
		return;
	it->second.action = animation;
	it->second.action_speed = speed;
	++it->second.action_serial;
}

uint16_t ZoneSession::PlayerByPartialName(const std::string &name) const
{
	ZoneSpawn probe;
	probe.name = name;
	std::string wanted = probe.DisplayName();
	if (wanted.empty())
		return 0;
	auto starts = [&](const std::string &text) {
		if (text.size() < wanted.size())
			return false;
		for (size_t i = 0; i < wanted.size(); ++i)
			if (std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(wanted[i])))
				return false;
		return true;
	};
	uint16_t found = 0;
	size_t found_length = 0;
	auto consider = [&](uint16_t id, const ZoneSpawn &spawn) {
		if (!starts(spawn.DisplayName()))
			return;
		if (!found || spawn.name.size() < found_length) {
			found = id;
			found_length = spawn.name.size();
		}
	};
	for (const auto &[id, spawn] : m_spawns)
		consider(id, spawn);
	consider(MySpawnId(), Self());
	return found;
}

std::string ZoneSpawn::DisplayName() const
{
	return TrimName(name);
}

GuildNames ParseGuildList(const std::vector<uint8_t> &data)
{
	// HandleWorldMessage 0x4192 keeps up to 512 entries of 0x60 bytes after the 4-byte head.
	constexpr size_t Head = 4, EntrySize = 96, MaxGuilds = 512;
	GuildNames guilds;
	for (size_t i = 0; i < MaxGuilds && Head + (i + 1) * EntrySize <= data.size(); ++i) {
		size_t o = Head + i * EntrySize;
		if (Read<uint16_t>(data, o + 72) == 0)
			continue;
		guilds[static_cast<int16_t>(Read<uint32_t>(data, o))] = CString(data, o + 4, 64);
	}
	return guilds;
}

// ---------------------------------------------------------------- crypto

void ZoneCrypto::DecryptProfile(uint8_t *bytes, size_t size)
{
	size_t len = size >> 3;
	if (len == 0)
		return;
	uint64_t crypt = 0x659365E7;
	for (size_t i = 0; i < len; ++i) {
		uint64_t v;
		memcpy(&v, bytes + i * 8, 8);
		v += crypt;
		v = Rotr(v, 7);
		v -= 0x422437A9;
		v = Rotl(v, 25);
		crypt = crypt + v - 0x422437A9;
		memcpy(bytes + i * 8, &v, 8);
	}
	uint64_t a, b;
	memcpy(&a, bytes, 8);
	memcpy(&b, bytes + (len / 2) * 8, 8);
	memcpy(bytes, &b, 8);
	memcpy(bytes + (len / 2) * 8, &a, 8);
}

void ZoneCrypto::DecryptZoneSpawns(uint8_t *bytes, size_t size)
{
	size_t len = size >> 3;
	if (len == 0)
		return;
	uint64_t crypt = 0;
	for (size_t i = 0; i < len; ++i) {
		uint64_t v;
		memcpy(&v, bytes + i * 8, 8);
		v += crypt;
		v = Rotr(v, 14);
		v -= 0x659365E7;
		v = Rotr(v, 29);
		crypt = crypt + v - 0x659365E7;
		memcpy(bytes + i * 8, &v, 8);
	}
	uint64_t a, b;
	memcpy(&a, bytes, 8);
	memcpy(&b, bytes + (len / 2) * 8, 8);
	memcpy(bytes, &b, 8);
	memcpy(bytes + (len / 2) * 8, &a, 8);
}

bool ZoneCrypto::Unpack(std::vector<uint8_t> &data, bool profile)
{
	if (profile)
		DecryptProfile(data.data(), data.size());
	else
		DecryptZoneSpawns(data.data(), data.size());
	std::vector<uint8_t> out;
	if (!Inflate::Zlib(data.data(), data.size(), out))
		return false;
	data.swap(out);
	return true;
}

// ---------------------------------------------------------------- session

ZoneSession::ZoneSession() = default;
ZoneSession::~ZoneSession() = default;
ZoneSession::ZoneSession(ZoneSession &&) noexcept = default;
ZoneSession &ZoneSession::operator=(ZoneSession &&) noexcept = default;

void ZoneSession::SwapCharacter(ZoneSession &other)
{
	if (this == &other)
		return;
	ZoneSession theirs = std::move(other);
	other = std::move(*this);
	*this = std::move(theirs);
	// The runners' own, back where they were.
	std::swap(m_log, other.m_log);
	std::swap(m_verbose, other.m_verbose);
	std::swap(m_eqstr, other.m_eqstr);
	std::swap(m_spells, other.m_spells);
	std::swap(vehicle_frame, other.vehicle_frame);
	std::swap(current_buffs, other.current_buffs);
	std::swap(m_record_dir, other.m_record_dir);
	std::swap(m_server_filters, other.m_server_filters);
	std::swap(m_dynamic_lights, other.m_dynamic_lights);
}

void ZoneSession::Log(const std::string &line)
{
	if (m_log)
		m_log(line);
}

void ZoneSession::Fail(std::vector<Event> &events, const std::string &text, bool not_responding)
{
	Log("[zone] " + text);
	m_state = State::Failed;
	if (m_session)
		m_session->Close();
	Event e;
	e.type = Event::Type::Error;
	e.text = text;
	e.value = not_responding ? 1 : 0;
	events.push_back(e);
}

bool ZoneSession::Send(uint16_t opcode, const void *body, size_t size, const std::string &what, bool reliable)
{
	if (!what.empty())
		Log("[zone] -> " + what);
	if (m_recorder)
		m_recorder->Write(true, opcode, body, size);
	if (m_replay) {
		RecordPacket(true, opcode, size);
		return true;
	}
	if (!m_session)
		return false;
	RecordPacket(true, opcode, size);
	return m_session->Send(opcode, body, size, reliable);
}

uint64_t ZoneSession::Now()
{
	return NowMs();
}

void ZoneSession::RecordPacket(bool outgoing, uint16_t opcode, size_t size)
{
	constexpr size_t MaxRecords = 64;
	uint64_t now = NowMs();
	if (!m_recent_packets.empty()) {
		PacketRecord &last = m_recent_packets.back();
		if (last.outgoing == outgoing && last.opcode == opcode) {
			last.ms = now;
			last.size = size;
			++last.count;
			return;
		}
	}
	m_recent_packets.push_back({now, outgoing, opcode, size, 1});
	if (m_recent_packets.size() > MaxRecords)
		m_recent_packets.pop_front();
}

void ZoneSession::RecordSent(const uint8_t *update)
{
	int16_t y, x, z;
	memcpy(&y, update + 5, 2);
	memcpy(&x, update + 7, 2);
	memcpy(&z, update + 9, 2);
	m_last_sent.ms = NowMs();
	m_last_sent.y = y;
	m_last_sent.x = x;
	m_last_sent.z = z / 10.0f;
	m_last_sent.heading = update[3] * 2.0f;
	++m_last_sent.count;
}

void ZoneSession::Reset(const std::string &character)
{
	Close();
	// The AA timers are eqgame's AltAdvManager's, kept from zone to zone (the zone sends them
	// again as we come in); another character's are its own.
	if (character != m_character)
		std::fill(std::begin(m_aa_last_used), std::end(m_aa_last_used), 0);
	m_character = character;
	m_profile = ZoneProfile{};
	m_info = ZoneInfo{};
	m_spawns.clear();
	m_ground.clear();
	ClearLoot();
	m_self = ZoneSpawn{};
	m_self_corpse = false;
	m_my_id = 0;
	m_berserk = false;
	m_discipline = 0;
	m_worn_known = false;
	m_hp = m_max_hp = 0;
	m_items.clear();
	m_replay_answers.clear();
	m_have_profile = m_have_zone_entry = m_sent_req_new_zone = m_sent_exp_zonein = false;
	m_movement = ZoneMovement{};
	m_have_movement = m_movement_dirty = false;
	m_locating_vehicle = false;
	m_steered_id = 0;
	m_steered_dirty = false;
	m_identical_updates = 0;
	m_recent_packets.clear();
	m_last_sent = SentPosition{};
	m_zone_points.clear();
	m_doors.clear();
	m_zone_target = 0;
	m_camp_started_ms = 0;
}

const std::string &ZoneSession::RecordingPath() const
{
	static const std::string none;
	return m_recorder ? m_recorder->Path() : none;
}

bool ZoneSession::BeginReplay(const std::string &path, std::string &error)
{
	auto replay = std::make_unique<PacketLog>();
	if (!replay->Load(path, error))
		return false;
	Reset(replay->character);
	m_replay = std::move(replay);
	m_replay_next = 0;
	m_replay_finished = false;
	m_state = State::Entering;
	m_started_ms = NowMs();
	Log("[zone] replaying " + path + ": " + m_character + " at " + m_replay->peer + ", " +
		std::to_string(m_replay->packets.size()) + " packets over " +
		std::to_string(m_replay->packets.empty() ? 0 : m_replay->packets.back().ms / 1000) + " s");
	return true;
}

bool ZoneSession::Begin(const std::string &host, uint16_t port, const std::string &character)
{
	Reset(character);
	m_session = std::make_unique<RdpSession>();
	if (!m_session->Connect(host, port)) {
		m_state = State::Failed;
		return false;
	}
	m_state = State::Entering;
	m_started_ms = NowMs();
	if (!m_record_dir.empty()) {
		std::string error;
		m_recorder = std::make_unique<PacketLogWriter>();
		if (m_recorder->Open(m_record_dir, character, host + ":" + std::to_string(port), error)) {
			Log("[zone] recording to " + m_recorder->Path());
			if (!m_guilds_packet.empty())
				m_recorder->Write(false, ZoneOp::GuildsList, m_guilds_packet.data(), m_guilds_packet.size());
		}
		else {
			Log("[zone] not recording: " + error);
			m_recorder.reset();
		}
	}

	// ZoneAuthenticate: the data rate from DataRate.txt (default 5.0, clamped to 2..15).
	float data_rate = 5.0f;
	Send(ZoneOp::DataRate, &data_rate, sizeof(data_rate), "OP_DataRate 5.0");

	// GetZoneInfoFromNetwork: { crc32mem(name, 0x20), name[64] }, 0x44 bytes.
	uint8_t entry[68] = {};
	memcpy(entry + 4, character.c_str(), std::min<size_t>(character.size(), 63));
	uint32_t crc = Crc32(entry + 4, 0x20);
	memcpy(entry, &crc, 4);
	return Send(ZoneOp::ZoneEntry, entry, sizeof(entry), "OP_ZoneEntry " + character);
}

void ZoneSession::SendPosition()
{
	// SpawnPositionUpdate_Struct, 15 bytes (DoMainLoop sends 0xf bytes from pack_physics).
	uint8_t update[15] = {};
	int16_t y = static_cast<int16_t>(m_profile.y), x = static_cast<int16_t>(m_profile.x);
	int16_t z = static_cast<int16_t>(m_profile.z * 10.0f);
	uint8_t heading = static_cast<uint8_t>(static_cast<int>(m_profile.heading / 2) & 0xff); // 512ths -> 256ths
	memcpy(update, &m_my_id, 2);
	update[3] = heading;
	memcpy(update + 5, &y, 2);
	memcpy(update + 7, &x, 2);
	memcpy(update + 9, &z, 2);
	if (Send(ZoneOp::ClientUpdate, update, sizeof(update), "OP_ClientUpdate"))
		RecordSent(update);
}

bool ZoneSession::RequestZoneChange(uint32_t zone_id, int32_t reason)
{
	if (m_state != State::InZone || zone_id == 0)
		return false;
	// The zone checks the request against where it last heard we are.
	SendPosition();
	// ZoneChange_Struct: char_name[64], zoneID @64, zone_reason @68 (0: a zone line, 10: our death,
	// MoveToZone's last argument), success @72.
	uint8_t body[76] = {};
	memcpy(body, m_profile.name.c_str(), std::min<size_t>(m_profile.name.size(), 63));
	int32_t zone = static_cast<int32_t>(zone_id);
	memcpy(body + 64, &zone, 4);
	memcpy(body + 68, &reason, 4);
	m_zone_target = zone_id;
	m_zone_reason = reason;
	m_zone_state_ms = NowMs();
	m_state = State::ZoneRequested;
	return Send(ZoneOp::ZoneChange, body, sizeof(body), "OP_ZoneChange " + std::to_string(zone_id));
}

bool ZoneSession::SendChannel(uint16_t channel, const std::string &target, const std::string &text, bool drunk,
	const std::string &sender)
{
	if (m_state != State::InZone || text.empty())
		return false;
	// ChannelMessage_Struct: targetname[64], sender[64], language u16 @128, chan_num u16 @130,
	// skill u16 @134, message @136. The client sends strlen + 141 bytes (Handle_OP_ChannelMessage notes the extra 4).
	std::string message = text.substr(0, 2000);
	std::vector<uint8_t> body(141 + message.size(), 0);
	memcpy(&body[0], target.c_str(), std::min<size_t>(target.size(), 63));
	const std::string &from = sender.empty() ? m_profile.name : sender;
	memcpy(&body[64], from.c_str(), std::min<size_t>(from.size(), 63));
	// CEverQuest_GetCurrentLanguage: the chat window's choice among the languages we know (an
	// out of range one is -1); our skill in it less Drunkness / 4, no less than 0, and a GM's 100.
	int16_t language = -1;
	for (int i = 0, known = 0; i < 32; ++i)
		if (m_profile.languages[i] != 0 && known++ == m_chat_language) {
			language = static_cast<int16_t>(i);
			break;
		}
	int skill = language >= 0 ? m_profile.languages[language] - (drunk ? m_profile.drunk >> 2 : 0) : 0;
	if (skill < 0)
		skill = 0;
	if (m_self.gm != 0)
		skill = 100;
	uint16_t skill16 = static_cast<uint16_t>(skill);
	memcpy(&body[128], &language, 2);
	memcpy(&body[130], &channel, 2);
	memcpy(&body[134], &skill16, 2);
	memcpy(&body[136], message.c_str(), message.size());
	return Send(ZoneOp::ChannelMessage, body.data(), body.size(),
		"OP_ChannelMessage " + std::to_string(channel) + (target.empty() ? "" : " to " + target) +
			(sender.empty() ? "" : " from " + sender) + ": " + message);
}

bool ZoneSession::Emote(const std::string &text, uint16_t first)
{
	if (m_state != State::InZone || text.empty())
		return false;
	// Emote_Struct: u16 unknown, message[1024], sent whole.
	std::vector<uint8_t> body(1026, 0);
	memcpy(&body[0], &first, 2);
	memcpy(&body[2], text.c_str(), std::min<size_t>(text.size(), 511));
	return Send(ZoneOp::Emote, body.data(), body.size(), "OP_Emote" + text);
}

bool ZoneSession::SendAnimation(int animation, float speed)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[12] = {};
	uint16_t id = m_my_id;
	int32_t anim = animation;
	memcpy(body, &id, 2);
	memcpy(body + 4, &anim, 4);
	memcpy(body + 8, &speed, 4);
	return Send(ZoneOp::Animation, body, sizeof(body), "OP_Animation " + std::to_string(animation));
}

void ZoneSession::SetServerFilters(const std::vector<uint8_t> &filters)
{
	m_server_filters = filters;
	if (m_my_id != 0 && (m_state == State::Entering || m_state == State::InZone) && !filters.empty())
		Send(ZoneOp::SetServerFilter, filters.data(), filters.size(), "OP_SetServerFilter");
}

bool ZoneSession::SendSkill(uint16_t opcode, const void *body, size_t size)
{
	if (m_state != State::InZone)
		return false;
	return Send(opcode, body, size, ZoneOpcodeName(opcode));
}

bool ZoneSession::SendAutoAttack(bool on)
{
	if (m_state != State::InZone)
		return false;
	uint32_t body = on ? 1 : 0;
	std::string what = on ? " 1" : " 0";
	bool sent = Send(ZoneOp::AutoAttack2, &body, sizeof(body), "OP_AutoAttack2" + what);
	return Send(ZoneOp::AutoAttack, &body, sizeof(body), "OP_AutoAttack" + what) && sent;
}

bool ZoneSession::Random(uint32_t low, uint32_t high)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[8];
	memcpy(body, &low, 4);
	memcpy(body + 4, &high, 4);
	return Send(ZoneOp::RandomReq, body, sizeof(body), "OP_RandomReq " + std::to_string(low) + " " + std::to_string(high));
}

void ZoneSession::SetTarget(uint16_t id, bool command)
{
	if (m_state != State::InZone)
		return;
	Send(command ? ZoneOp::TargetCommand : ZoneOp::TargetMouse, &id, sizeof(id),
		std::string(command ? "OP_TargetCommand " : "OP_TargetMouse ") + std::to_string(id));
	if (m_replay && command && m_spawns.count(id))
		m_replay_target = id; // no zone to answer: as if it took it
}

bool ZoneSession::ClickDoor(uint8_t door, uint16_t item, int16_t skill, int spawn)
{
	if (m_state != State::InZone)
		return false;
	// ClickDoor_Struct: door id, a byte unused, then UseSwitch's lockpick/disarm skill (i16), the item
	// held (u16, 0xffff none) and who's using it (our spawn id).
	uint8_t body[8] = {door, 0};
	memcpy(body + 2, &skill, 2);
	memcpy(body + 4, &item, 2);
	uint16_t who = spawn < 0 ? m_my_id : static_cast<uint16_t>(spawn);
	memcpy(body + 6, &who, 2);
	return Send(ZoneOp::ClickDoor, body, sizeof(body), "OP_ClickDoor " + std::to_string(door));
}

bool ZoneSession::ClickItemLink(uint16_t id, const std::string &text)
{
	if (m_state != State::InZone)
		return false;
	// ItemViewRequest_Struct: the id, then the name (sscanf's "%s": up to the first space).
	uint8_t body[66] = {};
	memcpy(body, &id, 2);
	std::string word = text.substr(0, text.find(' '));
	memcpy(body + 2, word.c_str(), std::min<size_t>(word.size(), 63));
	return Send(ZoneOp::ItemLinkResponse, body, sizeof(body), "OP_ItemLinkResponse " + std::to_string(id));
}

bool ZoneSession::MemorizeSpell(int slot, int spell, int scribing)
{
	if (m_state != State::InZone)
		return false;
	uint32_t body[3] = {static_cast<uint32_t>(slot), static_cast<uint32_t>(spell), static_cast<uint32_t>(scribing)};
	bool sent = Send(ZoneOp::MemorizeSpell, body, sizeof(body),
		"OP_MemorizeSpell " + std::to_string(slot) + " " + std::to_string(spell) + " " + std::to_string(scribing));
	if (sent && scribing == 0) {
		m_scribe_slot = slot;
		m_scribe_spell = spell;
	}
	if (m_replay) {
		// The zone's answers: OPMemorizeSpell's Scribe, Mem or UnmemSpell (which sends the gem's
		// spell after clearing it), and for a scribe, DeleteItemInInventory's OP_MoveItem.
		if (scribing == 2)
			body[1] = 0xffff;
		ReplayAnswer(ZoneOp::MemorizeSpell, body, sizeof(body));
		if (scribing == 0) {
			int32_t gone[3] = {Inventory::Cursor, -1, -1};
			ReplayAnswer(ZoneOp::MoveItem, gone, sizeof(gone));
		}
	}
	return sent;
}

bool ZoneSession::SwapSpells(int from, int to)
{
	if (m_state != State::InZone)
		return false;
	uint32_t body[2] = {static_cast<uint32_t>(from), static_cast<uint32_t>(to)};
	bool sent = Send(ZoneOp::SwapSpell, body, sizeof(body), "OP_SwapSpell " + std::to_string(from) + " " + std::to_string(to));
	if (m_replay)
		ReplayAnswer(ZoneOp::SwapSpell, body, sizeof(body)); // Handle_OP_SwapSpell sends it back
	return sent;
}

bool ZoneSession::DeleteSpell(int slot)
{
	if (m_state != State::InZone)
		return false;
	// RequestSpellDeletion: {slot, 0} as two i32s, success in the second's low byte.
	int32_t body[2] = {slot, 0};
	bool sent = Send(ZoneOp::DeleteSpell, body, sizeof(body), "OP_DeleteSpell " + std::to_string(slot));
	if (m_replay) {
		body[1] = slot >= 0 && slot < ZoneProfile::BookSlots && m_profile.spell_book[slot] != -1;
		ReplayAnswer(ZoneOp::DeleteSpell, body, sizeof(body));
	}
	return sent;
}

void ZoneSession::ReplayAnswer(uint16_t opcode, const void *body, size_t size, uint64_t delay_ms)
{
	const uint8_t *bytes = static_cast<const uint8_t *>(body);
	if (delay_ms > 0)
		m_replay_later.push_back({NowMs() + delay_ms, opcode, std::vector<uint8_t>(bytes, bytes + size)});
	else
		m_replay_answers.emplace_back(opcode, std::vector<uint8_t>(bytes, bytes + size));
}

bool ZoneSession::StopCasting()
{
	if (m_state != State::InZone)
		return false;
	return Send(ZoneOp::ManaChange, nullptr, 0, "OP_ManaChange (stop casting)");
}

bool ZoneSession::SendSpellText(const std::string &text, size_t size)
{
	if (m_state != State::InZone)
		return false;
	// StopSpellCast's local_30c: the id, then the text and its NUL, sent as strlen + 6.
	if (size == 0)
		size = text.size() + 6;
	std::vector<uint8_t> body(std::max(size, size_t(3)), 0);
	memcpy(body.data(), &m_my_id, 2);
	memcpy(body.data() + 2, text.data(), std::min(text.size(), body.size() - 3));
	return Send(ZoneOp::SpellTextMessage, body.data(), body.size(), "OP_SpellTextMessage");
}

bool ZoneSession::SendBuff(int slot, const ZoneBuff &buff, uint32_t how)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[20] = {};
	memcpy(body, &m_my_id, 2);
	body[2] = buff.type;
	body[3] = buff.level;
	body[4] = buff.bard_modifier;
	body[5] = buff.activated;
	memcpy(body + 6, &buff.spell, 2);
	memcpy(body + 8, &buff.duration, 2);
	memcpy(body + 10, &buff.counters, 2);
	uint16_t slot16 = static_cast<uint16_t>(slot);
	memcpy(body + 12, &slot16, 2);
	memcpy(body + 16, &how, 4);
	return Send(ZoneOp::Buff, body, sizeof(body),
		"OP_Buff slot " + std::to_string(slot) + " spell " + std::to_string(buff.spell) + " how " + std::to_string(how));
}

bool ZoneSession::ReadBook(uint8_t type, const std::string &file)
{
	if (m_state != State::InZone)
		return false;
	std::vector<uint8_t> body(file.size() + 2, 0);
	body[0] = type;
	std::memcpy(body.data() + 1, file.data(), file.size());
	return Send(ZoneOp::ReadBook, body.data(), body.size(), "OP_ReadBook " + file);
}

bool ZoneSession::Consume(int16_t slot, int type, bool by_hand)
{
	if (m_state != State::InZone)
		return false;
	int32_t body[4] = {slot, by_hand ? 999 : -1, -1, type};
	bool sent = Send(ZoneOp::Consume, body, sizeof(body), "OP_Consume " + std::to_string(slot));
	if (sent)
		TakeOne(slot);
	return sent;
}

bool ZoneSession::InspectRequest(uint16_t target)
{
	if (m_state != State::InZone)
		return false;
	uint16_t body[2] = {target, m_my_id};
	return Send(ZoneOp::InspectRequest, body, sizeof(body), "OP_InspectRequest " + std::to_string(target));
}

bool ZoneSession::InspectAnswer(uint16_t to, const std::string &text)
{
	if (m_state != State::InZone)
		return false;
	constexpr size_t Size = 0x6d0, Names = 4, Icons = 0x584, Text = 0x5b0, Rest = 0x6b0;
	std::vector<uint8_t> body(Size, 0);
	std::memcpy(body.data(), &to, 2);
	std::memcpy(body.data() + 2, &m_my_id, 2);
	for (int slot = 0; slot < 22; ++slot) {
		uint16_t icon = 0xffff;
		if (auto it = m_items.find(static_cast<int16_t>(slot)); it != m_items.end()) {
			std::memcpy(body.data() + Names + slot * 64, it->second.name.data(), std::min<size_t>(it->second.name.size(), 63));
			icon = it->second.icon;
		}
		std::memcpy(body.data() + Icons + slot * 2, &icon, 2);
	}
	std::memcpy(body.data() + Text, text.data(), std::min<size_t>(text.size(), 255));
	if (m_profile_bytes.size() >= 102 + 32) // LastName + 0x20 of pinstPCData: the profile's 102
		for (size_t i = 0; i < 31 && m_profile_bytes[102 + i]; ++i)
			body[Rest + i] = m_profile_bytes[102 + i];
	return Send(ZoneOp::InspectAnswer, body.data(), body.size(), "OP_InspectAnswer " + std::to_string(to));
}

bool ZoneSession::ApplyPoison(int16_t slot)
{
	if (m_state != State::InZone)
		return false;
	int32_t body[2] = {slot, 0};
	return Send(ZoneOp::ApplyPoison, body, sizeof(body), "OP_ApplyPoison " + std::to_string(slot));
}

bool ZoneSession::DeleteCharge(int16_t slot)
{
	if (m_state != State::InZone)
		return false;
	int32_t body[3] = {slot, -1, -1};
	bool sent = Send(ZoneOp::DeleteCharge, body, sizeof(body), "OP_DeleteCharge " + std::to_string(slot));
	if (sent)
		TakeOne(slot);
	return sent;
}

void ZoneSession::TakeOne(int16_t slot)
{
	// The item's charges (a stack's count) less one, or gone with its last.
	auto it = m_items.find(slot);
	if (it == m_items.end())
		return;
	if (it->second.charges == 1)
		m_items.erase(it);
	else
		--it->second.charges;
}

bool ZoneSession::CastSpell(int gem, int spell, uint16_t target, uint16_t inventory_slot)
{
	if (m_state != State::InZone)
		return false;
	uint16_t body[6] = {static_cast<uint16_t>(gem), static_cast<uint16_t>(spell), inventory_slot, target, 0, 0};
	bool sent = Send(ZoneOp::CastSpell, body, sizeof(body),
		"OP_CastSpell " + std::to_string(gem) + " " + std::to_string(spell) + " at " + std::to_string(target));
	if (m_replay) {
		// Mob::CastSpell's answers when it goes off: OP_BeginCast, then at the end CastedSpellFinished's
		// OP_Action on the target, OP_MemorizeSpell 3 (memSpellSpellbar) and SendSpellBarEnable.
		const SpellInfo *info = m_spells ? m_spells->Find(spell) : nullptr;
		int32_t cast_ms = info ? info->cast_ms : 0;
		uint8_t begin[8] = {};
		memcpy(begin, &m_my_id, 2);
		memcpy(begin + 2, &body[1], 2);
		memcpy(begin + 4, &cast_ms, 4);
		ReplayAnswer(ZoneOp::BeginCast, begin, sizeof(begin));
		uint64_t end_ms = std::max(cast_ms, 1);
		uint8_t action[36] = {};
		uint16_t on = target != 0 ? target : m_my_id;
		int32_t instrument_mod = 10;
		memcpy(action, &on, 2);
		memcpy(action + 2, &m_my_id, 2);
		action[4] = m_profile.level;
		memcpy(action + 8, &instrument_mod, 4);
		action[24] = 231;
		memcpy(action + 30, &body[1], 2);
		action[33] = 4;
		ReplayAnswer(ZoneOp::Action, action, sizeof(action), end_ms);
		uint32_t recast[3] = {static_cast<uint32_t>(gem), static_cast<uint32_t>(spell), 3};
		ReplayAnswer(ZoneOp::MemorizeSpell, recast, sizeof(recast), end_ms);
		uint16_t mana[2] = {static_cast<uint16_t>(std::max(m_profile.mana - (info ? info->mana : 0), 0)), body[1]};
		ReplayAnswer(ZoneOp::ManaChange, mana, sizeof(mana), end_ms);
	}
	return sent;
}

bool ZoneSession::MoveItem(int16_t from, int16_t to, int32_t qty)
{
	if (m_state != State::InZone)
		return false;
	// MoveItem_Struct: from, to and the count, each an i32.
	int32_t body[3] = {from, to, qty};
	bool sent = Send(ZoneOp::MoveItem, body, sizeof(body),
		"OP_MoveItem " + std::to_string(from) + " -> " + std::to_string(to) + (qty ? " x" + std::to_string(qty) : ""));
	UpdateAppearance();
	return sent;
}

float ZoneSession::SpawnDistance(uint16_t id) const
{
	auto it = m_spawns.find(id);
	if (it == m_spawns.end())
		return -1e27f;
	float dx = it->second.x - m_profile.x, dy = it->second.y - m_profile.y, dz = it->second.z - m_profile.z;
	return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool ZoneSession::PickUp(uint32_t drop_id)
{
	if (m_state != State::InZone)
		return false;
	// ClickObject_Struct {u32 drop id, u32 us}.
	uint32_t body[2] = {drop_id, m_my_id};
	bool sent = Send(ZoneOp::ClickObject, body, sizeof(body), "OP_ClickObject " + std::to_string(drop_id));
	if (sent && m_replay) {
		// The replay's zone: it's gone (Object::HandleClick tells everyone); nothing's summoned.
		auto it = m_ground.find(drop_id);
		if (it != m_ground.end() && it->second.object_type == 1)
			ReplayAnswer(ZoneOp::ClickObject, body, sizeof(body));
		else {
			uint32_t refused[2] = {0xffffffff, m_my_id};
			ReplayAnswer(ZoneOp::ClickObject, refused, sizeof(refused));
		}
	}
	return sent;
}

bool ZoneSession::DropCursorItem()
{
	auto held = m_items.find(Inventory::Cursor);
	if (m_state != State::InZone || held == m_items.end())
		return false;
	// DropHeldItemOnGround's EQItemList (Object_Struct): the item's id, its charges, its price @136,
	// where we stand (z @144, x @148, y @152), "<IDFile>_ACTORDEF" @156, a bag's items' ids @186
	// (-1 none) and charges, its weight @212.
	const ZoneItem &item = held->second;
	uint8_t body[224] = {};
	std::memcpy(body + 8, &item.id, 2);
	std::memcpy(body + 136, &item.price, 4);
	std::memcpy(body + 144, &m_profile.z, 4);
	std::memcpy(body + 148, &m_profile.x, 4);
	std::memcpy(body + 152, &m_profile.y, 4);
	std::string model = item.idfile + "_ACTORDEF";
	std::memcpy(body + 156, model.c_str(), std::min<size_t>(model.size(), 29)); // up to the contents @186: "IT10650_ACTORDEF" is 16
	if (item.item_class == 0)
		body[24] = static_cast<uint8_t>(item.charges);
	for (int n = 0; n < 10; ++n) {
		auto inside = item.item_class == 1 ? m_items.find(Inventory::BagSlot(Inventory::Cursor, n)) : m_items.end();
		int16_t id = inside != m_items.end() ? static_cast<int16_t>(inside->second.id) : -1;
		std::memcpy(body + 186 + n * 2, &id, 2);
		if (inside != m_items.end() && inside->second.item_class == 0)
			body[34 + n * 10] = static_cast<uint8_t>(inside->second.charges);
	}
	uint32_t weight = item.weight;
	std::memcpy(body + 212, &weight, 4);
	std::string what = "OP_GroundSpawn (drop) " + item.name;
	Inventory::Remove(m_items, Inventory::Cursor);
	return Send(ZoneOp::GroundSpawn, body, sizeof(body), what);
}

bool ZoneSession::CloseWorldContainer(uint32_t drop_id)
{
	for (int n = 0; n < 10; ++n)
		m_items.erase(static_cast<int16_t>(Inventory::WorldContainer + n));
	if (m_state != State::InZone)
		return false;
	uint8_t body[20] = {};
	std::memcpy(body, &m_my_id, 2);
	std::memcpy(body + 4, &drop_id, 4);
	return Send(ZoneOp::ClickObjectAction, body, sizeof(body), "OP_ClickObjectAction (close) " + std::to_string(drop_id));
}

bool ZoneSession::TradeRequest(uint16_t target)
{
	if (m_state != State::InZone)
		return false;
	uint16_t body[2] = {target, m_my_id};
	bool sent = Send(ZoneOp::TradeRequest, body, sizeof(body), "OP_TradeRequest " + std::to_string(target));
	// The replay's zone answers an NPC's as the zone does (Handle_OP_TradeRequest): its go-ahead.
	if (sent && m_replay) {
		auto it = m_spawns.find(target);
		if (it != m_spawns.end() && it->second.npc == 1) {
			uint16_t ack[2] = {m_my_id, target};
			ReplayAnswer(ZoneOp::TradeRequestAck, ack, sizeof(ack));
		}
	}
	return sent;
}

bool ZoneSession::TradeRequestAck(uint16_t target)
{
	if (m_state != State::InZone)
		return false;
	uint16_t body[2] = {target, m_my_id};
	return Send(ZoneOp::TradeRequestAck, body, sizeof(body), "OP_TradeRequestAck " + std::to_string(target));
}

bool ZoneSession::TradeRefuse(uint16_t target, uint8_t reason)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[6] = {};
	std::memcpy(body, &target, 2);
	std::memcpy(body + 2, &m_my_id, 2);
	body[4] = reason;
	return Send(ZoneOp::TradeRefused, body, sizeof(body), "OP_TradeRefused " + std::to_string(target));
}

bool ZoneSession::TradeAccept(uint16_t target)
{
	if (m_state != State::InZone)
		return false;
	// ReadyTrade_Struct {u16 the other side, u8 1, u8}.
	uint8_t body[4] = {};
	std::memcpy(body, &target, 2);
	body[2] = 1;
	bool sent = Send(ZoneOp::TradeAcceptClick, body, sizeof(body), "OP_TradeAcceptClick " + std::to_string(target));
	if (sent && m_replay) { // an NPC takes it: OP_FinishTrade
		auto it = m_spawns.find(target);
		if (it != m_spawns.end() && it->second.npc == 1)
			ReplayAnswer(ZoneOp::FinishTrade, nullptr, 0);
	}
	return sent;
}

bool ZoneSession::CancelTrade(uint16_t target)
{
	if (m_state != State::InZone)
		return false;
	uint16_t body[2] = {target, m_my_id};
	bool sent = Send(ZoneOp::CancelTrade, body, sizeof(body), "OP_CancelTrade " + std::to_string(target));
	if (sent && m_replay) {
		uint16_t answer[2] = {m_my_id, 0}; // CancelTradeSession: cancelled by us
		ReplayAnswer(ZoneOp::CancelTrade, answer, sizeof(answer));
	}
	return sent;
}

namespace
{
	// A name in a 64-byte field.
	void PutName(std::vector<uint8_t> &body, size_t at, const std::string &name)
	{
		std::memcpy(body.data() + at, name.data(), std::min<size_t>(name.size(), 63));
	}
}

bool ZoneSession::GroupInvite(const std::string &invitee, bool as_leader)
{
	if (m_state != State::InZone)
		return false;
	// GroupInvite_Struct, 193 bytes: the invitee, us, no group name, our PvP flag.
	std::vector<uint8_t> body(193, 0);
	PutName(body, 0, invitee);
	PutName(body, 64, m_profile.name);
	body[192] = m_self.pvp;
	return Send(as_leader ? ZoneOp::GroupInvite2 : ZoneOp::GroupInvite, body.data(), body.size(),
		std::string(as_leader ? "OP_GroupInvite2 " : "OP_GroupInvite ") + invitee);
}

bool ZoneSession::FriendsWho(const std::string &names)
{
	if (m_state != State::InZone || names.empty())
		return false;
	return Send(ZoneOp::FriendsWho, names.c_str(), names.size() + 1, "OP_FriendsWho " + names);
}

bool ZoneSession::WhoAll(const std::string &whom, int16_t race, int16_t class_id, int16_t level_low, int16_t level_high,
	int16_t gm, int16_t guild)
{
	if (m_state != State::InZone)
		return false;
	std::vector<uint8_t> body(140, 0);
	PutName(body, 0, whom);
	int16_t fields[6] = {race, class_id, level_low, level_high, gm, guild};
	std::memcpy(body.data() + 64, fields, sizeof(fields));
	return Send(ZoneOp::WhoAllRequest, body.data(), body.size(), "OP_WhoAllRequest '" + whom + "'");
}

bool ZoneSession::GroupFollow(const std::string &inviter)
{
	if (m_state != State::InZone)
		return false;
	std::vector<uint8_t> body(128, 0);
	PutName(body, 0, inviter);
	PutName(body, 64, m_profile.name);
	return Send(ZoneOp::GroupFollow, body.data(), body.size(), "OP_GroupFollow " + inviter);
}

bool ZoneSession::GroupCancelInvite(const std::string &inviter, uint8_t why)
{
	if (m_state != State::InZone)
		return false;
	std::vector<uint8_t> body(129, 0);
	PutName(body, 0, inviter);
	PutName(body, 64, m_profile.name);
	body[128] = why;
	return Send(ZoneOp::GroupCancelInvite, body.data(), body.size(), "OP_GroupCancelInvite " + inviter);
}

bool ZoneSession::GroupMakeLeader(const std::string &member)
{
	if (m_state != State::InZone)
		return false;
	std::vector<uint8_t> body(136, 0);
	uint32_t action = 8;
	std::memcpy(body.data(), &action, 4);
	PutName(body, 4, m_profile.name);
	PutName(body, 68, member);
	return Send(ZoneOp::GroupUpdate, body.data(), body.size(), "OP_GroupUpdate makeleader " + member);
}

bool ZoneSession::RaidCommand(uint32_t action, const std::string &first, const std::string &second, int32_t param)
{
	if (m_state != State::InZone && !m_logout_pending)
		return false;
	std::vector<uint8_t> body(0x88, 0);
	std::memcpy(body.data(), &action, 4);
	PutName(body, 4, first);
	PutName(body, 0x44, second);
	std::memcpy(body.data() + 0x84, &param, 4);
	return Send(ZoneOp::RaidInvite, body.data(), body.size(),
		"OP_RaidInvite " + std::to_string(action) + " " + first + " " + second + " " + std::to_string(param));
}

bool ZoneSession::SendAltAdv(const std::string &text)
{
	// send_message(0x4214, 256 bytes): the text, zero-filled.
	if (m_state != State::InZone)
		return false;
	std::vector<uint8_t> body(256, 0);
	std::copy_n(text.begin(), std::min<size_t>(text.size(), 255), body.begin());
	return Send(ZoneOp::AAAction, body.data(), body.size(), "OP_AAAction " + text);
}

bool ZoneSession::SendLfg(bool on)
{
	if (m_state != State::InZone)
		return false;
	std::vector<uint8_t> body(68, 0);
	PutName(body, 0, m_profile.name);
	body[64] = on ? 1 : 0;
	m_self.lfg = on ? 1 : 0;
	return Send(ZoneOp::LFGCommand, body.data(), body.size(), on ? "OP_LFGCommand on" : "OP_LFGCommand off");
}

bool ZoneSession::GroupDisband(const std::string &name)
{
	if (m_state != State::InZone && !m_logout_pending)
		return false;
	std::vector<uint8_t> body(128, 0);
	PutName(body, 0, name);
	PutName(body, 64, name);
	return Send(ZoneOp::GroupDisband, body.data(), body.size(), "OP_GroupDisband " + name);
}

void ZoneSession::ClearTrade()
{
	for (int16_t slot = Inventory::FirstTrade; slot <= Inventory::LastHisTrade; ++slot)
		Inventory::Remove(m_items, slot);
	for (int32_t &coins : m_profile.trade_coins)
		coins = 0;
}

bool ZoneSession::LootRequest(uint16_t corpse)
{
	ClearLoot();
	if (m_state != State::InZone)
		return false;
	bool sent = Send(ZoneOp::LootRequest, &corpse, sizeof(corpse), "OP_LootRequest " + std::to_string(corpse));
	if (sent && m_replay) { // the replay's corpse: "You may not loot this corpse at this time."
		uint8_t answer[20] = {2};
		ReplayAnswer(ZoneOp::MoneyOnCorpse, answer, sizeof(answer));
	}
	return sent;
}

bool ZoneSession::LootItem(uint16_t corpse, int index, bool auto_loot)
{
	int16_t slot = LootSlot(index);
	if (m_state != State::InZone || slot < 0)
		return false;
	// LootingItem_Struct (12 bytes): {u16 corpse, u16 us, u16 slot, u16, u32 auto loot}.
	uint8_t body[12] = {};
	uint32_t automatic = auto_loot ? 1 : 0;
	std::memcpy(body, &corpse, 2);
	std::memcpy(body + 2, &m_my_id, 2);
	std::memcpy(body + 4, &slot, 2);
	std::memcpy(body + 8, &automatic, 4);
	return Send(ZoneOp::LootItem, body, sizeof(body),
		"OP_LootItem " + std::to_string(slot) + (auto_loot ? " (auto)" : ""));
}

bool ZoneSession::EndLoot(uint16_t corpse)
{
	if (m_state != State::InZone)
		return false;
	bool sent = Send(ZoneOp::EndLootRequest, &corpse, sizeof(corpse), "OP_EndLootRequest " + std::to_string(corpse));
	if (sent && m_replay)
		ReplayAnswer(ZoneOp::LootComplete, nullptr, 0);
	return sent;
}

void ZoneSession::ClearLoot()
{
	for (int i = 0; i < 30; ++i) {
		m_items.erase(static_cast<int16_t>(5000 + i));
		m_loot_slots[i] = -1;
	}
}

bool ZoneSession::ShopRequest(uint16_t npc)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[12] = {};
	std::memcpy(body, &npc, 2);
	std::memcpy(body + 2, &m_my_id, 2);
	bool sent = Send(ZoneOp::ShopRequest, body, sizeof(body), "OP_ShopRequest " + std::to_string(npc));
	if (sent && m_replay) { // the replay's merchant is closed
		uint8_t answer[12] = {};
		std::memcpy(answer, &npc, 2);
		ReplayAnswer(ZoneOp::ShopRequest, answer, sizeof(answer));
	}
	return sent;
}

bool ZoneSession::GMTraining(uint16_t npc)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[244] = {};
	std::memcpy(body, &npc, 2);
	std::memcpy(body + 2, &m_my_id, 2);
	return Send(ZoneOp::GMTraining, body, sizeof(body), "OP_GMTraining " + std::to_string(npc));
}

bool ZoneSession::GMTrainSkill(uint16_t npc, uint32_t bank, uint32_t skill)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[12] = {};
	std::memcpy(body, &npc, 2);
	std::memcpy(body + 4, &bank, 4);
	std::memcpy(body + 8, &skill, 4);
	return Send(ZoneOp::GMTrainSkill, body, sizeof(body),
		"OP_GMTrainSkill " + std::to_string(npc) + " bank " + std::to_string(bank) + " skill " + std::to_string(skill));
}

bool ZoneSession::GMEndTraining(uint16_t npc)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[4] = {};
	std::memcpy(body, &npc, 2);
	std::memcpy(body + 2, &m_my_id, 2);
	return Send(ZoneOp::GMEndTraining, body, sizeof(body), "OP_GMEndTraining " + std::to_string(npc));
}

bool ZoneSession::ShopBuy(uint16_t npc, int16_t slot, int32_t quantity)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[16] = {};
	std::memcpy(body, &npc, 2);
	std::memcpy(body + 2, &m_my_id, 2);
	std::memcpy(body + 4, &slot, 2);
	std::memcpy(body + 8, &quantity, 4);
	return Send(ZoneOp::ShopPlayerBuy, body, sizeof(body),
		"OP_ShopPlayerBuy slot " + std::to_string(slot) + " x" + std::to_string(quantity));
}

bool ZoneSession::ShopSell(uint16_t npc, int16_t slot, int32_t quantity)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[16] = {};
	std::memcpy(body, &npc, 2);
	std::memcpy(body + 2, &m_my_id, 2);
	std::memcpy(body + 4, &slot, 2);
	std::memcpy(body + 8, &quantity, 4);
	return Send(ZoneOp::ShopPlayerSell, body, sizeof(body),
		"OP_ShopPlayerSell slot " + std::to_string(slot) + " x" + std::to_string(quantity));
}

bool ZoneSession::ShopEnd(uint16_t npc)
{
	for (int16_t slot = 6000; slot < 6080; ++slot)
		m_items.erase(slot);
	if (m_state != State::InZone)
		return false;
	uint16_t body[2] = {npc, m_my_id};
	return Send(ZoneOp::ShopEnd, body, sizeof(body), "OP_ShopEnd " + std::to_string(npc));
}

bool ZoneSession::TraderEnd(uint16_t trader)
{
	for (int16_t slot = 6000; slot < 6080; ++slot)
		m_items.erase(slot);
	if (m_state != State::InZone)
		return false;
	uint32_t body[5] = {4, trader, m_my_id, 0, 0};
	return Send(ZoneOp::Trader, body, sizeof(body), "OP_Trader 4 (done with " + std::to_string(trader) + ")");
}

bool ZoneSession::MoveCoin(int from, int to, int from_coin, int to_coin, int32_t amount)
{
	if (m_state != State::InZone)
		return false;
	int32_t body[5] = {from, to, from_coin, to_coin, amount};
	return Send(ZoneOp::MoveCoin, body, sizeof(body),
		"OP_MoveCoin " + std::to_string(from) + ":" + std::to_string(from_coin) + " -> " + std::to_string(to) + ":" +
			std::to_string(to_coin) + " x" + std::to_string(amount));
}

bool ZoneSession::TradeSkillCombine(uint8_t bag_type, int16_t slot, const int16_t ids[10], uint16_t bag_id)
{
	if (m_state != State::InZone)
		return false;
	// Combine_Struct (32 bytes): {u8 type, u8, i16 skill (0), i16 slot @4, i16 ids[10] @6,
	// i16 product (-1) @26, i16 @28, u16 the bag's id @30}.
	uint8_t body[32] = {};
	body[0] = bag_type;
	std::memcpy(body + 4, &slot, 2);
	std::memcpy(body + 6, ids, 20);
	int16_t none = -1;
	std::memcpy(body + 26, &none, 2);
	std::memcpy(body + 30, &bag_id, 2);
	bool sent = Send(ZoneOp::TradeSkillCombine, body, sizeof(body), "OP_TradeSkillCombine " + std::to_string(slot));
	if (sent && m_replay) // the replay's zone has nothing to make
		ReplayAnswer(ZoneOp::TradeSkillCombine, nullptr, 0);
	return sent;
}

void ZoneSession::WornLook(uint16_t material[9], uint32_t color[9]) const
{
	auto at = [&](int16_t slot) -> const ZoneItem * {
		auto it = m_items.find(slot);
		return it != m_items.end() && it->second.item_class == 0 ? &it->second : nullptr;
	};
	auto it_number = [](const ZoneItem *item) {
		return item && item->idfile.size() > 2 ? static_cast<uint16_t>(atoi(item->idfile.c_str() + 2)) : uint16_t{0};
	};
	// HandleMaterial: head, chest, arms, wrists (the first that has one), hands, legs and feet show
	// their item's material and tint; a helm whose model is IT240 or over (the custom ones) that.
	static const int16_t worn[7] = {2, 17, 7, 9, 12, 18, 19};
	for (int k = 0; k < 9; ++k) {
		material[k] = 0;
		color[k] = 0;
	}
	for (int k = 0; k < 7; ++k) {
		const ZoneItem *item = at(worn[k]);
		if (k == 3 && !item)
			item = at(10);
		if (!item)
			continue;
		material[k] = item->material;
		color[k] = item->color;
		if (k == 0 && it_number(item) >= 240)
			material[k] = it_number(item);
	}
	// UpdateEquipmentDisplay: the hands hold their items' IT models, the left the ranged item when
	// both are empty.
	const ZoneItem *left = at(14);
	if (!at(13) && !left)
		left = at(11);
	material[7] = it_number(at(13));
	material[8] = it_number(left);
}

void ZoneSession::SetBodyInWater(bool in_water)
{
	if (in_water == m_body_in_water)
		return;
	m_body_in_water = in_water;
	const uint8_t light = m_self.light;
	if (!in_water || light == 0 || (light > 2 && light != 4 && light != 6))
		return;
	auto held = m_items.find(Inventory::Secondary);
	if (held != m_items.end() && held->second.idfile == "IT36") {
		m_torch_out = true;
		++m_self.look_serial;
	}
	m_self.light = 0;
	TellLight();
}

void ZoneSession::TellLight()
{
	// SpawnAppearance_Struct {u16 spawn, u16 type, u32 value}.
	uint8_t body[8] = {};
	memcpy(body, &m_my_id, 2);
	uint16_t type = AppearanceLight;
	memcpy(body + 2, &type, 2);
	uint32_t value = m_self.light;
	memcpy(body + 4, &value, 4);
	Send(ZoneOp::SpawnAppearance, body, sizeof(body), "OP_SpawnAppearance light " + std::to_string(m_self.light));
}

void ZoneSession::UpdateAppearance()
{
	uint16_t material[9];
	uint32_t color[9];
	WornLook(material, color);
	if (!m_worn_known) {
		std::copy(material, material + 9, m_worn_material);
		std::copy(color, color + 9, m_worn_color);
		m_worn_known = true;
	}
	bool tell = m_my_id != 0 && (m_state == State::InZone || m_state == State::Camping);
	bool looks = false;
	for (uint8_t k = 0; k < 9; ++k) {
		if (m_worn_material[k] == material[k] && m_worn_color[k] == color[k])
			continue;
		m_worn_material[k] = material[k];
		m_worn_color[k] = color[k];
		m_self.equipment[k] = material[k];
		m_self.colors[k] = color[k];
		looks = true;
		if (!tell)
			continue;
		// WearChange_Struct: {u16 spawn, u8 slot, pad, u16 material, pad, u32 color}.
		uint8_t body[12] = {};
		memcpy(body, &m_my_id, 2);
		body[2] = k;
		memcpy(body + 4, &material[k], 2);
		memcpy(body + 8, &color[k], 4);
		Send(ZoneOp::WearChange, body, sizeof(body),
			"OP_WearChange slot " + std::to_string(k) + " material " + std::to_string(material[k]));
	}
	if (looks) {
		++m_self.look_serial;
		m_torch_out = false;
	}

	auto at = [&](int16_t slot) -> const ZoneItem * {
		auto it = m_items.find(slot);
		return it != m_items.end() && it->second.item_class == 0 ? &it->second : nullptr;
	};
	// UpdateLight: the brightest light (CDisplay_GetIntensity) of a common item we have on, unless
	// one in a general slot is a lightstone's (types 9 to 13), which shines instead.
	auto intensity = [](uint8_t type) {
		static const uint8_t by_type[16] = {0, 1, 2, 3, 6, 7, 8, 9, 10, 3, 7, 9, 4, 5, 4, 5};
		return type < 16 ? by_type[type] : uint8_t{0};
	};
	uint8_t light = 0, brightest = 0;
	for (int16_t slot = 1; slot <= 21; ++slot)
		if (const ZoneItem *item = at(slot); item && intensity(item->light) > brightest) {
			brightest = intensity(item->light);
			light = item->light;
		}
	for (int16_t slot = 22; slot <= 29; ++slot)
		if (const ZoneItem *item = at(slot); item && item->light >= 9 && item->light <= 13 && item->light > intensity(item->light))
			light = item->light;
	// A flame with our body in water goes out.
	if (m_body_in_water && light != 0 && (light < 3 || light == 4 || light == 6))
		light = 0;
	if (light != m_self.light) {
		m_self.light = light;
		if (tell && m_dynamic_lights) // CDisplay::ChangeLight
			TellLight();
	}
}

void ZoneSession::SetMovement(const ZoneMovement &movement)
{
	if (m_state != State::InZone && m_state != State::Camping)
		return;
	if (!m_have_movement) {
		m_have_movement = true;
		m_flagged_heading = movement.heading;
		m_flagged_speed = movement.speed;
		m_last_tick_ms = NowMs();
	}
	m_movement = movement;
	m_profile.x = movement.x;
	m_profile.y = movement.y;
	m_profile.z = movement.z;
	m_profile.heading = movement.heading;
	// ProcessControls: flag an update when the heading or the speed changed enough.
	if (std::fabs(movement.heading - m_flagged_heading) >= 2) {
		m_movement_dirty = true;
		m_flagged_heading = movement.heading;
	}
	if (std::fabs(movement.speed - m_flagged_speed) >= 0.2f) {
		m_movement_dirty = true;
		m_flagged_speed = movement.speed;
	}
	// Ours: eqgame leaves the end of a turn to the next second's update.
	if (m_update_mode == UpdateMode::Normal && movement.heading_speed == 0 && static_cast<int8_t>(m_last_update[2]) != 0)
		m_movement_dirty = true;
}

void ZoneSession::Jump()
{
	if (m_state != State::InZone && m_state != State::Camping)
		return;
	m_movement_dirty = true;
	Send(ZoneOp::Jump, nullptr, 0, "OP_Jump");
}

void ZoneSession::SetStance(uint8_t stance)
{
	if (m_state != State::InZone)
		return;
	// SpawnAppearance_Struct: {u16 spawn id, u16 type, u32 value}.
	uint8_t body[8] = {};
	uint32_t value = stance;
	memcpy(body, &m_my_id, 2);
	memcpy(body + 2, &AppearanceAnimation, 2);
	memcpy(body + 4, &value, 4);
	Send(ZoneOp::SpawnAppearance, body, sizeof(body), "OP_SpawnAppearance " + std::to_string(stance));
	m_self.stance = stance;
}

void ZoneSession::SendAppearance(uint16_t type, uint32_t value)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[8] = {};
	memcpy(body, &m_my_id, 2);
	memcpy(body + 2, &type, 2);
	memcpy(body + 4, &value, 4);
	Send(ZoneOp::SpawnAppearance, body, sizeof(body),
		"OP_SpawnAppearance " + std::to_string(type) + " " + std::to_string(value));
	if (type == AppearanceInvis)
		m_self.invis = static_cast<uint8_t>(value);
	else if (type == AppearanceSneak)
		m_self.sneaking = static_cast<uint8_t>(value);
}

void ZoneSession::SetAfk(bool afk)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[8] = {};
	uint32_t value = afk ? 1 : 0;
	memcpy(body, &m_my_id, 2);
	memcpy(body + 2, &AppearanceAfk, 2);
	memcpy(body + 4, &value, 4);
	Send(ZoneOp::SpawnAppearance, body, sizeof(body), "OP_SpawnAppearance afk " + std::to_string(value));
	m_self.afk = static_cast<uint8_t>(value);
}

void ZoneSession::SetAutoSplit(bool on)
{
	m_profile.autosplit = on;
	if (m_state != State::InZone)
		return;
	uint8_t body[8] = {};
	uint32_t value = on ? 1 : 0;
	memcpy(body, &m_my_id, 2);
	memcpy(body + 2, &AppearanceAutoSplit, 2);
	memcpy(body + 4, &value, 4);
	Send(ZoneOp::SpawnAppearance, body, sizeof(body), "OP_SpawnAppearance autosplit " + std::to_string(value));
}

void ZoneSession::SetRunMode(bool run)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[4] = {static_cast<uint8_t>(run ? 1 : 0), 0, 0, 0};
	Send(ZoneOp::SetRunMode, body, sizeof(body), run ? "OP_SetRunMode run" : "OP_SetRunMode walk");
}

std::vector<uint8_t> ZoneSession::CurrentProfile() const
{
	std::vector<uint8_t> body = m_profile_bytes;
	if (body.size() < ProfileSize)
		return body;
	const ZoneProfile &p = m_profile;
	auto put8 = [&](size_t at, uint8_t v) { body[at] = v; };
	auto put16 = [&](size_t at, int16_t v) { memcpy(&body[at], &v, 2); };
	auto put32 = [&](size_t at, int32_t v) { memcpy(&body[at], &v, 4); };
	auto putf = [&](size_t at, float v) { memcpy(&body[at], &v, 4); };
	// The profile's offsets are EQ_Character's + 4.
	put8(148, p.level);
	put32(152, static_cast<int32_t>(p.exp));
	put16(156, p.practice_points);
	put16(158, p.mana);
	put16(160, p.cur_hp);
	// SavePC (its third argument, 1 from every caller) and SavePCForce: ZoneEnter and the heading
	// from where we are (on a boat, vehicle_premove's frame; ours is the world's).
	float y = p.y, x = p.x, z = p.z, heading = p.heading;
	if (m_locating_vehicle) {
		// IFoundMyVehicle's wait: ZoneEnter and the heading as the zone sent them.
		y = Read<float>(m_profile_bytes, 2904);
		x = Read<float>(m_profile_bytes, 2908);
		z = Read<float>(m_profile_bytes, 2912);
		heading = Read<float>(m_profile_bytes, 2916);
	}
	else if (m_save_enter) {
		y = m_save_enter->y;
		x = m_save_enter->x;
		z = m_save_enter->z;
		heading = m_save_enter->heading;
	}
	else if (m_have_movement) {
		y = m_movement.y;
		x = m_movement.x;
		z = m_movement.z;
		heading = m_movement.heading;
	}
	putf(2904, y);
	putf(2908, x);
	putf(2912, z);
	putf(2916, heading);
	const int32_t coins[12] = {p.platinum, p.gold, p.silver, p.copper, p.bank_platinum, p.bank_gold, p.bank_silver,
		p.bank_copper, p.cursor_platinum, p.cursor_gold, p.cursor_silver, p.cursor_copper};
	for (int i = 0; i < 12; ++i)
		put32(2924 + i * 4, coins[i]);
	for (int i = 0; i < 100; ++i)
		put16(2988 + i * 2, p.skills[i]);
	for (int i = 0; i < ZoneProfile::BookSlots; ++i)
		put16(1846 + i * 2, p.spell_book[i]);
	for (int i = 0; i < ZoneProfile::Gems; ++i)
		put16(2870 + i * 2, p.mem_spells[i]);
	ZoneBuff buffs[ZoneProfile::BuffSlots];
	for (int i = 0; i < ZoneProfile::BuffSlots; ++i)
		buffs[i] = p.buffs[i];
	if (current_buffs)
		current_buffs(buffs);
	for (int i = 0; i < ZoneProfile::BuffSlots; ++i) {
		size_t at = 616 + i * 10;
		put8(at, buffs[i].type);
		put8(at + 1, buffs[i].level);
		put8(at + 2, buffs[i].bard_modifier);
		put8(at + 3, buffs[i].activated);
		put16(at + 4, buffs[i].spell);
		put16(at + 6, buffs[i].duration);
		put16(at + 8, static_cast<int16_t>(buffs[i].counters));
	}
	put8(3348, p.autosplit ? 1 : 0);
	put32(3444, static_cast<int32_t>(p.zone_id));
	put32(3784, static_cast<int32_t>(p.bind_zone));
	putf(3804, p.bind_y);
	putf(3824, p.bind_x);
	putf(3844, p.bind_z);
	put32(3416, p.hunger);
	put32(3420, p.thirst);
	put16(4946, p.guild_id);
	put8(4962, static_cast<uint8_t>(p.fatigue));
	put8(4964, p.highest_level);
	put8(4965, m_self.anon); // AnonymousState
	put8(4966, p.gm);
	put8(4967, p.guild_rank);
	put8(4968, static_cast<uint8_t>(std::clamp<int>(p.drunk, 0, 255))); // Drunkness, a byte
	if (p.air_remaining >= 0)
		put16(5900, p.air_remaining);
	put16(5902, p.aa_unspent);
	put8(5425, static_cast<uint8_t>(p.aa_percentage));
	memset(&body[3256], 0, 32);
	memcpy(&body[3256], p.boat.data(), std::min<size_t>(p.boat.size(), 31));
	// EQ_PC::SetArmorType of EQPlayer::GetArmorType for the nine, and EQPlayer's tints.
	for (int i = 0; i < 9; ++i) {
		put8(179 + i, static_cast<uint8_t>(m_self.equipment[i]));
		put32(188 + i * 4, static_cast<int32_t>(m_self.colors[i]));
	}
	// +0xcf4 and +0xcf8: the primary's and secondary's IT number (their idfile past "IT"), 0 none.
	auto it_number = [&](int16_t slot) {
		auto it = m_items.find(slot);
		if (it == m_items.end() || it->second.idfile.size() < 3)
			return 0;
		const std::string digits = it->second.idfile.substr(2);
		if (digits.find_first_not_of("0123456789") != std::string::npos)
			return 0;
		return std::atoi(digits.c_str());
	};
	put32(3320, it_number(13));
	put32(3324, it_number(14));
	put32(3368, m_self.gm != 0 || p.gm != 0 ? 1 : 0); // +0xd24
	// The item numbers: -1 each, its properties' bytes 0 and 2 cleared, then each item over 999 (and a
	// common one's properties). Slots 0 (the cursor) to 29; the bags in 22..29 and the cursor's; the
	// bank's eight and their bags.
	auto slots = [&](size_t ids, size_t props, int count) {
		for (int i = 0; i < count; ++i) {
			put16(ids + i * 2, -1);
			body[props + i * 10] = 0;
			body[props + i * 10 + 2] = 0;
		}
	};
	auto fill = [&](size_t ids, size_t props, int index, int16_t slot) {
		auto it = m_items.find(slot);
		if (it == m_items.end())
			return;
		int16_t id = static_cast<int16_t>(it->second.id);
		if (id <= 999)
			return;
		put16(ids + index * 2, id);
		if (it->second.item_class == 0) {
			uint8_t props_now[10];
			memcpy(props_now, it->second.properties, 10);
			props_now[2] = static_cast<uint8_t>(it->second.charges);
			memcpy(&body[props + index * 10], props_now, 10);
		}
	};
	auto bag_slots = [&](int16_t slot) {
		auto it = m_items.find(slot);
		return it != m_items.end() && it->second.item_class == 1 ? std::min<int>(it->second.bag_slots, 10) : 0;
	};
	slots(224, 316, 30);
	for (int i = 0; i < 30; ++i)
		fill(224, 316, i, static_cast<int16_t>(i));
	slots(766, 946, 90); // containerinv[80], then cursorbaginventory[10]
	for (int n = 0; n < bag_slots(0); ++n)
		fill(766, 946, 80 + n, static_cast<int16_t>(330 + n));
	for (int bag = 0; bag < 8; ++bag)
		for (int n = 0; n < bag_slots(static_cast<int16_t>(22 + bag)); ++n)
			fill(766, 946, bag * 10 + n, static_cast<int16_t>(250 + bag * 10 + n));
	slots(4768, 3884, 8);
	slots(4784, 3964, 80);
	for (int i = 0; i < 8; ++i)
		fill(4768, 3884, i, static_cast<int16_t>(2000 + i));
	for (int bag = 0; bag < 8; ++bag)
		for (int n = 0; n < bag_slots(static_cast<int16_t>(2000 + bag)); ++n)
			fill(4784, 3964, bag * 10 + n, static_cast<int16_t>(2030 + bag * 10 + n));
	return body;
}

void ZoneSession::PrepareSave()
{
	// SavePC and SavePCForce: ZoneEnter where we are; on a boat, vehicle_premove's frame of it, or
	// the boat cleared when it isn't found.
	m_save_enter.reset();
	if (m_locating_vehicle || !m_have_movement || m_profile.boat.empty() || !vehicle_frame)
		return;
	ZoneMovement on_boat = m_movement;
	if (vehicle_frame(m_profile.boat, on_boat))
		m_save_enter = on_boat;
	else {
		Log("[zone]    Unable to find EQPlayer for vehicle " + m_profile.boat);
		m_profile.boat.clear();
	}
}

void ZoneSession::SavePC(uint8_t why)
{
	if (m_state != State::InZone || m_profile_bytes.size() < ProfileSize)
		return;
	PrepareSave();
	std::vector<uint8_t> body = CurrentProfile();
	m_save_enter.reset();
	// The item numbers just written, any from 0 to 999: the last kind found goes as OP_ClientError.
	int32_t error = 0;
	auto check = [&](size_t at, int count, int32_t kind) {
		for (int i = 0; i < count; ++i) {
			int16_t id = Read<int16_t>(body, at + i * 2);
			if (id >= 0 && id < 1000)
				error = kind;
		}
	};
	check(224, 30, 1);
	check(766, 90, 2);
	check(4768, 8, 3);
	check(4784, 80, 4);
	if (error != 0) {
		uint8_t report[0x5c] = {};
		int32_t none = -1;
		memcpy(report, &none, 4);
		memcpy(report + 4, &none, 4);
		memcpy(report + 8, &error, 4);
		Send(ZoneOp::ClientError, report, sizeof(report), "OP_ClientError " + std::to_string(error));
	}
	// crc32mem: the CRC-32 table without the final complement.
	uint32_t crc = ~Crc32(body.data() + 4, 0x2104);
	memcpy(body.data(), &crc, 4);
	body[0x2108] = why;
	body[0x2109] = body[0x210a] = body[0x210b] = 0;
	Send(ZoneOp::Save, body.data(), 0x210c, "OP_Save " + std::to_string(why));
}

void ZoneSession::ReportEnvDamage(uint8_t type, int32_t damage)
{
	if (m_state != State::InZone)
		return;
	// ApplyDamage's own struct: {u16 target, u16 source, u16, u16, i32 damage, float force, heading,
	// pitch, u8 type @0x18, ..., i16 spell @0x1e}; OP_Damage's is its first 0x18 bytes with the type
	// at 4 and the spell at 6.
	uint8_t env[0x24] = {};
	memcpy(env, &m_my_id, 2);
	memcpy(env + 8, &damage, 4);
	env[0x18] = type;
	int16_t no_spell = -1;
	memcpy(env + 0x1e, &no_spell, 2);
	Send(ZoneOp::EnvDamage, env, sizeof(env), "OP_EnvDamage " + std::to_string(type) + " " + std::to_string(damage));
}

void ZoneSession::ReportDamage(uint8_t type, int32_t damage)
{
	if (m_state != State::InZone)
		return;
	int16_t no_spell = -1;
	uint8_t hit[0x18] = {};
	memcpy(hit, &m_my_id, 2);
	hit[4] = type;
	memcpy(hit + 6, &no_spell, 2);
	memcpy(hit + 8, &damage, 4);
	Send(ZoneOp::Damage, hit, sizeof(hit), "OP_Damage " + std::to_string(type) + " " + std::to_string(damage));
}

ZoneSession::Event ZoneSession::SendDeath(uint16_t killer, int16_t spell, uint8_t skill, int32_t damage)
{
	uint8_t body[20] = {};
	memcpy(body, &m_my_id, 2);
	memcpy(body + 2, &killer, 2);
	body[6] = m_profile.level;
	memcpy(body + 8, &spell, 2);
	body[10] = skill;
	memcpy(body + 12, &damage, 4);
	body[16] = 1;
	if (m_state == State::InZone)
		Send(ZoneOp::Death, body, sizeof(body), "OP_Death (ours)");
	Event died(Event::Type::Died);
	died.cast.target = m_my_id;
	died.cast.caster = killer;
	died.cast.spell = spell;
	died.cast.type = skill;
	died.cast.damage = damage;
	died.text = m_self.DisplayName();
	return died;
}

void ZoneSession::SafeFallSuccess()
{
	if (m_state == State::InZone)
		Send(ZoneOp::SafeFallSuccess, nullptr, 0, "OP_SafeFallSuccess");
}

void ZoneSession::SafePoint(uint16_t id, float y, float x, float z)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[16] = {};
	std::memcpy(body, &id, 2);
	std::memcpy(body + 4, &y, 4);
	std::memcpy(body + 8, &x, 4);
	std::memcpy(body + 12, &z, 4);
	Send(ZoneOp::SafePoint, body, sizeof(body), "OP_SafePoint");
}

void ZoneSession::TargetGroupBuff(uint32_t value)
{
	if (m_state == State::InZone)
		Send(ZoneOp::TargetGroupBuff, &value, sizeof(value), "OP_TGB " + std::to_string(value));
}

void ZoneSession::Split(int32_t platinum, int32_t gold, int32_t silver, int32_t copper)
{
	if (m_state != State::InZone)
		return;
	m_profile.platinum -= platinum;
	m_profile.gold -= gold;
	m_profile.silver -= silver;
	m_profile.copper -= copper;
	int32_t body[4] = {platinum, gold, silver, copper};
	Send(ZoneOp::Split, body, sizeof(body),
		"OP_Split " + std::to_string(platinum) + " " + std::to_string(gold) + " " + std::to_string(silver) + " " +
			std::to_string(copper));
}

void ZoneSession::YellForHelp()
{
	if (m_state == State::InZone)
		Send(ZoneOp::YellForHelp, nullptr, 0, "OP_YellForHelp");
}

void ZoneSession::RezzRequest(uint16_t corpse, float y, float x, float z, int32_t value, int16_t spell,
	const std::string &corpse_name)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[228] = {};
	memcpy(body, &corpse, 2);
	memcpy(body + 4, &m_profile.zone_id, 4); // EQ_Character's ZoneId
	memcpy(body + 8, &y, 4);
	memcpy(body + 12, &x, 4);
	memcpy(body + 16, &z, 4);
	memcpy(body + 20, &value, 4);
	memcpy(body + 92, m_profile.name.c_str(), std::min<size_t>(m_profile.name.size(), 63)); // rezzer_name
	memcpy(body + 156, &spell, 2);
	memcpy(body + 158, corpse_name.c_str(), std::min<size_t>(corpse_name.size(), 63));
	Send(ZoneOp::RezzRequest, body, sizeof(body), "OP_RezzRequest " + corpse_name);
}

void ZoneSession::PreserveCorpse(uint16_t corpse)
{
	if (m_state != State::InZone)
		return;
	Send(ZoneOp::PreserveCorpse, &corpse, 2, "MSG_PRESERVE_CORPSE " + std::to_string(corpse));
}

void ZoneSession::MoveLog()
{
	if (m_state == State::InZone)
		Send(ZoneOp::MoveLog, nullptr, 0, "OP_MoveLog");
}

void ZoneSession::Surname(const std::string &surname)
{
	// CConfirmationDialog::ProcessYes's 10.
	uint8_t body[100] = {};
	std::memcpy(body, m_profile.name.data(), std::min<size_t>(m_profile.name.size(), 63));
	std::memcpy(body + 68, surname.data(), std::min<size_t>(surname.size(), 31));
	if (m_state == State::InZone)
		Send(ZoneOp::Surname, body, sizeof(body), "OP_Surname " + surname);
}

void ZoneSession::Discipline(int32_t id)
{
	if (m_state == State::InZone)
		Send(ZoneOp::Discipline, &id, sizeof(id), "OP_Discipline " + std::to_string(id));
}

bool ZoneSession::SendBug(const std::vector<uint8_t> &body)
{
	return m_state == State::InZone && Send(ZoneOp::Bug, body.data(), body.size(), "OP_Bug");
}

bool ZoneSession::SendFeedback(const std::vector<uint8_t> &body)
{
	return m_state == State::InZone && Send(ZoneOp::Feedback, body.data(), body.size(), "OP_Feedback");
}

bool ZoneSession::Petition(const std::string &text)
{
	return m_state == State::InZone && Send(ZoneOp::Petition, text.c_str(), text.size() + 1, "OP_Petition");
}

bool ZoneSession::Report(const std::string &text)
{
	return m_state == State::InZone && Send(ZoneOp::Report, text.c_str(), text.size() + 1, "OP_Report");
}

void ZoneSession::Shield(uint16_t id)
{
	if (m_state == State::InZone)
		Send(ZoneOp::Shielding, &id, sizeof(id), "OP_Shielding " + std::to_string(id));
}

void ZoneSession::Keys()
{
	// /keys (@004f8ec7): DAT_0060c99c's four bytes.
	static const uint8_t body[4] = {'K', 'E', 'Y', 0};
	if (m_state == State::InZone)
		Send(ZoneOp::Key, body, sizeof(body), "OP_Key");
}

void ZoneSession::FaceChange(const uint8_t (&body)[7])
{
	if (m_state == State::InZone)
		Send(ZoneOp::FaceChange, body, sizeof(body), "OP_FaceChange");
}

void ZoneSession::Consent(const std::string &name)
{
	if (m_state == State::InZone)
		Send(ZoneOp::Consent, name.c_str(), name.size() + 1, "OP_Consent " + name);
}

void ZoneSession::RequestDuel(uint16_t target, bool accept)
{
	if (m_state != State::InZone)
		return;
	const uint16_t body[2] = {target, m_my_id};
	Send(ZoneOp::RequestDuel, body, sizeof(body), "OP_RequestDuel " + std::to_string(target));
	if (accept)
		Send(ZoneOp::DuelAccept, body, sizeof(body), "OP_DuelAccept " + std::to_string(target));
}

void ZoneSession::DuelResponse(uint16_t to, uint8_t type)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[6] = {};
	std::memcpy(body, &to, 2);
	std::memcpy(body + 2, &m_my_id, 2);
	body[4] = type;
	Send(ZoneOp::DuelResponse, body, sizeof(body), "OP_DuelResponse " + std::to_string(to) + " " + std::to_string(type));
}

void ZoneSession::DuelWon(uint16_t loser)
{
	if (m_state != State::InZone)
		return;
	const uint16_t body[2] = {loser, m_my_id};
	Send(ZoneOp::DuelWon, body, sizeof(body), "OP_DuelWon " + std::to_string(loser));
}

bool ZoneSession::SendTrader(const std::vector<uint8_t> &body, const std::string &what)
{
	return m_state == State::InZone && Send(ZoneOp::Trader, body.data(), body.size(), "OP_Trader " + what);
}

bool ZoneSession::SendBazaarSearch(const std::vector<uint8_t> &body, const std::string &what)
{
	return m_state == State::InZone && Send(ZoneOp::BazaarSearch, body.data(), body.size(), "OP_BazaarSearch " + what);
}

bool ZoneSession::TraderShop(uint16_t trader)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[16] = {};
	memcpy(body, &trader, 2);
	return Send(ZoneOp::TraderShop, body, sizeof(body), "OP_TraderShop " + std::to_string(trader));
}

bool ZoneSession::TraderBuy(uint16_t trader, int32_t item, int32_t price, uint16_t quantity, uint16_t slot)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[80] = {};
	memcpy(body + 2, &trader, 2);
	memcpy(body + 4, &item, 4);
	memcpy(body + 8, &price, 4);
	memcpy(body + 12, &quantity, 2);
	memcpy(body + 14, &slot, 2);
	return Send(ZoneOp::TraderBuy, body, sizeof(body),
		"OP_TraderBuy " + std::to_string(trader) + " slot " + std::to_string(slot) + " x" + std::to_string(quantity));
}

bool ZoneSession::RequestItem(uint16_t id, const std::string &name)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[66] = {};
	memcpy(body, &id, 2);
	memcpy(body + 2, name.c_str(), std::min<size_t>(name.size(), 63));
	return Send(ZoneOp::ItemLinkResponse, body, sizeof(body), "OP_ItemLinkResponse " + std::to_string(id) + " " + name);
}

std::string CorpseName(const std::string &name, bool player, uint16_t corpse_id)
{
	// EQPlayer::IDied (@0050b637): a player (Type 0, deity not 20000) "%s's corpse%u", anyone else
	// MakeNPCCorpseName (@004ef4be): the name cut to leave room for "'s_corpse%u" in its 64 bytes,
	// then each of its last three characters, in turn, ends it there if it's a digit.
	if (player)
		return (name + "'s corpse" + std::to_string(corpse_id)).substr(0, 63);
	std::string suffix = "'s_corpse" + std::to_string(corpse_id);
	std::string out = name.substr(0, 64 - (suffix.size() + 1));
	size_t len = out.size();
	if (len > 2)
		for (size_t i = len - 3; i < len; ++i)
			if (i < out.size() && std::isdigit(static_cast<unsigned char>(out[i])))
				out.resize(i);
	return out + suffix;
}

void ZoneSession::BecomeCorpse(uint16_t id, uint16_t corpse_id)
{
	if (id != 0 && id == m_my_id) {
		// IDied of pinstLocalPlayer: named as its corpse too, until the next zone's spawn record.
		if (m_self_corpse)
			return;
		m_self_corpse = true;
		m_self.name = CorpseName(m_self.name, m_profile.deity != 20000, corpse_id);
		return;
	}
	auto it = m_spawns.find(id);
	if (it == m_spawns.end() || it->second.npc >= 2)
		return; // EQPlayer::IDied: only a spawn that isn't a corpse already (Type under 2)
	ZoneSpawn &s = it->second;
	s.name = CorpseName(s.name, s.npc == 0 && s.deity != 20000, corpse_id);
	s.npc = 2;
	s.speed = s.heading_speed = s.dx = s.dy = s.dz = 0;
}

void ZoneSession::SetSpawnHp(uint16_t id, int16_t hp)
{
	if (auto it = m_spawns.find(id); it != m_spawns.end())
		it->second.hp = hp;
}

void ZoneSession::RezzAnswer(const std::vector<uint8_t> &request, bool yes)
{
	// CConfirmationDialog::ProcessYes and ProcessNo, category 2: the request kept, action @224.
	if (m_state != State::InZone || request.size() < 228)
		return;
	std::vector<uint8_t> body(request.begin(), request.begin() + 228);
	uint32_t action = yes ? 1 : 0;
	memcpy(&body[224], &action, 4);
	Send(ZoneOp::RezzAnswer, body.data(), body.size(), yes ? "OP_RezzAnswer (yes)" : "OP_RezzAnswer (no)");
}

void ZoneSession::AcceptPvp()
{
	if (m_state == State::InZone)
		Send(ZoneOp::QuestPkill, nullptr, 0, "MSG_QUEST_PKILL");
}

void ZoneSession::SacrificeAnswer(bool yes)
{
	// Category 0x14: {0, our spawn id, 1 or 0}.
	if (m_state != State::InZone)
		return;
	uint32_t body[3] = {0, m_my_id, yes ? 1u : 0u};
	Send(ZoneOp::Sacrifice, body, sizeof(body), yes ? "OP_Sacrifice (yes)" : "OP_Sacrifice (no)");
}

void ZoneSession::TranslocateAnswer(bool yes)
{
	// Category 0x19: complete @88 is all the zone reads (eqgame sends the rest from its stack).
	if (m_state != State::InZone)
		return;
	uint8_t body[92] = {};
	int32_t complete = yes ? 1 : -1;
	memcpy(body + 88, &complete, 4);
	Send(ZoneOp::Translocate, body, sizeof(body), yes ? "OP_Translocate (yes)" : "OP_Translocate (no)");
}

void ZoneSession::Summon(const std::string &name, float y, float x, float z)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[152] = {};
	memcpy(body, name.c_str(), std::min<size_t>(name.size(), 63));
	memcpy(body + 64, m_profile.name.c_str(), std::min<size_t>(m_profile.name.size(), 63));
	uint32_t zone = m_profile.zone_id;
	int32_t where[3] = {static_cast<int32_t>(y), static_cast<int32_t>(x), static_cast<int32_t>(z)}; // __ftol
	memcpy(body + 132, &zone, 4);
	memcpy(body + 136, where, sizeof(where));
	Send(ZoneOp::GMSummon, body, sizeof(body), "OP_GMSummon " + name);
}

void ZoneSession::LogoutNow()
{
	// As a camp whose timer has run (started at 1, steady_clock's far past): the next Pump sends
	// OP_Logout (a replay's is over at once).
	if (m_state != State::InZone && m_state != State::ZoneRequested)
		return;
	m_state = State::Camping;
	m_camp_started_ms = 1;
	m_logout_dead = true;
}

void ZoneSession::GuildInvite(const std::string &other, int32_t officer)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[0x88] = {};
	PutString(body, 64, other);
	PutString(body + 64, 64, m_profile.name);
	memcpy(body + 128, &m_profile.guild_id, 2);
	memcpy(body + 132, &officer, 4);
	Send(ZoneOp::GuildInvite, body, sizeof(body), "OP_GuildInvite " + other + " " + std::to_string(officer));
}

void ZoneSession::GuildInviteAnswer(const std::string &inviter, uint32_t response, int16_t guild)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[0x88] = {};
	PutString(body, 64, inviter);
	PutString(body + 64, 64, m_profile.name);
	memcpy(body + 128, &response, 4);
	memcpy(body + 132, &guild, 2);
	Send(ZoneOp::GuildInviteAccept, body, sizeof(body),
		"OP_GuildInviteAccept " + inviter + " " + std::to_string(response) + " " + std::to_string(guild));
}

void ZoneSession::GuildRemove(const std::string &other)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[0x88] = {};
	PutString(body, 64, other);
	PutString(body + 64, 64, m_profile.name);
	memcpy(body + 128, &m_profile.guild_id, 2);
	uint32_t rank = m_profile.guild_rank;
	memcpy(body + 132, &rank, 4);
	Send(ZoneOp::GuildRemove, body, sizeof(body), "OP_GuildRemove " + other);
}

void ZoneSession::GuildDelete()
{
	if (m_state == State::InZone)
		Send(ZoneOp::GuildDelete, &m_profile.guild_id, 2, "OP_GuildDelete " + std::to_string(m_profile.guild_id));
}

void ZoneSession::GuildLeader(const std::string &name)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[64] = {};
	PutString(body, sizeof(body), name);
	Send(ZoneOp::GuildLeader, body, sizeof(body), "OP_GuildLeader " + name);
}

void ZoneSession::GuildWar(const std::string &other, int32_t days)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[0x8c] = {};
	PutString(body, 64, other);
	PutString(body + 64, 64, m_profile.name);
	int32_t fields[3] = {m_profile.guild_id, days, 1};
	memcpy(body + 128, fields, sizeof(fields));
	Send(ZoneOp::GuildWar, body, sizeof(body), "OP_GuildWar " + other + " " + std::to_string(days));
}

void ZoneSession::GuildPeace(const std::string &other)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[0x8c] = {};
	PutString(body, 64, other);
	PutString(body + 64, 64, m_profile.name);
	int32_t fields[3] = {m_profile.guild_id, 0, 1};
	memcpy(body + 128, fields, sizeof(fields));
	Send(ZoneOp::GuildPeace, body, sizeof(body), "OP_GuildPeace " + other);
}

void ZoneSession::GuildWarAnswer(bool peace, const std::string &asker, const std::string &us, int32_t guild, int32_t days,
	int32_t answer)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[0x8c] = {};
	PutString(body, 64, asker);
	PutString(body + 64, 64, us);
	int32_t fields[3] = {guild, days, answer};
	memcpy(body + 128, fields, sizeof(fields));
	Send(peace ? ZoneOp::GuildPeaceAnswer : ZoneOp::GuildWarAnswer, body, sizeof(body),
		std::string(peace ? "OP_GuildPeaceAnswer " : "OP_GuildWarAnswer ") + asker + " " + std::to_string(answer));
}

void ZoneSession::SetGuildMOTD(const std::string &motd)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[0x244] = {};
	PutString(body, 64, m_self.name);
	int32_t guild = m_self.guild_id;
	memcpy(body + 64, &guild, 4);
	PutString(body + 68, 512, motd);
	Send(ZoneOp::SetGuildMOTD, body, sizeof(body), "OP_SetGuildMOTD " + motd);
}

void ZoneSession::RequestGuild(int16_t guild)
{
	if (m_state == State::Idle || m_state == State::LoggedOut || m_state == State::Failed)
		return;
	int32_t id = guild;
	Send(ZoneOp::GetGuildsList, &id, sizeof(id), "OP_GetGuildsList " + std::to_string(guild));
	Log("[zone]    Requesting guild record for guild number " + std::to_string(guild) + ".");
}

bool ZoneSession::MissingGuild(const ZoneSpawn &spawn) const
{
	// A player with a guild FindGuildIndex doesn't find (any under 0 but -1 among them).
	return spawn.npc == 0 && spawn.guild_id != -1 && (spawn.guild_id < 0 || !m_guilds.count(spawn.guild_id));
}

std::string ZoneSession::GuildName(int16_t guild) const
{
	auto it = m_guilds.find(guild);
	return it != m_guilds.end() && !it->second.empty() ? it->second : std::string("Unknown Guild");
}

std::string ZoneSession::GuildSlotName(int16_t guild) const
{
	auto it = m_guilds.find(guild);
	return it != m_guilds.end() ? it->second : std::string();
}

void ZoneSession::SetAnonymous(uint8_t anon)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[8] = {};
	uint32_t value = anon;
	memcpy(body, &m_my_id, 2);
	memcpy(body + 2, &AppearanceAnonymous, 2);
	memcpy(body + 4, &value, 4);
	Send(ZoneOp::SpawnAppearance, body, sizeof(body), "OP_SpawnAppearance anonymous " + std::to_string(value));
	m_self.anon = anon;
}

void ZoneSession::SendAppearance(uint16_t id, uint16_t type, uint32_t value)
{
	if (m_state != State::InZone)
		return;
	auto it = m_spawns.find(id);
	ZoneSpawn *spawn = id != 0 && id == m_my_id ? &m_self : it != m_spawns.end() ? &it->second : nullptr;
	if (!spawn)
		return;
	if (type == AppearanceInvis)
		spawn->invis = static_cast<uint8_t>(value);
	else if (type == AppearanceAnonymous)
		spawn->anon = static_cast<uint8_t>(value);
	uint8_t body[8] = {};
	memcpy(body, &id, 2);
	memcpy(body + 2, &type, 2);
	memcpy(body + 4, &value, 4);
	Send(ZoneOp::SpawnAppearance, body, sizeof(body),
		"OP_SpawnAppearance " + std::to_string(type) + " of " + std::to_string(id) + ": " + std::to_string(value));
}

bool ZoneSession::SendGm(uint16_t opcode, const void *body, size_t size, const std::string &what)
{
	return m_state == State::InZone && Send(opcode, body, size, ZoneOpcodeName(opcode) + (what.empty() ? "" : " " + what));
}

bool ZoneSession::Consider(uint16_t id, bool corpse)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[24] = {};
	memcpy(body, &m_my_id, 2);
	memcpy(body + 2, &id, 2);
	return Send(corpse ? ZoneOp::ConsiderCorpse : ZoneOp::Consider, body, sizeof(body),
		std::string(corpse ? "OP_ConsiderCorpse " : "OP_Consider ") + std::to_string(id));
}

bool ZoneSession::Assist(uint16_t id)
{
	if (m_state != State::InZone)
		return false;
	return Send(ZoneOp::Assist, &id, sizeof(id), "OP_Assist " + std::to_string(id));
}

bool ZoneSession::PetCommand(uint32_t command, uint16_t target)
{
	if (m_state != State::InZone)
		return false;
	uint8_t body[8] = {};
	memcpy(body, &command, 4);
	memcpy(body + 4, &target, 2);
	return Send(ZoneOp::PetCommands, body, sizeof(body),
		"OP_PetCommands " + std::to_string(command) + " " + std::to_string(target));
}

void ZoneSession::SetSteeredMovement(uint16_t id, const ZoneMovement &movement)
{
	if (id != m_steered_id) {
		m_steered_id = id;
		m_steered_heading = movement.heading;
		m_steered_speed = movement.speed;
		m_steered_dirty = id != 0;
		m_steered_tick_ms = NowMs();
	}
	if (!id)
		return;
	m_steered = movement;
	// ProcessControls: on pinstCharSpawn when it isn't us.
	if (std::fabs(movement.heading - m_steered_heading) >= 2) {
		m_steered_dirty = true;
		m_steered_heading = movement.heading;
	}
	if (std::fabs(movement.speed - m_steered_speed) >= 0.2f) {
		m_steered_dirty = true;
		m_steered_speed = movement.speed;
	}
}

void ZoneSession::SendSteered(uint64_t now_ms)
{
	if (!m_steered_id)
		return;
	// DoPassageOfTime flags it every second; DoMainLoop sends it 300 ms after the last.
	if (now_ms - m_steered_tick_ms >= 1000) {
		m_steered_tick_ms = now_ms;
		m_steered_dirty = true;
	}
	if (!m_steered_dirty || now_ms - m_steered_sent_ms <= 300)
		return;
	const ZoneMovement &m = m_steered;
	uint8_t update[15] = {};
	memcpy(update, &m_steered_id, 2);
	update[2] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(m.speed, -12.8f, 12.7f) * 10));
	float heading = std::fmod(m.heading, 512.0f);
	if (heading < 0)
		heading += 512;
	update[3] = static_cast<uint8_t>(static_cast<int>(heading * 0.5f) & 0xff);
	update[4] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(m.heading_speed, -128.0f, 127.0f)));
	int16_t y = static_cast<int16_t>(m.y), x = static_cast<int16_t>(m.x), z = static_cast<int16_t>(m.z * 10);
	memcpy(update + 5, &y, 2);
	memcpy(update + 7, &x, 2);
	memcpy(update + 9, &z, 2);
	int32_t dy = static_cast<int32_t>(std::clamp(m.dy, -64.0f, 63.0f) * 16);
	int32_t dx = static_cast<int32_t>(std::clamp(m.dx, -32.0f, 31.0f) * 16);
	int32_t dz = static_cast<int32_t>(std::clamp(m.dz, -64.0f, 63.0f) * 16);
	uint32_t deltas = (static_cast<uint32_t>(dx) & 0x3ff) << 22 | (static_cast<uint32_t>(dz) & 0x7ff) << 11 |
	                  (static_cast<uint32_t>(dy) & 0x7ff);
	memcpy(update + 11, &deltas, 4);
	Send(ZoneOp::ClientUpdate, update, sizeof(update), m_verbose ? "OP_ClientUpdate (steered)" : "");
	m_steered_dirty = false;
	m_steered_sent_ms = now_ms;
}

void ZoneSession::BoardBoat(const std::string &name)
{
	if (m_state != State::InZone)
		return;
	// DoPassageOfTime sends strlen + 4 bytes of the name (the zone takes 8 to 32).
	std::vector<uint8_t> body(std::min<size_t>(name.size() + 4, 32), 0);
	memcpy(body.data(), name.data(), std::min(name.size(), body.size() - 1));
	Send(ZoneOp::BoardBoat, body.data(), body.size(), "OP_BoardBoat " + name);
}

void ZoneSession::LeaveBoat()
{
	if (m_state != State::InZone)
		return;
	Send(ZoneOp::LeaveBoat, nullptr, 0, "OP_LeaveBoat");
}

void ZoneSession::ControlBoat(uint16_t boat, bool take)
{
	if (m_state != State::InZone)
		return;
	uint8_t body[4] = {};
	memcpy(body, &boat, 2);
	body[2] = take ? 1 : 0;
	Send(ZoneOp::ControlBoat, body, sizeof(body), std::string("OP_ControlBoat ") + (take ? "take " : "let go ") + std::to_string(boat));
}

void ZoneSession::LocateVehicle(const std::string &name)
{
	if (m_state != State::InZone)
		return;
	std::vector<uint8_t> body(name.begin(), name.end());
	body.push_back(0);
	Send(ZoneOp::LocateVehicle, body.data(), body.size(), "MSG_LOCATE_VEHICLE " + name);
}

void ZoneSession::SendMovement(uint64_t now_ms)
{
	// DoPassageOfTime flags an update every second.
	if (now_ms - m_last_tick_ms >= 1000) {
		m_last_tick_ms = now_ms;
		m_movement_dirty = true;
	}
	// DoMainLoop without control of ourselves (StunnedState over 2, or stance 102): only frozen,
	// and not by 0x40be, every 300 ms, whatever the last ones were.
	if (m_update_mode == UpdateMode::None)
		return;
	const bool frozen = m_update_mode == UpdateMode::Frozen;
	if (!m_movement_dirty || now_ms - m_last_update_ms <= (frozen ? 300u : 150u))
		return;

	// pack_physics: SpawnPositionUpdate_Struct after the spawn id.
	const ZoneMovement &m = m_movement;
	uint8_t body[13] = {};
	body[0] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(m.speed, -12.8f, 12.7f) * 10));
	float heading = std::fmod(m.heading, 512.0f);
	if (heading < 0)
		heading += 512;
	body[1] = static_cast<uint8_t>(static_cast<int>(heading * 0.5f) & 0xff);
	body[2] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(m.heading_speed, -128.0f, 127.0f)));
	int16_t y = static_cast<int16_t>(m.y), x = static_cast<int16_t>(m.x), z = static_cast<int16_t>(m.z * 10);
	memcpy(body + 3, &y, 2);
	memcpy(body + 5, &x, 2);
	memcpy(body + 7, &z, 2);
	int32_t dy = static_cast<int32_t>(std::clamp(m.dy, -64.0f, 63.0f) * 16);
	int32_t dx = static_cast<int32_t>(std::clamp(m.dx, -32.0f, 31.0f) * 16);
	int32_t dz = static_cast<int32_t>(std::clamp(m.dz, -64.0f, 63.0f) * 16);
	uint32_t deltas = (static_cast<uint32_t>(dx) & 0x3ff) << 22 | (static_cast<uint32_t>(dz) & 0x7ff) << 11 |
	                  (static_cast<uint32_t>(dy) & 0x7ff);
	memcpy(body + 9, &deltas, 4);

	// The same update goes out at most 6 times in a row (ActorInfo's IsMovingTimer).
	if (frozen) {
		// pack_physics and send, IsMovingTimer left alone.
	}
	else if (memcmp(body, m_last_update, sizeof(body)) == 0) {
		if (++m_identical_updates >= 7) {
			m_identical_updates = 7;
			return;
		}
	}
	else {
		m_identical_updates = 0;
		memcpy(m_last_update, body, sizeof(body));
	}
	uint8_t update[15];
	memcpy(update, &m_my_id, 2);
	memcpy(update + 2, body, sizeof(body));
	if (Send(ZoneOp::ClientUpdate, update, sizeof(update), m_verbose ? "OP_ClientUpdate" : ""))
		RecordSent(update);
	m_movement_dirty = false;
	m_last_update_ms = now_ms;
}

bool ZoneSession::Camp()
{
	if (m_state != State::InZone || m_camp_started_ms != 0)
		return false;
	m_camp_started_ms = NowMs();
	m_logout_dead = false;
	if (m_camp_to != 0)
		return Send(ZoneOp::Camp, &m_camp_to, 4, "OP_Camp " + std::to_string(m_camp_to));
	return Send(ZoneOp::Camp, nullptr, 0, "OP_Camp");
}

void ZoneSession::CancelCamp()
{
	// CampingInProgress back to 0; nothing is sent (EQMacEmu ends its own camp when we stand).
	if (m_state == State::InZone)
		m_camp_started_ms = 0;
	m_camp_to = 0;
}

bool ZoneSession::NetworkStats(RdpStats &out) const
{
	return m_session && m_session->Stats(out);
}

bool ZoneSession::GameTime(int &hour, float &minute) const
{
	if (!m_time_received_ms)
		return false;
	double seconds = ((m_time_hour - 1) * 60.0 + m_time_minute) * 60.0 + (NowMs() - m_time_received_ms) * 0.02;
	seconds = std::fmod(seconds, 86400.0);
	if (seconds < 0)
		seconds += 86400;
	hour = static_cast<int>(seconds / 3600) + 1;
	minute = static_cast<float>(std::fmod(seconds, 3600.0) / 60);
	return true;
}

bool ZoneSession::GameDate(int &hour, int &minute, int &day, int &month, int &year) const
{
	// EQWorldData::AdvanceTime: the time since OP_TimeOfDay at 20 game seconds a second, into
	// years (12 months), months (28 days), days, hours and minutes, each added to what the zone sent
	// and carried over.
	if (!m_time_received_ms)
		return false;
	uint64_t game = (NowMs() - m_time_received_ms) / 50; // game seconds
	int years = static_cast<int>(game / 29030400);
	game %= 29030400;
	int months = static_cast<int>(game / 2419200);
	game %= 2419200;
	int days = static_cast<int>(game / 86400);
	game %= 86400;
	int hours = static_cast<int>(game / 3600);
	minute = static_cast<int>(game % 3600 / 60) + m_time_minute;
	for (; minute > 59; minute -= 60)
		++hours;
	hour = m_time_hour + hours - 1;
	for (; hour > 23; hour -= 24)
		++days;
	++hour;
	day = m_time_day + days - 1;
	for (; day > 27; day -= 28)
		++months;
	++day;
	month = m_time_month + months;
	for (; month > 12; month -= 12)
		++years;
	year = m_time_year + years;
	if (year > 9999)
		year = 0;
	return true;
}

uint32_t ZoneSession::MinutesPlayed() const
{
	return m_profile.minutes_played + (m_profile_ms ? static_cast<uint32_t>((NowMs() - m_profile_ms) / 60000) : 0);
}

uint64_t ZoneSession::CampRemainingMs() const
{
	if (m_camp_started_ms == 0)
		return 0;
	uint64_t elapsed = NowMs() - m_camp_started_ms;
	return elapsed >= CampMs ? 0 : CampMs - elapsed;
}

void ZoneSession::Close()
{
	if (m_session)
		m_session->Close();
	m_session.reset();
	m_recorder.reset();
	m_replay.reset();
	if (m_state != State::LoggedOut && m_state != State::Failed)
		m_state = State::Idle;
}

bool ZoneSession::ApplyIllusion(const std::vector<uint8_t> &data)
{
	// EQPlayer::do_change_form: a race of -1, a gender of 0xff, a helm or face of -1 keep theirs;
	// the texture is always taken. Not for races 142 and 143: the hair and beard all 0xff take the
	// face's defaults (SetDefaultFacialFeaturesByFace(-1, 1, 0)), else all four are taken. A size
	// of 0 keeps it, -1 is the race's default (Height -1, SetHeights).
	if (data.size() < 20)
		return false;
	uint16_t id = Read<uint16_t>(data, 0);
	auto change = [&](ZoneSpawn &spawn) {
		int16_t race = Read<int16_t>(data, 2);
		if (race != -1)
			spawn.race = static_cast<uint16_t>(race);
		if (data[4] != 0xff)
			spawn.gender = data[4];
		spawn.body_texture = data[5];
		if (static_cast<int8_t>(data[6]) != -1)
			spawn.helm = data[6];
		int16_t face = Read<int16_t>(data, 8);
		if (face != -1)
			spawn.face = static_cast<uint8_t>(face);
		if (race != 142 && race != 143) {
			spawn.default_features = data[10] == 0xff && data[11] == 0xff && data[12] == 0xff && data[13] == 0xff;
			if (spawn.default_features)
				spawn.hair_style = spawn.hair_color = spawn.beard = spawn.beard_color = 0xff;
			else {
				spawn.hair_style = data[10];
				spawn.hair_color = data[11];
				spawn.beard = data[12];
				spawn.beard_color = data[13];
			}
		}
		int32_t size = Read<int32_t>(data, 16);
		if (size == -1)
			spawn.size = 0;
		else if (size != 0)
			spawn.size = static_cast<float>(size);
		if (spawn.race == 20 && m_profile.zone_id == 163)
			SetToRandomRace(spawn);
		++spawn.look_serial;
	};
	auto it = m_spawns.find(id);
	bool mine = m_my_id != 0 && id == m_my_id;
	if (it != m_spawns.end())
		change(it->second);
	if (mine)
		change(m_self);
	return it != m_spawns.end() || mine;
}

void ZoneSession::HandlePacket(uint16_t opcode, std::vector<uint8_t> &data, std::vector<Event> &events)
{
	switch (opcode) {
	case ZoneOp::PlayerProfile: {
		if (!ZoneCrypto::Unpack(data, true) || data.size() < ProfileSize) {
			Fail(events, "couldn't decrypt the player profile");
			return;
		}
		m_profile_bytes.assign(data.begin(), data.begin() + ProfileSize);
		ZoneProfile &p = m_profile;
		p.name = CString(data, 6, 64);
		p.last_name = CString(data, 70, 66);
		p.gender = data[140];
		p.race = Read<uint16_t>(data, 142);
		p.class_id = Read<uint16_t>(data, 144);
		p.level = data[148];
		p.exp = Read<uint32_t>(data, 152);
		p.practice_points = Read<int16_t>(data, 156);
		p.highest_level = data[4964];
		p.expansions = Read<uint32_t>(data, 3392);
		p.mana = Read<int16_t>(data, 158);
		p.cur_hp = Read<int16_t>(data, 160);
		p.str = Read<int16_t>(data, 164);
		p.sta = Read<int16_t>(data, 166);
		p.cha = Read<int16_t>(data, 168);
		p.dex = Read<int16_t>(data, 170);
		p.int_ = Read<int16_t>(data, 172);
		p.agi = Read<int16_t>(data, 174);
		p.wis = Read<int16_t>(data, 176);
		p.fatigue = Read<int8_t>(data, 4962);
		for (int i = 0; i < 32; ++i)
			p.languages[i] = Read<uint8_t>(data, 284 + i);
		p.y = Read<float>(data, 2904);
		p.x = Read<float>(data, 2908);
		p.z = Read<float>(data, 2912);
		p.heading = Read<float>(data, 2916);
		p.platinum = Read<int32_t>(data, 2924);
		p.gold = Read<int32_t>(data, 2928);
		p.silver = Read<int32_t>(data, 2932);
		p.copper = Read<int32_t>(data, 2936);
		p.bank_platinum = Read<int32_t>(data, 2940);
		p.bank_gold = Read<int32_t>(data, 2944);
		p.bank_silver = Read<int32_t>(data, 2948);
		p.bank_copper = Read<int32_t>(data, 2952);
		p.cursor_platinum = Read<int32_t>(data, 2956);
		p.cursor_gold = Read<int32_t>(data, 2960);
		p.cursor_silver = Read<int32_t>(data, 2964);
		p.cursor_copper = Read<int32_t>(data, 2968);
		p.zone_id = Read<uint32_t>(data, 3444);
		p.autosplit = Read<uint8_t>(data, 3348) != 0;
		p.become_npc = data[3352] != 0;
		p.attack_block = Read<int32_t>(data, 3332);
		p.last_modulated = Read<uint32_t>(data, 6720);
		{
			const char *boat = reinterpret_cast<const char *>(data.data() + 3256);
			p.boat.assign(boat, strnlen(boat, 32));
		}
		p.bind_zone = Read<uint32_t>(data, 3784); // bind_point_zone[0]
		p.bind_y = Read<float>(data, 3804);       // bind_y[0], bind_x[0], bind_z[0]
		p.bind_x = Read<float>(data, 3824);
		p.bind_z = Read<float>(data, 3844);
		p.deity = Read<uint16_t>(data, 4944);
		p.guild_id = Read<int16_t>(data, 4946);
		p.guild_rank = data[4967];
		p.drunk = Read<int16_t>(data, 4968); // intoxication (and eqbackground, always 0), as eqgame's short
		p.hunger = Read<int32_t>(data, 3416);
		p.thirst = Read<int32_t>(data, 3420);
		p.birthday = Read<uint32_t>(data, 4948);
		p.minutes_played = Read<uint32_t>(data, 4956);
		m_profile_ms = NowMs();
		for (int i = 0; i < 100; ++i)
			p.skills[i] = Read<int16_t>(data, 2988 + i * 2);
		p.air_remaining = Read<int16_t>(data, 5900);
		for (int i = 0; i < 6; ++i)
			p.group_members[i] = CString(data, 5012 + i * 64, 64);
		for (int i = 0; i < ZoneProfile::BookSlots; ++i)
			p.spell_book[i] = Read<int16_t>(data, 1846 + i * 2);
		for (int i = 0; i < ZoneProfile::Gems; ++i)
			p.mem_spells[i] = Read<int16_t>(data, 2870 + i * 2);
		for (int i = 0; i < ZoneProfile::BuffSlots; ++i)
			p.buffs[i] = ReadBuff(data, 616 + i * 10);
		p.aa_unspent = Read<int16_t>(data, 5902);
		p.aa_percentage = Read<int8_t>(data, 5425);
		p.gm = data[4966];
		p.face = data[178];
		p.hair_color = data[5426];
		p.beard_color = data[5427];
		p.eye_color1 = data[5428];
		p.eye_color2 = data[5429];
		p.hair_style = data[5430];
		p.beard = data[5431];
		// EQPlayer::EQPlayer: with Luclin or later (Expansions 0x1c), the 120 aa_array entries, each
		// a word of the id (the low 12 bits; 0 none, past 226 an error) and the rank (the top 4).
		if (p.expansions & 0x1c)
			for (int i = 0; i < 120; ++i) {
				uint16_t entry = Read<uint16_t>(data, 5612 + i * 2);
				int id = entry & 0xfff;
				if (id != 0 && id < 227)
					p.aa_ranks[id] = static_cast<uint8_t>(entry >> 12);
			}
		m_have_profile = true;
		char line[160];
		snprintf(line, sizeof(line), "[zone]    profile: %s level %u, zone %u at (%.1f, %.1f, %.1f), hp %d", p.name.c_str(), p.level,
			p.zone_id, p.x, p.y, p.z, p.cur_hp);
		Log(line);
		events.push_back({Event::Type::Profile});
		break;
	}
	case ZoneOp::ZoneEntry: {
		// ServerZoneEntry_Struct: our own spawn record.
		if (data.size() >= ZoneEntrySize) {
			m_self = ParseZoneEntry(data);
			m_self_corpse = false;
			// EQPlayer::EQPlayer: our own AA title is worked out from our ranks
			// (AltAdvManager::GetAbilityTitle), not taken from the record.
			if (m_have_profile) {
				AltAdv::Character ch{m_profile.class_id, m_profile.level, m_profile.expansions, m_profile.aa_unspent,
					m_profile.aa_ranks};
				m_self.aa_title = static_cast<uint8_t>(AltAdv::Title(ch));
			}
			// msg_eq_netplayer: a player's guild we don't know is asked for.
			if (MissingGuild(m_self))
				RequestGuild(m_self.guild_id);
			char line[160];
			snprintf(line, sizeof(line), "[zone]    our spawn: race %u gender %u face %u size %.2f at (%.1f, %.1f, %.1f) heading %.0f",
				m_self.race, m_self.gender, m_self.face, m_self.size, m_self.x, m_self.y, m_self.z, m_self.heading);
			Log(line);
		}
		m_have_zone_entry = true;
		break;
	}
	case ZoneOp::NewZone: {
		m_info.short_name = CString(data, 64, 32);
		m_info.long_name = CString(data, 96, 278);
		m_info.zone_type = Read<uint8_t>(data, 374);
		m_info.fog_color = (Read<uint8_t>(data, 375) << 16) | (Read<uint8_t>(data, 379) << 8) | Read<uint8_t>(data, 383);
		m_info.fog_start = Read<float>(data, 388);
		m_info.fog_end = Read<float>(data, 404);
		m_info.sky = Read<uint8_t>(data, 474);
		m_info.time_type = Read<uint8_t>(data, 424);
		m_info.gravity = Read<float>(data, 420);
		if (!(m_info.gravity > 0 && m_info.gravity < 10))
			m_info.gravity = 0.4f;
		m_info.min_clip = Read<float>(data, 508);
		m_info.max_clip = Read<float>(data, 512);
		// HandleWorldMessage's fallbacks: no fog means grey fog from 500 to 600, and the clip
		// range is at least 50, out to four times the fog when it's missing or too close.
		if (m_info.fog_start == 0 && m_info.fog_end == 0) {
			m_info.fog_start = 500;
			m_info.fog_end = 600;
			m_info.fog_color = 0xc0c0c0;
		}
		if (m_info.min_clip < 50)
			m_info.min_clip = 50;
		if (m_info.max_clip < 51)
			m_info.max_clip = m_info.fog_end * 4;
		if (m_info.max_clip < m_info.min_clip)
			m_info.max_clip = m_info.min_clip * 4;
		m_info.safe_y = Read<float>(data, 488);
		m_info.safe_x = Read<float>(data, 492);
		m_info.safe_z = Read<float>(data, 496);
		m_info.underworld = Read<float>(data, 504);
		{
			char line[400];
			snprintf(line, sizeof(line), "[zone]    zone: %s (%s), sky %u, fog #%06x %.0f..%.0f, clip %.0f..%.0f", m_info.long_name.c_str(),
				m_info.short_name.c_str(), m_info.sky, m_info.fog_color, m_info.fog_start, m_info.fog_end, m_info.min_clip,
				m_info.max_clip);
			Log(line);
		}
		events.push_back({Event::Type::ZoneInfo});
		{
			// DoMainLoop's msg_eq_netplayer_missingGuilds: the players' guilds not in the list, once
			// each, before OP_ReqClientSpawn.
			bool asked[MaxGuilds] = {};
			auto check = [&](const ZoneSpawn &spawn) {
				if (spawn.npc == 0 && spawn.guild_id >= 0 && spawn.guild_id < MaxGuilds && MissingGuild(spawn))
					asked[spawn.guild_id] = true;
			};
			if (m_have_zone_entry)
				check(m_self);
			for (const auto &[id, spawn] : m_spawns)
				check(spawn);
			for (int guild = 0; guild < MaxGuilds; ++guild)
				if (asked[guild])
					RequestGuild(static_cast<int16_t>(guild));
		}
		Send(ZoneOp::ReqClientSpawn, nullptr, 0, "OP_ReqClientSpawn");
		break;
	}
	case ZoneOp::ZoneSpawns: {
		// Bulk spawns and single new spawns (OP_NewSpawn is encoded as this) are deflated + encrypted.
		if (!ZoneCrypto::Unpack(data, false)) {
			Log("[zone]    couldn't decrypt OP_ZoneSpawns");
			break;
		}
		size_t count = data.size() / SpawnSize;
		for (size_t i = 0; i < count; ++i) {
			ZoneSpawn spawn = ParseSpawn(data, i * SpawnSize);
			spawn.updated_ms = NowMs();
			spawn.created = ++m_spawns_made;
			if (spawn.race == 20 && m_profile.zone_id == 163)
				SetToRandomRace(spawn);
			if (MissingGuild(spawn)) // msg_eq_netplayer
				RequestGuild(spawn.guild_id);
			m_spawns[spawn.id] = spawn;
			// EQPlayer::EQPlayer: our pet (not a temporary one) is our ActorInfo's PetID.
			if (!spawn.temporary_pet && m_my_id != 0 && spawn.pet_owner == m_my_id)
				m_self.pet_id = spawn.id;
			Event e;
			e.type = Event::Type::SpawnAdded;
			e.id = spawn.id;
			events.push_back(e);
		}
		if (count > 1) {
			char line[64];
			snprintf(line, sizeof(line), "[zone]    %zu spawns", count);
			Log(line);
		}
		break;
	}
	case ZoneOp::DeleteSpawn: {
		uint16_t id = Read<uint16_t>(data, 0);
		Event e;
		e.type = Event::Type::SpawnRemoved;
		e.id = id;
		if (auto it = m_spawns.find(id); it != m_spawns.end())
			e.text = it->second.name;
		m_spawns.erase(id);
		if (m_self.pet_id == id) // ~EQPlayer: our pet gone
			m_self.pet_id = 0xffff;
		events.push_back(e);
		break;
	}
	case ZoneOp::MobUpdate:
	case ZoneOp::ClientUpdate: {
		// Batched SpawnPositionUpdate_Structs: u32 count, then 15 bytes each.
		uint32_t count = Read<uint32_t>(data, 0);
		uint64_t now = NowMs();
		for (uint32_t i = 0; i < count && 4 + (i + 1) * 15 <= data.size(); ++i) {
			size_t o = 4 + i * 15;
			auto it = m_spawns.find(Read<uint16_t>(data, o));
			if (it == m_spawns.end())
				continue;
			// unpack_physics: the animation byte is the speed * 10, then the heading, its change per tick,
			// the position and the velocities.
			it->second.speed = static_cast<float>(static_cast<int8_t>(data[o + 2])) * 0.1f;
			it->second.heading = data[o + 3] * 2.0f;
			it->second.heading_speed = static_cast<float>(static_cast<int8_t>(data[o + 4]));
			UnpackDeltas(Read<uint32_t>(data, o + 11), it->second.dy, it->second.dz, it->second.dx);
			it->second.updated_ms = now;
			it->second.y = static_cast<float>(Read<int16_t>(data, o + 5));
			it->second.x = static_cast<float>(Read<int16_t>(data, o + 7));
			it->second.z = static_cast<float>(Read<int16_t>(data, o + 9)) / 10.0f;
		}
		events.push_back({Event::Type::SpawnsMoved});
		break;
	}
	case ZoneOp::HPUpdate: {
		// SpawnHPUpdate_Struct: a percentage (of 100) for everyone but us; ours is our hit points
		// less what worn items add, and the total maximum.
		uint16_t id = Read<uint16_t>(data, 0);
		int32_t cur = Read<int32_t>(data, 4), max = Read<int32_t>(data, 8);
		if (id != 0 && id == m_my_id) {
			m_hp = cur;
			m_max_hp = max;
		}
		auto it = m_spawns.find(id);
		if (it != m_spawns.end())
			it->second.hp = static_cast<int16_t>(max > 0 && max != 100 ? cur * 100 / max : cur);
		break;
	}
	case ZoneOp::ManaUpdate:
		// HandleWorldMessage's 0x4219: our mana, whatever spawn it names.
		if (data.size() >= 4)
			m_profile.mana = static_cast<int16_t>(Read<uint16_t>(data, 2));
		break;
	case ZoneOp::DespawnDoor: {
		// HandleWorldMessage's 0x409b: every EQSwitch deleted.
		m_doors.clear();
		events.push_back(Event{Event::Type::DoorsSpawned});
		break;
	}
	case ZoneOp::SilenceSet:
	case ZoneOp::SilenceClear:
		// HandleWorldMessage: strcmp with our name.
		if (CString(data, 0, data.size()) == m_self.name)
			m_silenced = opcode == ZoneOp::SilenceSet;
		break;
	case ZoneOp::HarmlessSet:
	case ZoneOp::HarmlessClear:
		if (CString(data, 0, data.size()) == m_self.name)
			m_harmless = opcode == ZoneOp::HarmlessSet;
		break;
	case ZoneOp::SpellWornOff:
		// t3dParticleSystemDestroyTaggedEmitters (@004e81ef).
		if (data.size() >= 4) {
			Event e(Event::Type::SpellWornOff);
			e.id = Read<uint16_t>(data, 0);
			e.value = Read<uint16_t>(data, 2);
			events.push_back(e);
		}
		break;
	case ZoneOp::SpellActivateParticles:
	case ZoneOp::SpellActivateParticlesArray:
		// DoParticleEffectNew (@004e8208): nothing to see with the files there are (opcodes.h).
		break;
	case ZoneOp::YellForHelp:
		if (data.size() >= 2) {
			Event e(Event::Type::Yelled);
			e.id = Read<uint16_t>(data, 0);
			events.push_back(e);
		}
		break;
	case ZoneOp::CancelSneakHide:
		events.push_back({Event::Type::SneakHideCancelled});
		break;
	case ZoneOp::ControlBoat: {
		// HandleWorldMessage's 0x4126: the boat's helm is ours (1), or not.
		if (data.size() < 3)
			break;
		Event e(Event::Type::BoatControl);
		e.id = Read<uint16_t>(data, 0);
		e.value = data[2];
		Log("[zone]    boat " + std::to_string(e.id) + (e.value ? " steered by us" : " let go"));
		events.push_back(e);
		break;
	}
	case ZoneOp::VehicleReset:
		events.push_back({Event::Type::VehicleReset});
		break;
	case ZoneOp::VehicleFound: {
		if (data.size() < 0x44)
			break;
		Event e(Event::Type::VehicleFound);
		e.text.assign(reinterpret_cast<const char *>(data.data()), strnlen(reinterpret_cast<const char *>(data.data()), 64));
		e.value = static_cast<int32_t>(Read<uint32_t>(data, 0x40));
		Log("[zone]    vehicle " + e.text + " in zone " + std::to_string(e.value));
		events.push_back(e);
		break;
	}
	case ZoneOp::Illusion: {
		// HandleWorldMessage's 0x4091 (@004e33c0): the spawn by its id (1..4999), and
		// EQPlayer::do_change_form. Races 142 and 143 take the nearest zone object's model, which
		// the front end looks for (GetNearestActorTag) before ApplyIllusion; failing, nothing changes.
		if (data.size() < 20)
			break;
		uint16_t id = Read<uint16_t>(data, 0);
		if (id == 0 || id >= 5000 || (m_spawns.find(id) == m_spawns.end() && !(m_my_id != 0 && id == m_my_id)))
			break;
		int16_t race = Read<int16_t>(data, 2);
		Log("[zone]    spawn " + std::to_string(id) + " takes race " + std::to_string(race) + " texture " + std::to_string(data[5]));
		Event e(race == 142 || race == 143 ? Event::Type::IllusionObject : Event::Type::Illusion);
		e.id = id;
		if (e.type == Event::Type::IllusionObject) {
			e.value = race;
			e.data = data;
		}
		else
			ApplyIllusion(data);
		events.push_back(e);
		break;
	}
	case ZoneOp::RequestClientZoneChange: {
		if (data.size() < 24)
			break;
		Event e(Event::Type::Teleport);
		e.teleport.zone = Read<uint32_t>(data, 0);
		e.teleport.y = Read<float>(data, 4);
		e.teleport.x = Read<float>(data, 8);
		e.teleport.z = Read<float>(data, 12);
		e.teleport.heading = Read<float>(data, 16);
		e.teleport.type = Read<uint32_t>(data, 20);
		Log("[zone]    MSG_TELEPORT_PC zone " + std::to_string(e.teleport.zone) + " type " + std::to_string(e.teleport.type));
		events.push_back(e);
		break;
	}
	case ZoneOp::Stun: {
		Event e(Event::Type::Stunned);
		e.value = data.size() >= 4 ? static_cast<int32_t>(Read<uint32_t>(data, 0)) : 0;
		Log("[zone]    stunned for " + std::to_string(e.value) + " ms");
		events.push_back(e);
		break;
	}
	case ZoneOp::ShopEndConfirm:
		events.push_back({Event::Type::MerchantEnded});
		break;
	case ZoneOp::BerserkStart:
	case ZoneOp::BerserkEnd:
		m_berserk = opcode == ZoneOp::BerserkStart;
		break;
	case ZoneOp::DisciplineChange:
		if (data.size() >= 4)
			m_discipline = Read<int32_t>(data, 0);
		break;
	case ZoneOp::Surname:
		if (data.size() >= 100) {
			Event e{Event::Type::SurnameAnswered};
			e.value = Read<int32_t>(data, 64);
			e.text = CString(data, 68, 32);
			events.push_back(e);
		}
		break;
	case ZoneOp::GMLastName:
	case ZoneOp::GMNameChange: {
		// HandleWorldMessage's 0x416e (CDisplay_UpdateNameSprite @004e4651) and 0x40cb: the spawn
		// named first (EQPlayer_get_player, us included), when the u16 at 194 isn't 0, takes the
		// surname or name at 128; ours (pinstPCData's LastName or Name) too. The name over their
		// head follows (drawn from the spawn each frame).
		if (data.size() < 196 || Read<uint16_t>(data, 194) == 0)
			break;
		std::string name = CString(data, 0, 64), value = CString(data, 128, 64);
		if (name.empty())
			break;
		ZoneSpawn *spawn = nullptr;
		for (auto &[id, other] : m_spawns)
			if (SameName(other.name, name)) {
				spawn = &other;
				break;
			}
		if (!spawn && SameName(m_self.name, name))
			spawn = &m_self;
		if (!spawn)
			break;
		bool surname = opcode == ZoneOp::GMLastName;
		std::string ZoneSpawn::*field = surname ? &ZoneSpawn::surname : &ZoneSpawn::name;
		spawn->*field = value;
		if (spawn == &m_self || (m_my_id != 0 && spawn->id == m_my_id)) {
			m_self.*field = value;
			(surname ? m_profile.last_name : m_profile.name) = value;
		}
		break;
	}
	case ZoneOp::CorpsePosition: {
		// CEverQuest_HandleWorldMessage_FloorRelated_ (@004dcdd1): the spawn put there, its speed,
		// turning and velocities stopped (SpawnActor drops it to the floor below).
		if (data.size() < 16)
			break;
		auto it = m_spawns.find(Read<uint16_t>(data, 0));
		if (it == m_spawns.end())
			break;
		ZoneSpawn &corpse = it->second;
		corpse.y = Read<float>(data, 4);
		corpse.x = Read<float>(data, 8);
		corpse.z = Read<float>(data, 12);
		corpse.speed = corpse.heading_speed = 0;
		corpse.dx = corpse.dy = corpse.dz = 0;
		corpse.updated_ms = NowMs();
		events.push_back({Event::Type::SpawnsMoved});
		break;
	}
	case ZoneOp::RequestDuel: // msg_duel: DuelChallenge_Struct's challenger
		if (data.size() >= 4) {
			Event e(Event::Type::DuelRequested);
			e.id = Read<uint16_t>(data, 2);
			events.push_back(e);
		}
		break;
	case ZoneOp::DuelResponse: // HandleWorldMessage's 0x40d0: the sender and the type
		if (data.size() >= 5) {
			Event e(Event::Type::DuelResponded);
			e.id = Read<uint16_t>(data, 2);
			e.value = data[4];
			events.push_back(e);
		}
		break;
	case ZoneOp::BecomeTrader: { // CEverQuest_HandleWorldMessage_UpdateEntityBazaarStatus
		if (data.size() < 8)
			break;
		uint16_t id = Read<uint16_t>(data, 0);
		auto it = m_spawns.find(id);
		ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
		if (!spawn)
			break;
		spawn->trader = static_cast<uint8_t>(Read<uint32_t>(data, 4));
		Event e(Event::Type::TraderChanged);
		e.id = id;
		events.push_back(e);
		break;
	}
	case ZoneOp::Trader:
	case ZoneOp::BazaarSearch: {
		Event e(opcode == ZoneOp::Trader ? Event::Type::TraderMessage : Event::Type::BazaarMessage);
		e.data = data;
		events.push_back(e);
		break;
	}
	case ZoneOp::TraderShop: // CMerchantWnd_Activate2
		if (data.size() >= 16) {
			Event e(Event::Type::TraderShopAnswered);
			e.id = Read<uint16_t>(data, 0);
			e.value = static_cast<int32_t>(Read<uint32_t>(data, 12));
			events.push_back(e);
		}
		break;
	case ZoneOp::TraderBuy: // CMerchantWnd_FinishBuyingItem_processMerchantPurchase: as a merchant's
		if (data.size() >= 16) {
			Event e(Event::Type::MerchantBought);
			e.merchant.npc = Read<uint16_t>(data, 2);
			e.merchant.slot = Read<int16_t>(data, 14);
			e.merchant.quantity = Read<int16_t>(data, 12);
			e.merchant.price = Read<int32_t>(data, 8);
			events.push_back(e);
		}
		break;
	case ZoneOp::ConsentResponse:
		if (data.size() >= 129) {
			Event e(Event::Type::Consented);
			e.text = CString(data, 0, 64);
			e.text2 = CString(data, 64, 64);
			e.value = data[128];
			events.push_back(e);
		}
		break;
	case ZoneOp::RezzRequest:
	case ZoneOp::RezzComplete:
		if (data.size() >= 228) {
			Event e(opcode == ZoneOp::RezzRequest ? Event::Type::RezzRequested : Event::Type::RezzCompleted);
			e.data.assign(data.begin(), data.begin() + 228);
			events.push_back(e);
		}
		break;
	case ZoneOp::QuestPkill:
		events.push_back(Event(Event::Type::PvpAsked));
		break;
	case ZoneOp::Sacrifice:
		if (data.size() >= 12) {
			Event e(Event::Type::SacrificeAsked);
			e.id = static_cast<uint16_t>(Read<uint32_t>(data, 0));
			e.value = static_cast<int32_t>(Read<uint32_t>(data, 4));
			events.push_back(e);
		}
		break;
	case ZoneOp::Translocate:
		if (data.size() >= 92) {
			Event e(Read<int32_t>(data, 88) == 1 ? Event::Type::Translocated : Event::Type::TranslocateAsked);
			e.data.assign(data.begin(), data.begin() + 92);
			events.push_back(e);
		}
		break;
	case ZoneOp::GMKill:
		if (data.size() >= 64) {
			Event e(Event::Type::GMKilled);
			e.text = CString(data, 0, 64);
			events.push_back(e);
		}
		break;
	case ZoneOp::PlaySound:
		if (data.size() >= 4) {
			Event e(Event::Type::SoundPlayed);
			e.id = Read<uint16_t>(data, 0);
			e.value = Read<int16_t>(data, 2);
			events.push_back(e);
		}
		break;
	case ZoneOp::ManaChange: {
		// ManaChange_Struct: {u16 new mana, u16 the spell that used it}. The spell is there in the
		// zone's (SendSpellBarEnable's) 4 bytes; eqgame stops the cast it has without it.
		if (data.size() < 2)
			break;
		m_profile.mana = Read<int16_t>(data, 0);
		Event e(Event::Type::ManaChanged);
		e.value = data.size() == 4 ? Read<int16_t>(data, 2) : -1;
		events.push_back(e);
		break;
	}
	case ZoneOp::Stamina:
		// Stamina_Struct: {i16 food, i16 water, i8 fatigue}.
		if (data.size() >= 5) {
			m_profile.hunger = Read<int16_t>(data, 0);
			m_profile.thirst = Read<int16_t>(data, 2);
			m_profile.fatigue = Read<int8_t>(data, 4);
			m_stamina_fatigue = m_profile.fatigue;
		}
		break;
	case ZoneOp::ExpUpdate:
		m_profile.exp = Read<uint32_t>(data, 0);
		break;
	case ZoneOp::AAExpUpdate:
		// CEverQuest_HandleWorldMessage_AA_update2, then CAAWnd::Update.
		if (data.size() >= 7) {
			m_profile.aa_exp = Read<int32_t>(data, 0);
			m_profile.aa_unspent = Read<int16_t>(data, 4);
			m_profile.aa_percentage = Read<int8_t>(data, 6);
			events.push_back({Event::Type::AltAdvChanged});
		}
		break;
	case ZoneOp::RespondAA:
		// AltAdvManager_UpdateTrainableAbilities: every rank, then CAAWnd::Update.
		if (data.size() >= 227) {
			std::copy(data.begin(), data.begin() + 227, m_profile.aa_ranks);
			events.push_back({Event::Type::AltAdvChanged});
		}
		break;
	case ZoneOp::AAAction:
		// updateAltAdvancementTimers: the ability's last use, moved by how far the zone's clock
		// (its `end`) is from ours; the four elemental forms share a timer, and the two touches.
		if (data.size() >= 12) {
			int32_t begin = Read<int32_t>(data, 0), end = Read<int32_t>(data, 8);
			int16_t id = Read<int16_t>(data, 4);
			int64_t skew = static_cast<int64_t>(std::time(nullptr)) - end;
			if (id > 0 && id < 227) {
				for (int shared : AltAdv::SharedTimer(id))
					m_aa_last_used[shared] = begin + skew;
				Event event{Event::Type::AltAdvChanged};
				event.id = static_cast<uint16_t>(id);
				events.push_back(event);
			}
		}
		break;
	case ZoneOp::LevelUpdate:
		// LevelUpdate_Struct: {u32 level, u32 old level, u32 exp}.
		if (data.size() >= 12) {
			// CEverQuest_HandleWorldMessage_LevelUpdate (@004e06ef): only a level above ours counts
			// (a lower or the same one is dropped whole, its experience too); up from the level
			// before, 5 practices. Our spawn's level goes with it.
			int32_t level = Read<int32_t>(data, 0), old_level = Read<int32_t>(data, 4);
			if (m_profile.level >= level)
				break;
			if (old_level < level)
				m_profile.practice_points = static_cast<int16_t>(m_profile.practice_points + 5);
			m_profile.level = static_cast<uint8_t>(level);
			if (m_profile.highest_level < level) // PCData+0x1360
				m_profile.highest_level = static_cast<uint8_t>(level);
			m_profile.exp = Read<uint32_t>(data, 8);
			m_self.level = m_profile.level;
			Event e{Event::Type::LevelGained};
			e.value = level;
			events.push_back(e);
		}
		break;
	case ZoneOp::DeleteCharge: {
		// HandleWorldMessage's 0x4147 (@004dd106), MoveItem_Struct {slot, -1, -count}: that many off
		// the charges of the item in the slot (in a bag: 30 + its general slot * 10 + the bag's
		// slot, which is our numbering too), gone when it has no more than that. Anything else, or
		// nothing there, says so.
		bool done = false;
		if (data.size() >= 12 && Read<int32_t>(data, 4) == -1 && Read<int32_t>(data, 8) <= -1) {
			auto it = m_items.find(static_cast<int16_t>(Read<int32_t>(data, 0)));
			if (it != m_items.end()) {
				uint8_t count = static_cast<uint8_t>(-Read<int32_t>(data, 8));
				uint8_t have = static_cast<uint8_t>(it->second.charges);
				if (count >= have)
					m_items.erase(it);
				else
					it->second.charges = static_cast<int8_t>(have - count);
				done = true;
			}
		}
		if (!done)
			events.push_back({Event::Type::ChargeNotFound});
		break;
	}
	case ZoneOp::Reward:
		// HandleWorldMessage's 0x4080: each coin over 0 into the purse; the front end says them.
		if (data.size() >= 32) {
			m_profile.copper += std::max(Read<int32_t>(data, 16), 0);
			m_profile.silver += std::max(Read<int32_t>(data, 20), 0);
			m_profile.gold += std::max(Read<int32_t>(data, 24), 0);
			m_profile.platinum += std::max(Read<int32_t>(data, 28), 0);
			Event e{Event::Type::Rewarded};
			e.id = Read<uint16_t>(data, 0);
			e.data = data;
			events.push_back(e);
		}
		break;
	case ZoneOp::ResetSkill:
		if (data.size() >= 8) {
			Event e{Event::Type::SkillReset};
			e.id = Read<uint16_t>(data, 0);
			e.value = Read<int32_t>(data, 4);
			events.push_back(e);
		}
		break;
	case ZoneOp::Disarm:
		// msg_disarm (@004dfc2a), Disarm_Struct {u16 them, u16 us, i16 skill, u8 status}: the answer
		// to our disarm. Status 0xff is someone disarming us, which the client rolls itself and
		// EQMacEmu never sends (it disarms on its own side).
		if (data.size() >= 7 && data[6] != 0xff) {
			Event e{Event::Type::DisarmAnswered};
			e.id = Read<uint16_t>(data, 0);
			e.value = static_cast<int8_t>(data[6]);
			events.push_back(e);
		}
		break;
	case ZoneOp::GMFind:
	case ZoneOp::GMKick:
	case ZoneOp::GMGoto:
	case ZoneOp::GMSummon:
	case ZoneOp::GMSearchCorpse:
	case ZoneOp::GMZoneRequest:
	case ZoneOp::PetitionText: {
		// OP_GMKick is read by its first name alone, the petition's text by its two strings.
		size_t least = opcode == ZoneOp::GMKick || opcode == ZoneOp::PetitionText ? 1
			: opcode == ZoneOp::GMZoneRequest ? 88 : opcode == ZoneOp::GMSearchCorpse ? 132 : 148;
		if (data.size() < least)
			break;
		Event e(Event::Type::GmPacket);
		e.id = opcode;
		e.data = data;
		events.push_back(e);
		break;
	}
	case ZoneOp::LevelSet: {
		// LevelUpAffects (@004eff2d): the level whatever ours is, the highest reached raised to it, no
		// practices, our spawn's level; full HP and mana are the front end's. (Its setSkillsByLevel
		// isn't ours: the zone has the skills.)
		if (data.size() < 3 || m_my_id == 0 || Read<uint16_t>(data, 0) != m_my_id)
			break;
		m_profile.level = data[2];
		m_profile.highest_level = std::max(m_profile.highest_level, data[2]);
		m_profile.practice_points = 0;
		m_self.level = data[2];
		Event e(Event::Type::GmPacket);
		e.id = opcode;
		e.data = data;
		events.push_back(e);
		break;
	}
	case ZoneOp::AbilityChange: {
		// msg_ability_change (@004e1a0c): ours, a base stat over 0 set without a word; another's only
		// said to have worked or not.
		if (data.size() < 12)
			break;
		if (m_my_id != 0 && Read<uint16_t>(data, 0) == m_my_id) {
			int16_t ZoneProfile::*const stats[] = {&ZoneProfile::agi, &ZoneProfile::cha, &ZoneProfile::dex, &ZoneProfile::int_,
				&ZoneProfile::sta, &ZoneProfile::str, &ZoneProfile::wis};
			int32_t which = Read<int32_t>(data, 4), value = Read<int32_t>(data, 8);
			if (value > 0 && which >= 1 && which <= 7)
				m_profile.*stats[which - 1] = static_cast<int16_t>(value);
			break;
		}
		Event e(Event::Type::GmPacket);
		e.id = opcode;
		e.data = data;
		events.push_back(e);
		break;
	}
	case ZoneOp::GMBecomeNPC:
		m_profile.become_npc = true;
		events.push_back(Event{Event::Type::BecameNpc});
		break;
	case ZoneOp::FreezeClientControl:
	case ZoneOp::UnfreezeClientControl:
		// HandleWorldMessage's 0x406a and 0x406b (0x40c1's block): for our name only, the stance set
		// here with nothing told to the zone.
		if (CString(data, 0, 64) == m_self.name) {
			bool freeze = opcode == ZoneOp::FreezeClientControl;
			m_self.stance = freeze ? 102 : 100;
			Event e{Event::Type::ClientControl};
			e.value = freeze ? 0 : 1;
			events.push_back(e);
		}
		break;
	case ZoneOp::ReturnClientControl: {
		Event e{Event::Type::ClientControl};
		e.value = 2;
		events.push_back(e);
		break;
	}
	case ZoneOp::FreezeClientControlSilent:
		// 0x40be: 0x406a's freeze for our name, and DAT_007cf1e4.
		if (CString(data, 0, 64) == m_self.name) {
			m_self.stance = 102;
			Event e{Event::Type::ClientControl};
			e.value = 3;
			events.push_back(e);
		}
		break;
	case ZoneOp::InspectRequest:
		// HandleWorldMessage's 0x40b5 (msg_req_inspect): Inspect_Struct's player, who asks.
		if (data.size() >= 4) {
			Event e{Event::Type::InspectRequested};
			e.id = Read<uint16_t>(data, 2);
			events.push_back(e);
		}
		break;
	case ZoneOp::InspectAnswer:
		// 0x40b6 (CInspectWnd_Activate, the new UI's msg_inspect).
		if (data.size() >= 0x6b0) {
			Event e{Event::Type::Inspected};
			e.id = Read<uint16_t>(data, 2);
			e.data.assign(data.begin(), data.end());
			events.push_back(e);
		}
		break;
	case ZoneOp::ApplyPoison:
		// The 0x41ba case of HandleWorldMessage (@004e1778): ApplyPoison_Struct's success.
		if (data.size() >= 8) {
			Event e{Event::Type::PoisonApplied};
			e.value = Read<int32_t>(data, 4);
			events.push_back(e);
		}
		break;
	case ZoneOp::BindWound:
		// The 0x4093 case of HandleWorldMessage: BindWound_Struct's type.
		if (data.size() >= 3) {
			Event e{Event::Type::BindWoundAnswered};
			e.id = Read<uint16_t>(data, 0);
			e.value = data[2];
			events.push_back(e);
		}
		break;
	case ZoneOp::Begging:
	case ZoneOp::PickPocket: {
		// msg_beg and msg_steal: the result at 6 and the coins at 8, put in our purse; a stolen
		// item after the first 12 bytes. Someone picking our pockets (0xff) isn't ours.
		if (data.size() < 12)
			break;
		int8_t result = static_cast<int8_t>(data[6]);
		if (result < 0)
			break;
		Event e{opcode == ZoneOp::Begging ? Event::Type::Begged : Event::Type::Stolen};
		e.id = static_cast<uint16_t>(result);
		e.value = Read<int32_t>(data, 8);
		switch (result) {
		case 1: m_profile.platinum += e.value; break;
		case 2: m_profile.gold += e.value; break;
		case 3: m_profile.silver += e.value; break;
		case 4: m_profile.copper += e.value; break;
		case 5:
			if (opcode == ZoneOp::PickPocket && data.size() >= 12 + ItemSize) {
				ZoneItem item = ParseItem(data, 12);
				e.text = item.name;
				e.value = item.slot;
				if (item.slot >= 0) {
					m_items[item.slot] = item;
					CheckDupLoreItems(); // msg_steal
				}
			}
			break;
		default:
			break;
		}
		events.push_back(e);
		break;
	}
	case ZoneOp::SkillUpdate: {
		// msg_skillimprove: skills 0..99, with its message.
		int32_t skill = Read<int32_t>(data, 0);
		if (data.size() < 8 || skill < 0 || skill >= 100)
			break;
		m_profile.skills[skill] = static_cast<int16_t>(Read<int32_t>(data, 4));
		Event e{Event::Type::SkillUp};
		e.id = static_cast<uint16_t>(skill);
		e.value = m_profile.skills[skill];
		events.push_back(e);
		break;
	}
	case ZoneOp::SkillUpdate2: {
		// HandleWorldMessage's 0x41be: ours only, skills 0..73, and no value below 0.
		int32_t skill = Read<int32_t>(data, 4), value = Read<int32_t>(data, 8);
		if (data.size() >= 12 && Read<uint16_t>(data, 0) == m_my_id && skill >= 0 && skill <= 73 && value >= 0)
			m_profile.skills[skill] = static_cast<int16_t>(value);
		break;
	}
	case ZoneOp::TradeMoneyUpdate: {
		// UpdateMoneyDisplay: the amount added to one kind of coin.
		if (data.size() < 8)
			break;
		int32_t amount = Read<int32_t>(data, 4);
		switch (data[2]) {
		case 0: m_profile.copper += amount; break;
		case 1: m_profile.silver += amount; break;
		case 2: m_profile.gold += amount; break;
		case 3: m_profile.platinum += amount; break;
		default: break;
		}
		break;
	}
	case ZoneOp::CharInventory: {
		// A count byte, a byte unused, then deflated {u16 opcode, Item_Struct} records.
		std::vector<uint8_t> items;
		if (data.size() > 2 && Inflate::Zlib(data.data() + 2, data.size() - 2, items)) {
			m_items.clear();
			for (size_t o = 0; o + 2 + ItemSize <= items.size(); o += 2 + ItemSize) {
				ZoneItem item = ParseItem(items, o + 2);
				m_items[item.slot] = item;
			}
			Log("[zone]    inventory: " + std::to_string(m_items.size()) + " items");
			CheckDupLoreItems(); // CEverQuest::HandleCompressedItems' msg_snd_ieq
			WornLook(m_worn_material, m_worn_color); // what the zone already showed us in
			m_worn_known = true;
		}
		break;
	}
	case ZoneOp::ItemPacket:
	case ZoneOp::MerchantItemPacket: // ItemPacketTrade: what we bought, traded for or were given, in its slot
	case ZoneOp::ContainerPacket:
	case ZoneOp::BookPacket:
	case ZoneOp::SummonedItem:
		if (data.size() >= ItemSize) {
			ZoneItem item = ParseItem(data, 0);
			m_items[item.slot] = item;
			if (opcode == ZoneOp::MerchantItemPacket)
				CheckDupLoreItems(); // 0x4031's msg_snd_ieq
			UpdateAppearance(); // msg_snd_ieq
		}
		break;
	case ZoneOp::GroundSpawn: {
		// Object_Struct (224 bytes, 222 as it comes): an EQItemList entry (the 0x402c case of
		// HandleWorldMessage).
		if (data.size() < 216)
			break;
		ZoneGroundItem item;
		item.item_id = Read<uint16_t>(data, 8);
		item.drop_id = Read<uint32_t>(data, 12);
		item.charges = data[24];
		item.heading = Read<float>(data, 140);
		item.z = Read<float>(data, 144);
		item.x = Read<float>(data, 148);
		item.y = Read<float>(data, 152);
		item.model = CString(data, 156, 30);
		for (int n = 0; n < 10; ++n)
			item.contents[n] = Read<int16_t>(data, 186 + n * 2);
		item.object_type = Read<uint32_t>(data, 212);
		m_ground[item.drop_id] = item;
		Event e{Event::Type::GroundItemAdded};
		e.value = static_cast<int32_t>(item.drop_id);
		events.push_back(e);
		break;
	}
	case ZoneOp::ClickObject: {
		// ClickObject_Struct {u32 drop id, u32 who}: it's gone (picked up, or decayed: who 0), and
		// our own pickup answered (who us or 0; drop id 0xffffffff: refused).
		if (data.size() < 6)
			break;
		uint32_t drop_id = Read<uint32_t>(data, 0);
		uint16_t who = Read<uint16_t>(data, 4);
		Event e{Event::Type::GroundItemRemoved};
		e.value = static_cast<int32_t>(drop_id);
		e.id = who == 0 || who == m_my_id ? 1 : 0;
		m_ground.erase(drop_id);
		events.push_back(e);
		break;
	}
	case ZoneOp::ClickObjectAction: {
		// ClickObjectAction_Struct {u32 who, u32 drop id, u8 open, u8, u8 type, u8, u8 slots, u8[3],
		// u16 icon} (msg_chest_lock).
		if (data.size() < 18)
			break;
		Event e{Event::Type::WorldContainerOpened};
		e.world.player = Read<uint16_t>(data, 0);
		e.world.drop_id = Read<uint32_t>(data, 4);
		e.world.open = data[8];
		e.world.type = data[10];
		e.world.slots = data[12];
		e.world.icon = Read<uint16_t>(data, 16);
		events.push_back(e);
		break;
	}
	case ZoneOp::ObjectItemPacket:
		// msg_snd_weq_wnotes: one of an open tradeskill container's items, in its slot (0..9).
		if (data.size() >= ItemSize) {
			ZoneItem item = ParseItem(data, 0);
			if (item.id == 0 || (item.item_class == 0 && item.item_type == 13) || item.slot < 0 || item.slot > 9)
				break;
			item.slot = static_cast<int16_t>(Inventory::WorldContainer + item.slot);
			m_items[item.slot] = item;
		}
		break;
	case ZoneOp::ClearObject:
		// CContainerMgr_ClearWorldContainerItems: the open container's items gone (a combine's).
		for (int n = 0; n < 10; ++n)
			m_items.erase(static_cast<int16_t>(Inventory::WorldContainer + n));
		events.push_back({Event::Type::WorldContainerCleared});
		break;
	case ZoneOp::TradeRequest:
	case ZoneOp::TradeRequestAck: {
		// BeginTrade_Struct {u16 target, u16 source}: who asks us, or who said yes to us.
		if (data.size() < 4)
			break;
		Event e{opcode == ZoneOp::TradeRequest ? Event::Type::TradeRequested : Event::Type::TradeBegan};
		e.id = Read<uint16_t>(data, 2);
		events.push_back(e);
		break;
	}
	case ZoneOp::TradeRefused: {
		// RefuseTrade_Struct {u16 target, u16 source, u8 reason}.
		if (data.size() < 5)
			break;
		Event e{Event::Type::TradeRefused};
		e.id = Read<uint16_t>(data, 2);
		e.value = data[4];
		events.push_back(e);
		break;
	}
	case ZoneOp::ReadBook: {
		if (data.empty())
			break;
		Event e{Event::Type::BookText};
		e.value = data[0];
		e.text = CString(data, 1, data.size());
		events.push_back(e);
		break;
	}
	case ZoneOp::WhoAllResponse: {
		if (data.size() < 0x3a)
			break;
		Event e{Event::Type::WhoAnswered};
		ZoneWho &who = e.who;
		who.heading = Read<int16_t>(data, 4);
		who.line = CString(data, 6, 27);
		who.closing = Read<int16_t>(data, 0x24);
		for (int i = 0; i < 4; ++i)
			who.numbers[i] = Read<int32_t>(data, 0x28 + i * 4);
		int count = Read<int16_t>(data, 0x38);
		size_t at = 0x3a;
		auto text = [&](size_t &p) {
			std::string out = CString(data, p, 256);
			p += out.size() + 1;
			return out;
		};
		for (int i = 0; i < count && at + 2 <= data.size(); ++i) {
			ZoneWhoPlayer player;
			player.format = Read<uint16_t>(data, at);
			if (player.format == 5026 || player.format == 5027) { // a zone server's state
				player.zone = Read<uint32_t>(data, at + 2);
				at += 6;
				who.players.push_back(player);
				continue;
			}
			player.pid = Read<uint16_t>(data, at + 2);
			at += 4;
			player.name = text(at);
			player.rank = Read<uint16_t>(data, at);
			at += 2;
			player.guild = text(at);
			player.gm = Read<uint32_t>(data, at);
			player.flag = Read<uint16_t>(data, at + 4);
			player.zone_string = Read<uint16_t>(data, at + 6);
			player.zone = Read<uint32_t>(data, at + 8);
			player.class_id = Read<uint16_t>(data, at + 12);
			player.level = Read<uint16_t>(data, at + 14);
			player.race = Read<uint16_t>(data, at + 16);
			at += 18;
			player.account = text(at);
			player.ending = Read<uint16_t>(data, at);
			at += 2;
			who.players.push_back(player);
		}
		events.push_back(e);
		break;
	}
	case ZoneOp::GroupInvite:
	case ZoneOp::GroupInvite2: {
		Event e{Event::Type::GroupInvited};
		e.value = opcode;
		e.group.your_name = CString(data, 0, 64);
		e.group.names[0] = CString(data, 64, 64);
		e.group.second = CString(data, 128, 64);
		events.push_back(e);
		break;
	}
	case ZoneOp::GroupCancelInvite: {
		Event e{Event::Type::GroupInviteCancelled};
		e.group.names[0] = CString(data, 0, 64);
		e.group.second = CString(data, 64, 64);
		e.group.param = data.size() > 128 ? data[128] : 0;
		events.push_back(e);
		break;
	}
	case ZoneOp::GroupFollow: {
		Event e{Event::Type::GroupFollowed};
		e.group.names[0] = CString(data, 0, 64);
		e.group.second = CString(data, 64, 64);
		events.push_back(e);
		break;
	}
	case ZoneOp::GroupUpdate: {
		if (data.size() < 4)
			break;
		Event e{Event::Type::GroupUpdated};
		ZoneGroup &g = e.group;
		g.action = Read<uint32_t>(data, 0);
		g.your_name = CString(data, 4, 64);
		for (int i = 0; i < 5; ++i)
			g.names[i] = CString(data, 68 + i * 64, 64);
		g.second = CString(data, 132, 64);
		g.param = data.size() >= 136 ? Read<int32_t>(data, 132) : 0;
		g.leader = CString(data, 388, 64);
		// The member lists in the profile, as msg_wldgroup2 keeps them; frontend/group.* does the rest.
		std::string *list = m_profile.group_members;
		auto same = [](const std::string &a, const std::string &b) {
			return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
				return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
			});
		};
		switch (g.action) {
		case 0: { // ProcessMSG_WLDGROUP: added once, into the first empty place, up to six
			if (g.names[0].empty())
				break;
			bool there = false;
			int count = 0;
			for (int i = 0; i < 6; ++i) {
				there |= same(g.names[0], list[i]);
				count += !list[i].empty();
			}
			if (there || count >= 6)
				break;
			for (int i = 0; i < 6; ++i)
				if (list[i].empty()) {
					list[i] = g.names[0];
					break;
				}
			break;
		}
		case 1: // msg_wldgroup3: ours empties the list, another's takes them out
			if (g.names[0].empty())
				break;
			if (same(g.names[0], m_profile.name))
				for (int i = 0; i < 6; ++i)
					list[i].clear();
			else
				for (int i = 0; i < 6; ++i)
					if (same(g.names[0], list[i]))
						list[i].clear();
			break;
		case 3: // msg_wldgroup4: a name changed
			if (!g.names[0].empty())
				for (int i = 0; i < 6; ++i)
					if (same(g.names[0], list[i]))
						list[i] = g.second;
			break;
		case 6: // disbanded
			for (int i = 0; i < 6; ++i)
				list[i].clear();
			break;
		case 7: // copyWldGroupStrings: the five names, the sixth left as it was
			for (int i = 0; i < 5; ++i)
				list[i] = g.names[i];
			break;
		default:
			break;
		}
		events.push_back(e);
		break;
	}
	case ZoneOp::RaidInvite:
	case ZoneOp::RaidUpdate: {
		if (data.size() < 4)
			break;
		Event e{opcode == ZoneOp::RaidInvite ? Event::Type::RaidInvited : Event::Type::RaidUpdated};
		ZoneRaid &r = e.raid;
		r.action = Read<uint32_t>(data, 0);
		if (opcode == ZoneOp::RaidUpdate && r.action == 6) {
			// CRaid::InitializeRaid's walk through the list.
			auto text = [&](size_t &at) {
				std::string out = CString(data, at, data.size());
				at += out.size() + 1;
				return out;
			};
			auto big = [&](size_t &at) {
				uint32_t v = 0;
				for (int i = 0; i < 4; ++i)
					v = (v << 8) | (at + i < data.size() ? data[at + i] : 0);
				at += 4;
				return v;
			};
			size_t at = 4;
			r.first = text(at);
			r.raid_id = big(at);
			uint32_t count = big(at);
			for (uint32_t i = 0; i < count && i < 72 && at < data.size(); ++i) {
				ZoneRaidMember m;
				m.group = big(at);
				m.name = text(at);
				m.class_id = Read<uint8_t>(data, at);
				m.level = Read<uint8_t>(data, at + 1);
				m.flag = Read<uint8_t>(data, at + 2) != 0;
				m.group_leader = Read<uint8_t>(data, at + 3) != 0;
				at += 4;
				r.members.push_back(m);
			}
			r.loot_type = big(at);
			uint32_t looters = big(at);
			for (uint32_t i = 0; i < looters && at < data.size(); ++i)
				r.looters.push_back(text(at));
			r.leader = text(at);
		}
		else {
			r.first = CString(data, 4, 64);
			r.name = CString(data, 0x44, 64);
			r.param = Read<int32_t>(data, 0x84);
			r.renamed = CString(data, 0x84, 64);
			r.raid_id = Read<uint32_t>(data, 0x44);
			r.class_id = Read<uint8_t>(data, 0x88);
			r.level = Read<uint8_t>(data, 0x89);
			r.group_leader = Read<uint8_t>(data, 0x8a) != 0;
		}
		events.push_back(e);
		break;
	}
	case ZoneOp::CancelTrade: {
		// CancelTrade_Struct {u16 target: who cancelled, u16}.
		Event e{Event::Type::TradeCancelled};
		e.id = data.size() >= 2 ? Read<uint16_t>(data, 0) : 0;
		events.push_back(e);
		break;
	}
	case ZoneOp::TradeAcceptClick: {
		// ReadyTrade_Struct {u16, u8 flag}: the other side accepted (1) or not (0).
		Event e{Event::Type::TradeReady};
		e.value = data.size() >= 3 ? data[2] : 0;
		events.push_back(e);
		break;
	}
	case ZoneOp::FinishTrade:
		events.push_back({Event::Type::TradeFinished});
		break;
	case ZoneOp::TradeCoins: {
		// TradeMoney_Struct {u16, u8 type (0 copper .. 3 platinum), u8, i32 amount}: CTradeWnd_SetHisMoney.
		if (data.size() < 8)
			break;
		Event e{Event::Type::TradeCoins};
		e.id = data[2];
		e.value = Read<int32_t>(data, 4);
		events.push_back(e);
		break;
	}
	case ZoneOp::TradeItemPacket: {
		// TradeItemHeader_Struct {u16 from, i16 slot, u8 type, item} (msg_trade_ieq): the other side
		// put an item in their slot (0..7; 30.. in their bags), or took it out (type 0xff). Bags and
		// books come short; what isn't there reads as 0.
		if (data.size() < 5)
			break;
		int16_t slot = Read<int16_t>(data, 2);
		uint8_t type = data[4];
		if (slot < 0 || (type > 2 && type != 0xff))
			break;
		// CTradeWnd's Add...ToHisTradeArray and DeleteItemFromHisTradeArray: a bag's slot (30 + bag *
		// 10 + n, under 400) only while that bag's in their slot as a container; a bag only in 0..7.
		int16_t at = -1;
		if (slot < 8)
			at = static_cast<int16_t>(Inventory::FirstHisTrade + slot);
		else if (type != 1 && slot >= 30 && slot < 400 && (slot - 30) / 10 < 8) {
			int16_t bag = static_cast<int16_t>(Inventory::FirstHisTrade + (slot - 30) / 10);
			auto it = m_items.find(bag);
			if (it != m_items.end() && it->second.item_class == 1)
				at = Inventory::BagSlot(bag, (slot - 30) % 10);
		}
		if (type == 0xff) {
			if (at >= 0)
				Inventory::Remove(m_items, at);
		}
		else {
			std::vector<uint8_t> body(data.begin() + 5, data.end());
			body.resize(std::max(body.size(), ItemSize), 0);
			ZoneItem item = ParseItem(body, 0);
			// eqstr 1366 for an item with no id (and, for an item not a bag or book, of type 13).
			if (item.id == 0 || (type == 0 && item.item_type == 13)) {
				Event e(Event::Type::Message);
				e.value = 13;
				e.text = m_eqstr ? m_eqstr->Format(1366, {}) : "Got a bogus item, deleting it";
				events.push_back(e);
				Log("[zone]    a bogus trade item");
				break;
			}
			if (at < 0)
				break;
			item.slot = at;
			auto there = m_items.find(at);
			if (type == 1)
				Inventory::Remove(m_items, at); // AddContainerToHisTradeArray: the bag comes empty
			// AddEquipmentToHisTradeArray: more of the same stack tops it up, to 20.
			else if (there != m_items.end() && Inventory::Stacks(there->second) && there->second.id == item.id) {
				there->second.charges = static_cast<int8_t>(std::min(
					static_cast<int>(static_cast<uint8_t>(there->second.charges)) + static_cast<uint8_t>(item.charges), 20));
				events.push_back({Event::Type::TradeItem});
				break;
			}
			m_items[at] = item;
		}
		events.push_back({Event::Type::TradeItem});
		break;
	}
	case ZoneOp::MoneyOnCorpse: {
		// moneyOnCorpseStruct {u8 response, u8[3], u32 platinum, gold, silver, copper}.
		if (data.size() < 20)
			break;
		Event e{Event::Type::LootOpened};
		e.loot.response = data[0];
		e.loot.platinum = Read<int32_t>(data, 4);
		e.loot.gold = Read<int32_t>(data, 8);
		e.loot.silver = Read<int32_t>(data, 12);
		e.loot.copper = Read<int32_t>(data, 16);
		events.push_back(e);
		break;
	}
	case ZoneOp::LootItemPacket:
		// One of the corpse's (TAKP's eqgame.dll hands each to msg_send_corpse_eq_equip):
		// AddEquipmentToLootArray puts it in the first free loot slot, keeping its corpse slot
		// (its equipSlot) to ask for it by. Item 0 is a bogus one; what's in its bags isn't shown.
		if (data.size() >= ItemSize) {
			ZoneItem item = ParseItem(data, 0);
			if (item.id == 0 || (item.item_class == 0 && item.item_type == 13)) {
				Log("[zone]    a bogus loot item");
				break;
			}
			if (item.slot < 0 || item.slot >= 30)
				break;
			for (int i = 0; i < 30; ++i)
				if (m_loot_slots[i] < 0) {
					m_loot_slots[i] = item.slot;
					item.slot = static_cast<int16_t>(5000 + i);
					m_items[item.slot] = item;
					break;
				}
		}
		break;
	case ZoneOp::LootItem: {
		// msg_loot_slot (SlotLooted): the corpse slot taken (-1: "You may not loot that item").
		if (data.size() < 6)
			break;
		Event e{Event::Type::LootTaken};
		e.loot.slot = Read<int16_t>(data, 4);
		for (int i = 0; i < 30 && e.loot.slot >= 0; ++i)
			if (m_loot_slots[i] == e.loot.slot) {
				m_items.erase(static_cast<int16_t>(5000 + i));
				break;
			}
		events.push_back(e);
		break;
	}
	case ZoneOp::EndLootRequest:
	case ZoneOp::LootComplete:
		events.push_back({Event::Type::LootEnded});
		break;
	case ZoneOp::ShopRequest: {
		// msg_req_merchantitems: {u16 npc, u16, u8 command, u8[3], float rate}.
		if (data.size() < 12)
			break;
		Event e{Event::Type::MerchantOpened};
		e.merchant.npc = Read<uint16_t>(data, 0);
		e.merchant.command = data[4];
		e.merchant.rate = Read<float>(data, 8);
		events.push_back(e);
		break;
	}
	case ZoneOp::GMTraining: {
		// msg_req_guildmaster: GMTrainee_Struct {u16 npc, u16 us, u16 skills[100], float greed,
		// u8 success, u8 languages[32]}.
		if (data.size() < 241)
			break;
		Event e{Event::Type::TrainerAnswered};
		e.trainer.npc = Read<uint16_t>(data, 0);
		for (int i = 0; i < 100; ++i)
			e.trainer.skills[i] = Read<uint16_t>(data, 4 + i * 2);
		e.trainer.greed = Read<float>(data, 204);
		e.trainer.success = data[208];
		for (int i = 0; i < 32; ++i)
			e.trainer.languages[i] = data[209 + i];
		events.push_back(e);
		break;
	}
	case ZoneOp::ShopInventoryPacket: {
		// A count, a byte, then deflated {u16 item class, Item_Struct} records, each in its slot.
		std::vector<uint8_t> list;
		if (data.size() > 2 && Inflate::Zlib(data.data() + 2, data.size() - 2, list))
			for (size_t o = 0; o + 2 + ItemSize <= list.size(); o += 2 + ItemSize) {
				ZoneItem item = ParseItem(list, o + 2);
				if (item.slot >= 0 && item.slot < 80) {
					item.slot = static_cast<int16_t>(6000 + item.slot);
					m_items[item.slot] = item;
				}
			}
		break;
	}
	case ZoneOp::ShopPlayerBuy:
	case ZoneOp::ShopPlayerSell: {
		// Merchant_Sell_Struct {u16 npc, u16, u16 slot, u8, u8, u8 quantity @8, u8[3], u32 price @12};
		// Merchant_Purchase_Struct {u16 npc, u16, u16 slot, u16 price, u8 quantity @8, ...}.
		if (data.size() < 12)
			break;
		bool buy = opcode == ZoneOp::ShopPlayerBuy;
		Event e{buy ? Event::Type::MerchantBought : Event::Type::MerchantSold};
		e.merchant.npc = Read<uint16_t>(data, 0);
		e.merchant.slot = Read<int16_t>(data, 4);
		e.merchant.quantity = Read<int32_t>(data, 8);
		e.merchant.price = buy ? (data.size() >= 16 ? Read<int32_t>(data, 12) : 0) : Read<uint16_t>(data, 6);
		events.push_back(e);
		break;
	}
	case ZoneOp::ShopDelItem: {
		// Merchant_DelItem_Struct {u16 npc, u16, u8 slot, u8 type}.
		if (data.size() < 5)
			break;
		int16_t slot = static_cast<int8_t>(data[4]);
		if (slot >= 0)
			m_items.erase(static_cast<int16_t>(6000 + slot));
		Event e{Event::Type::MerchantItemGone};
		e.merchant.slot = slot;
		events.push_back(e);
		break;
	}
	case ZoneOp::ItemLinkResponse:
		// msg_request_inspect_item: a link's item, for the item display.
		if (data.size() >= ItemSize) {
			m_linked_item = ParseItem(data, 0);
			events.push_back({Event::Type::ItemLink});
		}
		break;
	case ZoneOp::MoveItem: {
		// The zone moving one of our items (or deleting it: to -1); one already there swaps, and a
		// bag's contents go with it.
		if (data.size() < 8)
			break;
		int16_t from = static_cast<int16_t>(Read<int32_t>(data, 0)), to = static_cast<int16_t>(Read<int32_t>(data, 4));
		if (!m_items.count(from))
			break;
		if (to < 0)
			Inventory::Remove(m_items, from);
		else
			Inventory::Swap(m_items, from, to);
		UpdateAppearance();
		break;
	}
	case ZoneOp::TradeSkillCombine:
		events.push_back({Event::Type::CombineAnswered});
		break;
	case ZoneOp::MemorizeSpell: {
		// msg_launchspell_info: 0 a spell scribed (FinishScribing), 1 memorized (FinishMemorizing),
		// 2 forgotten (ForgetMemorizedSpell), 3 a gem's spell gone off (its recast and recovery
		// times start), -1 neither (the zone turning one down).
		if (data.size() < 12)
			break;
		int32_t slot = Read<int32_t>(data, 0), spell = Read<int32_t>(data, 4), scribing = Read<int32_t>(data, 8);
		Event e;
		e.id = static_cast<uint16_t>(slot);
		e.value = spell;
		if (scribing == 0 && slot >= 0 && slot < ZoneProfile::BookSlots) {
			m_profile.spell_book[slot] = static_cast<int16_t>(spell);
			e.type = Event::Type::SpellScribed;
			e.asked = slot == m_scribe_slot && spell == m_scribe_spell;
			if (e.asked)
				m_scribe_slot = m_scribe_spell = -1;
		}
		else if (scribing == 1 && slot >= 0 && slot < ZoneProfile::Gems) {
			m_profile.mem_spells[slot] = static_cast<int16_t>(spell);
			e.type = Event::Type::SpellMemorized;
		}
		else if (scribing == 2 && slot >= 0 && slot < ZoneProfile::Gems) {
			e.value = m_profile.mem_spells[slot];
			m_profile.mem_spells[slot] = -1;
			e.type = Event::Type::SpellForgotten;
		}
		else if (scribing == 3) {
			if (slot >= ZoneProfile::Gems && slot != 9) // a gem, or 9 (an ability's)
				break;
			e.type = Event::Type::SpellRecast;
		}
		else
			e.type = Event::Type::SpellBarUnlocked;
		events.push_back(e);
		break;
	}
	case ZoneOp::SwapSpell: {
		// HandleWorldMessage's 0x41ce: the two book slots trade spells.
		if (data.size() < 8)
			break;
		int32_t from = Read<int32_t>(data, 0), to = Read<int32_t>(data, 4);
		if (from < 0 || to < 0 || from >= ZoneProfile::BookSlots || to >= ZoneProfile::BookSlots)
			break;
		std::swap(m_profile.spell_book[from], m_profile.spell_book[to]);
		Event e(Event::Type::SpellsSwapped);
		e.id = static_cast<uint16_t>(from);
		e.value = to;
		events.push_back(e);
		break;
	}
	case ZoneOp::DeleteSpell: {
		// CSpellBookWnd::DeleteSpellFromBook: success 1 empties the slot.
		if (data.size() < 5)
			break;
		int16_t slot = Read<int16_t>(data, 0);
		bool deleted = data[4] == 1 && slot >= 0 && slot < ZoneProfile::BookSlots;
		if (deleted)
			m_profile.spell_book[slot] = -1;
		Event e(Event::Type::SpellDeleted);
		e.id = static_cast<uint16_t>(slot);
		e.value = deleted;
		events.push_back(e);
		break;
	}
	case ZoneOp::Emote: {
		// Emote_Struct: u16 unknown, then the text with the sender's name in front.
		Event e;
		e.type = Event::Type::Emote;
		e.text = CString(data, 2, 1024);
		events.push_back(e);
		break;
	}
	case ZoneOp::RandomReply: {
		// HandleWorldMessage's 0x4016: who rolled and what (eqstr 1086, 1087), in color 0x11f; text2
		// the roller, whose rolls the front end leaves out if we ignore them (CEverQuest_BeingIgnored).
		if (data.size() < 12)
			break;
		std::string name = CString(data, 12, 64);
		std::string low = std::to_string(Read<uint32_t>(data, 0)), high = std::to_string(Read<uint32_t>(data, 4)),
		            result = std::to_string(Read<uint32_t>(data, 8));
		Event e(Event::Type::Message);
		e.value = 0x11f;
		e.text2 = name;
		e.text = m_eqstr ? m_eqstr->Format(1086, {name}) : "**A Magic Die is rolled by " + name + ".";
		events.push_back(e);
		e.text = m_eqstr ? m_eqstr->Format(1087, {low, high, result})
		                 : "**It could have been any number from " + low + " to " + high + ", but this time it turned up a " + result + ".";
		Log("[zone]    random: " + name + " " + result);
		events.push_back(e);
		break;
	}
	case ZoneOp::LFGCommand: {
		uint16_t id = Read<uint16_t>(data, 0);
		auto it = m_spawns.find(id);
		ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
		if (spawn)
			spawn->lfg = Read<int32_t>(data, 4) != 0;
		break;
	}
	case ZoneOp::GuildsList:
		// HandleWorldMessage's 0x4192: the whole list, when there's an entry in it.
		if (data.size() >= 4 + 96)
			m_guilds = ParseGuildList(data);
		break;
	case ZoneOp::GuildAdded: {
		// CEverQuest_HandleWorldMessage_save_guilds2: the entry goes into its slot (a guild's id is
		// its slot in the list the zone and world send).
		int32_t slot = Read<int32_t>(data, 0);
		if (slot < 0 || slot >= MaxGuilds || data.size() < 4 + 96)
			break;
		m_guilds.erase(static_cast<int16_t>(slot));
		if (Read<uint16_t>(data, 4 + 72) != 0)
			m_guilds[static_cast<int16_t>(Read<uint32_t>(data, 4))] = CString(data, 8, 64);
		break;
	}
	case ZoneOp::GuildMOTD: {
		// HandleWorldMessage's 0x4204: the text, in yellow (print_chat_dsp_chat 15); none prints nothing.
		Event e(Event::Type::Message);
		e.text = CString(data, 68, 512);
		e.value = 15;
		if (!e.text.empty())
			events.push_back(e);
		break;
	}
	case ZoneOp::GuildInvite: {
		if (data.size() < 136)
			break;
		Event e(Event::Type::GuildInvited);
		e.guild.us = CString(data, 0, 64);
		e.guild.name = CString(data, 64, 64);
		e.guild.guild = Read<int16_t>(data, 128);
		e.guild.rank = Read<int32_t>(data, 132);
		events.push_back(e);
		break;
	}
	case ZoneOp::GuildMemberRank: {
		if (data.size() < 132)
			break;
		Event e(Event::Type::GuildMemberRank);
		e.guild.us = CString(data, 0, 64);
		e.guild.name = CString(data, 64, 64);
		e.guild.rank = Read<int32_t>(data, 128);
		events.push_back(e);
		break;
	}
	case ZoneOp::GuildDisband: {
		// CEverQuest_HandleWorldMessage_GuildDisband: ours, when the second is 0, and we're in none.
		if (data.size() < 8 || !m_have_profile)
			break;
		if (m_profile.guild_id == Read<int32_t>(data, 0) && Read<int32_t>(data, 4) == 0) {
			m_profile.guild_id = -1;
			m_profile.guild_rank = 0;
			events.push_back({Event::Type::GuildDisbanded});
		}
		break;
	}
	case ZoneOp::GuildWar:
	case ZoneOp::GuildPeace:
	case ZoneOp::GuildWarAnswer:
	case ZoneOp::GuildPeaceAnswer: {
		if (data.size() < 140)
			break;
		Event e(opcode == ZoneOp::GuildWar     ? Event::Type::GuildWarAsked
		        : opcode == ZoneOp::GuildPeace ? Event::Type::GuildPeaceAsked
		        : opcode == ZoneOp::GuildWarAnswer ? Event::Type::GuildWarRefused
		                                       : Event::Type::GuildPeaceRefused);
		e.guild.us = CString(data, 0, 64);
		e.guild.name = CString(data, 64, 64);
		e.guild.guild = Read<int32_t>(data, 128);
		e.guild.days = Read<int32_t>(data, 132);
		e.guild.flag = Read<int32_t>(data, 136);
		e.guild.rank = e.guild.flag;
		events.push_back(e);
		break;
	}
	case ZoneOp::Consider: {
		if (data.size() < 24)
			break;
		Event e(Event::Type::Considered);
		e.consider.target = Read<uint16_t>(data, 2);
		e.consider.faction = Read<uint32_t>(data, 4);
		e.consider.color = Read<uint32_t>(data, 8);
		e.consider.pvpcon = data[20];
		events.push_back(e);
		break;
	}
	case ZoneOp::Assist: {
		// HandleWorldMessage's 0x4200: a spawn we know becomes our target; -1 (no one) changes nothing.
		Event e(Event::Type::Assisted);
		e.id = Read<uint16_t>(data, 0);
		if (e.id != 0 && e.id != 0xffff)
			events.push_back(e);
		break;
	}
	case ZoneOp::TargetCommand: {
		Event e;
		e.type = Event::Type::TargetChanged;
		e.id = Read<uint16_t>(data, 0);
		events.push_back(e);
		break;
	}
	case ZoneOp::SpawnAppearance: {
		uint16_t type = Read<uint16_t>(data, 2);
		if (type == AppearanceSpawnId) {
			m_my_id = static_cast<uint16_t>(Read<uint32_t>(data, 4));
			Log("[zone]    my spawn id " + std::to_string(m_my_id));
			// msg_stat_change: our /filter switches, as we get our id.
			if (!m_server_filters.empty())
				Send(ZoneOp::SetServerFilter, m_server_filters.data(), m_server_filters.size(), "OP_SetServerFilter");
			events.push_back(Event(Event::Type::SpawnIdAssigned));
		}
		else if (type == AppearanceTrader) {
			// msg_stat_change's 0x1f: ActorInfo's IsTrader.
			uint16_t id = Read<uint16_t>(data, 0);
			auto it = m_spawns.find(id);
			ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
			if (spawn) {
				spawn->trader = static_cast<uint8_t>(Read<uint32_t>(data, 4));
				Event e(Event::Type::TraderChanged);
				e.id = id;
				events.push_back(e);
			}
		}
		else if (type == AppearanceInvis || type == AppearancePvp || type == AppearanceLinkdead || type == AppearanceGm ||
		         type == AppearanceAnonymous || type == AppearanceAfk) {
			// What the name over their head shows; drawn from the spawn each frame.
			uint16_t id = Read<uint16_t>(data, 0);
			auto it = m_spawns.find(id);
			ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
			uint32_t value = Read<uint32_t>(data, 4);
			if (spawn) {
				switch (type) {
				case AppearanceInvis: spawn->invis = static_cast<uint8_t>(value); break;
				case AppearancePvp: spawn->pvp = static_cast<uint8_t>(value); break;
				case AppearanceLinkdead:
					spawn->linkdead = static_cast<uint8_t>(value);
					if (id != 0 && id == m_my_id && value == 0)
						events.push_back(Event(Event::Type::OwnLinkdeadCleared));
					break;
				case AppearanceGm:
				case AppearanceAnonymous:
					if (type == AppearanceGm)
						spawn->gm = static_cast<uint8_t>(value);
					else
						spawn->anon = static_cast<uint8_t>(value);
					// msg_stat_change's 0x14 and 0x15 on us: PCData's GM flag (+0x1362) or
					// AnonymousState, then SavePC(2) or (3).
					if (spawn == &m_self) {
						if (type == AppearanceGm)
							m_profile.gm = static_cast<uint8_t>(value);
						Event e{Event::Type::SaveAsked};
						e.value = type == AppearanceGm ? 2 : 3;
						events.push_back(e);
					}
					break;
				default: spawn->afk = static_cast<uint8_t>(value); break;
				}
			}
		}
		else if (type == AppearanceGuild || type == AppearanceGuildRank) {
			// msg_stat_change's 0x16 and 0x17: a spawn's guild or rank; ours (the profile's) too when
			// it's us and it changed (a rank only 0..2). The messages are the front end's.
			uint16_t id = Read<uint16_t>(data, 0);
			auto it = m_spawns.find(id);
			ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
			int32_t value = Read<int32_t>(data, 4);
			if (spawn) {
				Event e(type == AppearanceGuild ? Event::Type::GuildChanged : Event::Type::GuildRankChanged);
				e.id = id;
				e.value = value;
				e.guild.name = spawn->name;
				e.guild.self = spawn == &m_self;
				e.guild.old_guild = spawn->guild_id;
				e.guild.old_rank = static_cast<int16_t>(spawn->guild_rank);
				e.guild.our_guild = m_have_profile ? m_profile.guild_id : -1;
				e.guild.our_rank = m_profile.guild_rank;
				if (type == AppearanceGuild) {
					if (e.guild.self && m_have_profile)
						m_profile.guild_id = static_cast<int16_t>(value);
					spawn->guild_id = static_cast<int16_t>(value);
				}
				else {
					if (e.guild.self && m_have_profile && m_profile.guild_rank != value && value >= 0 && value < 3)
						m_profile.guild_rank = static_cast<uint8_t>(value);
					spawn->guild_rank = static_cast<uint8_t>(value);
				}
				events.push_back(e);
			}
		}
		else if (type == AppearancePet) {
			// msg_stat_change's 0x19: whose pet it is (0 none: a charm broke).
			uint16_t id = Read<uint16_t>(data, 0);
			auto it = m_spawns.find(id);
			ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
			if (spawn)
				spawn->pet_owner = static_cast<uint16_t>(Read<uint32_t>(data, 4));
		}
		else if (type == AppearanceHeight) {
			// msg_stat_change's 0x1d: EQPlayer::ChangeHeight (@0050c160), the model built again at the
			// new height (shrinking and growing, #size).
			uint16_t id = Read<uint16_t>(data, 0);
			auto it = m_spawns.find(id);
			ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
			if (spawn) {
				spawn->size = static_cast<float>(Read<int32_t>(data, 4));
				++spawn->look_serial;
			}
		}
		else if (type == AppearanceFlyMode) {
			// msg_stat_change's 0x13: EQPlayer::SetNoGrav on the spawn (0 or our own id: us) and its
			// mount. Ours (GM #flymode, a levitation landing or refused) is the front end's to apply.
			uint16_t id = Read<uint16_t>(data, 0);
			auto it = m_spawns.find(id);
			bool self = id == 0 || id == m_my_id;
			ZoneSpawn *spawn = self ? &m_self : it != m_spawns.end() ? &it->second : nullptr;
			if (spawn) {
				spawn->fly_mode = static_cast<uint8_t>(Read<uint32_t>(data, 4));
				Event e(self ? Event::Type::OwnFlyModeChanged : Event::Type::SpawnChanged);
				e.id = self ? m_my_id : id;
				e.value = spawn->fly_mode;
				events.push_back(e);
			}
		}
		else if (type == AppearanceSummoned) {
			uint16_t id = Read<uint16_t>(data, 0);
			auto it = m_spawns.find(id);
			ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
			if (spawn)
				spawn->summoned = Read<int32_t>(data, 4);
		}
		else if (type == AppearanceSneak) {
			uint16_t id = Read<uint16_t>(data, 0);
			auto it = m_spawns.find(id);
			ZoneSpawn *spawn = it != m_spawns.end() ? &it->second : id != 0 && id == m_my_id ? &m_self : nullptr;
			if (spawn)
				spawn->sneaking = static_cast<uint8_t>(Read<uint32_t>(data, 4));
		}
		else if (type == AppearanceLight && Read<uint16_t>(data, 0) == m_my_id && m_my_id != 0) {
			m_self.light = static_cast<uint8_t>(Read<uint32_t>(data, 4)); // we're not among the spawns
		}
		else if (type == AppearanceAnimation || type == AppearanceLight) {
			auto it = m_spawns.find(Read<uint16_t>(data, 0));
			if (it != m_spawns.end()) {
				uint8_t value = static_cast<uint8_t>(Read<uint32_t>(data, 4));
				(type == AppearanceLight ? it->second.light : it->second.stance) = value;
				Event e;
				e.type = Event::Type::SpawnChanged;
				e.id = it->first;
				events.push_back(e);
			}
		}
		break;
	}
	case ZoneOp::Charm: {
		// updatePetTargetInfo (@004e53df): {owner, pet, command}; both here and the pet not a
		// temporary one, the owner's PetID is the pet (command 1) or none.
		if (data.size() < 5)
			break;
		auto find = [&](uint16_t id) -> ZoneSpawn * {
			if (id != 0 && id == m_my_id)
				return &m_self;
			auto it = m_spawns.find(id);
			return it != m_spawns.end() ? &it->second : nullptr;
		};
		ZoneSpawn *owner = find(Read<uint16_t>(data, 0));
		uint16_t pet_id = Read<uint16_t>(data, 2);
		ZoneSpawn *pet = find(pet_id);
		if (owner && pet && !pet->temporary_pet)
			owner->pet_id = data[4] == 1 ? pet_id : 0xffff;
		break;
	}
	case ZoneOp::WearChange: {
		// WearChange_Struct: a slot's material and tint changed (an item worn or taken off).
		uint16_t id = Read<uint16_t>(data, 0);
		auto it = m_spawns.find(id);
		uint8_t slot = data.size() >= 12 ? data[2] : 0xff;
		if (id == m_my_id && id != 0 && slot < 9) {
			// SwapItem's for us, after an item went on: we're not among the spawns.
			uint16_t material = Read<uint16_t>(data, 4);
			uint32_t color = Read<uint32_t>(data, 8);
			if (m_self.equipment[slot] != material || m_self.colors[slot] != color) {
				m_self.equipment[slot] = material;
				m_self.colors[slot] = color;
				++m_self.look_serial;
			}
		}
		else if (it != m_spawns.end() && slot < 9) {
			it->second.equipment[slot] = Read<uint16_t>(data, 4);
			it->second.colors[slot] = Read<uint32_t>(data, 8);
			++it->second.look_serial;
			Event e;
			e.type = Event::Type::SpawnChanged;
			e.id = it->first;
			events.push_back(e);
		}
		break;
	}
	case ZoneOp::Animation: {
		// Animation_Struct: {u16 spawn, pad, i32 animation id, float speed}, played once. Ours (the
		// zone's swings of ours) goes to whoever draws us.
		if (data.size() < 12)
			break;
		uint16_t id = Read<uint16_t>(data, 0);
		auto it = m_spawns.find(id);
		if (it != m_spawns.end()) {
			it->second.action = Read<int32_t>(data, 4);
			it->second.action_speed = Read<float>(data, 8);
			++it->second.action_serial;
		}
		else if (id != 0 && id == m_my_id) {
			Event e(Event::Type::OwnAnimation);
			e.value = Read<int32_t>(data, 4);
			events.push_back(e);
		}
		break;
	}
	case ZoneOp::BeginCast: {
		if (data.size() < 8)
			break;
		Event e;
		e.type = Event::Type::CastBegan;
		e.cast.caster = Read<uint16_t>(data, 0);
		e.cast.spell = Read<uint16_t>(data, 2);
		e.cast.cast_ms = Read<int32_t>(data, 4);
		events.push_back(e);
		break;
	}
	case ZoneOp::Action: {
		if (data.size() < 34)
			break;
		Event e;
		e.type = Event::Type::SpellAction;
		e.cast.target = Read<uint16_t>(data, 0);
		e.cast.caster = Read<uint16_t>(data, 2);
		e.cast.level = Read<uint16_t>(data, 4);
		e.cast.instrument_mod = Read<int32_t>(data, 8);
		e.cast.type = data[24];
		e.cast.spell = Read<int16_t>(data, 30);
		e.cast.flags = data[33];
		events.push_back(e);
		break;
	}
	case ZoneOp::Projectile: {
		if (data.size() < 97)
			break;
		Event e{Event::Type::MissileLaunched};
		ZoneMissile &m = e.missile;
		m.y = Read<float>(data, 12);
		m.x = Read<float>(data, 16);
		m.z = Read<float>(data, 20);
		m.heading = Read<float>(data, 24);
		m.pitch = Read<float>(data, 28);
		m.speed = Read<float>(data, 32);
		m.velocity_y = Read<float>(data, 36);
		m.velocity_x = Read<float>(data, 40);
		m.velocity_z = Read<float>(data, 44);
		m.heading_rate = Read<float>(data, 48);
		m.pitch_rate = Read<float>(data, 52);
		m.climb = Read<float>(data, 56);
		m.source = Read<uint16_t>(data, 64);
		m.target = Read<uint16_t>(data, 66);
		m.object = Read<uint32_t>(data, 72);
		m.light = data[76];
		m.aimed = data[78];
		m.kind = data[79];
		m.skill = data[80];
		m.model = CString(data, 81, 16);
		events.push_back(e);
		break;
	}
	case ZoneOp::Buff: {
		if (data.size() < 20)
			break;
		Event e(Event::Type::BuffChanged);
		e.buff = ReadBuff(data, 2);
		e.id = Read<uint16_t>(data, 12);
		e.value = static_cast<int32_t>(Read<uint32_t>(data, 16));
		events.push_back(e);
		break;
	}
	case ZoneOp::Damage: {
		if (data.size() < 12)
			break;
		Event e;
		e.type = Event::Type::Damaged;
		e.cast.target = Read<uint16_t>(data, 0);
		e.cast.caster = Read<uint16_t>(data, 2);
		e.cast.type = data[4];
		e.cast.spell = Read<int16_t>(data, 6);
		e.cast.damage = Read<int32_t>(data, 8);
		if (data.size() >= 24) {
			e.cast.force = Read<float>(data, 12);
			e.cast.heading = Read<float>(data, 16);
			e.cast.pitch = Read<float>(data, 20);
		}
		events.push_back(e);
		break;
	}
	case ZoneOp::Death: {
		// Death_Struct: the spawn falls over and becomes its corpse.
		if (data.size() < 16)
			break;
		uint16_t id = Read<uint16_t>(data, 0);
		Event died(Event::Type::Died);
		died.cast.target = id;
		died.cast.caster = Read<uint16_t>(data, 2);
		died.cast.spell = Read<int16_t>(data, 8);
		died.cast.type = data[10];
		died.cast.damage = Read<int32_t>(data, 12);
		died.value = Read<uint16_t>(data, 4); // corpseid, the number in the corpse's name
		auto it = m_spawns.find(id);
		if (it != m_spawns.end())
			died.text = it->second.DisplayName();
		else if (id != 0 && id == m_my_id)
			died.text = m_self.DisplayName();
		events.push_back(died);
		break;
	}
	case ZoneOp::SendExpZonein:
		if (!m_sent_exp_zonein) {
			// After doors/objects: tell the server we're ready for our own spawn.
			m_sent_exp_zonein = true;
			Send(ZoneOp::SendExpZonein, nullptr, 0, "OP_SendExpZonein");
		}
		else if (m_state == State::Entering) {
			// The second one: send our position, which makes the server CompleteConnect().
			SendPosition();
			m_state = State::InZone;
			Log("[zone]    in zone");
			events.push_back({Event::Type::InZone});
		}
		break;
	case ZoneOp::TimeOfDay: {
		// TimeOfDay_Struct: {u8 hour, u8 minute, u8 day, u8 month, u16 year}.
		if (data.size() >= 2) {
			m_time_hour = data[0];
			m_time_minute = data[1];
			m_time_received_ms = NowMs();
		}
		if (data.size() >= 6) {
			m_time_day = data[2];
			m_time_month = data[3];
			m_time_year = Read<uint16_t>(data, 4);
		}
		char text[32];
		snprintf(text, sizeof(text), "%u:%02u", data.size() > 0 ? data[0] : 0, data.size() > 1 ? data[1] : 0);
		Event e;
		e.type = Event::Type::TimeOfDay;
		e.text = text;
		events.push_back(e);
		break;
	}
	case ZoneOp::Weather: {
		// Weather_Struct: u32 type, u32 intensity. HandleWorldMessage keeps them for RealRender_World.
		Event e;
		e.type = Event::Type::Weather;
		e.id = static_cast<uint16_t>(Read<uint32_t>(data, 0));
		e.value = Read<int32_t>(data, 4);
		events.push_back(e);
		break;
	}
	case ZoneOp::ChannelMessage: {
		Event e;
		e.type = Event::Type::Chat;
		e.chat.target = CString(data, 0, 64);
		e.chat.sender = CString(data, 64, 64);
		e.chat.language = Read<uint16_t>(data, 128);
		e.chat.channel = Read<uint16_t>(data, 130);
		e.chat.skill = Read<uint16_t>(data, 134);
		e.chat.text = CString(data, 136, 2048);
		Log("[zone]    chat " + std::to_string(e.chat.channel) + " " + e.chat.sender + ": " + e.chat.text);
		events.push_back(e);
		break;
	}
	case ZoneOp::SpecialMesg: {
		// Mac::structs::SpecialMesg_Struct: u32 msg_type, then the text.
		Event e;
		e.type = Event::Type::Message;
		e.value = Read<int32_t>(data, 0);
		e.text = CString(data, 4, 2048);
		Log("[zone]    message: " + e.text);
		events.push_back(e);
		break;
	}
	case ZoneOp::TokenText: {
		// HandleWorldMessage's 0x4235: an eqstr string as it is, in its color (InterruptSpell's).
		if (data.size() < 4)
			break;
		int16_t id = Read<int16_t>(data, 0);
		Event e(Event::Type::Message);
		e.value = Read<int16_t>(data, 2);
		e.text = m_eqstr ? m_eqstr->Format(id, {}) : "[string " + std::to_string(id) + "]";
		Log("[zone]    message: " + e.text);
		events.push_back(e);
		break;
	}
	case ZoneOp::FormattedMessage: {
		// FormattedMessage_Struct: u16 unknown, u16 string_id, u16 type, then NUL-separated arguments.
		uint16_t id = Read<uint16_t>(data, 2);
		std::vector<std::string> args;
		for (size_t pos = 6; pos < data.size();) {
			std::string arg = CString(data, pos, data.size());
			pos += arg.size() + 1;
			if (!arg.empty() || pos < data.size())
				args.push_back(arg);
		}
		Event e;
		e.type = Event::Type::Message;
		e.value = Read<uint16_t>(data, 4);
		if (m_eqstr) {
			e.text = m_eqstr->Format(id, args);
		}
		else {
			e.text = "[string " + std::to_string(id) + "]";
			for (const auto &arg : args)
				e.text += " " + arg;
		}
		Log("[zone]    message: " + e.text);
		events.push_back(e);
		break;
	}
	case ZoneOp::SpellTextMessage:
	case ZoneOp::SpellTextMessageStringID: {
		// HandleWorldMessage's 0x41d3 and 0x4241: the zone's InterruptSpell, CastedSpellFinished and
		// the like, told to those near the caster. 0x4241's arguments (CEverQuest_HandleWorldMessag2)
		// are the NUL-separated strings from 6, the first even when empty, at most 9; its eqstr string
		// is expanded with them (orderedStringExpansion).
		if (data.size() < 2)
			break;
		Event e(Event::Type::SpellText);
		e.id = Read<uint16_t>(data, 0);
		if (opcode == ZoneOp::SpellTextMessage) {
			e.text = CString(data, 2, 2048);
		}
		else {
			if (data.size() < 6)
				break;
			uint32_t id = Read<uint32_t>(data, 2);
			std::vector<std::string> args;
			for (size_t pos = 6; args.size() < 9;) {
				std::string arg = CString(data, pos, data.size());
				args.push_back(arg);
				pos += arg.size() + 1;
				if (pos + 1 >= data.size())
					break;
			}
			e.text = m_eqstr ? m_eqstr->Format(id, args) : "[string " + std::to_string(id) + "]";
		}
		Log("[zone]    spell text from " + std::to_string(e.id) + ": " + e.text);
		events.push_back(e);
		break;
	}
	case ZoneOp::SendZonepoints: {
		// ZonePoints: count, then {iterator, y, x, z, heading, zoneid u16, unused u16}; one extra at the end.
		m_zone_points.clear();
		uint32_t count = data.size() >= 4 ? Read<uint32_t>(data, 0) : 0;
		for (uint32_t i = 0; i < count && 4 + (i + 1) * 24 <= data.size(); ++i) {
			size_t at = 4 + i * 24;
			ZonePoint point;
			point.index = Read<uint32_t>(data, at);
			point.y = Read<float>(data, at + 4);
			point.x = Read<float>(data, at + 8);
			point.z = Read<float>(data, at + 12);
			point.heading = Read<float>(data, at + 16);
			point.zone = Read<uint16_t>(data, at + 20);
			m_zone_points.push_back(point);
		}
		Log("[zone]    " + std::to_string(m_zone_points.size()) + " zone points");
		break;
	}
	case ZoneOp::SpawnDoor: {
		// A u16 count, then the Door_Structs deflated (EntityList::MakeDoorSpawnPacket).
		std::vector<uint8_t> doors;
		uint16_t count = Read<uint16_t>(data, 0);
		if (data.size() < 2 || !Inflate::Zlib(data.data() + 2, data.size() - 2, doors)) {
			Log("[zone]    couldn't inflate OP_SpawnDoor");
			break;
		}
		m_doors.clear();
		for (size_t i = 0; i < count && (i + 1) * 44 <= doors.size(); ++i) {
			size_t at = i * 44;
			ZoneDoor door;
			door.name = CString(doors, at, 16);
			door.y = Read<float>(doors, at + 16);
			door.x = Read<float>(doors, at + 20);
			door.z = Read<float>(doors, at + 24);
			door.heading = Read<float>(doors, at + 28);
			door.incline = Read<int16_t>(doors, at + 32);
			door.size = Read<int16_t>(doors, at + 34);
			door.id = doors[at + 38];
			door.type = doors[at + 39];
			door.open = doors[at + 40];
			door.inverted = doors[at + 41];
			door.param = Read<int16_t>(doors, at + 42);
			m_doors.push_back(door);
		}
		Log("[zone]    " + std::to_string(m_doors.size()) + " doors");
		events.push_back({Event::Type::DoorsSpawned});
		break;
	}
	case ZoneOp::MoveDoor: {
		if (data.size() < 2)
			break;
		Event e(Event::Type::DoorMoved);
		e.id = data[0];
		e.value = data[1];
		if (m_verbose)
			Log("[zone]    door " + std::to_string(e.id) + " -> " + std::to_string(e.value));
		events.push_back(e);
		break;
	}
	case ZoneOp::ZoneChange: {
		// IsZoneAvailable reads the answer's success: 1, or why not.
		int32_t zone = data.size() >= 76 ? Read<int32_t>(data, 64) : 0;
		int32_t success = data.size() >= 76 ? Read<int32_t>(data, 72) : 0;
		Log("[zone]    zone change to " + std::to_string(zone) + ": " + std::to_string(success));
		if (m_state != State::ZoneRequested)
			break;
		// MoveToZone_2: a deity 20000 character is refused whatever the zone says.
		if (m_profile.deity == 20000)
			success = 0;
		Event e(success == 1 ? Event::Type::ZoneApproved : Event::Type::ZoneDenied);
		if (success == 1) {
			// MoveToZone_2: SavePCForce (not going home dead, its third argument 1: then
			// RefitNewbieEQ in its place), OP_DeleteSpawn with our spawn id, then wait to be let go.
			if (m_zone_reason != 10 && m_profile_bytes.size() >= ProfileSize) {
				PrepareSave();
				std::vector<uint8_t> profile = CurrentProfile();
				m_save_enter.reset();
				Send(ZoneOp::SaveOnZoneReq, profile.data() + 4, 0x2104, "OP_SaveOnZoneReq");
			}
			Send(ZoneOp::DeleteSpawn, &m_my_id, sizeof(m_my_id), "OP_DeleteSpawn (leaving)");
			m_state = State::Departing;
			m_zone_state_ms = NowMs();
			e.value = static_cast<int32_t>(m_zone_target);
		}
		else {
			m_state = State::InZone;
			e.value = success;
		}
		events.push_back(e);
		break;
	}
	case ZoneOp::LogoutReply:
		if (m_state == State::Departing) {
			// The zone lets us go after OP_DeleteSpawn: on to world.
			m_state = State::LoggedOut;
			Log("[zone]    left for zone " + std::to_string(m_zone_target));
			events.push_back({Event::Type::Departed});
			if (m_session)
				m_session->Close();
			break;
		}
		m_state = State::LoggedOut;
		Log("[zone]    logged out");
		events.push_back({Event::Type::LoggedOut});
		// Still open for what eqgame sends after DoMainLoop ends (ProcessGameLoop's 0xca: the group
		// and raid left); FinishLogout, or the next Pump, closes it.
		m_logout_pending = true;
		break;
	default:
		break;
	}
}

bool ZoneSession::NextReplayed(uint16_t &opcode, std::vector<uint8_t> &data)
{
	uint64_t elapsed = NowMs() - m_started_ms;
	const auto &packets = m_replay->packets;
	while (m_replay_next < packets.size()) {
		const LoggedPacket &p = packets[m_replay_next];
		if (p.ms > elapsed)
			return false;
		++m_replay_next;
		// What we sent then, and the zone letting that session go (it camped or zoned), are skipped.
		if (p.outgoing || p.opcode == ZoneOp::LogoutReply)
			continue;
		opcode = p.opcode;
		data = p.data;
		return true;
	}
	if (!m_replay_finished) {
		m_replay_finished = true;
		Log("[zone] replay finished; staying in the zone");
	}
	return false;
}

void ZoneSession::FinishLogout()
{
	if (!m_logout_pending)
		return;
	m_logout_pending = false;
	if (m_session)
		m_session->Close();
}

void ZoneSession::Pump(int timeout_ms, std::vector<Event> &events)
{
	FinishLogout();
	if ((!m_session && !m_replay) || m_state == State::Idle || m_state == State::Failed || m_state == State::LoggedOut)
		return;

	for (;;) {
		AppPacket packet;
		RdpSession::Status status;
		if (m_replay)
			status = NextReplayed(packet.opcode, packet.data) ? RdpSession::Status::Packet : RdpSession::Status::Timeout;
		else
			status = m_session->Receive(packet, timeout_ms);
		timeout_ms = 0;
		if (status == RdpSession::Status::Timeout)
			break;
		if (status == RdpSession::Status::Closed) {
			if (m_state == State::Departing) {
				m_state = State::LoggedOut;
				events.push_back({Event::Type::Departed});
				return;
			}
			if (m_state == State::Camping) {
				// The zone may just drop the connection once the logout is processed.
				m_state = State::LoggedOut;
				events.push_back({Event::Type::LoggedOut});
				return;
			}
			char text[64];
			snprintf(text, sizeof(text), "connection closed (reason 0x%08x)", m_session->DisconnectReason());
			Fail(events, text);
			return;
		}

		bool chatty = packet.opcode == ZoneOp::MobUpdate || packet.opcode == ZoneOp::ClientUpdate ||
		              packet.opcode == ZoneOp::HPUpdate || packet.opcode == ZoneOp::ManaChange ||
		              packet.opcode == ZoneOp::Animation;
		if (!chatty || m_verbose) {
			char header[96];
			snprintf(header, sizeof(header), "[zone] <- %s (0x%04x) %zu bytes", ZoneOpcodeName(packet.opcode), packet.opcode,
				packet.data.size());
			Log(header);
		}
		if (m_verbose)
			HexDump(packet.data);
		if (m_recorder)
			m_recorder->Write(false, packet.opcode, packet.data.data(), packet.data.size());
		RecordPacket(false, packet.opcode, packet.data.size());
		HandlePacket(packet.opcode, packet.data, events);
		if (m_state == State::Failed || m_state == State::LoggedOut)
			return;

		// EnterZone requests the zone header once the profile and our spawn are in (after loading the zone).
		if (m_state == State::Entering && m_have_profile && m_have_zone_entry && !m_sent_req_new_zone) {
			m_sent_req_new_zone = true;
			Send(ZoneOp::ReqNewZone, m_character.c_str(), m_character.size() + 1, "OP_ReqNewZone");
		}
	}

	if ((m_state == State::InZone || m_state == State::Camping) && m_have_movement)
		SendMovement(NowMs());
	if (m_state == State::InZone || m_state == State::Camping)
		SendSteered(NowMs());
	while (m_replay && !m_replay_later.empty() && NowMs() >= m_replay_later.front().due_ms) {
		m_replay_answers.emplace_back(m_replay_later.front().opcode, std::move(m_replay_later.front().body));
		m_replay_later.pop_front();
	}
	while (m_replay && !m_replay_answers.empty() && m_state == State::InZone) {
		auto answer = std::move(m_replay_answers.front());
		m_replay_answers.pop_front();
		HandlePacket(answer.first, answer.second, events);
	}
	if (m_replay && m_replay_target) {
		Event e(Event::Type::TargetChanged);
		e.id = m_replay_target;
		m_replay_target = 0;
		events.push_back(e);
	}
	if (m_replay && m_state == State::ZoneRequested) {
		// No zone to ask: "not ready".
		m_state = State::InZone;
		Event e(Event::Type::ZoneDenied);
		e.value = -1;
		events.push_back(e);
	}
	if (m_state == State::Entering && !(m_have_profile && m_have_zone_entry) && NowMs() - m_started_ms > ZoneInfoTimeoutMs)
		Fail(events, "timed out waiting for the profile and our spawn", true);
	// The zone gives up on world after a while and answers "not ready"; this is in case it never answers.
	if (m_state == State::ZoneRequested && NowMs() - m_zone_state_ms > 60000) {
		m_state = State::InZone;
		Event e(Event::Type::ZoneDenied);
		e.value = -1;
		events.push_back(e);
	}
	if (m_state == State::Departing && NowMs() - m_zone_state_ms > 10000) {
		// No OP_LogoutReply; the zone drops us on its own timer anyway.
		m_state = State::LoggedOut;
		events.push_back({Event::Type::Departed});
		if (m_session)
			m_session->Close();
	}
	// DoPassageOfTime: the camp's timer run out, OP_Logout. We stay in the zone until then.
	if ((m_state == State::InZone || m_state == State::Camping) && m_camp_started_ms != 0 && CampRemainingMs() == 0) {
		m_camp_started_ms = 0; // send once
		m_state = State::Camping;
		Send(ZoneOp::Logout, nullptr, 0, "OP_Logout");
		// DoMainLoop's next pass, DAT_00799777 set: alive (no DeathTimer), ZoneEnter where we are,
		// SavePCForce and OP_DeleteSpawn; then wait_for_disconnect.
		if (!m_logout_dead && m_profile_bytes.size() >= ProfileSize) {
			PrepareSave();
			std::vector<uint8_t> profile = CurrentProfile();
			m_save_enter.reset();
			Send(ZoneOp::SaveOnZoneReq, profile.data() + 4, 0x2104, "OP_SaveOnZoneReq");
			Send(ZoneOp::DeleteSpawn, &m_my_id, sizeof(m_my_id), "OP_DeleteSpawn (leaving)");
		}
		if (m_replay) { // no zone to answer
			m_state = State::LoggedOut;
			events.push_back({Event::Type::LoggedOut});
		}
	}
}

namespace
{
	// eqgame's 30 inventory pointers (EQ_Character+0xd78) as the zone numbers them: worn 1..21,
	// general 22..29, the cursor; a bag's items in 250 + (general - 22) * 10 + n (330 + n on the
	// cursor). The bank's 8 (+0x20b4) are 2000..2007, their bags' 2030 + bank * 10 + n.
	int16_t BagSlot(int16_t slot, int n)
	{
		if (slot == 0)
			return static_cast<int16_t>(330 + n);
		if (slot >= 22 && slot <= 29)
			return static_cast<int16_t>(250 + (slot - 22) * 10 + n);
		if (slot >= 2000 && slot <= 2007)
			return static_cast<int16_t>(2030 + (slot - 2000) * 10 + n);
		return -1;
	}
}

void ZoneSession::DelLoreItemDup(int16_t keep_slot, int keep_bag, const ZoneItem &item)
{
	// DelLoreItemDup (@004f1266): a lore item ('*' first in its lore text) takes every other of the
	// same item out of the inventory and its bags (not where it is, nor what's at its own slot),
	// and every one from the bank and its bags; a bag taken goes with all in it.
	if (item.lore.empty() || item.lore[0] != '*')
		return;
	const uint16_t id = item.id;
	auto erase_bag = [&](int16_t slot) {
		m_items.erase(slot);
		for (int n = 0; n < 10; ++n)
			if (int16_t in = BagSlot(slot, n); in >= 0)
				m_items.erase(in);
	};
	auto sweep = [&](int16_t slot, bool bank) {
		auto it = m_items.find(slot);
		if (it == m_items.end())
			return;
		for (int n = 0; n < 10; ++n) {
			int16_t in = BagSlot(slot, n);
			auto inside = in >= 0 ? m_items.find(in) : m_items.end();
			if (inside != m_items.end() && inside->second.id == id && (bank || slot != keep_slot || n != keep_bag))
				m_items.erase(inside);
		}
		it = m_items.find(slot);
		if (it != m_items.end() && it->second.id == id && (bank || slot != keep_slot))
			erase_bag(slot);
	};
	for (int16_t slot = 1; slot <= 29; ++slot)
		sweep(slot, false);
	sweep(0, false);
	for (int16_t slot = 2000; slot <= 2007; ++slot)
		sweep(slot, true);
}

void ZoneSession::CheckDupLoreItems()
{
	// CheckDupLoreItems (@004f13d2): each item of ours in turn (a bag's items before the bag), the
	// first of a lore item keeping it.
	auto check = [&](int16_t slot) {
		if (!m_items.count(slot))
			return;
		for (int n = 0; n < 10; ++n) {
			int16_t in = BagSlot(slot, n);
			auto inside = in >= 0 ? m_items.find(in) : m_items.end();
			if (inside != m_items.end()) {
				ZoneItem item = inside->second;
				DelLoreItemDup(slot, n, item);
			}
		}
		if (auto it = m_items.find(slot); it != m_items.end()) {
			ZoneItem item = it->second;
			DelLoreItemDup(slot, -1, item);
		}
	};
	for (int16_t slot = 1; slot <= 29; ++slot)
		check(slot);
	check(0);
}
