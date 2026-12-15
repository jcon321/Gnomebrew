// A GM's slash commands, and what the zone answers or does to a GM, as eqgame does them:
//   - /private (@004f9062, CEverQuest::send_private @005368d9), /broadcast (@004f416c, send_broadcast
//     @005384f1), /emotezone (@004fb964), /toggletell (@004fa597), /approval (@004f9673);
//   - /find (@004f9092), /goto (@004fa723), /summon (@004f8c9b), /zone (do_switchzone @004f43e2),
//     /servers (@004f43bc), /searchcorpse (@004f91a1), /delcorpse (@004f470f);
//   - /kick (@004f418d), /kill (@004f45af, CEverQuest_Kill @0053d9bb), /lastname (@004f4086),
//     /hideme (@004f4277), /height (@004f47b8), /becomenpc (do_becomenpc @004fcc2e);
//   - /viewpetition (@004f8e67) and /deletepetition (@004f8e8f), which anyone can use;
//   - HandleWorldMessage's 0x4069, 0x406d, 0x406e, 0x40c5, 0x40d2, 0x414f, 0x41a7, 0x41bf and 0x4263.
// InterpretCmd lets a command with a GM level through for any GM (IsGameMaster); the zone checks the
// account's status itself. /inquire, /praise and /warn do nothing: CSoulmarkWnd is only made for a GM
// with an EQUI_GUIDE.xml (CDisplay::InitGameUI), which TAKP's UI files don't have. The bodies' parts
// eqgame leaves unset are 0 here.

#include "frontend.h"
#include "item_display.h"
#include "opcodes.h"
#include "zone_names.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
	constexpr uint16_t AppearanceInvisible = 3, AppearanceHeight = 29; // SpawnAppearance types
	constexpr uint64_t ZoneAnswerMs = 60000;       // do_switchzone's wait
	constexpr uint64_t KillQuestionMs = 10000;     // CEverQuest_Kill's dialog

	std::string TrimName(const std::string &name) // CEverQuest::trimName: '_' a space, the digits gone
	{
		std::string out;
		for (char c : name)
			if (!std::isdigit(static_cast<unsigned char>(c)))
				out.push_back(c == '_' ? ' ' : c);
		return out;
	}

	bool SameText(const std::string &a, const std::string &b) // stricmp
	{
		return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
			return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
		});
	}

	// CEverQuest_GrabFirstWord: the next word off the front of `rest`.
	std::string GrabWord(std::string &rest)
	{
		size_t start = rest.find_first_not_of(" \t");
		if (start == std::string::npos) {
			rest.clear();
			return "";
		}
		size_t end = rest.find_first_of(" \t", start);
		std::string word = rest.substr(start, end == std::string::npos ? std::string::npos : end - start);
		size_t next = end == std::string::npos ? end : rest.find_first_not_of(" \t", end);
		rest = next == std::string::npos ? "" : rest.substr(next);
		return word;
	}

	void PutString(uint8_t *at, size_t size, const std::string &text) // strcpy, with room for its 0
	{
		std::memcpy(at, text.data(), std::min(text.size(), size - 1));
	}

	std::string CString(const std::vector<uint8_t> &data, size_t offset, size_t size)
	{
		if (offset >= data.size())
			return "";
		const char *text = reinterpret_cast<const char *>(data.data() + offset);
		return std::string(text, strnlen(text, std::min(size, data.size() - offset)));
	}

	template <typename T> T Read(const std::vector<uint8_t> &data, size_t offset)
	{
		T value{};
		if (offset + sizeof(T) <= data.size())
			std::memcpy(&value, data.data() + offset, sizeof(T));
		return value;
	}

	std::string Print(const char *format, double value)
	{
		char text[64];
		std::snprintf(text, sizeof(text), format, value);
		return text;
	}
}

const ZoneSpawn *FrontEnd::SpawnById(uint16_t id) const
{
	if (id == 0)
		return nullptr;
	if (id == m_zone.MySpawnId())
		return &m_zone.Self();
	auto it = m_zone.Spawns().find(id);
	return it != m_zone.Spawns().end() ? &it->second : nullptr;
}

uint16_t FrontEnd::SpawnNamed(const std::string &name) const
{
	// EQPlayer_get_player (@005081db): the whole name, any case, us too.
	for (const auto &[id, spawn] : m_zone.Spawns())
		if (SameText(spawn.name, name))
			return id;
	return SameText(m_zone.Self().name, name) ? m_zone.MySpawnId() : 0;
}

void FrontEnd::SendGmNamed(uint16_t opcode, const std::string &name)
{
	// GMKick_Struct, GMKill_Struct, GMDelCorpse_Struct: {char name[64], char gm[64], u8}.
	uint8_t body[129] = {};
	PutString(body, 64, name);
	PutString(body + 64, 64, m_zone.Self().name);
	m_zone.SendGm(opcode, body, sizeof(body), name);
}

void FrontEnd::GoAnonymous(uint16_t id, const std::string &word)
{
	// /anonymous (@004fc5d1) of a player: off, on, or turned over; not while roleplaying. The zone
	// hears SpawnAppearance 21 (EQMacEmu takes only our own) and ours is kept (SavePC); the name
	// sprites follow the spawns.
	const ZoneSpawn *spawn = SpawnById(id);
	if (!spawn || spawn->npc != 0)
		return;
	if (id != m_zone.MySpawnId() && m_zone.Self().gm == 0) {
		id = m_zone.MySpawnId();
		spawn = &m_zone.Self();
	}
	if (spawn->anon > 1) {
		ChatOut(EqString(13235, "You may not use /anonymous while roleplaying."), ChatType::Default);
		return;
	}
	auto starts = [&](uint32_t string, const char *text, size_t n) { // UTF8_strnicmp
		return SameText(word.substr(0, n), EqString(string, text).substr(0, n));
	};
	uint32_t anon = starts(12946, "off", 3) ? 0 : starts(12947, "on", 2) ? 1 : 1 - spawn->anon;
	if (id == m_zone.MySpawnId())
		ChatOut(anon == 0 ? EqString(13237, "You are no longer anonymous.") : EqString(13236, "You are now anonymous."),
			ChatType::Default);
	else
		ChatOut(anon == 0 ? FormatEqString(m_ui.eqstr, 13239, "%1 is no longer anonymous.", {TrimName(spawn->name)})
		                  : FormatEqString(m_ui.eqstr, 13238, "%1 is now anonymous.", {TrimName(spawn->name)}),
			ChatType::Default);
	m_zone.SendAppearance(id, 21, anon);
	if (id == m_zone.MySpawnId())
		SavePC(0xb);
}

void FrontEnd::GmHeight(const std::string &typed)
{
	// /height: our target's, or ours with none, to a number over 0. Only asked of the zone
	// (SpawnAppearance 29, truncated), which has the last word: EQMacEmu ignores it.
	float height = static_cast<float>(std::atof(typed.c_str()));
	const ZoneSpawn *spawn = SpawnById(Target());
	uint16_t id = spawn ? Target() : m_zone.MySpawnId();
	if (!spawn)
		spawn = &m_zone.Self();
	if (!(height > 0))
		return;
	ChatOut(FormatEqString(m_ui.eqstr, 12964, "Requesting to change %1's height from %2 to %3.",
				{spawn->name, Print("%f", spawn->size), Print("%f", height)}),
		ChatType::Default);
	m_zone.SendAppearance(id, AppearanceHeight, static_cast<uint32_t>(static_cast<int32_t>(height)));
}

void FrontEnd::GmBecomeNpc(const std::string &typed)
{
	if (typed.empty()) {
		ChatOut("FORMAT: /becomenpc <race#> [sex (M, F, N, N is default)] [material#] [head#] [face#] [height] [level max]",
			ChatType::Default);
		ChatOut("level max is the highest level character that can attack you, and the highest level character that you can "
		        "attack (60 is default).",
			ChatType::Default);
		return;
	}
	uint16_t id = Target();
	const ZoneSpawn *spawn = SpawnById(id);
	if (!spawn) {
		ChatOut("You must first select a target to change.", ChatType::Red);
		return;
	}
	if (spawn->npc != 0 && !spawn->name.empty() && std::isdigit(static_cast<unsigned char>(spawn->name.back()))) {
		ChatOut("You can only change PCs.", ChatType::Red);
		return;
	}
	std::string name = spawn->name, rest = typed;
	std::string words[7]; // race, sex, material, head, face, height, level max
	for (std::string &word : words)
		word = GrabWord(rest);
	int race = std::atoi(words[0].c_str());
	char sex = words[1].empty() ? 'N' : static_cast<char>(std::toupper(static_cast<unsigned char>(words[1][0])));

	// Illusion_Struct (20 bytes), all that isn't typed -1 (as it was).
	uint8_t look[20];
	std::memset(look, 0xff, sizeof(look));
	int16_t race16 = static_cast<int16_t>(race);
	std::memcpy(look, &id, 2);
	std::memcpy(look + 2, &race16, 2);
	look[4] = sex == 'M' ? 0 : sex == 'F' ? 1 : 2;
	if (!words[2].empty())
		look[5] = static_cast<uint8_t>(std::atoi(words[2].c_str()));
	if (!words[3].empty())
		look[6] = static_cast<uint8_t>(std::atoi(words[3].c_str()));
	if (!words[4].empty()) {
		int16_t face = static_cast<int16_t>(std::atoi(words[4].c_str()));
		std::memcpy(look + 8, &face, 2);
	}
	m_zone.SendGm(ZoneOp::Illusion, look, sizeof(look), name + " race " + std::to_string(race));
	ChatOut("Changing " + name + " to race: " + RaceDescription(m_game_values, race) + ".", ChatType::Default);
	if (!words[5].empty())
		GmHeight(words[5]);

	int32_t level = words[6].empty() ? 0x41 : std::atoi(words[6].c_str());
	if (id == m_zone.MySpawnId())
		m_zone.EditProfile().npc_max_level = level; // ActorInfo+0x420, read of us alone
	ChatOut(name + " is now able to kill anyone (or be killed) as if they were an NPC.", ChatType::Default);
	uint8_t become[8] = {};
	std::memcpy(become, &id, 2);
	std::memcpy(become + 4, &level, 4);
	m_zone.SendGm(ZoneOp::GMBecomeNPC, become, sizeof(become), name + " to level " + std::to_string(level));
}

void FrontEnd::GmCommand(const std::string &command, const std::string &args)
{
	auto say = [this](uint32_t id, const char *text, const std::vector<std::string> &with, int type) {
		ChatOut(FormatEqString(m_ui.eqstr, id, text, with), type);
	};
	const ZoneSpawn *target = SpawnById(Target());
	const std::string &me = m_zone.Self().name;
	// Who a command is for: the name typed, or our target's.
	const std::string who = args.empty() && target ? target->name : args;
	bool nobody = who.empty();
	// /find and /goto: the one named is our target too when they're here.
	auto target_named = [&] {
		if (uint16_t id = args.empty() ? 0 : SpawnNamed(args))
			SetTarget(id);
	};
	// GMSummon_Struct with only its names set.
	auto send_names = [&](uint16_t opcode) {
		uint8_t body[152] = {};
		PutString(body, 64, who);
		PutString(body + 64, 64, me);
		m_zone.SendGm(opcode, body, sizeof(body), who);
	};
	auto is_on = [&] { return SameText(args, EqString(12947, "on")); };
	auto is_off = [&] { return SameText(args, EqString(12946, "off")); };

	if (command == "/private" || command == "/broadcast") {
		// SendNewText on channel 11 or 6, and our own echo.
		bool gmsay = command == "/private";
		std::string text = PercentConvert(args);
		m_zone.SendChannel(gmsay ? 11 : 6, "", text);
		if (gmsay)
			say(12327, "You GMSAY, '%1'", {text}, ChatType::White);
		else
			say(12340, "You broadcast, '%1'", {text}, ChatType::Default);
	}
	else if (command == "/emotezone") {
		uint8_t body[512] = {};
		PutString(body, sizeof(body), args);
		m_zone.SendGm(ZoneOp::GMEmoteZone, body, sizeof(body), args);
	}
	else if (command == "/toggletell") {
		if (!is_on() && !is_off()) {
			say(13174, "Please specify if you want to turn tells 'on' or 'off'.", {}, ChatType::Default);
			return;
		}
		uint32_t on = is_on() ? 1 : 0;
		if (on)
			say(13172, "Asking server to turn ON your incoming tells.", {}, ChatType::Default);
		else
			say(13173, "Asking server to turn OFF all incoming tells for you.", {}, ChatType::Default);
		uint8_t body[68] = {};
		std::memcpy(body + 64, &on, 4);
		m_zone.SendGm(ZoneOp::GMToggle, body, sizeof(body), on ? "on" : "off");
	}
	else if (command == "/approval") {
		if (is_on())
			say(13137, "Approval *ON*.", {}, ChatType::Default);
		else if (is_off())
			say(13138, "Approval *OFF*.", {}, ChatType::Default);
		else {
			say(13139, "FORMAT: /approval <on/off>.", {}, ChatType::Default);
			return;
		}
		if (m_approval_off != is_off())
			SendApproval(is_off());
	}
	else if (command == "/find") {
		if (nobody)
			return;
		target_named();
		send_names(ZoneOp::GMFind);
		say(13114, "Searching for %1.", {who}, ChatType::Red);
	}
	else if (command == "/goto") {
		if (nobody)
			return;
		target_named();
		send_names(ZoneOp::GMGoto);
		if (args.empty())
			say(13176, "Teleporting to %1 (%2, %3, %4).",
				{who, Print("%6.2f", target->y), Print("%6.2f", target->x), Print("%6.2f", target->z)}, ChatType::Red);
		else
			say(13175, "Teleporting to %1.", {who}, ChatType::Red);
	}
	else if (command == "/summon") {
		if (nobody)
			return;
		ZoneMovement here = m_zone_view ? m_zone_view->Movement() : ZoneMovement{};
		m_zone.Summon(who, here.y, here.x, here.z);
		say(13105, "Summoning %1.", {who}, ChatType::Red);
	}
	else if (command == "/zone") {
		uint32_t zone = args.empty() || args.size() > 31 ? 0 : ZoneIdFromShortName(args);
		if (zone == 0) {
			say(12949, "Please type a valid zone name after your command.", {}, ChatType::Default);
			return;
		}
		// eqgame stops here up to a minute for the answer (ProcessMBox); ours carries on meanwhile,
		// and takes no other /zone.
		if (m_gm_zone.id != 0)
			return;
		m_gm_zone = {zone, args, m_now_ms + ZoneAnswerMs};
		uint8_t body[88] = {};
		std::memcpy(body + 64, &zone, 4);
		m_zone.SendGm(ZoneOp::GMZoneRequest, body, sizeof(body), args);
	}
	else if (command == "/servers") {
		uint16_t id = m_zone.MySpawnId();
		m_zone.SendGm(ZoneOp::GMServers, &id, sizeof(id), "");
	}
	else if (command == "/searchcorpse") {
		if (args.empty()) {
			say(13113, "Format: /searchcorpse <charactername>.", {}, ChatType::Yellow);
			return;
		}
		uint8_t body[132] = {};
		PutString(body + 64, 64, args);
		m_zone.SendGm(ZoneOp::GMSearchCorpse, body, sizeof(body), args);
		say(13115, "Searching zones for corpse of that name....", {}, ChatType::Yellow);
	}
	else if (command == "/delcorpse") {
		const ZoneSpawn *corpse = args.empty() ? target : SpawnById(SpawnNamed(args));
		if (!corpse || corpse->npc < 2) {
			say(12962, "The specified player must be a corpse in this zone.", {}, ChatType::Default);
			return;
		}
		SendGmNamed(ZoneOp::GMDelCorpse, who);
	}
	else if (command == "/kick") {
		if (nobody)
			return;
		SendGmNamed(ZoneOp::GMKick, who);
		say(12959, "Booting %1.", {who}, ChatType::Red);
	}
	else if (command == "/kill") {
		if (nobody)
			return;
		// An NPC or a corpse here at once; a player, or a name that isn't here, only after a Yes
		// (CEverQuest_Kill: category 0xd, nothing while the dialog's up).
		const ZoneSpawn *them = args.empty() ? target : SpawnById(SpawnNamed(args));
		if (them && them->npc != 0) {
			say(12961, "Killing %1.", {who}, ChatType::Red);
			SendGmNamed(ZoneOp::GMKill, who);
			return;
		}
		AskInGame(FormatEqString(m_ui.eqstr, 10006, "Kill %1, is this correct?", {who}), KillQuestionMs, [this, who](bool yes) {
			if (!yes)
				return;
			SendGmNamed(ZoneOp::GMKill, who);
			ChatOut(FormatEqString(m_ui.eqstr, 10007, "Killing %1.", {who}), ChatType::Red);
		});
	}
	else if (command == "/lastname") {
		if (args.empty()) {
			say(12952, "Format = /lastname targetname newlastname", {}, ChatType::Yellow);
			return;
		}
		std::string rest = args;
		std::string name = GrabWord(rest), last = GrabWord(rest);
		uint8_t body[196] = {}; // GMLastName_Struct, its response 0
		PutString(body, 64, name);
		PutString(body + 64, 64, me);
		PutString(body + 128, 32, last);
		m_zone.SendGm(ZoneOp::GMLastName, body, sizeof(body), name + " " + last);
		say(12953, "You have changed %1's last name to %2.", {name, last}, ChatType::Red);
	}
	else if (command == "/hideme") {
		if (!target) {
			say(12948, "You must target a player to turn invisible first.", {}, ChatType::Default);
			return;
		}
		uint16_t id = Target();
		uint32_t invisible = target->invis == 0 ? 1 : 0;
		if (invisible) {
			say(12950, "%1 is now Invisible.", {TrimName(target->name)}, ChatType::Yellow);
			GoAnonymous(id, "on");
		}
		else
			say(12951, "%1 is now Visible.", {TrimName(target->name)}, ChatType::Yellow);
		if (id == m_zone.MySpawnId()) {
			// eqgame sends this one before it fills it in, whatever was on the stack. EQMacEmu hides
			// us for a parameter of 0 and shows us for any other (Handle_OP_GMHideMe).
			uint8_t body[8] = {};
			uint32_t shown = invisible ? 0 : 1;
			std::memcpy(body, &id, 2);
			std::memcpy(body + 2, &AppearanceInvisible, 2);
			std::memcpy(body + 4, &shown, 4);
			m_zone.SendGm(ZoneOp::GMHideMe, body, sizeof(body), invisible ? "hidden" : "shown");
		}
		m_zone.SendAppearance(id, AppearanceInvisible, invisible); // and kept in the spawn
	}
	else if (command == "/height")
		GmHeight(args);
	else if (command == "/becomenpc")
		GmBecomeNpc(args);
	else if (command == "/viewpetition" || command == "/deletepetition") {
		const std::string &name = m_zone.Profile().name;
		m_zone.SendGm(command == "/viewpetition" ? ZoneOp::PetitionView : ZoneOp::PetitionDeleteMine, name.c_str(),
			name.size() + 1, "");
	}
}

void FrontEnd::SendApproval(bool off)
{
	uint8_t body[68] = {};
	uint32_t value = off ? 1 : 0;
	PutString(body, 64, m_zone.Profile().name);
	std::memcpy(body + 64, &value, 4);
	m_zone.SendGm(ZoneOp::GMApproval, body, sizeof(body), off ? "off" : "on");
	m_approval_off = off;
}

void FrontEnd::GmZoneAnswered(int32_t result)
{
	// do_switchzone once the zone has answered, or a minute has gone by: we ask to go, or it says why
	// not and saves us (SavePC 0x1f).
	GmZoneRequest asked = m_gm_zone;
	m_gm_zone = {};
	if (result == 1) {
		m_zone.SendGm(ZoneOp::GMZoneRequest2, &asked.id, sizeof(asked.id), asked.name);
		return;
	}
	uint32_t why = result == -2 ? 5049 : result == -3 ? 5050 : result == -6 ? 5052 : result == -7 ? 252 : 0;
	ChatOut(why ? EqString(why, "You can't enter that zone.")
	            : FormatEqString(m_ui.eqstr, 12960, "ERROR: Couldn't get safe coords for %1, unable to zone.", {asked.name}),
		ChatType::Red);
	SavePC(0x1f);
}

void FrontEnd::GmPassageOfTime()
{
	if (m_gm_zone.id != 0 && m_now_ms >= m_gm_zone.until_ms)
		GmZoneAnswered(-5);
}

void FrontEnd::GmMoved(const std::vector<uint8_t> &data, int32_t reason)
{
	// 0x406e and 0x40c5: off any boat and still at the place given (GMSummon_Struct's y, x and z), on
	// the floor there in this zone, else to the zone (MoveToZone "goto player" 5, "summon player" 3).
	// EQMacEmu sends neither: it teleports us (OP_RequestClientZoneChange).
	uint32_t zone = Read<uint32_t>(data, 132);
	float y = static_cast<float>(Read<int32_t>(data, 136)), x = static_cast<float>(Read<int32_t>(data, 140)),
	      z = static_cast<float>(Read<int32_t>(data, 144));
	bool here = zone == m_zone.Profile().zone_id;
	m_zone.SetBoat("");
	if (m_zone_view)
		m_zone_view->SpellMove(x, y, z + (here ? 1 : 0), m_zone_view->Movement().heading, here);
	if (!here)
		MoveToZone(zone, reason);
}

void FrontEnd::GmPacket(uint16_t opcode, const std::vector<uint8_t> &data)
{
	switch (opcode) {
	case ZoneOp::GMFind:
		// The packet's y goes in as "x", its x as "y", as eqgame has them.
		if (data[128] != 0)
			ChatOut(FormatEqString(m_ui.eqstr, 2134, "Player is in zone %1 at x = %2 y = %3 z = %4.",
						{ShortZoneName(Read<uint32_t>(data, 132)), std::to_string(Read<int32_t>(data, 136)),
							std::to_string(Read<int32_t>(data, 140)), std::to_string(Read<int32_t>(data, 144))}),
				10);
		else
			ChatOut(EqString(2135, "Could not locate player with that name."), 10);
		break;
	case ZoneOp::GMKick:
		// EQMacEmu hands it to everyone here: only the one named goes. The connection closed and the
		// game ended, as /quit ends it.
		if (!SameText(CString(data, 0, 64), m_zone.Self().name))
			break;
		ChatOut(EqString(1392, "Thou hast been expelled by the gods!"), 10);
		Log("*** DISCONNECTING: Thou hast been expelled by the gods!");
		m_zone.Close();
		m_quit = true;
		break;
	case ZoneOp::GMGoto:
		// Only as ourselves (or on a horse), with StunnedState 0 and control of ourselves.
		if (m_stunned || m_frozen || m_knocked_out || m_dead || m_zone.Self().stance == 102 ||
			(m_zone_view && m_zone_view->Steered() != 0))
			break;
		GmMoved(data, 5);
		break;
	case ZoneOp::GMSummon:
		ChatOut(EqString(1393, "You have been summoned!"), ChatType::Yellow);
		GmMoved(data, 3);
		break;
	case ZoneOp::GMSearchCorpse:
		ChatOut("Corpse: " + CString(data, 64, 64) + " in zone: " + ShortZoneName(Read<uint32_t>(data, 128)), ChatType::Yellow);
		break;
	case ZoneOp::GMZoneRequest: {
		// Ours and for the zone we asked about: a yes puts us at its safe place already, off any boat
		// and still, and then we ask to go.
		if (m_gm_zone.id == 0)
			break;
		int32_t result = Read<int32_t>(data, 84);
		if (result == 1 && Read<uint32_t>(data, 64) == m_gm_zone.id && SameText(CString(data, 0, 64), m_zone.Profile().name)) {
			m_zone.SetBoat("");
			if (m_zone_view)
				m_zone_view->SpellMove(Read<float>(data, 72), Read<float>(data, 68), Read<float>(data, 76), Read<float>(data, 80), false);
		}
		GmZoneAnswered(result);
		break;
	}
	case ZoneOp::PetitionText: // {name, text}
		ChatOut(FormatEqString(m_ui.eqstr, 5058, "Your petition text is : %1",
					{CString(data, CString(data, 0, data.size()).size() + 1, data.size())}),
			ChatType::Default);
		break;
	case ZoneOp::LevelSet: {
		// LevelUpAffects: full mana and HP (without buffs), and the line.
		m_zone.EditProfile().mana = static_cast<int16_t>(m_game_values.MaxMana());
		m_zone.ModifyHp(m_game_values.MaxHp(false) - m_zone.BaseHp());
		if (m_zone.Profile().deity != 20000)
			ChatOut(FormatEqString(m_ui.eqstr, 12932, "You are now level %1!", {std::to_string(m_zone.Profile().level)}),
				ChatType::Default);
		m_abilities.RefreshSelect();
		break;
	}
	case ZoneOp::AbilityChange: // someone else's
		if (Read<int32_t>(data, 8) < 0)
			ChatOut(EqString(12915, "Ability change operation failed.  Please try again."), ChatType::Yellow);
		else
			ChatOut(EqString(12916, "Ability change operation successful.  Target's ability score has been adjusted."),
				ChatType::Yellow);
		break;
	default:
		break;
	}
}
