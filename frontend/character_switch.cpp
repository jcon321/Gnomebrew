// The bots as the game sees them, and the switch into one of them (ours: HeadlessClientBots.md). The bots
// run in bots/, behind BotHooks. A switch trades what's in m_zone, which every window and module goes on
// using, and CharacterState, the rest of what we keep of a character.

#include "chat_text.h"
#include "frontend.h"
#include "ini_file.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <sstream>
#include <utility>

namespace
{
	std::string Lower(std::string text)
	{
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return text;
	}
}

void FrontEnd::LoggingIn(const std::string &user, const std::string &password, bool single_player)
{
	m_account_user = user;
	m_account_password = password;
	m_single_player = single_player;
	m_bots_allowed = single_player || m_ui.bots.any_login;
}

std::string FrontEnd::UiLayoutPath(const std::string &character) const
{
	return CharacterIniDir() + "/UI_" + character + "_" + m_config.login_host.substr(0, 7) + ".ini";
}

void FrontEnd::BotFrame()
{
	if (!m_ui.bots)
		return;
	if (!m_switch_to.empty())
		SwitchCharacter(std::exchange(m_switch_to, {}));
	BotHooks::You you;
	you.in_game = m_screen == Screen::Zone && !m_logged_out;
	if (you.in_game) {
		const ZoneProfile &me = m_zone.Profile();
		you.name = me.name;
		// Its time run out, it's still a camp until the zone answers the logout: not one we've cancelled.
		you.camping = m_zone.CampRemainingMs() != 0 || m_zone.GetState() == ZoneSession::State::Camping;
		if (m_zone.GetState() == ZoneSession::State::InZone) {
			you.zone = me.zone_id;
			you.x = me.x, you.y = me.y, you.z = me.z;
			you.hp = m_game_values.CurHp();
			you.max_hp = m_zone.MaxHp();
			you.level = me.level;
			for (int i = 0; i < Buffs::Slots; ++i)
				you.buffs[i] = m_buffs.Slot(i);
		}
	}
	m_ui.bots.frame(you);
	if (std::string roster; m_ui.bots.roster_changed(roster))
		SaveSetting("SinglePlayer", "Bots", roster);
	if (std::string choices; m_ui.bots.buff_choices_changed(choices))
		SaveSetting("SinglePlayer", "BotBuffs", choices);
	for (const std::string &name : m_ui.bots.deleted())
		if (m_bot_groups.Forget(name)) {
			SaveSetting("SinglePlayer", "BotGroups", m_bot_groups.Write());
			m_bots_window.ShowGroups();
		}
	if (!you.in_game)
		m_bot_gather.Clear();
	else if (BotsAllowed() && m_now_ms - m_bot_infos_ms >= 250 && m_ui.bots.info(m_bot_infos)) {
		m_bot_infos_ms = m_now_ms;
		if (m_bots_window.Shown())
			m_bots_window.SetBots(m_bot_infos);
		m_bot_gather.Frame(m_bot_infos, you.zone, m_now_ms);
	}
	if (you.in_game)
		for (const std::string &line : m_ui.bots.news())
			ChatOut(line, ChatType::Default);
}

void FrontEnd::BotCommand(const std::string &args)
{
	std::istringstream in(args);
	std::string what, name, rest;
	in >> what >> name;
	std::getline(in >> std::ws, rest);
	what = Lower(what);
	auto answer = [this](const std::string &why) {
		if (!why.empty())
			ChatOut(why, ChatType::Red);
	};
	const std::string one = Lower(name) == "all" ? "" : name; // for the ones that take "all"
	if (what == "add" && !name.empty()) {
		NewBot bot;
		bot.name = name;
		static std::mt19937 random{std::random_device{}()};
		if (std::string why = ParseNewBot(rest, m_rules, random, bot); !why.empty()) {
			answer(why);
			return;
		}
		const std::string why = m_ui.bots.add(bot, BotLogin());
		answer(why);
		if (why.empty())
			m_bot_gather.Added(bot.name, m_now_ms);
	}
	else if (what == "switch" && !name.empty())
		m_switch_to = name; // between frames: a window may be what asked
	else if (what == "come" && !name.empty())
		answer(m_ui.bots.come(one));
	else if (what == "sync")
		answer(m_ui.bots.sync(one));
	else if (what == "buff") {
		if (std::string why = m_ui.bots.buff(one); !why.empty())
			answer(why);
		else
			ChatOut(one.empty() ? "Your bots cast the buffs they can, once there's no fight and you stand still."
			                    : "They cast the buffs they can, once there's no fight and you stand still.", ChatType::Default);
	}
	else if (what == "buffs" && !name.empty())
		BotBuffsCommand(name, rest);
	else if (what == "rez" || what == "raise") {
		if (std::string why = m_ui.bots.raise(); !why.empty())
			answer(why);
		else
			ChatOut("Your bots resurrect whoever of you has a corpse near them, once there's no fight.", ChatType::Default);
	}
	else if (what == "stay" || what == "follow" || what == "active" || what == "permissive" || what == "passive") {
		std::string why = what == "stay" || what == "follow" ? m_ui.bots.stay(one, what == "stay")
			: m_ui.bots.stance(one, what == "active" ? BotStance::Active : what == "passive" ? BotStance::Passive : BotStance::Permissive);
		std::string who = one.empty() ? "All your bots" : Lower(one);
		who[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(who[0])));
		if (!why.empty())
			answer(why);
		else
			ChatOut(who + ": " + (what == "stay" ? "staying put." : what == "follow" ? "following you."
				: what == "active" ? "active, fighting and all." : what == "passive" ? "passive, no fighting and no spells." : "permissive, no fighting, but healing and buffs."),
				ChatType::Default);
	}
	else if (what == "log") { // what the bots have been doing, and why: the last 10, or as many as asked
		std::vector<BotHooks::Note> notes = m_ui.bots.notes(0);
		const size_t count = static_cast<size_t>(std::clamp(name.empty() ? 10 : std::atoi(name.c_str()), 1, 100));
		const uint64_t now = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
		if (notes.empty())
			ChatOut("Your bots haven't done anything yet.", ChatType::Default);
		for (size_t i = notes.size() > count ? notes.size() - count : 0; i < notes.size(); ++i)
			ChatOut(std::to_string((now - std::min(notes[i].ms, now)) / 1000) + " s ago: " + (notes[i].who.empty() ? "" : notes[i].who + ": ") +
				notes[i].what + (notes[i].why.empty() ? "" : " (" + notes[i].why + ")"), ChatType::Default);
	}
	else if (what == "camp" && !name.empty()) {
		if (one.empty())
			m_bot_gather.Clear(); // no more waiting for them
		answer(m_ui.bots.dismiss(one));
	}
	else if (what == "delete" && !name.empty())
		DeleteBot(name);
	else if (what == "invite" && !name.empty())
		answer(InviteBots(one));
	else if (what == "group" || what == "groups")
		BotGroupCommand(Lower(name), rest);
	else if (what.empty() || what == "window")
		m_bots_window.Toggle();
	else if (what == "list") {
		std::vector<std::string> lines = m_ui.bots.list();
		if (lines.empty())
			ChatOut("You have no bots.  /bot add <name> <class> [race] makes one.", ChatType::Default);
		for (const std::string &line : lines)
			ChatOut(line, ChatType::Default);
	}
	else
		ChatOut("Usage: /bot (the window), /bot list, /bot add <name> [<class> [race]], /bot invite, come, sync or camp <name or all>, /bot switch or delete <name>, "
			"/bot buff [name], /bot buffs <name> [<kind> always, never or auto], /bot rez, /bot stay, follow, active, permissive or passive [name], "
			"/bot group save, recall or delete <group>, /bot group, /bot log [count]", ChatType::Default);
}

void FrontEnd::BotBuffsCommand(const std::string &name, const std::string &rest)
{
	const bool all = Lower(name) == "all";
	auto bot = std::find_if(m_bot_infos.begin(), m_bot_infos.end(), [&](const BotHooks::Info &b) { return Lower(b.name) == Lower(name); });
	if (!rest.empty()) { // "resist fire always"
		const size_t space = rest.find_last_of(' ');
		const std::string choice = Lower(space == std::string::npos ? "" : rest.substr(space + 1)), kind = Lower(rest.substr(0, space));
		if (std::string why = m_ui.bots.choose_buff(all ? "" : name, kind, choice); !why.empty())
			ChatOut(why, ChatType::Red);
		else
			ChatOut((all ? "All your bots" : bot != m_bot_infos.end() ? bot->name : name) + ": " + BuffTitle(kind) + ", " + choice + ".", ChatType::Default);
		return;
	}
	if (all || bot == m_bot_infos.end() || !bot->online || bot->you) {
		ChatOut(all ? "Whose buffs?  /bot buffs <name>" : bot == m_bot_infos.end() ? "There's no bot called " + name + "." : bot->you
			? "You're playing " + bot->name + "." : bot->name + " is offline.", ChatType::Red);
		return;
	}
	const auto rows = BuffChoices(*bot);
	if (rows.empty())
		ChatOut(bot->name + " has no buffs to cast.", ChatType::Default);
	for (const BuffRow &row : rows)
		ChatOut(row.cells[0] + ": " + row.cells[1] + (row.cells[2].empty() ? "" : ", " + row.cells[2]) + (row.cells[3].empty() ? "" : ", group " + row.cells[3]),
			ChatType::Default);
}

BotHooks::Login FrontEnd::BotLogin() const
{
	BotHooks::Login login;
	bool single_player = m_single_player && !m_sp.login.host.empty(); // whichever of them we are now
	login.host = single_player ? m_sp.login.host : m_config.login_host;
	login.port = single_player ? m_sp.login.port : m_config.login_port;
	login.world_port = m_config.world_port;
	login.password = m_account_password;
	if (single_player)
		login.maps = m_sp.login.maps;
	return login;
}

void FrontEnd::DeleteBot(const std::string &name)
{
	auto red = [this](const std::string &why) { ChatOut(why, ChatType::Red); };
	auto bot = std::find_if(m_bot_infos.begin(), m_bot_infos.end(),
		[&](const BotHooks::Info &b) { return Lower(b.name) == Lower(name); });
	if (bot == m_bot_infos.end() || !bot->made)
		red(bot == m_bot_infos.end() ? "There's no bot called " + name + "." : bot->name + " is your own character, not a bot.");
	else if (bot->you)
		red("You're playing " + bot->name + ": switch to another character first.");
	else if (bot->deleting)
		red(bot->name + " is being deleted.");
	else if (!AskInGame("Delete " + bot->name + ", your level " + std::to_string(bot->level) + " " + RaceName(static_cast<uint16_t>(bot->race)) +
				 " " + ClassName(static_cast<uint8_t>(bot->class_id)) + ", and everything they carry?  This can't be undone.",
			 0, [this, red, who = bot->name](bool yes) {
				 if (!yes)
					 return;
				 m_bot_gather.Forget(who);
				 if (std::string why = m_ui.bots.remove(who, BotLogin()); !why.empty())
					 red(why);
				 else
					 ChatOut("Deleting " + who + ".  One that's in the game camps out first.", ChatType::Default);
			 }))
		red("Answer the question that's up first.");
}

std::string FrontEnd::InviteBots(const std::string &name)
{
	if (std::string why = m_group.CantInvite(); !why.empty())
		return why;
	std::vector<std::string> names;
	if (!name.empty())
		names.push_back(name);
	else
		for (const BotHooks::Info &bot : m_bot_infos)
			if (bot.online && !bot.you && bot.zone == m_zone.Profile().zone_id)
				names.push_back(bot.name);
	if (names.empty())
		return "None of your bots is in your zone.";
	m_bot_gather.Start(names, false, m_now_ms);
	return {};
}

void FrontEnd::BotGroupCommand(const std::string &what, const std::string &name)
{
	auto red = [this](const std::string &why) { ChatOut(why, ChatType::Red); };
	const BotGroup *group = m_bot_groups.Find(name);
	if (what == "save") {
		// The bots of our group, and us if we're one of them now.
		std::vector<std::string> bots;
		for (const BotHooks::Info &bot : m_bot_infos)
			if (bot.made && m_group.InGroup() && (bot.you || m_group.HasMember(bot.name)))
				bots.push_back(bot.name);
		if (std::string why = m_bot_groups.Save(name, bots); !why.empty()) {
			red(why);
			return;
		}
		SaveSetting("SinglePlayer", "BotGroups", m_bot_groups.Write());
		m_bots_window.ShowGroups(m_bot_groups.Find(name)->name);
		ChatOut("Saved " + m_bot_groups.Find(name)->name + ": " + std::to_string(bots.size()) + (bots.size() == 1 ? " bot." : " bots."),
			ChatType::Default);
	}
	else if ((what == "recall" || what == "delete") && !group)
		red(name.empty() ? "Which group?  /bot group lists them." : "There's no group called " + name + ".");
	else if (what == "recall") {
		if (std::string why = m_group.CantInvite(); !why.empty()) {
			red(why);
			return;
		}
		ChatOut("Calling " + group->name + " together.", ChatType::Default);
		m_bot_gather.Start(group->bots, true, m_now_ms);
	}
	else if (what == "delete") {
		ChatOut("Forgot " + group->name + ".", ChatType::Default);
		m_bot_groups.Delete(name);
		SaveSetting("SinglePlayer", "BotGroups", m_bot_groups.Write());
		m_bots_window.ShowGroups();
	}
	else if (what.empty()) {
		if (m_bot_groups.All().empty())
			ChatOut("You have no groups.  /bot group save <name> keeps the bots in yours.", ChatType::Default);
		for (const BotGroup &g : m_bot_groups.All()) {
			std::string bots;
			for (const std::string &bot : g.bots)
				bots += (bots.empty() ? "" : ", ") + bot;
			ChatOut(g.name + ": " + bots, ChatType::Default);
		}
	}
	else
		red("Usage: /bot group, /bot group save <name>, /bot group recall <name>, /bot group delete <name>");
}

void FrontEnd::AttachBotsWindow()
{
	if (!m_ui.bots)
		return;
	BotsWindow::Host host;
	host.command = [this](const std::string &args) { BotCommand(args); };
	host.member = [this](const std::string &name) { return m_group.HasMember(name); };
	host.notes = m_ui.bots.notes;
	host.load = [this](const std::string &key) {
		IniFile ini;
		if (!m_ui_layout_path.empty())
			ini.Load(m_ui_layout_path);
		return ini.Get(BotsWindow::Screen, key);
	};
	host.save = [this](const std::string &key, const std::string &value) {
		if (m_ui_layout_path.empty())
			return;
		IniFile ini;
		ini.Load(m_ui_layout_path);
		ini.Set(BotsWindow::Screen, key, value);
		if (!ini.Save(m_ui_layout_path))
			Log("UI: couldn't write " + m_ui_layout_path);
	};
	m_bots_window.Attach(m_windows, m_bot_groups, m_rules, std::move(host));
	if (!BotsAllowed())
		m_windows.Show(BotsWindow::Screen, false);

	BotGather::Host gather;
	gather.add = [this](const std::string &name) {
		NewBot bot;
		bot.name = name;
		return m_ui.bots.add(bot, BotLogin());
	};
	gather.come = m_ui.bots.come;
	gather.member = [this](const std::string &name) { return m_group.HasMember(name); };
	gather.cant_invite = [this] { return m_group.CantInvite(); };
	gather.invite = [this](const std::string &name) { m_group.InviteByName(name); };
	gather.say = [this](const std::string &text) { ChatOut(text, ChatType::Red); };
	m_bot_gather.SetHost(std::move(gather));
}

std::string FrontEnd::CantSwitch() const
{
	if (m_screen != Screen::Zone || m_zoning || ZoneLoading() || m_zone.GetState() != ZoneSession::State::InZone)
		return "You can't switch between zones.";
	if (m_dead)
		return "You can't switch while you're dead.";
	if (m_zone.CampRemainingMs() != 0)
		return "You can't switch while you're camping.";
	if (m_zone_view && (m_zone_view->Vehicle() != 0 || m_zone_view->Steered() != 0))
		return "You can't switch from a boat, or while you steer something.";
	return {};
}

CharacterState FrontEnd::SaveCharacter()
{
	CharacterState state;
	state.user = m_account_user;
	state.password = m_account_password;
	state.login = m_login;
	state.hired = m_hired;
	state.buffs = m_buffs.Save();
	state.cast = m_spell_cast.Save();
	state.abilities = m_abilities.Save();
	state.group_leader = m_group.Leader();
	state.raid = m_raid.Save();
	state.target = m_game_values.target;
	state.toggle_target = m_toggle_target;
	state.attack = m_attack;
	state.attack_sent = m_attack_sent;
	state.attack_timer_ms = m_attack_timer_ms;
	state.secondary_timer_ms = m_secondary_timer_ms;
	state.range_ready = m_range_ready;
	state.secondary_ready = m_secondary_ready;
	state.last_attack = m_last_attack;
	state.stunned = m_stunned;
	state.frozen = m_frozen;
	state.frozen_silent = m_frozen_silent;
	state.knocked_out = m_knocked_out;
	state.stun_until_ms = m_stun_until_ms;
	state.sat_ms = m_sat_ms;
	state.air = m_air;
	state.air_tick_ms = m_air_tick_ms;
	state.breath_window_ms = m_breath_window_ms;
	state.hunger_ms = m_hunger_ms;
	state.drunk_ms = m_drunk_ms;
	state.last_fatigue = m_last_fatigue;
	state.save_ticks = m_save_ticks;
	state.save_tick_ms = m_save_tick_ms;
	state.run_walk_state = m_run_walk_state;
	state.lfg = m_lfg;
	state.approval_off = m_approval_off;
	if (m_rez_asking && m_question.open)
		state.rez_request = m_rez_request;
	return state;
}

void FrontEnd::RestoreCharacter(const CharacterState &state)
{
	m_account_user = state.user;
	m_account_password = state.password;
	LoginResult login = state.login;
	login.world = m_login.world; // the same world, by the address we reached it at
	m_login = login;
	m_hired = state.hired;
	m_buffs.Restore(state.buffs);
	m_spell_cast.Restore(state.cast);
	m_abilities.Restore(state.abilities);
	m_group.Restore(state.group_leader);
	m_raid.Restore(state.raid);
	m_toggle_target = state.toggle_target;
	SetAutoAttack(state.attack); // the combat music with it
	m_attack_sent = state.attack_sent;
	m_attack_timer_ms = state.attack_timer_ms;
	m_secondary_timer_ms = state.secondary_timer_ms;
	m_range_ready = state.range_ready;
	m_secondary_ready = state.secondary_ready;
	m_last_attack = state.last_attack;
	if (m_stunned && !state.stunned && m_sound)
		m_sound->SetGenericEnvironment(); // the stun's room
	m_stunned = state.stunned;
	m_frozen = state.frozen;
	m_frozen_silent = state.frozen_silent;
	m_knocked_out = state.knocked_out;
	m_stun_until_ms = state.stun_until_ms;
	m_sat_ms = state.sat_ms;
	m_air = state.air >= 0 ? state.air : m_zone.Profile().air_remaining >= 0 ? m_zone.Profile().air_remaining : -1;
	m_air_tick_ms = state.air_tick_ms;
	m_breath_window_ms = state.breath_window_ms;
	m_hunger_ms = state.hunger_ms;
	m_drunk_ms = state.drunk_ms;
	m_last_fatigue = state.last_fatigue;
	m_save_ticks = state.save_ticks;
	m_save_tick_ms = state.save_tick_ms;
	m_run_walk_state = state.run_walk_state;
	m_lfg = state.lfg;
	m_approval_off = state.approval_off;
	m_rez_request.clear();
	m_rez_asking = false;
	SetBlind(false);
	for (int slot = 0; slot < Buffs::Slots; ++slot)
		BuffLook(slot);
}

void FrontEnd::SwitchCharacter(const std::string &name)
{
	std::string why = Lower(name) == Lower(m_zone.Profile().name) ? "That's who you are." : CantSwitch();
	if (why.empty())
		why = m_ui.bots.can_switch(name);
	if (!why.empty()) {
		ChatOut(why, ChatType::Red);
		return;
	}

	// Out of this one: its settings kept, and whatever we have open with somebody closed.
	m_bot_gather.Clear();
	SaveUiLayout();
	SaveCustom();
	CharacterState state = SaveCharacter();
	DeactivateMainUI();
	ReleaseZoneWaits();
	m_duel.Reset();
	m_inspect.Reset();
	m_tracking.Reset();
	m_autorun = m_jump_requested = false;
	m_following = 0;
	m_keys = HeldKeys{};
	m_mouse_turn = m_mouse_pan = m_mouse_grabbed = false;
	m_poison_ms = 0;
	m_poison_item = 0;

	const uint32_t zone = m_zone.Profile().zone_id;
	std::set<uint32_t> ground;
	for (const auto &[drop_id, item] : m_zone.GroundItems())
		ground.insert(drop_id);
	const std::string layout = m_ui_layout_path;
	const bool was_down = m_knocked_out;
	why = m_ui.bots.swap(name, m_zone, state);
	if (!why.empty()) { // since we asked
		m_spell_cast.Restore(state.cast);
		m_abilities.Restore(state.abilities);
		ChatOut(why, ChatType::Red);
		return;
	}

	// Into the other. Its first time, its windows are where ours were.
	m_switching = true;
	const std::string character = m_zone.Profile().name;
	if (IniFile ini; !layout.empty() && !ini.Load(UiLayoutPath(character)) && ini.Load(layout)) {
		ini.Set("CastSpellWnd", "Show", "1"); // hidden in a layout of someone who has no spells
		if (!ini.Save(UiLayoutPath(character)))
			Log("UI: couldn't write " + UiLayoutPath(character));
	}
	auto text = m_chats.TakeText();
	BuildZoneWindows();
	m_chats.GiveText(std::move(text));
	m_help_window.SetFile(HelpWindow::File);
	m_alarm.Activate();

	const ZoneProfile &me = m_zone.Profile();
	const bool here = m_zone_view && me.zone_id == zone;
	m_mounts.Reset();
	m_was_mounted = false;
	m_horse_levitation = 0;
	if (here) {
		m_zone_view->ChangePlayer(m_zone.MySpawnId());
		ShowOurLook();
		// Its session may have heard of something dropped or picked up that ours hadn't yet.
		for (const auto &[drop_id, item] : m_zone.GroundItems())
			if (ground.erase(drop_id) == 0)
				m_zone_view->AddGroundItem(drop_id, item.model, item.x, item.y, item.z, item.heading);
		for (uint32_t gone : ground)
			m_zone_view->RemoveGroundItem(gone);
	}
	else {
		m_weather.Kill(m_sound.get());
		m_loading.Reset();
		m_loading_percent = -1;
		m_main_loop_started = false;
		m_hidden_corpses.clear();
		m_gm_zone = {};
		m_zone_view.reset();
		if (!m_ui.eq_dir.empty())
			StartZoneView();
	}
	if (m_zone_view) {
		m_zone_view->SetPlayerPosition(me.x, me.y, me.z, me.heading);
		m_zone_view->SetStance(m_zone.Self().stance, true);
		if (state.knocked_out)
			m_zone_view->SetOverheadView();
		else if (was_down)
			m_zone_view->SwitchToDefaultCamera();
		m_zone_view->ResetViewAngle();
	}
	m_crouch_sent = m_zone.Self().stance == 111;
	m_autorun_stance = m_zone.Self().stance;
	m_held_slot = 0;
	m_ranged_look = false;
	m_cycle_index = -1;
	RestoreCharacter(state);
	m_tgb_sent = false; // [Defaults] TargetGroupBuff, for this one too
	m_zone.SetServerFilters(m_filters.Packet());
	// Whom the bot had: the zone's told again, a heal's patient never was its target.
	if (state.target != 0 && state.target != m_zone.MySpawnId() && !m_zone.Spawns().count(state.target))
		m_game_values.target = 0;
	else {
		m_game_values.target = state.target;
		m_debug.SelectTarget(state.target);
		if (state.target != 0)
			m_zone.SetTarget(state.target);
	}
	m_switching = false;
	Log("switched to " + character);
	ChatOut("You are now " + character + ".", ChatType::Default);
}
