#pragma once

#include "creation_rules.h"
#include "login_client.h"
#include "zone_session.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class RdpSession;

// One slot of CharacterSelect_Struct (common/eq_packet_structs.h in EQMacEmu).
struct CharacterSlot
{
	std::string name;
	uint8_t level = 0;
	uint8_t class_id = 0;
	uint16_t race = 0;
	uint32_t zone = 0;
	uint8_t gender = 0;
	uint8_t face = 0;
	uint16_t deity = 0;
	uint32_t equip[9] = {}; // material per slot: head, chest, arms, wrists, hands, legs, feet, primary, secondary
	uint32_t tint[9] = {};  // 0xFFRRGGBB when tinted
	// The Luclin models' hair and beard style and color, and eye colors.
	uint8_t hair_color = 0xff, beard_color = 0xff, eye_color1 = 0xff, eye_color2 = 0xff, hair_style = 0xff, beard = 0xff;

	bool Empty() const { return name.empty() || name == "<none>"; }
};

// What character creation sends. The defaults are a legal Human Warrior of
// deity 201 starting in Qeynos (zone 1) on an EQMacEmu database.
struct NewCharacter
{
	std::string name;
	uint16_t race = 1;
	uint16_t class_id = 1;
	uint8_t gender = 0;
	uint16_t deity = 201;
	StartPoint start;
	int16_t str = 85, sta = 110, cha = 75, dex = 75, int_ = 75, agi = 80, wis = 75;
	uint8_t face = 0;
	// The Luclin features (EQ_PC +0x152e..0x1533), what FinalizeNewPCAndSendToWorld leaves there.
	uint8_t hair_style = 0, hair_color = 0, beard = 0, beard_color = 0, eye_color1 = 0, eye_color2 = 0;
};

const char *ClassName(uint8_t class_id);
const char *RaceName(uint16_t race);

// One world server connection, driven by Pump(). Mirrors WorldAuthenticate and
// CEverQuest::DoCharacterSelection in eqgame.exe.
class WorldSession
{
public:
	enum class State { Idle, Authenticating, CharacterSelect, ApprovingName, Creating, EnteringWorld, ZoneHandoff, Failed };

	struct Event
	{
		enum class Type
		{
			Approved,       // OP_ApproveWorld: the session key was accepted
			Characters,     // Characters() changed (OP_SendCharInfo)
			ZoneServer,     // ZoneAddress()/ZonePort() are set; the world connection is closed
			ZoneUnavailable,
			CharacterCreated, // the new list follows as a Characters event
			CreateFailed,     // text says why; the session stays at character select
			ChatServer,       // OP_SetChatServer: text is "host,port,shortname.character,key"
			Error,          // the session is over
		};
		// Why an Error: the connection closed, a wait for the server ran out, or the server said no
		// (and our own wait on a character being made).
		enum class Reason { Disconnected, NotResponding, Refused };
		Type type;
		std::string text;
		Reason reason = Reason::Disconnected;
	};

	WorldSession();
	~WorldSession();

	void SetLogger(std::function<void(const std::string &)> logger) { m_log = std::move(logger); }
	void SetVerbose(bool verbose) { m_verbose = verbose; }

	bool Begin(const std::string &host, uint16_t port, const std::string &session_name, const std::string &key);
	// Back to world after leaving a zone (the zoning flag in OP_SendLoginInfo): world answers with
	// the character it has in the game, we enter the world as it, and it sends the new zone's
	// address (a ZoneServer event), skipping character select.
	bool BeginZoning(const std::string &host, uint16_t port, const std::string &session_name, const std::string &key,
		const std::string &character);
	void Pump(int timeout_ms, std::vector<Event> &events);
	bool EnterWorld(const std::string &character);
	bool DeleteCharacter(const std::string &character);
	// OP_ApproveName, then OP_CharacterCreate once the name is approved.
	bool CreateCharacter(const NewCharacter &character);
	void Logout(); // OP_WorldLogout, then close
	void Close();

	State GetState() const { return m_state; }
	const std::vector<CharacterSlot> &Characters() const { return m_characters; }
	uint32_t Expansions() const { return m_expansions; }
	uint32_t ServerType() const { return m_server_type; } // OP_LogServer: the ruleset (2 and 4 are team PvP)
	void SetServerTypeForTests(uint32_t type) { m_server_type = type; } // the preview's
	bool StrictNames() const { return m_strict_names; }   // OP_LogServer: no four consonants in a row
	bool Gibberish() const { return m_gibberish; }        // OP_LogServer +16 (DAT_0079976c): HearBabel garbles
	bool FvRules() const { return m_fv_rules; }           // OP_LogServer: no drop items can be dropped (@0079975c)
	bool AutoIdentify() const { return m_auto_identify; } // OP_LogServer: items show their lore (@00799764)
	bool TestServer() const { return m_test_server; }     // OP_LogServer: a test server (@00799760: raids for all)
	const std::string &WorldShortName() const { return m_world_short_name; }
	const std::string &Motd() const { return m_motd; }
	// DoMainLoop as a zone is entered: the MOTD that came since character select, once ("" after
	// that, and for none or "~").
	std::string TakeEnteringMotd();
	// OP_GuildsList, asked for as we enter the world: for the zone (ZoneSession::SetGuilds).
	const GuildNames &Guilds() const { return m_guilds; }
	const std::vector<uint8_t> &GuildsPacket() const { return m_guilds_packet; } // as it came
	const std::string &ZoneAddress() const { return m_zone_address; }
	uint16_t ZonePort() const { return m_zone_port; }
	const std::string &EnteringCharacter() const { return m_entering; }
	const std::string &ChatServer() const { return m_chat_server; } // the latest OP_SetChatServer

private:
	void Log(const std::string &line);
	void Fail(std::vector<Event> &events, const std::string &text, Event::Reason reason = Event::Reason::Disconnected);
	bool Send(uint16_t opcode, const void *body, size_t size, const std::string &what);
	void RequestGuilds();

	std::unique_ptr<RdpSession> m_session;
	State m_state = State::Idle;
	bool m_approved = false;
	bool m_zoning = false;
	std::vector<CharacterSlot> m_characters;
	uint32_t m_expansions = 0;
	uint32_t m_server_type = 0;
	bool m_gibberish = false;
	bool m_strict_names = false;
	bool m_fv_rules = false, m_auto_identify = false, m_test_server = false;
	std::string m_world_short_name;
	std::string m_motd;
	std::string m_motd_entering = "~"; // DAT_0079978a: "~" from character select until OP_MOTD comes
	GuildNames m_guilds;
	std::vector<uint8_t> m_guilds_packet;
	std::string m_entering;
	std::string m_chat_server;
	NewCharacter m_new_character;
	std::string m_zone_address;
	uint16_t m_zone_port = 0;
	uint64_t m_wait_started_ms = 0;
	std::function<void(const std::string &)> m_log;
	bool m_verbose = false;
};

struct WorldOptions
{
	std::string host;           // defaults to the address from the server list
	uint16_t port = 9000;       // the client has no port in the server list; world listens on 9000
	std::string character;      // if set, send OP_EnterWorld for this character
	std::string create;         // if set, first create this character (a Human Warrior)
	uint8_t create_class = 1;   // or a Human of this class: its first deity and city, base stats
	int idle_seconds = 0;       // stay at character select this long when not entering world
	bool verbose = false;
	int timeout_ms = 10000;
};

struct ZoneHandoff
{
	std::string character;
	std::string address;
	uint16_t port = 0;
	GuildNames guilds;                  // the world's OP_GuildsList, for ZoneSession::SetGuilds
	std::vector<uint8_t> guilds_packet;
	std::string chat_server;            // OP_SetChatServer's text, empty when none came
};

// Blocking helper for the console client.
bool RunWorld(const LoginResult &login, const WorldOptions &options, ZoneHandoff &handoff);
