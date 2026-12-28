// gnomebrew-bots: headless bots from a console, against a server on this computer. For testing the bots
// library; in the game it runs inside Gnomebrew.

#include "load_meter.h"
#include "party.h"
#include "skills.h"
#include "strikes.h"

#include "eqstr.h"
#include "spell_file.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

namespace
{
	std::atomic<bool> g_stop{false};

	uint64_t NowMs()
	{
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	void Usage(const char *argv0)
	{
		fprintf(stderr,
			"usage: %s --eqdir DIR (--leader USER:PASS:NAME | --follow NAME) --bot USER:PASS:NAME[:CLASS]...\n"
			"  --eqdir DIR           the EQ install (spells_en.txt)\n"
			"  --maps DIR            the server's Maps, for ways round the walls (none: straight lines)\n"
			"  --bot U:P:NAME[:N]    a bot. With N it's made first when the account hasn't got it, a Human of\n"
			"                        class N (2 cleric). A new account is made at its first login\n"
			"  --follow NAME         the bots follow NAME, who plays with their own client\n"
			"  --leader U:P:NAME     or a character run here, which does what --script says\n"
			"  --script FILE         the leader's steps, one a line ('#' first: a comment):\n"
			"      wait S            do nothing for S seconds\n"
			"      say TEXT          (a GM's #commands too)\n"
			"      target NAME|self  the nearest spawn whose name starts so\n"
			"      invite NAME       into the group\n"
			"      walk X Y [Z]      straight there, at a run (over the ground, with --maps)\n"
			"      zone ID           ask to zone, where they stand\n"
			"      attack NAME|NAME  target the nearest NPC whose name starts so (or so) and fight it to the end,\n"
			"        [S]             or with S for that many seconds\n"
			"      together S        fail unless every bot is within 40 of us in S seconds\n"
			"      healed P S        fail unless we're at P percent in S seconds\n"
			"      died NAME S       fail unless the bot has died since the start, and is in a zone again, in S\n"
			"      drill on|off      the bots cast their cheapest heal on us over and over\n"
			"      come, sync, buff  as /bot come all, sync all and buff all\n"
			"      rez               as /bot rez\n"
			"      choose KIND C     as /bot buffs all: C is always, never or auto\n"
			"      stay, follow      as /bot stay and /bot follow\n"
			"      walls [N]         with --maps: how often each bot has gone through a wall since the last one (over N:\n"
			"                        fail), and how often it was under the ground\n"
			"      blows [P]         from where each bot has swung since the last one, and fail under P percent from\n"
			"                        behind\n"
			"      buffs             print what's on everyone, with the minutes left\n"
			"      measure NAME      from here to 'measure end': CPU, the loop, casts and traffic\n"
			"  --seconds S           stop after S seconds (default: at the script's end, or Ctrl-C)\n"
			"  --login HOST[:PORT]   the login server (127.0.0.1:6000; nowhere but this computer)\n"
			"  --record DIR          every zone session's packets to DIR\n"
			"  -v                    every packet's line\n"
			"Camps everyone out at the end (30 s). Exit 0: every step worked.\n",
			argv0);
	}

	bool ParseAccount(const std::string &text, BotAccount &account)
	{
		std::vector<std::string> parts;
		std::stringstream in(text);
		for (std::string part; std::getline(in, part, ':');)
			parts.push_back(part);
		if (parts.size() < 3 || parts.size() > 4 || parts[0].size() > 19 || parts[1].size() > 19)
			return false;
		account.user = parts[0];
		account.password = parts[1];
		account.character = parts[2];
		account.create_class = parts.size() == 4 ? static_cast<uint8_t>(atoi(parts[3].c_str())) : 0;
		return true;
	}

	// From where the bots have swung at their enemies, and what those did about it.
	class Blows
	{
	public:
		struct Count
		{
			int front = 0, side = 0, back = 0; // Mob::InFrontMob's 56 degrees, BehindMob's 90
			std::map<int, int> strikes; // by skill, those on the combat timer
			int dodged = 0, parried = 0, blocked = 0, riposted = 0;
			int All() const { return front + side + back; }
		};
		void Look(Party &party)
		{
			for (auto &bot : party.Bots()) {
				if (!bot->Connection().InZone())
					continue;
				const ZoneSession &zone = bot->Connection().Zone();
				const ZoneProfile &me = zone.Profile();
				for (const ZoneSession::Event &event : bot->Events()) {
					auto it = zone.Spawns().find(event.cast.target);
					if (event.type != ZoneSession::Event::Type::Damaged || event.cast.caster != zone.MySpawnId() || event.cast.type == 231 ||
						it == zone.Spawns().end() || it->second.npc != 1)
						continue;
					Count &c = m_bots[bot->Name()];
					const float off = OffFront({it->second.x, it->second.y, it->second.z}, it->second.heading, {me.x, me.y, me.z});
					++(off < 56 ? c.front : off > 90 ? c.back : c.side);
					if (Skills::Get(event.cast.type).type == Skills::Combat)
						++c.strikes[event.cast.type];
					switch (event.cast.damage) {
					case -1: ++c.blocked; break;
					case -2: ++c.parried; break;
					case -3: ++c.riposted; break;
					case -4: ++c.dodged; break;
					default: break;
					}
				}
			}
		}
		std::map<std::string, Count> Take() { return std::exchange(m_bots, {}); }

	private:
		std::map<std::string, Count> m_bots;
	};

	// How the bots have walked: what they went through, by the zone's walls.
	class Walked
	{
	public:
		struct Count
		{
			Place at;
			uint32_t zone = 0;
			int steps = 0, walls = 0, under = 0;
			float far = 0, deepest = 0;
		};
		void Look(Party &party)
		{
			for (auto &bot : party.Bots()) {
				Count &c = m_bots[bot->Name()];
				if (!bot->Connection().InZone()) {
					c.zone = 0;
					continue;
				}
				const ZoneProfile &me = bot->Connection().Zone().Profile();
				const ZoneRoutes *routes = party.Maps().In(me.zone_id);
				const Place at = {me.x, me.y, me.z};
				const float moved = Distance(at, c.at);
				if (routes && c.zone == me.zone_id && moved > 0.1f && moved < 20) { // further: the server moved it
					++c.steps;
					c.far += moved;
					if (!routes->Sees({c.at.x, c.at.y, c.at.z + 1}, {at.x, at.y, at.z + 1})) {
						++c.walls;
						printf("          %s through a wall: %.1f %.1f %.1f to %.1f %.1f %.1f, %s\n", bot->Name().c_str(), c.at.x, c.at.y, c.at.z,
							at.x, at.y, at.z, bot->Doing().c_str());
					}
				}
				if (routes && c.zone == me.zone_id && moved > 0.1f && moved < 20) {
					const float size = bot->Connection().Zone().Self().size;
					const float feet = at.z - (size > 0 ? size : 6) * 0.625f;
					if (float z = 0; routes->Walls().Floor({at.x, at.y, feet}, 8, 0, z) && z - feet > 0.5f) {
						++c.under;
						c.deepest = std::max(c.deepest, z - feet);
					}
				}
				c.at = at;
				c.zone = me.zone_id;
			}
		}
		std::map<std::string, Count> Take()
		{
			auto counts = m_bots;
			for (auto &[name, c] : m_bots)
				c.steps = c.walls = c.under = 0, c.far = c.deepest = 0;
			return counts;
		}

	private:
		std::map<std::string, Count> m_bots;
	};

	// The leader's script: a step at a time, true from Step once they're all done or one failed.
	class Script
	{
	public:
		bool Load(const std::string &path)
		{
			std::ifstream in(path);
			if (!in)
				return false;
			for (std::string line; std::getline(in, line);) {
				while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
					line.pop_back();
				if (!line.empty() && line[0] != '#')
					m_lines.push_back(line);
			}
			return true;
		}
		bool Failed() const { return m_failed; }

		bool Step(uint64_t now_ms, Party &party, LoadMeter &meter, Walked &walked, Blows &blows)
		{
			if (m_failed || m_next >= m_lines.size())
				return true;
			BotConnection &leader = *party.Leader();
			for (const auto &event : party.LeaderEvents()) {
				using Type = ZoneSession::Event::Type;
				if (event.type == Type::ZoneDenied)
					m_denied = true;
				if (!leader.InZone())
					continue;
				if (event.type == Type::Died && event.cast.target == leader.Zone().MySpawnId())
					return Fail("the leader died");
				if (event.type == Type::Died)
					leader.Zone().BecomeCorpse(event.cast.target, static_cast<uint16_t>(event.value));
				if (event.type == Type::Teleport && event.teleport.zone != leader.Zone().Profile().zone_id)
					leader.Zone().RequestZoneChange(event.teleport.zone, static_cast<int32_t>(event.teleport.type)); // #zone
				else if (event.type == Type::Teleport)
					Move(leader.Zone(), {event.teleport.x, event.teleport.y, event.teleport.z}, 0);
				if (event.type == Type::Message)
					printf("          [%s] %s\n", leader.Account().character.c_str(), event.text.c_str());
			}
			const std::string &line = m_lines[m_next];
			std::stringstream in(line);
			std::string verb;
			in >> verb;
			// Zoning ends in the next zone; everything else needs one to be in.
			if (!leader.InZone())
				return false;
			ZoneSession &zone = leader.Zone();
			if (!m_begun) {
				m_begun = true;
				m_begun_ms = m_step_ms = now_ms;
				m_zones = leader.ZonesEntered();
				m_denied = false;
				printf("         * %s\n", line.c_str());
			}
			const uint64_t spent = now_ms - m_begun_ms;
			auto rest = [&] {
				std::string text;
				std::getline(in >> std::ws, text);
				return text;
			};
			auto late = [&](double seconds) { return static_cast<double>(spent) > seconds * 1000; };

			if (verb == "wait") {
				double seconds = 0;
				in >> seconds;
				return late(seconds) && Done();
			}
			if (verb == "say") {
				zone.Say(rest());
				return Done();
			}
			if (verb == "drill") {
				const bool on = rest() == "on";
				for (auto &bot : party.Bots())
					bot->SetDrill(on);
				return Done();
			}
			if (verb == "come" || verb == "sync" || verb == "buff") {
				for (auto &bot : party.Bots()) {
					if (!bot->Connection().InZone())
						continue;
					if (verb == "come")
						bot->Come();
					else if (verb == "sync")
						bot->Sync(zone.Profile().level, leader.Account().character, now_ms);
					else
						party.TopUp(*bot, now_ms);
				}
				return Done();
			}
			if (verb == "rez") {
				const std::string why = party.RaiseAll(now_ms);
				return why.empty() ? Done() : Fail(why);
			}
			if (verb == "choose") {
				const std::string text = rest();
				const size_t space = text.find_last_of(' ');
				const BuffKind kind = BuffKindNamed(text.substr(0, space));
				const std::string choice = space == std::string::npos ? "" : text.substr(space + 1);
				if (kind == BuffKind::None || (choice != "always" && choice != "never" && choice != "auto"))
					return Fail("a kind of buff, then always, never or auto");
				for (auto &bot : party.Bots()) {
					BotOrders orders = bot->Orders();
					if (choice == "auto")
						orders.buffs.erase(BuffKindName(kind));
					else
						orders.buffs[BuffKindName(kind)] = choice == "always";
					party.Order(*bot, orders);
				}
				return Done();
			}
			if (verb == "stay" || verb == "follow") {
				for (auto &bot : party.Bots()) {
					BotOrders orders = bot->Orders();
					orders.stay = verb == "stay";
					party.Order(*bot, orders);
				}
				return Done();
			}
			if (verb == "blows") {
				int least = 0;
				in >> least;
				bool under = false;
				for (const auto &[name, c] : blows.Take()) {
					printf("          %s swung %d times from in front, %d from the side, %d from behind; dodged %d, parried %d, blocked %d, riposted %d\n",
						name.c_str(), c.front, c.side, c.back, c.dodged, c.parried, c.blocked, c.riposted);
					for (const auto &[skill, count] : c.strikes)
						printf("          %s: %d of them %s\n", name.c_str(), count, Strikes::Name(skill, 0));
					under |= c.back * 100 < c.All() * least;
				}
				return under ? Fail("too few from behind") : Done();
			}
			if (verb == "walls") {
				int most = 0;
				const bool limit = static_cast<bool>(in >> most);
				bool over = false;
				for (const auto &[name, c] : walked.Take()) {
					printf("          %s walked %.0f in %d steps, %d through a wall, %d under the ground (%.1f at most)\n", name.c_str(), c.far, c.steps,
						c.walls, c.under, c.deepest);
					over |= limit && c.walls > most;
				}
				return over ? Fail("through too many") : Done();
			}
			if (verb == "buffs") {
				for (const auto &[who, buffs] : party.BuffsOnUs())
					printf("          %s has %s\n", who.c_str(), buffs.empty() ? "nothing" : buffs.c_str());
				return Done();
			}
			if (verb == "measure") {
				std::string name = rest();
				if (name == "end")
					meter.End(now_ms, party);
				else
					meter.Begin(name, now_ms, party);
				return Done();
			}
			if (verb == "invite") {
				zone.GroupInvite(rest(), m_invited);
				m_invited = true;
				return Done();
			}
			if (verb == "target") {
				std::string name = rest();
				uint16_t id = name == "self" ? zone.MySpawnId() : Nearest(zone, name, false);
				if (id == 0)
					return Fail("nobody called that");
				if (!m_sent) {
					zone.SetTarget(id);
					m_sent = true;
				}
				return late(1) && Done(); // the zone has it before the next step's #command
			}
			if (verb == "walk") {
				Place to;
				Place here = {zone.Profile().x, zone.Profile().y, zone.Profile().z};
				to.z = here.z;
				in >> to.x >> to.y >> to.z;
				Place next = StepTowards(here, to, TickDistance(0.7f) * static_cast<float>(std::min<uint64_t>(now_ms - m_step_ms, 250)) / 50);
				m_step_ms = now_ms;
				bool there = FlatDistance(next, to) < 0.5f;
				if (const ZoneRoutes *routes = party.Maps().In(zone.Profile().zone_id)) { // on the ground, as a player's
					const float body = (zone.Self().size > 0 ? zone.Self().size : 6) * 0.625f;
					if (float z = 0; routes->Walls().Floor({next.x, next.y, here.z - body}, 5, 12, z))
						next.z = z + body;
				}
				Move(zone, next, there ? 0 : 0.7f, FlatDistance(here, to) > 1 ? HeadingTo(here, to) : zone.Profile().heading);
				return there && Done();
			}
			if (verb == "zone") {
				uint32_t to = 0;
				in >> to;
				if (leader.ZonesEntered() > m_zones)
					return zone.Profile().zone_id == to ? Done() : Fail("came out somewhere else");
				if (m_denied)
					return Fail("the zone line refused us");
				if (!m_sent)
					m_sent = zone.RequestZoneChange(to);
				return late(60) && Fail("still not there");
			}
			if (verb == "attack") {
				if (m_enemy == 0) {
					std::string names;
					in >> names;
					m_fight_s = 0;
					in >> m_fight_s;
					m_enemy = Nearest(zone, names, true);
					if (m_enemy == 0)
						return Fail("nothing called that");
					zone.SetTarget(m_enemy);
					zone.SendAutoAttack(true);
				}
				auto it = zone.Spawns().find(m_enemy);
				if (it == zone.Spawns().end() || it->second.npc != 1 || (m_fight_s > 0 && late(m_fight_s))) {
					zone.SendAutoAttack(false);
					m_enemy = 0;
					return Done();
				}
				Place here = {zone.Profile().x, zone.Profile().y, zone.Profile().z};
				Place there = {it->second.x, it->second.y, it->second.z};
				bool close = Distance(here, there) <= 8;
				Place next = close ? here
				                   : StepTowards(here, there, TickDistance(0.7f) * static_cast<float>(std::min<uint64_t>(now_ms - m_step_ms, 250)) / 50);
				m_step_ms = now_ms;
				Move(zone, next, close ? 0 : 0.7f, HeadingTo(here, there));
				return late(180) && Fail("it's still alive");
			}
			if (verb == "together") {
				double seconds = 0;
				in >> seconds;
				std::string away;
				for (const auto &bot : party.Bots()) {
					bool near = false;
					if (bot->Connection().InZone() && bot->Connection().Zone().Profile().zone_id == zone.Profile().zone_id) {
						const ZoneProfile &b = bot->Connection().Zone().Profile();
						near = Distance({b.x, b.y, b.z}, {zone.Profile().x, zone.Profile().y, zone.Profile().z}) <= 40;
					}
					if (!near)
						away += " " + bot->Name();
				}
				if (away.empty()) {
					printf("          together after %.1f s\n", static_cast<double>(spent) / 1000);
					return Done();
				}
				return late(seconds) && Fail("not here:" + away);
			}
			if (verb == "healed") {
				// The damage before it has to be in: a second first.
				if (spent < 1000)
					return false;
				int percent = 0;
				double seconds = 0;
				in >> percent >> seconds;
				const int hp = BotConnection::CurrentHp(zone);
				if (!m_sent) {
					printf("          from %d/%d\n", hp, zone.MaxHp());
					m_sent = true;
				}
				if (zone.MaxHp() > 0 && hp * 100 >= zone.MaxHp() * percent) {
					printf("          at %d/%d after %.1f s\n", hp, zone.MaxHp(), static_cast<double>(spent) / 1000);
					return Done();
				}
				return late(seconds) && Fail("still at " + std::to_string(hp) + "/" + std::to_string(zone.MaxHp()));
			}
			if (verb == "died") {
				std::string name;
				double seconds = 0;
				in >> name >> seconds;
				for (const auto &bot : party.Bots())
					if (bot->Name() == name && bot->Deaths() > 0 && bot->Connection().InZone() && bot->Doing() != "dead" &&
						bot->Doing() != "going home")
						return Done();
				return late(seconds) && Fail("no");
			}
			return Fail("no such step");
		}

	private:
		static void Move(ZoneSession &zone, const Place &to, float speed, float heading = 0)
		{
			ZoneMovement m;
			m.x = to.x;
			m.y = to.y;
			m.z = to.z;
			m.heading = heading;
			m.speed = speed;
			if (speed > 0) {
				float angle = heading * 2 * 3.14159265f / 512;
				m.dx = std::sin(angle) * TickDistance(speed);
				m.dy = std::cos(angle) * TickDistance(speed);
			}
			zone.SetMovement(m);
		}
		static bool Called(const std::string &spawn, const std::string &names)
		{
			std::stringstream in(names);
			for (std::string name; std::getline(in, name, '|');)
				if (spawn.rfind(name, 0) == 0)
					return true;
			return false;
		}
		static uint16_t Nearest(const ZoneSession &zone, const std::string &name, bool npc)
		{
			uint16_t best = 0;
			for (const auto &[id, spawn] : zone.Spawns())
				if (id != zone.MySpawnId() && Called(spawn.name, name) && (npc ? spawn.npc == 1 : spawn.npc < 2) &&
					(best == 0 || zone.SpawnDistance(id) < zone.SpawnDistance(best)))
					best = id;
			return best;
		}
		bool Done()
		{
			++m_next;
			m_begun = m_sent = false;
			return m_next >= m_lines.size();
		}
		bool Fail(const std::string &why)
		{
			printf("FAILED: %s: %s\n", m_lines[m_next].c_str(), why.c_str());
			m_failed = true;
			return true;
		}

		std::vector<std::string> m_lines;
		size_t m_next = 0;
		bool m_begun = false, m_sent = false, m_denied = false, m_failed = false, m_invited = false;
		uint64_t m_begun_ms = 0, m_step_ms = 0;
		int m_zones = 0;
		uint16_t m_enemy = 0;
		double m_fight_s = 0;
	};
}

int main(int argc, char **argv)
{
	std::string eq_dir, maps, follow, script_path, record, host = "127.0.0.1";
	uint16_t port = 6000;
	std::vector<BotAccount> bots;
	BotAccount leader;
	double seconds = 0;
	bool verbose = false;
	for (int i = 1; i < argc; ++i) {
		std::string arg = argv[i];
		auto next = [&]() -> std::string {
			if (i + 1 >= argc) {
				Usage(argv[0]);
				exit(2);
			}
			return argv[++i];
		};
		auto account = [&] {
			BotAccount a;
			if (!ParseAccount(next(), a)) {
				fprintf(stderr, "%s wants USER:PASS:NAME\n", arg.c_str());
				exit(2);
			}
			return a;
		};
		if (arg == "--eqdir")
			eq_dir = next();
		else if (arg == "--maps")
			maps = next();
		else if (arg == "--bot")
			bots.push_back(account());
		else if (arg == "--leader")
			leader = account();
		else if (arg == "--follow")
			follow = next();
		else if (arg == "--script")
			script_path = next();
		else if (arg == "--seconds")
			seconds = atof(next().c_str());
		else if (arg == "--record")
			record = next();
		else if (arg == "--login") {
			host = next();
			if (size_t colon = host.rfind(':'); colon != std::string::npos) {
				port = static_cast<uint16_t>(atoi(host.c_str() + colon + 1));
				host.resize(colon);
			}
		}
		else if (arg == "-v")
			verbose = true;
		else {
			Usage(argv[0]);
			return 2;
		}
	}
	if (eq_dir.empty() || (bots.empty() && script_path.empty()) || leader.character.empty() == follow.empty() ||
		(!script_path.empty() && leader.character.empty())) {
		Usage(argv[0]);
		return 2;
	}

	SpellFile spells;
	if (!spells.Load(eq_dir + "/spells_en.txt")) {
		fprintf(stderr, "no spells_en.txt in %s\n", eq_dir.c_str());
		return 1;
	}
	EqStr strings;
	strings.Load(eq_dir + "/eqstr_en.txt");
	Script script;
	if (!script_path.empty() && !script.Load(script_path)) {
		fprintf(stderr, "can't read %s\n", script_path.c_str());
		return 1;
	}

	const uint64_t start = NowMs();
	Party party(&spells, [start](const std::string &who, const std::string &line) {
		printf("%7.1f  %-12s %s\n", static_cast<double>(NowMs() - start) / 1000, who.c_str(), line.c_str());
		fflush(stdout);
	});
	party.SetMapsDir(maps);
	auto place = [&](BotAccount &a) {
		a.host = host;
		a.login_port = port;
	};
	if (!leader.character.empty()) {
		place(leader);
		BotConnection &connection = party.AddLeader(leader);
		connection.SetVerbose(verbose);
		connection.SetStringTable(&strings);
		connection.SetRecordDir(record);
	}
	else
		party.SetLeader(follow);
	for (BotAccount &account : bots) {
		place(account);
		Bot &bot = party.AddBot(account);
		bot.Connection().SetVerbose(verbose);
		bot.Connection().SetStringTable(&strings);
		bot.Connection().SetRecordDir(record);
	}
	if (!party.Start(NowMs()))
		return 1;

	std::signal(SIGINT, [](int) { g_stop = true; });
	std::signal(SIGTERM, [](int) { g_stop = true; });
	bool camping = false;
	uint64_t camp_ms = 0;
	LoadMeter meter;
	Walked walked;
	Blows blows;
	using Clock = std::chrono::steady_clock;
	auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
	Clock::time_point last_turn = Clock::now();
	while (!camping || (!party.Finished() && NowMs() - camp_ms < 60000)) {
		uint64_t now = NowMs();
		Clock::time_point turn = Clock::now();
		party.Step(now);
		walked.Look(party);
		blows.Look(party);
		meter.Loop(ms(Clock::now() - turn), ms(turn - last_turn));
		last_turn = turn;
		bool over = g_stop || (seconds > 0 && static_cast<double>(now - start) > seconds * 1000);
		if (!camping && !script_path.empty())
			over |= script.Step(now, party, meter, walked, blows);
		if (over && !camping) {
			camping = true;
			camp_ms = now;
			party.Camp();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
	for (const auto &bot : party.Bots())
		printf("%s: %d zones entered, %d heals, %d deaths%s\n", bot->Name().c_str(), bot->Connection().ZonesEntered(),
			bot->HealsLanded(), bot->Deaths(), bot->Connection().Finished() ? "" : ", still in the game");
	bool ok = !script.Failed() && party.Finished();
	printf("%s\n", ok ? "OK" : "FAILED");
	return ok ? 0 : 1;
}
