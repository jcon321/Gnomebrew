#pragma once

// One character's way through the servers, with no waiting: login, world, a zone, the next zone. Pump() moves
// it on, so one loop runs many. It logs in again, later each time, when a connection is lost.
//
// Bots play on this computer only: Start refuses any login server but 127.0.0.1, and the world is looked for
// there too, whatever address the server list names.

#include "character_state.h"
#include "login_client.h"
#include "world_client.h"
#include "zone_session.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct BotAccount
{
	std::string user, password;
	std::string character;
	uint8_t create_class = 0; // over 0: made, with this class, when the account doesn't have it
	uint16_t create_race = 1;
	uint8_t create_gender = 0;
	uint8_t create_face = 0;
	std::string host = "127.0.0.1";
	uint16_t login_port = 6000, world_port = 9000;
};

class BotConnection
{
public:
	enum class State { Offline, LoggingIn, AtWorld, Entering, InZone, Zoning, Camping, Failed };
	static const char *StateName(State state);

	using Log = std::function<void(const std::string &)>;
	BotConnection(BotAccount account, const SpellFile *spells, Log log);

	void SetVerbose(bool verbose) { m_verbose = verbose; } // every packet's line
	void SetStringTable(const EqStr *strings) { m_strings = strings; } // optional: messages as text
	void SetRecordDir(const std::string &dir) { m_record_dir = dir; }

	bool Start(uint64_t now_ms); // false: not a local server
	void Camp();                 // out of the game properly: 30 s, then Offline
	void CancelCamp();           // and back, while it's still in the zone
	// The character off the server for good: out of the game if it's in it, then in again as far as the
	// character list, and out once it isn't on it. Camp and CancelCamp do nothing from here on.
	void Delete();
	bool Deleting() const { return m_delete; }
	bool Deleted() const { return m_deleted; }
	// Trades characters with whoever runs `zone` (both in one): the session, the account and the way back
	// through world. The rest of `state` is Bot's.
	void SwapCharacter(ZoneSession &zone, CharacterState &state);
	// `may_login`: a login may begin now (they go one at a time). The zone's events, to act on.
	void Pump(uint64_t now_ms, bool may_login, std::vector<ZoneSession::Event> &events);

	State GetState() const { return m_state; }
	bool LoggingIn() const; // between the login server and the first zone
	bool InZone() const { return m_state == State::InZone; }
	bool Finished() const { return m_state == State::Offline && !m_wanted; }
	bool NoCharacter() const { return m_no_character; } // the last login found none, and we weren't to make one
	bool GivenUp() const { return !m_wanted; } // on its way out, or failed for good
	const std::string &Problem() const { return m_problem; } // the last failure
	// The last failure is only the login server making our account, which it turns down that once.
	bool MakingAccount() const { return m_state == State::Failed && m_account.create_class != 0 && m_rejections == 1; }
	// Hit points now, with what's worn (GameValues::CurHp).
	static int CurrentHp(const ZoneSession &zone);
	bool Made() const { return m_created; } // this login (or one before it) made the character
	int ZonesEntered() const { return m_zones_entered; }
	const BotAccount &Account() const { return m_account; }
	ZoneSession &Zone() { return *m_zone; } // while InZone, Zoning or Camping
	const ZoneSession &Zone() const { return *m_zone; }

private:
	void To(State state);
	void Leave(); // camps, if it's in a zone
	void Fail(uint64_t now_ms, const std::string &why, bool may_retry = true);
	void PumpLogin(uint64_t now_ms);
	void PumpWorld(uint64_t now_ms);
	void PumpZone(uint64_t now_ms, std::vector<ZoneSession::Event> &events);
	void WatchOurHealth(size_t first, std::vector<ZoneSession::Event> &events);
	bool Create();

	BotAccount m_account;
	const SpellFile *m_spells;
	const EqStr *m_strings = nullptr;
	Log m_log;
	bool m_verbose = false;
	std::string m_record_dir;
	State m_state = State::Offline;
	bool m_wanted = false;     // we're to be in the game
	bool m_played = false;     // the login server's asked for the world
	bool m_created = false;
	bool m_delete = false, m_deleted = false;
	bool m_delete_sent = false; // on this world connection
	bool m_no_character = false;
	int m_rejections = 0;      // a new account's first login is always one
	bool m_dead = false;       // since the zone was entered
	int m_failures = 0;        // in a row
	uint64_t m_retry_ms = 0;
	uint64_t m_camp_ms = 0;    // since when we camp
	std::string m_problem;
	int m_zones_entered = 0;
	LoginResult m_login_result;
	std::unique_ptr<LoginSession> m_login;
	std::unique_ptr<WorldSession> m_world;
	std::unique_ptr<ZoneSession> m_zone;
};

// The human of a class whom CreateCharacter takes: the rules' first deity and city, the base stats.
NewCharacter MakeCharacter(const std::string &name, uint8_t class_id, uint16_t race = 1, uint8_t gender = 0, uint8_t face = 0);
