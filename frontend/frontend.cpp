#include "frontend.h"

#include "selector_extras.h"
#include "window_children.h"
#include "login_guard.h"
#include "net_status.h"
#include "screenshot.h"
#include "babel.h"

#include "actor_tags.h"
#include "eqstr.h"
#include "game_windows.h"
#include "ini_file.h"
#include "settings_file.h"
#include "inventory.h"
#include "load_stats.h"
#include "skills.h"
#include "spell_casting.h"
#include "zone_names.h"
#include "spawn_names.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <limits>

namespace
{
	// createStandardButton styles: bitmap triples (normal, over, down) from the table at 0x100550e8.
	const char *const ButtonStyles[4][3] = {
		{"sbutton1.bmp", "sbutton2.bmp", "sbutton3.bmp"},    // 0: 88x34
		{"mbutton1.bmp", "mbutton2.bmp", "mbutton3.bmp"},    // 1: 112x34
		{"button1.bmp", "button2.bmp", "button3.bmp"},       // 2: 228x34
		{"eqbutton1.bmp", "eqbutton2.bmp", "eqbutton3.bmp"}, // 3: 192x80 "PLAY EverQuest"
	};

	constexpr uint64_t ServerListRefreshMs = 60000; // displayServerSelectionScreen re-requests every 0x3c seconds

	std::string Lower(const std::string &s)
	{
		std::string out = s;
		for (auto &c : out)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return out;
	}

	// Our model's look: our spawn, as the zone entered us and our items since have it.
	render::CharacterAppearance PlayerAppearance(const ZoneSession &zone, bool shooting = false)
	{
		const ZoneSpawn &me = zone.Self();
		render::CharacterAppearance appearance;
		appearance.race = me.race ? me.race : zone.Profile().race;
		appearance.gender = me.gender;
		appearance.face = me.face;
		appearance.height = me.size;
		appearance.player = true;
		appearance.class_id = me.class_id ? me.class_id : static_cast<uint8_t>(zone.Profile().class_id);
		appearance.hair_style = me.hair_style;
		appearance.hair_color = me.hair_color;
		appearance.beard = me.beard;
		appearance.beard_color = me.beard_color;
		appearance.eye_color1 = me.eye_color1;
		appearance.eye_color2 = me.eye_color2;
		appearance.default_features = me.default_features;
		// Illusioned into a race that isn't a player's (do_change_form takes the texture and helm):
		// its body texture. Our own spawn comes in with texture 0 from EQMacEmu, so a player race
		// keeps dressing from the slots.
		if (!render::IsPlayerRace(appearance.race)) {
			appearance.texture = me.body_texture;
			appearance.helm = me.helm;
		}
		for (int k = 0; k < render::EquipSlots; ++k) {
			appearance.equip[k] = me.equipment[k];
			appearance.tint[k] = me.colors[k];
		}
		// DoAttack(11)'s UpdateItemSlot: shooting, nothing in the primary hand and the range item in
		// the secondary.
		if (shooting) {
			auto range = zone.Items().find(Inventory::Range);
			appearance.equip[7] = 0;
			appearance.equip[8] = range != zone.Items().end() && range->second.idfile.size() > 2
			                          ? static_cast<uint16_t>(std::atoi(range->second.idfile.c_str() + 2))
			                          : 0;
		}
		return appearance;
	}
}

FrontEnd::FrontEnd(FrontEndArt &art, const EqText &strings, TextRenderer &text, const FrontEndConfig &config, GameData ui)
	: m_art(art), m_strings(strings), m_text(text), m_config(config), m_ui(std::move(ui))
{
	if (IniFile ini; m_ui.bots && !m_config.settings_ini.empty() && ini.Load(m_config.settings_ini)) {
		m_ui.bots.set_roster(ini.Get("SinglePlayer", "Bots"));
		m_ui.bots.set_buff_choices(ini.Get("SinglePlayer", "BotBuffs"));
		m_bot_groups.Read(ini.Get("SinglePlayer", "BotGroups"));
	}
	m_skin_name = m_ui.skin;
	m_ui_message = m_ui.skin_message;
	m_session.SetLogger([this](const std::string &line) { Log(line); });
	m_world.SetLogger([this](const std::string &line) { Log(line); });
	m_zone.SetLogger([this](const std::string &line) { Log(line); });
	m_zone.vehicle_frame = [this](const std::string &boat, ZoneMovement &movement) {
		uint16_t id = VehicleSpawn(boat);
		return id != 0 && m_zone_view && m_zone_view->ToVehicleFrame(id, movement);
	};
	m_combat.SetStrings(m_ui.eqstr);
	m_combat.SetFilters(&m_filters);
	m_zone.SetStringTable(m_ui.eqstr);
	m_zone.SetSpellFile(m_ui.spells);
	m_zone.SetRecordDir(config.record_dir);
	if (!m_config.ui_dir.empty()) {
		std::error_code error; // the saves log it if there's no folder
		std::filesystem::create_directories(CharacterIniDir(), error);
	}
	m_debug.SetVSync(m_ui.vsync, m_ui.set_vsync);
	m_user.text = config.username;
	if (!m_ui.eq_dir.empty() && m_ui.definitions) {
		// Character select's zone takes a moment to load; start while the player logs in.
		MakeCharacterSelectView();
		if (config.char_select_anim_window)
			CharSelectAnimWindow::AddDefinitions(*m_ui.definitions);
	}
	if (m_ui.definitions) {
		WindowManager::AddDefinitions(*m_ui.definitions); // the context menus' screen
		StmlWindows::AddDefinitions(*m_ui.definitions);
		if (m_ui.bots)
			BotsWindow::AddDefinitions(*m_ui.definitions);
		QuestJournal::AddDefinitions(*m_ui.definitions);
	}
	if (!m_ui.eq_dir.empty() && !m_loading.Open(m_ui.eq_dir))
		Log("loading screen: no bmpwad*.s3d picture in " + m_ui.eq_dir);
	m_rules.CheckInstall(m_ui.eq_dir);
	if (m_ui.mixer && !m_ui.eq_dir.empty()) {
		m_sound = std::make_unique<audio::EqSound>(*m_ui.mixer, m_ui.eq_dir, m_ui.sound);
		m_debug.SetSound(m_sound.get());
		if (m_charselect_view)
			m_charselect_view->SetSound(m_sound.get());
	}
	m_debug.SetWeather(&m_weather);
	m_debug.SetSpells(m_ui.spells);
	if (!m_config.settings_ini.empty()) {
		m_chat_colors.Load(m_config.settings_ini);
		IniFile ini;
		if (ini.Load(m_config.settings_ini)) {
			LoadCameras(ini);
			m_key_bindings.Load(ini); // CEverQuest_loadOptions' readKeyMapFromIni
			LoadSettings(ini);
		}
	}
	m_zone.SetServerFilters(m_filters.Packet());
	m_game_values.zone = &m_zone;
	m_window_state.items = &m_zone.Items();
	m_game_values.eqstr = m_ui.eqstr;
	m_game_values.group = &m_group;
	Group::Host group_host;
	group_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	group_host.set_target = [this](uint16_t id) { SetTarget(id); };
	// The deity team servers' rule (DAT_006ec740 4).
	group_host.other_team = [this](const ZoneSpawn &spawn) { return m_world.ServerType() == 4 && NotOnSameDeity(spawn); };
	group_host.lfg_off = [this] { Lfg(true, "off"); };
	m_group.Attach(m_zone, m_game_values, std::move(group_host));
	Raid::Host raid_host;
	raid_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	raid_host.other_team = [this](const ZoneSpawn &spawn) { return m_world.ServerType() == 4 && NotOnSameDeity(spawn); };
	raid_host.target = [this](const std::string &name) { InterpretCommand("/target " + name); };
	m_raid.Attach(m_zone, m_game_values, m_group, std::move(raid_host));
	m_raid.SetWindow(&m_raid_window);
	m_group.SetRaid(&m_raid);
	Guild::Host guild_host;
	guild_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	guild_host.target = [this] { return m_game_values.Target(); };
	guild_host.other_team = [this](const ZoneSpawn &spawn) { return m_world.ServerType() == 4 && NotOnSameDeity(spawn); };
	guild_host.receive_invites = [this] { return m_guild_invites; };
	guild_host.asking = [this] { return m_windows.Shown("ConfirmationDialogBox"); };
	guild_host.ask = [this](int, uint32_t timeout_ms, const std::string &text, std::function<void(bool)> answer) {
		return AskInGame(text, timeout_ms, std::move(answer));
	};
	m_guild.Attach(m_zone, m_ui.eqstr, std::move(guild_host));

	// The setup panel beside the start screen: a new login server turns CONNECT on (or off), a new
	// TAKP folder needs the host to start again (everything here was loaded from the old one).
	std::string login_server = m_config.login_host.empty() ? "" : m_config.login_host + ":" + std::to_string(m_config.login_port);
	m_setup.Configure(m_ui.setup, m_ui.eq_dir, m_ui.eq_dir_fixed, login_server);
	if (m_setup.LoginServer().empty())
		m_config.login_host.clear(); // a denied one (or none) in the ini: CONNECT stays off
	m_setup.on_login_server = [this](const std::string &value) { SetLoginServer(value); };
	m_options_screen.on_save = [this](const std::vector<OptionsScreen::Change> &changes) { ApplyOptions(changes); };
	m_setup.on_eq_dir = [this](const std::string &dir) {
		ShowMessage("Gnomebrew will start again to load the game from " + dir + ".", [this](bool) {
			if (m_ui.restart)
				m_ui.restart();
		});
	};
	EnterStart();
}

// Gnomebrew.ini's settings the front end keeps: the debug menu's, /filter's, the options window's
// General, Mouse and Display pages', tracking's and the sound levels. As it starts, and again when
// the OPTIONS screen saves.
void FrontEnd::LoadSettings(const IniFile &ini)
{
	m_debug.Load(ini);
	m_filters.Load(ini);
	// The General page's settings (CEverQuest_loadOptions' eqOptions1.opt, its defaults).
	auto number = [&](const char *section, const char *key, int fallback, int low, int high) {
		std::string value = ini.Get(section, key);
		int n = fallback;
		try {
			if (!value.empty())
				n = std::stoi(value);
		}
		catch (...) {
		}
		return std::clamp(n, low, high);
	};
	m_fast_item_destroy = number("Defaults", "FastItemDestroy", 0, 0, 1) == 1;
	m_guild_invites = number("Defaults", "GuildInvites", 1, 0, 1) == 1;
	{
		// CEverQuest::CEverQuest: on with no key, or for a value starting T, t or 1.
		std::string lights = ini.Get("Defaults", "ShowDynamicLights");
		m_dynamic_lights = lights.empty() || lights[0] == 'T' || lights[0] == 't' || lights[0] == '1';
		std::string grass = ini.Get("Defaults", "ShowGrass");
		m_show_grass = grass.empty() || grass[0] == 'T' || grass[0] == 't' || grass[0] == '1';
		// 1 with no key, or anything but 0 and 1.
		std::string effects = ini.Get("Defaults", "ShowSpellEffects");
		m_show_spell_effects = effects.empty() || std::atoi(effects.c_str()) != 0;
		// CEverQuest_loadOptions (eqOptions1.opt there): the sensitivity 4 unless it's 1..8.
		m_mouse_sensitivity = std::atoi(ini.Get("Defaults", "MouseSensitivity").c_str());
		if (m_mouse_sensitivity < 1 || m_mouse_sensitivity > 8)
			m_mouse_sensitivity = 4;
		m_invert_mouse = number("Defaults", "InvertMouse", 0, 0, 1) == 1;
		m_look_spring = number("Defaults", "LookSpring", 0, 0, 1) == 1;
		m_mouse_look = number("Defaults", "MouseLook", 1, 0, 1) == 1;
		// 0 with no key, under 0 or over 10 (written so).
		m_mouse_speed = std::atoi(ini.Get("Defaults", "MousePointerSpeedMod").c_str());
		if (m_mouse_speed < 0 || m_mouse_speed > 10) {
			m_mouse_speed = 0;
			SaveSetting("Defaults", "MousePointerSpeedMod", 0);
		}
		std::string inspect = ini.Get("Defaults", "InspectOthers");
		m_inspect_others = inspect.empty() || inspect[0] == 'T' || inspect[0] == 't' || inspect[0] == '1';
		// DAT_007cf208, the same way.
		std::string message = ini.Get("Defaults", "ShowInspectMessage");
		m_inspect.show_message = message.empty() || message[0] == 'T' || message[0] == 't' || message[0] == '1';
	}
	m_tracking.Load(ini);
	m_trade_with = number("Defaults", "PlayerTrade", 2, 0, 2);
	m_sound_realism = number("Sound", "SoundRealism", 0, 0, 20);
	m_music_volume = number("Sound", "MusicVolume", 10, 0, 20);
	m_sound_volume = number("Sound", "SoundVolume", 10, 0, 20);
	// The Display page's.
	auto real = [&](const char *key, float fallback, float low, float high) {
		std::string value = ini.Get("Defaults", key);
		float f = fallback;
		try {
			if (!value.empty())
				f = std::stof(value);
		}
		catch (...) {
		}
		return std::clamp(f, low, high);
	};
	m_pc_names = number("Defaults", "PCNames", 1, 0, 1) == 1;
	m_npc_names = m_npc_name_sprites = number("Defaults", "NPCNames", 1, 0, 1) == 1;
	m_level_of_detail = number("Defaults", "LevelOfDetail", 0, 0, 1) == 1; // off to start with (eqgame: on)
	m_sky = number("Defaults", "Sky", 2, 0, 2); // both layers to start with (eqgame: 1)
	m_particle_density = number("Defaults", "ParticleDensity", 3, 0, 3); // 3
	m_gamma = real("Gamma", 3, 1, 8);                                     // 4 if out of range
	m_clip_slider = number("Defaults", "ClipPlane", 20, 0, 20);
	m_clip_plane = std::max(m_clip_slider * 0.2f, 0.1f);
	m_spell_density = real("SpellParticleDensity", 1, 0, 1);
	m_spell_opacity = real("SpellParticleOpacity", 1, 0, 1);
	m_spell_near_clip = real("SpellParticleNearClipPlane", 2, 1, 8);
	// SetEffectsLevel with Sound Realism's hundredths.
	m_ui.sound.effects_level = (m_sound_realism * 100 / 20) * 0.01f;
	// SetWaveVolume and SetMusicVolume with the levels' hundredths, as the General page's sliders.
	m_ui.sound.music_volume = (m_music_volume * 100 / 20) * 0.01f;
	m_ui.sound.sound_volume = (m_sound_volume * 100 / 20) * 0.01f;
	if (m_sound)
		m_sound->SetVolumes(m_ui.sound);
}

void FrontEnd::ReadConfigSettings(const IniFile &ini, FrontEndConfig &config)
{
	// CEverQuest::CEverQuest: anything but 0..4 is 4 (0..7 with Zeal's levels).
	config.show_names = ini.GetInt("Defaults", "ShowNamesLevel", 4);
	if (config.show_names < 0 || config.show_names > 7)
		config.show_names = 4;
	config.extended_nameplates = ini.GetInt("Defaults", "EnableExtendedNameplateDistance", 1) != 0;
	config.buff_timers = ini.GetInt("Defaults", "BuffTimers", 1) != 0;
	config.enhanced_item_info = ini.GetInt("SinglePlayer", "EnhancedItemInfo", 1) != 0;
	config.quest_journal = ini.GetInt("SinglePlayer", "QuestJournal", 1) != 0;
	config.hide_quest_spoilers = ini.GetInt("SinglePlayer", "HideQuestSpoilers", 0) != 0;
	config.velious_textures = ini.GetInt("Defaults", "VeliousTextures", 1) != 0;
	// UseLuclin<Race><Male|Female> and friends, as eqclient.ini spells them; TRUE or 1 is on.
	config.luclin_models = ReadLuclinModels(ini);
	config.char_select_anim_window = ini.GetInt("Defaults", "CharSelectAnimWindow", 1) != 0;
	config.char_select_emotes = ini.GetInt("Defaults", "CharSelectEmotes", 0) != 0;
	config.auto_abilities = ini.GetInt("SinglePlayer", "AutoAbilities", 1) != 0;
	config.attack_on_assist = ini.GetInt("Defaults", "AttackOnAssist", 0) != 0;
	config.combat_music = ini.GetInt("Defaults", "CombatMusic", 1) != 0;
	// CEverQuest::CEverQuest: Log starts /log on with T, t or 1.
	config.log = ini.GetBool("Defaults", "Log", false);
	config.loot_no_drop = std::clamp(ini.GetInt("Defaults", "LootNoDrop", 0), 0, 2);
	config.fast_drop = std::clamp(ini.GetInt("Defaults", "FastDrop", 0), -1, 1);
}

void FrontEnd::MakeCharacterSelectView()
{
	m_charselect_view.reset(); // its loader finishes first
	m_charselect_view = std::make_unique<CharacterSelectView>(m_ui.eq_dir, MakeRenderer());
	m_charselect_view->SetVeliousTextures(m_config.velious_textures);
	m_charselect_view->SetLuclinModels(m_config.luclin_models);
	m_charselect_view->SetEmotes(m_config.char_select_emotes);
	if (m_sound)
		m_charselect_view->SetSound(m_sound.get());
	m_charselect_view->StartLoading();
}

void FrontEnd::SetLoginServer(const std::string &value)
{
	size_t colon = value.rfind(':');
	m_config.login_host = colon == std::string::npos ? value : value.substr(0, colon);
	if (colon != std::string::npos)
		m_config.login_port = static_cast<uint16_t>(std::stoi(value.substr(colon + 1)));
	UpdateStartButtons();
}

void FrontEnd::OpenOptionsScreen()
{
	// The file as it is now (the game, the host and the setup panel write it too).
	IniFile ini;
	if (!m_config.settings_ini.empty())
		ini.Load(m_config.settings_ini);
	OptionsScreen::Hooks hooks;
	hooks.pick_folder = m_ui.pick_folder ? m_ui.pick_folder : m_ui.setup.pick_folder;
	hooks.pick_file = m_ui.pick_file;
	if (m_ui.video_modes)
		hooks.resolutions = [this] {
			std::vector<std::pair<int, int>> sizes;
			for (const VideoMode &mode : m_ui.video_modes())
				sizes.push_back({mode.width, mode.height});
			return sizes;
		};
	hooks.skins = [this] {
		// The uifiles folders, "default" as UISkin's own default spells it.
		std::vector<std::string> skins;
		std::error_code ec;
		namespace fs = std::filesystem;
		for (const auto &entry : fs::directory_iterator(fs::u8path(m_ui.eq_dir) / "uifiles", ec)) {
			if (!entry.is_directory(ec))
				continue;
			std::string name = entry.path().filename().u8string(), lower = name;
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
			skins.push_back(lower == "default" ? "Default" : name);
		}
		std::sort(skins.begin(), skins.end(), [](const std::string &a, const std::string &b) {
			return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
				[](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y)); });
		});
		return skins;
	};
	m_options_screen.Open(ini, std::move(hooks), m_ui.eq_dir_fixed);
}

void FrontEnd::ApplyOptions(const std::vector<OptionsScreen::Change> &changes)
{
	if (changes.empty() || m_config.settings_ini.empty())
		return;
	IniFile ini;
	ini.Load(m_config.settings_ini); // keep the rest
	std::vector<std::string> restart; // what waits for Gnomebrew to start again
	bool login = false, vsync = false, resolution = false, models = false, eq_dir = false, quality = false;
	for (const OptionsScreen::Change &change : changes) {
		const settings::Setting &setting = *change.setting;
		ini.Set(setting.section, setting.key, change.value);
		Log(std::string("options: [") + setting.section + "] " + setting.key + "=" + change.value);
		std::string section = setting.section, key = setting.key;
		if (setting.ui.restart && std::find(restart.begin(), restart.end(), setting.ui.label) == restart.end())
			restart.push_back(setting.ui.label);
		login |= section == "Login" && key == "Server";
		eq_dir |= section == "Paths" && key == "EQDir";
		vsync |= section == "Display" && key == "VSync";
		quality |= section == "Display" && (key == "Anisotropy" || key == "AntiAliasing");
		resolution |= section == "Display" && (key == "Width" || key == "Height");
		models |= section == "Defaults" && (key == "VeliousTextures" || key.rfind("UseLuclin", 0) == 0 ||
		                                    key == "AllLuclinPcModelsOff" || key == "LoadVeliousArmorsWithLuclin" ||
		                                    key == "LoadOldSkeletons");
	}
	if (!ini.Save(m_config.settings_ini)) {
		Log("options: couldn't write " + m_config.settings_ini);
		ShowMessage("Couldn't write " + m_config.settings_ini + ", so nothing was changed.");
		return;
	}

	// What the front end keeps, read again. Character select's Animations window stays as it
	// started: its window went into the UI as the front end started.
	LoadSettings(ini);
	bool anim_window = m_config.char_select_anim_window;
	ReadConfigSettings(ini, m_config);
	m_config.char_select_anim_window = anim_window;
	m_zone.SetServerFilters(m_filters.Packet());
	if (m_charselect_view && !models)
		m_charselect_view->SetEmotes(m_config.char_select_emotes);
	if (models && m_charselect_view)
		MakeCharacterSelectView(); // the models load again, the new way
	if (login || eq_dir) {
		std::string server = SetupPanel::NormalizeLoginServer(ini.Get("Login", "Server"));
		m_setup.Configure(m_ui.setup, m_ui.eq_dir_fixed ? m_ui.eq_dir : ini.Get("Paths", "EQDir"), m_ui.eq_dir_fixed, server);
		SetLoginServer(m_setup.LoginServer());
	}
	if (vsync && m_ui.set_vsync) {
		bool on = ini.GetInt("Display", "VSync", 1) != 0;
		m_ui.set_vsync(on);
		m_debug.SetVSync(on, m_ui.set_vsync);
	}
	if (quality && m_ui.set_quality)
		m_ui.set_quality(ini.GetInt("Display", "Anisotropy", 16), ini.GetInt("Display", "AntiAliasing", 4));
	if (resolution && m_ui.video_modes) {
		VideoMode mode = CurrentVideoMode();
		int width = ini.GetInt("Display", "Width", mode.width), height = ini.GetInt("Display", "Height", mode.height);
		if (width > 0 && height > 0 && (width != mode.width || height != mode.height)) {
			// The host's, between frames, as the Video Modes window's (ChangeVideoMode), but with no
			// game UI to take down yet and nothing to ask after.
			mode.width = width;
			mode.height = height;
			m_mode_request.pending = true;
			m_mode_request.confirm = false;
			m_mode_request.mode = mode;
		}
	}

	if (restart.empty())
		return;
	std::string list;
	for (size_t i = 0; i < restart.size() && i < 4; ++i)
		list += (i ? ", " : "") + restart[i];
	if (restart.size() > 4)
		list += " and " + std::to_string(restart.size() - 4) + " more";
	std::string text = "Saved. Gnomebrew reads some of these only as it starts (" + list + ").";
	if (!m_ui.restart) {
		ShowMessage(text + " They're used from the next start.");
		return;
	}
	ShowQuestion(text + " Start it again now?", [this](bool yes) {
		if (yes && m_ui.restart)
			m_ui.restart();
	});
}

void FrontEnd::Log(const std::string &line)
{
	if (log)
		log(line);
}

ButtonArt FrontEnd::Art(int style)
{
	return {&m_art.Get(ButtonStyles[style][0]), &m_art.Get(ButtonStyles[style][1]), &m_art.Get(ButtonStyles[style][2])};
}

// ---------------------------------------------------------------- screens

void FrontEnd::EnterStart()
{
	m_screen = Screen::Start;
	m_session.Close();
	m_world.Close();
	m_zone.Close();
	m_zone_view.reset();
	JoinWorldLoader();
	m_world_models.reset();
	m_world_effects.reset();
	m_world_sky.reset();
	m_weather.Kill(m_sound.get()); // StopWorldDisplay; then eqgame is gone, and its weather
	m_weather = Weather();
	m_entering_world = false;
	m_logging_in = false;
	// Out of eqgame: its music and the zone's sounds go with it (eqmain has none).
	if (m_sound) {
		m_sound->SetMusicSelection(audio::EqSound::CharacterSelect, false);
		m_sound->SetMusicSelection(audio::EqSound::Opening, false);
		m_sound->SetCurrentZone("");
	}
	m_opening_played = false;

	// displayLuclinOptionsScreen: five 228x34 buttons in a column at x=400.
	// Ours: SINGLE PLAYER where eqmain has ACCOUNT.
	const char *keys[] = {"SISATEXT_CONNECTBUTTON", nullptr, "SISATEXT_CREDITSBUTTON", "SISATEXT_CONFIGBUTTON",
		"SISATEXT_EXITBUTTON"};
	const int ys[] = {0xd2, 0xff, 300, 0x159, 0x186};
	m_start_buttons.assign(5, Button{});
	std::vector<std::string> labels;
	for (int i = 0; i < 5; ++i) {
		m_start_buttons[i].Place(400, ys[i], Art(2));
		m_start_buttons[i].label = keys[i] ? m_strings.Get(keys[i]) : "SINGLE PLAYER";
		labels.push_back(m_start_buttons[i].label);
	}
	int height = FitTextHeight(m_text, labels, 0xd2, 0x22);
	for (auto &button : m_start_buttons)
		button.text_height = height;
	UpdateStartButtons();
	if (m_sp.step != SinglePlayerFlow::Step::Working)
		m_sp.step = SinglePlayerFlow::Step::None;
}

void FrontEnd::UpdateStartButtons()
{
	if (m_start_buttons.size() < 2)
		return;
	m_start_buttons[0].enabled = !m_config.login_host.empty();
	m_start_buttons[1].enabled = static_cast<bool>(m_ui.single_player);
}

void FrontEnd::EnterLogin()
{
	m_screen = Screen::Login;
	m_login_status.clear();
	m_logging_in = false;

	// displayLoginScreen @100226b0: flag 4 puts the buttons at x=10.
	m_connect.Place(10, 0x118, Art(2));
	m_connect.label = m_strings.Get("SISATEXT_CONNECTBUTTON");
	m_cancel.Place(10, 0x14a, Art(2));
	m_cancel.label = m_strings.Get("SISATEXT_CANCELBUTTON");
	m_help.Place(10, 0x17c, Art(2));
	m_help.label = m_strings.Get("SISATEXT_HELPBUTTON");
	for (Button *b : {&m_connect, &m_cancel, &m_help})
		b->text_height = FontSize::Large;

	// createInputField(x=0x127, y, w=0x127, h=0x1a, maxlen incl. terminator 0x14 / 0x11, large
	// font, flag 1: centered)
	m_user.rect = {0x127, 0x104, 0x127, 0x1a};
	m_user.max_chars = 0x13;
	m_user.centered = true;
	m_password.rect = {0x127, 0x16d, 0x127, 0x1a};
	m_password.max_chars = 0x10;
	m_password.password = true;
	m_password.centered = true;
	m_password.text.clear();
	m_user.focused = m_user.text.empty();
	m_password.focused = !m_user.focused;
}

void FrontEnd::EnterServerSelect()
{
	m_screen = Screen::ServerSelect;
	m_submitting = false;
	m_overlay_message.clear();

	m_exit.Place(0xb, 0x1b1, Art(1));
	m_exit.label = m_strings.Get("SISATEXT_EXITBUTTON");
	m_news.Place(0x109, 0x1b1, Art(1));
	m_news.label = m_strings.Get("SISATEXT_NEWSBUTTON");
	int height = FitTextHeight(m_text, {m_exit.label, m_news.label, m_strings.Get("SISATEXT_CHATBUTTON")}, 100, 0x22);
	m_exit.text_height = m_news.text_height = height;

	m_play.Place(0x1a5, 0x185, Art(3));
	m_play.label.clear();

	m_names.rect = {0x82, 100, 0x117, 0xd4};
	m_names.highlight = &m_art.Get("highlight.bmp");
	m_statuses.rect = {0x19a, 100, 0x78, 0xd4};
	m_statuses.highlight = nullptr;

	m_scrollbar.rect = {0x36, 0x37, 0x10, 0x128};
	m_scrollbar.up = &m_art.Get("sbup1.bmp");
	m_scrollbar.up_pressed = &m_art.Get("sbup2.bmp");
	m_scrollbar.down = &m_art.Get("sbdown1.bmp");
	m_scrollbar.down_pressed = &m_art.Get("sbdown2.bmp");
	m_scrollbar.thumb = &m_art.Get("sbthumb.bmp");

	for (CheckBox *box : {&m_sort_name, &m_sort_population}) {
		box->unchecked = &m_art.Get("chekbox1.bmp");
		box->checked = &m_art.Get("chekbox2.bmp");
	}
	m_sort_name.rect = {0xbe, 0x52, 16, 16};
	m_sort_population.rect = {0x136, 0x52, 16, 16};

	// The banner's answer comes before the server list (LoginSession asks for it first).
	m_banner.image = &m_art.Get("sbanner.bmp");
	m_banner.overlay = &m_art.Get("sbanner_overlay.bmp");
	m_banner.Show(m_session.Banner(), m_text);

	m_last_list_request_ms = m_now_ms;
	RebuildServerLists();
	m_overlay_message = m_strings.Get("GREEN_SERVER_SHORT");
}

// ---------------------------------------------------------------- dialogs

void FrontEnd::ShowConfirmation(int category, uint32_t timeout_ms, const std::string &text, std::function<void(bool)> on_close)
{
	// CConfirmationDialog::Activate: one already up goes as No first (its timeout handler); Yes and
	// No, or OK alone for 0x1d; the text; centered on the screen.
	if (!m_ui.definitions) {
		ShowMessage(text, on_close);
		return;
	}
	if (!m_confirm.built) {
		std::string error;
		if (!m_confirm.window.Build(*m_ui.definitions, "ConfirmationDialogBox", error)) {
			Log("confirmation dialog: " + error);
			ShowMessage(text, on_close);
			return;
		}
		m_confirm.built = true;
	}
	if (m_confirm.open)
		CloseConfirmation(false);
	SidlWindow &window = m_confirm.window;
	for (const char *id : {"Yes_Button", "No_Button"})
		if (SidlWindow::Control *button = window.Find(id))
			button->visible = category != 0x1d;
	if (SidlWindow::Control *ok = window.Find("OK_Button"))
		ok->visible = category == 0x1d;
	if (SidlWindow::Control *output = window.Find("TextOutput")) {
		output->text = text;
		output->scroll_pos = 0;
	}
	Rect r = window.Bounds();
	r.x = (m_game_width - r.w) / 2;
	r.y = (m_game_height - r.h) / 2;
	window.Move(r);
	m_confirm.category = category;
	m_confirm.until_ms = timeout_ms ? m_now_ms + timeout_ms : 0;
	m_confirm.on_close = std::move(on_close);
	m_confirm.open = true;
}

void FrontEnd::CloseConfirmation(bool yes)
{
	// ProcessYes or ProcessNo for its category, then Deactivate.
	if (!m_confirm.open)
		return;
	m_confirm.open = false;
	auto on_close = std::move(m_confirm.on_close);
	m_confirm.on_close = nullptr;
	if (on_close)
		on_close(yes);
}

bool FrontEnd::ConfirmationEvent(const InputEvent &event)
{
	if (!m_confirm.open || !event.IsMouse())
		return false;
	const Rect &r = m_confirm.window.Bounds();
	bool over = event.x >= r.x && event.y >= r.y && event.x < r.x + r.w && event.y < r.y + r.h;
	std::string clicked = m_confirm.window.OnMouse(event);
	if (clicked == "Yes_Button" || clicked == "OK_Button")
		CloseConfirmation(true);
	else if (clicked == "No_Button")
		CloseConfirmation(false);
	return over || !clicked.empty();
}

void FrontEnd::ShowMessage(const std::string &text, std::function<void(bool)> on_close)
{
	m_dialog = Dialog{};
	m_dialog.open = true;
	m_dialog.text = text;
	m_dialog.on_close = std::move(on_close);
	// showConfirmationDialog: dialog.bmp for up to 220 characters, else dialogmedium.bmp.
	m_dialog.medium = text.size() > 0xdc;
	int button_y = (m_dialog.medium ? 0x1a9 : 0x11c) - 10 - 34; // flag 0x10: bottom-aligned
	m_dialog.ok.Place(320 - 44, button_y, Art(0));                 // flag 0x01: centered
	m_dialog.ok.label = m_strings.Get("SISATEXT_OKBUTTON");
	m_dialog.label_height = FitTextHeight(m_text, {m_dialog.ok.label}, 0x50, 0x22);
	m_dialog.ok.text_height = m_dialog.label_height;
	Rect area = DialogArea();
	m_dialog.ok.OnMouse({InputEvent::Type::MouseMove, m_mouse_x - area.x, m_mouse_y - area.y});
}

void FrontEnd::ShowQuestion(const std::string &text, std::function<void(bool)> on_close)
{
	ShowMessage(text, std::move(on_close));
	m_dialog.question = true;
	int button_y = m_dialog.ok.rect.y;
	m_dialog.yes.Place((m_dialog.medium ? 0x55 : 0xaa) + 10, button_y, Art(0));          // flag 0x14
	m_dialog.no.Place((m_dialog.medium ? 0x22b : 0x1d6) - 10 - 88, button_y, Art(0));    // flag 0x18
	m_dialog.yes.label = m_strings.Get("SISATEXT_YESBUTTON");
	m_dialog.no.label = m_strings.Get("SISATEXT_NOBUTTON");
	m_dialog.label_height = FitTextHeight(m_text, {m_dialog.yes.label, m_dialog.no.label}, 0x50, 0x22);
	m_dialog.yes.text_height = m_dialog.no.text_height = m_dialog.label_height;
}

void FrontEnd::CloseDialog(bool result)
{
	auto on_close = std::move(m_dialog.on_close);
	m_dialog = Dialog{};
	if (on_close)
		on_close(result);
}

void FrontEnd::DialogEvent(const InputEvent &event)
{
	if (event.type == InputEvent::Type::Key) {
		if (event.key == InputEvent::Key::Enter)
			CloseDialog(true);
		else if (event.key == InputEvent::Key::Escape)
			CloseDialog(!m_dialog.question);
		return;
	}
	if (m_dialog.question) {
		bool yes = m_dialog.yes.OnMouse(event);
		bool no = m_dialog.no.OnMouse(event);
		if (yes || no)
			CloseDialog(yes);
	}
	else if (m_dialog.ok.OnMouse(event))
		CloseDialog(true);
}

// ---------------------------------------------------------------- input

namespace
{
	// The DirectInput code of a key a host gave without one (the preview tools').
	int ScanOf(InputEvent::Key key)
	{
		using Key = InputEvent::Key;
		switch (key) {
		case Key::Enter: return 0x1c;
		case Key::Escape: return 0x01;
		case Key::Tab: return 0x0f;
		case Key::Backspace: return 0x0e;
		case Key::Up: return 0xc8;
		case Key::Down: return 0xd0;
		case Key::Left: return 0xcb;
		case Key::Right: return 0xcd;
		case Key::PageUp: return 0xc9;
		case Key::PageDown: return 0xd1;
		case Key::F1: return 0x3b;
		case Key::F9: return 0x43;
		case Key::F11: return 0x57;
		case Key::W: return 0x11;
		case Key::A: return 0x1e;
		case Key::S: return 0x1f;
		case Key::D: return 0x20;
		case Key::R: return 0x13;
		case Key::Space: return 0x39;
		case Key::Delete: return 0xd3;
		case Key::Alt: return 0x38;
		default: return 0;
		}
	}
}

void FrontEnd::OnEvent(const InputEvent &given)
{
	InputEvent event = given;
	if (m_lost.shown)
		return; // CEverQuest_DisplayScreen, then Sleep: no input
	if ((event.type == InputEvent::Type::Key || event.type == InputEvent::Type::KeyUp) && event.scan == 0)
		event.scan = ScanOf(event.key);
	// The character of a key that opened the chat line (OpenChatLine) isn't typed into it.
	if (event.type == InputEvent::Type::Key)
		m_chat_opened_by_key = false;
	else if (event.type == InputEvent::Type::Char && m_chat_opened_by_key) {
		m_chat_opened_by_key = false;
		return;
	}
	// ProcessMouseEvent under /safelock's lock: the mouse isn't read at all, so the cursor stays and
	// the buttons are as they were; what's let go meanwhile is seen once unlocked.
	if (event.IsMouse() && m_screen == Screen::Zone && !m_safelock.empty() && !m_dialog.open) {
		if (event.type == InputEvent::Type::MouseUp || event.type == InputEvent::Type::RightUp)
			m_locked_ups.push_back(event);
		return;
	}
	if (event.IsMouse()) {
		m_mouse_x = event.x;
		m_mouse_y = event.y;
		if (event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick || event.type == InputEvent::Type::MouseUp)
			m_left_down = event.type != InputEvent::Type::MouseUp;
		else if (event.type == InputEvent::Type::RightDown || event.type == InputEvent::Type::RightUp)
			m_right_down = event.type == InputEvent::Type::RightDown;
	}

	TrackKeyRepeat(event);
	// Held movement keys are let go even while a dialog has the input.
	bool alt_key = event.key == InputEvent::Key::Alt || event.scan == 0x38 || event.scan == 0xb8;
	if (alt_key && (event.type == InputEvent::Type::Key || event.type == InputEvent::Type::KeyUp)) {
		m_alt_down = event.type == InputEvent::Type::Key;
		return;
	}
	// ProcessKeyUp: what the key's bound to lets go, even while a dialog has the input.
	if (event.type == InputEvent::Type::KeyUp) {
		ZoneKey(event);
		return;
	}
	if (event.type == InputEvent::Type::FocusLost) {
		m_alt_down = false;
		m_keys = HeldKeys{};
		m_mouse_turn = m_mouse_pan = m_mouse_grabbed = false;
		m_left_down = m_right_down = false;
		return;
	}
	// Mouse drags end even if a dialog came up in the middle of one.
	if (event.type == InputEvent::Type::RightUp)
		m_mouse_turn = false;
	if (event.type == InputEvent::Type::MouseUp)
		m_mouse_pan = false;
	if (!m_mouse_turn && !m_mouse_pan)
		m_mouse_grabbed = false;

	// SINGLE PLAYER's message takes everything while it's up.
	if (m_sp_notice.IsOpen()) {
		m_sp_notice.OnEvent(event);
		return;
	}
	// The OPTIONS screen takes everything while it's up (only over the start screen).
	if (m_options_screen.IsOpen() && !m_dialog.open) {
		if (m_screen == Screen::Start) {
			m_options_screen.OnEvent(event);
			return;
		}
		m_options_screen.Close();
	}
	// The setup panel beside the start screen takes what's on it, and the keys while it's typed in.
	if (m_screen == Screen::Start && !m_dialog.open && m_setup.OnEvent(event))
		return;

	// Handlers see positions relative to the area they're laid out in.
	Rect area = m_dialog.open ? DialogArea() : ScreenArea();
	InputEvent local = event;
	local.x -= area.x;
	local.y -= area.y;
	if (m_dialog.open) {
		DialogEvent(local);
		return;
	}

	switch (m_screen) {
	case Screen::Start:
		StartEvent(local);
		break;
	case Screen::Login:
		LoginEvent(local);
		break;
	case Screen::ServerSelect:
		ServerSelectEvent(local);
		break;
	case Screen::Loading:
		break; // InitWorld runs before the messages are read again
	case Screen::CharacterSelect:
		CharacterSelectEvent(local);
		break;
	case Screen::CharacterCreate:
		CharacterCreateEvent(local);
		break;
	case Screen::Zone:
		// Nothing takes the input until the zone's in (DoMainLoop's FlushMouse and FlushKey).
		if (!ZoneLoading())
			ZoneEvent(local);
		break;
	}
}

void FrontEnd::StartEvent(const InputEvent &event)
{
	auto quit_prompt = [this]() {
		ShowQuestion(m_strings.Get("SISATEXT_QUIT_PROMPT"), [this](bool yes) { m_quit = yes; });
	};

	if (event.type == InputEvent::Type::Key) {
		if (event.key == InputEvent::Key::Enter && m_start_buttons[0].enabled)
			EnterLogin();
		else if (event.key == InputEvent::Key::Escape)
			quit_prompt();
		return;
	}

	int clicked = -1;
	for (int i = 0; i < static_cast<int>(m_start_buttons.size()); ++i)
		if (m_start_buttons[i].OnMouse(event))
			clicked = i;

	switch (clicked) {
	case 0:
		EnterLogin();
		break;
	case 1:
		StartSinglePlayer();
		break;
	case 2:
		ShowMessage(m_strings.Get("SISATEXT_NOT_IMPLEMENTED"));
		break;
	case 3:
		OpenOptionsScreen(); // ours, where eqmain's OPTIONS was its Luclin models screen
		break;
	case 4:
		quit_prompt();
		break;
	default:
		break;
	}
}

void FrontEnd::LoginEvent(const InputEvent &event)
{
	InputField *focused = m_user.focused ? &m_user : (m_password.focused ? &m_password : nullptr);

	if (event.type == InputEvent::Type::Char) {
		if (focused && !m_logging_in)
			focused->OnChar(event.ch);
		return;
	}
	if (event.type == InputEvent::Type::Key) {
		switch (event.key) {
		case InputEvent::Key::Backspace:
			if (focused && !m_logging_in)
				focused->OnBackspace();
			break;
		case InputEvent::Key::Tab:
		case InputEvent::Key::Up:
		case InputEvent::Key::Down:
			m_user.focused = !m_user.focused;
			m_password.focused = !m_user.focused;
			break;
		case InputEvent::Key::Enter:
			// Enter in the name field moves to the password; in the password it connects.
			if (m_user.focused) {
				m_user.focused = false;
				m_password.focused = true;
			}
			else
				SubmitLogin();
			break;
		case InputEvent::Key::Escape:
			EnterStart();
			break;
		default:
			break;
		}
		return;
	}

	if (event.type == InputEvent::Type::MouseDown) {
		if (m_user.rect.Contains(event.x, event.y)) {
			m_user.focused = true;
			m_password.focused = false;
		}
		else if (m_password.rect.Contains(event.x, event.y)) {
			m_user.focused = false;
			m_password.focused = true;
		}
	}

	bool connect = m_connect.OnMouse(event);
	bool cancel = m_cancel.OnMouse(event);
	bool help = m_help.OnMouse(event);
	if (connect)
		SubmitLogin();
	else if (cancel)
		EnterStart();
	else if (help)
		ShowMessage(m_strings.Get("SISATEXT_NOT_IMPLEMENTED"));
}

void FrontEnd::ServerSelectEvent(const InputEvent &event)
{
	int page = std::max(1, m_names.VisibleRows() - 1);

	if (event.type == InputEvent::Type::Key) {
		int move = 0;
		switch (event.key) {
		case InputEvent::Key::Up: move = -1; break;
		case InputEvent::Key::Down: move = 1; break;
		case InputEvent::Key::PageUp: move = -page; break;
		case InputEvent::Key::PageDown: move = page; break;
		case InputEvent::Key::Enter: PlaySelected(); return;
		case InputEvent::Key::Escape: EnterStart(); return;
		default: return;
		}
		if (!m_worlds.empty()) {
			m_names.selected = std::clamp(m_names.selected + move, 0, static_cast<int>(m_worlds.size()) - 1);
			m_selected_name = m_worlds[m_names.selected].name;
			m_names.EnsureVisible(m_names.selected);
			m_statuses.top = m_names.top;
		}
		return;
	}

	if (event.type == InputEvent::Type::Wheel) {
		m_names.top -= event.wheel * 3;
		m_names.ClampTop();
		m_statuses.top = m_names.top;
		return;
	}

	if (event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick) {
		int max_top = std::max(0, static_cast<int>(m_worlds.size()) - m_names.VisibleRows());
		int delta = m_scrollbar.OnMouseDown(event.x, event.y, m_names.top, max_top, page);
		if (delta) {
			m_names.top += delta;
			m_names.ClampTop();
			m_statuses.top = m_names.top;
		}

		int row = m_names.RowAt(event.x, event.y);
		if (row < 0)
			row = m_statuses.RowAt(event.x, event.y);
		if (row >= 0) {
			m_names.selected = row;
			m_selected_name = m_worlds[row].name;
			if (event.type == InputEvent::Type::DoubleClick)
				PlaySelected();
		}

		CheckBox *boxes[2] = {&m_sort_name, &m_sort_population};
		for (int mode = 0; mode < 2; ++mode) {
			if (boxes[mode]->rect.Contains(event.x, event.y) && m_sort_mode != mode) {
				m_sort_mode = mode;
				m_names.top = 0;
				RebuildServerLists();
			}
		}
	}
	if (event.type == InputEvent::Type::MouseUp)
		m_scrollbar.OnMouseUp();

	m_play.visible = !m_worlds.empty();
	bool exit = m_exit.OnMouse(event);
	bool news = m_news.OnMouse(event);
	bool play = m_play.OnMouse(event);
	if (exit)
		EnterStart();
	else if (news)
		ShowMessage(m_strings.Get("SISATEXT_NOT_IMPLEMENTED"));
	else if (play)
		PlaySelected();
}

// ---------------------------------------------------------------- login session

void FrontEnd::SubmitLogin()
{
	if (m_logging_in)
		return;
	if (m_user.text.empty() || m_password.text.empty()) {
		// The login screen only connects when both fields have text.
		(m_user.text.empty() ? m_user : m_password).focused = true;
		(m_user.text.empty() ? m_password : m_user).focused = false;
		return;
	}

	// Ours: never TAKP's live servers (LoginGuard), and say why.
	if (std::string why = LoginGuard::Check(m_config.login_host); !why.empty()) {
		ShowMessage(why);
		return;
	}
	m_login_status = m_strings.Get("CONNECT_LOGIN");
	m_logging_in = true;
	LoggingIn(m_user.text, m_password.text, false);
	if (!m_session.Begin(m_config.login_host, m_config.login_port, m_user.text, m_password.text)) {
		m_logging_in = false;
		m_login_status.clear();
		ShowMessage(m_strings.Get("SISATEXT_CONNECT_FAILED"));
	}
}

void FrontEnd::PlaySelected()
{
	if (m_submitting || m_names.selected < 0 || m_names.selected >= static_cast<int>(m_worlds.size()))
		return;
	m_submitting = true;
	m_overlay_message = m_strings.Get("SUBMITING_PLAYER");
	m_session.Play(m_worlds[m_names.selected]);
}

// ---------------------------------------------------------------- single player (ours)

void FrontEnd::StartSinglePlayer()
{
	const SinglePlayerHooks &hooks = m_ui.single_player;
	if (!hooks)
		return;
	SinglePlayerHooks::Status status = hooks.status();
	if (status.state == SinglePlayerHooks::Status::State::Ready) {
		AskSinglePlayerCharacter(); // already up (back from server select)
		return;
	}
	if (status.state == SinglePlayerHooks::Status::State::Working) {
		m_sp.step = SinglePlayerFlow::Step::Working;
		ShowSinglePlayerProgress(status.text);
		return;
	}
	// The question, every time: the releases to pick from (the player's own picked already), and
	// everything starting the picked one does. Its list fills in as GitHub answers.
	m_sp_notice.Open("SINGLE PLAYER", "", {"OK", "Cancel"}, [this](int button) {
		m_sp.asking = false;
		if (button != 0)
			return;
		m_ui.single_player.start();
		m_sp.step = SinglePlayerFlow::Step::Working;
		ShowSinglePlayerProgress("Starting");
	});
	m_sp.asking = true;
	m_sp.revision = 0;
	m_sp.shown.clear();
	hooks.refresh();
	UpdateSinglePlayerQuestion();
}

void FrontEnd::UpdateSinglePlayerQuestion()
{
	if (!m_sp.asking || !m_sp_notice.IsOpen()) {
		m_sp.asking = false;
		return;
	}
	const SinglePlayerHooks &hooks = m_ui.single_player;
	SinglePlayerHooks::Catalog catalog = hooks.catalog();
	if (catalog.revision == m_sp.revision && m_sp.revision != 0)
		return;
	m_sp.revision = catalog.revision;
	std::vector<NoticePanel::Choice> choices;
	m_sp.tags.clear();
	for (const auto &release : catalog.releases) {
		choices.push_back({release.label, release.badge});
		m_sp.tags.push_back(release.tag);
	}
	m_sp_notice.SetChoices("Server release", std::move(choices), catalog.selected, catalog.note);
	m_sp_notice.on_choose = [this](int row) {
		if (row >= 0 && row < static_cast<int>(m_sp.tags.size()))
			m_ui.single_player.select(m_sp.tags[row]);
	};
	std::string selected = catalog.selected >= 0 ? m_sp.tags[catalog.selected] : "";
	m_sp_notice.SetText(hooks.plan(), selected != m_sp.shown);
	m_sp.shown = selected;
	m_sp_notice.EnableButton(0, catalog.startable);
}

void FrontEnd::AskSinglePlayerCharacter()
{
	// Who to play, every time, the one played last picked already. Each character has an account of
	// its own (the server lets one character of an account in), so any of the others can be a bot.
	const SinglePlayerHooks &hooks = m_ui.single_player;
	if (!hooks.characters) {
		SinglePlayerLogin();
		return;
	}
	m_sp_notice.Open("SINGLE PLAYER",
		"Pick who to play. Each character has an account of its own, so any of the others can join you "
		"as a bot (/bot add NAME).\n\nNew character makes one on an account of its own.",
		{"Play", "Cancel"}, [this](int button) {
			m_sp.picking = false;
			if (button == 0)
				PlaySinglePlayerCharacter();
		});
	m_sp.picking = true;
	m_sp.picked_any = false;
	m_sp.characters_revision = 0;
	if (hooks.refresh_characters)
		hooks.refresh_characters();
	UpdateSinglePlayerCharacters(true);
	// A row picked shows at once (the panel marks it); the button follows it.
	m_sp_notice.on_choose = [this](int row) {
		const auto &list = m_sp.characters.list;
		m_sp.picked = row >= 0 && row < static_cast<int>(list.size()) ? list[row].name : "";
		m_sp.picked_any = true;
		m_sp_notice.EnableButton(0, !m_sp.characters.loading && (!m_sp.picked.empty() || !m_sp.characters.free_account.empty()));
	};
}

void FrontEnd::UpdateSinglePlayerCharacters(bool force)
{
	if (!m_sp.picking || !m_sp_notice.IsOpen()) {
		m_sp.picking = false;
		return;
	}
	SinglePlayerHooks::Characters characters = m_ui.single_player.characters();
	if (!force && characters.revision == m_sp.characters_revision)
		return;
	m_sp.characters_revision = characters.revision;
	m_sp.characters = characters;
	const auto &list = characters.list;
	auto has = [&](const std::string &name) {
		return std::any_of(list.begin(), list.end(), [&](const SinglePlayerHooks::Character &c) { return c.name == name; });
	};
	if (!m_sp.picked_any || (!m_sp.picked.empty() && !has(m_sp.picked))) {
		// The account played last's character; else the one played most lately, unless it was a new one.
		m_sp.picked.clear();
		auto last = std::find_if(list.begin(), list.end(),
			[&](const SinglePlayerHooks::Character &c) { return c.account == characters.last_account; });
		if (last != list.end())
			m_sp.picked = last->name;
		else if (!list.empty() && characters.last_account != characters.free_account)
			m_sp.picked = list.front().name;
	}
	std::vector<NoticePanel::Choice> choices;
	int selected = -1;
	for (const auto &c : list) {
		std::string label = c.name + "     level " + std::to_string(c.level) + " " +
			RaceName(static_cast<uint16_t>(c.race)) + " " + ClassName(static_cast<uint8_t>(c.class_id));
		if (!c.zone.empty())
			label += "     " + c.zone;
		if (c.name == m_sp.picked)
			selected = static_cast<int>(choices.size());
		choices.push_back({label, c.account == characters.last_account ? "last played" : ""});
	}
	if (!characters.loading) {
		if (m_sp.picked.empty())
			selected = static_cast<int>(choices.size());
		choices.push_back({"New character", ""});
	}
	m_sp_notice.SetChoices("Character", std::move(choices), selected, characters.note);
	m_sp_notice.EnableButton(0, !characters.loading && selected >= 0 &&
		(!m_sp.picked.empty() || !characters.free_account.empty()));
}

void FrontEnd::PlaySinglePlayerCharacter()
{
	const SinglePlayerHooks::Characters &characters = m_sp.characters;
	std::string account = characters.free_account;
	for (const auto &c : characters.list)
		if (c.name == m_sp.picked)
			account = c.account;
	if (account.empty()) {
		ShowSinglePlayerMessage("There's no account to make a character on.");
		return;
	}
	// One the bots are playing just now has to camp out first: its account can only have one of us in.
	std::vector<BotHooks::Info> infos;
	if (!m_sp.picked.empty() && m_ui.bots.info && m_ui.bots.info(infos))
		for (const auto &bot : infos)
			if (bot.name == m_sp.picked && bot.online && !bot.you) {
				if (m_ui.bots.dismiss)
					m_ui.bots.dismiss(bot.name);
				ShowSinglePlayerMessage(bot.name + " is in the game as a bot, and is camping out now. Pick " + bot.name +
					" again in half a minute.");
				return;
			}
	// The characters there are are the bots there are; the one played is "you" among them.
	if (m_ui.bots.set_characters && !characters.loading && characters.note.empty()) {
		std::vector<BotHooks::Character> bots;
		for (const auto &c : characters.list)
			bots.push_back({c.name, c.account, c.class_id, c.race, c.level});
		m_ui.bots.set_characters(bots);
	}
	m_sp.playing = m_sp.picked;
	m_ui.single_player.use_account(account);
	SinglePlayerLogin();
}

void FrontEnd::ShowSinglePlayerProgress(const std::string &text)
{
	// Its text follows the launcher (SinglePlayerFrame); Cancel stops it, or our login.
	m_sp_notice.Open("SINGLE PLAYER", text, {"Cancel"}, [this](int) {
		if (m_sp.step == SinglePlayerFlow::Step::Working) {
			m_ui.single_player.cancel();
			ShowSinglePlayerProgress("Cancelling");
		}
		else if (m_sp.step == SinglePlayerFlow::Step::LoggingIn) {
			m_sp.step = SinglePlayerFlow::Step::None;
			m_session.Close();
		}
	});
}

void FrontEnd::ShowSinglePlayerMessage(const std::string &text)
{
	m_sp_notice.Open("SINGLE PLAYER", text, {"OK"}, nullptr);
}

void FrontEnd::SinglePlayerLogin()
{
	m_sp.login = m_ui.single_player.login();
	LoggingIn(m_sp.login.user, m_sp.login.password, true);
	m_sp.retries = 0;
	m_sp.retry_at_ms = 0;
	m_sp.step = SinglePlayerFlow::Step::LoggingIn;
	ShowSinglePlayerProgress(m_strings.Get("CONNECT_LOGIN"));
	m_session.Close();
	if (!m_session.Begin(m_sp.login.host, m_sp.login.port, m_sp.login.user, m_sp.login.password)) {
		m_sp.step = SinglePlayerFlow::Step::None;
		ShowSinglePlayerMessage(m_strings.Get("SISATEXT_CONNECT_FAILED"));
	}
}

void FrontEnd::SinglePlayerFrame()
{
	if (m_sp.asking)
		UpdateSinglePlayerQuestion();
	if (m_sp.picking)
		UpdateSinglePlayerCharacters();
	if (m_sp.step == SinglePlayerFlow::Step::LoggingIn && m_sp.retry_at_ms && m_now_ms >= m_sp.retry_at_ms) {
		m_sp.retry_at_ms = 0;
		m_session.Close();
		if (!m_session.Begin(m_sp.login.host, m_sp.login.port, m_sp.login.user, m_sp.login.password)) {
			m_sp.step = SinglePlayerFlow::Step::None;
			ShowSinglePlayerMessage(m_strings.Get("SISATEXT_CONNECT_FAILED"));
		}
		return;
	}
	if (m_sp.step == SinglePlayerFlow::Step::ServerList && (m_screen != Screen::ServerSelect || m_submitting)) {
		// The player went on without us (PLAY on the world, or back out): nothing left to wait for.
		m_sp.step = SinglePlayerFlow::Step::None;
		return;
	}
	if (m_sp.step == SinglePlayerFlow::Step::ServerList && m_now_ms - m_last_list_request_ms > 3000) {
		// Its world reads DOWN until eqlaunch's zones have reached it (world's status every 15 s);
		// ask for the list every 3 s meanwhile, not eqmain's 60, so it's picked as soon as it's up.
		m_last_list_request_ms = m_now_ms;
		m_session.RequestServerList();
	}
	if (m_sp.step == SinglePlayerFlow::Step::ServerList && m_now_ms - m_sp.list_since_ms > 90000) {
		m_sp.step = SinglePlayerFlow::Step::None;
		ShowSinglePlayerMessage("The Single Player world didn't come up in the server list. Its logs are in "
		                        "singleplayer-data\\runtime\\logs next to Gnomebrew.");
		return;
	}
	if (m_sp.step != SinglePlayerFlow::Step::Working)
		return;
	SinglePlayerHooks::Status status = m_ui.single_player.status();
	using State = SinglePlayerHooks::Status::State;
	if (status.state == State::Working) {
		if (m_sp_notice.IsOpen() && m_sp_notice.Text() != "Cancelling")
			m_sp_notice.SetText(status.text);
		return;
	}
	m_sp.step = SinglePlayerFlow::Step::None;
	m_sp_notice.Close();
	if (status.state == State::Ready)
		AskSinglePlayerCharacter();
	else if (status.state == State::Failed)
		ShowSinglePlayerMessage("Single Player couldn't start.\n\n" + status.text);
}

bool FrontEnd::SinglePlayerPick()
{
	// Its world (the name the launcher gave; the login server may add to it), once it's up.
	for (size_t i = 0; i < m_worlds.size(); ++i) {
		const WorldListing &world = m_worlds[i];
		if (world.name.rfind(m_sp.login.server, 0) != 0 || world.status == -1)
			continue;
		m_names.selected = static_cast<int>(i);
		m_sp.step = SinglePlayerFlow::Step::None;
		PlaySelected();
		return true;
	}
	return false;
}

void FrontEnd::RebuildServerLists()
{
	m_worlds = m_session.Worlds();
	if (m_sort_mode == 0)
		std::stable_sort(m_worlds.begin(), m_worlds.end(),
			[](const WorldListing &a, const WorldListing &b) { return Lower(a.name) < Lower(b.name); });
	else
		std::stable_sort(m_worlds.begin(), m_worlds.end(),
			[](const WorldListing &a, const WorldListing &b) { return a.status > b.status; });
	m_sort_name.value = m_sort_mode == 0;
	m_sort_population.value = m_sort_mode == 1;

	m_names.items.clear();
	m_statuses.items.clear();
	m_names.selected = m_worlds.empty() ? -1 : 0;
	for (size_t i = 0; i < m_worlds.size(); ++i) {
		const auto &w = m_worlds[i];
		if (w.name == m_selected_name)
			m_names.selected = static_cast<int>(i);
		m_names.items.push_back({w.name, w.green_name ? Colors::Preferred : Colors::Entry});

		// updateServerLists: -1 DOWN (red), -2 LOCKED (blue), else UP (green) or the count.
		if (w.status == -1)
			m_statuses.items.push_back({m_strings.Get("TXT_DOWN"), Colors::Red});
		else if (w.status == -2)
			m_statuses.items.push_back({m_strings.Get("TXT_LOCKED"), Colors::Blue});
		else if (m_session.ShowUserCounts())
			m_statuses.items.push_back({std::to_string(w.status), Colors::Entry});
		else
			m_statuses.items.push_back({m_strings.Get("UP"), Colors::Preferred});
	}
	if (m_names.selected >= 0)
		m_selected_name = m_worlds[m_names.selected].name;
	m_names.ClampTop();
	m_statuses.top = m_names.top;
	m_play.visible = !m_worlds.empty();
}

void FrontEnd::HandleSessionEvents(const std::vector<LoginSession::Event> &events)
{
	using Type = LoginSession::Event::Type;
	using Error = LoginSession::Event::Error;

	for (const auto &event : events) {
		switch (event.type) {
		case Type::Status:
			m_login_status = m_strings.Get("LOGIN_QUEUE");
			break;
		case Type::LoggedIn:
			break;
		case Type::ServerList:
			if (m_sp.step == SinglePlayerFlow::Step::LoggingIn) {
				// Our own login's in: the server list, and its world picked as soon as it's up.
				m_sp_notice.Close();
				EnterServerSelect();
				m_sp.step = SinglePlayerFlow::Step::ServerList;
				m_sp.list_since_ms = m_now_ms;
				SinglePlayerPick();
			}
			else if (m_screen == Screen::Login) {
				m_logging_in = false;
				EnterServerSelect();
			}
			else if (m_screen == Screen::ServerSelect) {
				RebuildServerLists();
				if (m_sp.step == SinglePlayerFlow::Step::ServerList)
					SinglePlayerPick();
			}
			break;
		case Type::PlayApproved: {
			// eqmain hands over to eqgame here, which runs WorldAuthenticate against the chosen server.
			const LoginResult &result = m_login = m_session.Result();
			if (!m_ui.definitions) {
				ShowMessage("Character select needs the EQ UI files.\n\n" + m_ui.error, [this](bool) { EnterStart(); });
				break;
			}
			if (!m_world.Begin(result.world.address, m_config.world_port, result.session_name, result.world_key)) {
				m_submitting = false;
				ShowMessage(m_strings.Get("SISATEXT_CONNECT_FAILED"), [this](bool) { EnterStart(); });
			}
			break;
		}
		case Type::Error: {
			if (m_sp.step == SinglePlayerFlow::Step::LoggingIn && m_sp.retries < 2 && event.error != Error::ConnectFailed) {
				// The login server makes the account on the first try, and turns that try down.
				++m_sp.retries;
				m_sp.retry_at_ms = m_now_ms + 1500;
				Log("single player: login turned down (" + event.text + "); trying again");
				break;
			}
			if (m_sp.step != SinglePlayerFlow::Step::None && m_sp.step != SinglePlayerFlow::Step::Working) {
				m_sp.step = SinglePlayerFlow::Step::None;
				m_sp_notice.Close();
			}
			m_logging_in = false;
			m_login_status.clear();
			std::string text = event.text;
			if (event.error == Error::ConnectFailed)
				text = m_strings.Get("SISATEXT_CONNECT_FAILED");
			else if (event.error == Error::ConnectionLost)
				text = m_strings.Get("SISATEXT_LOSTCON");

			if (event.error == Error::PlayRejected) {
				m_submitting = false;
				m_overlay_message = m_strings.Get("GREEN_SERVER_SHORT");
				ShowMessage(text);
			}
			else if (m_screen == Screen::ServerSelect)
				ShowMessage(text, [this](bool) { EnterLogin(); });
			else
				ShowMessage(text);
			break;
		}
		}
	}
}

void FrontEnd::Update(uint64_t now_ms)
{
	m_now_ms = now_ms;
	if (m_lost.shown) {
		// The Sleep after CEverQuest_DisplayScreen, then ProcessGameLoop ends (0xca) and MainThread
		// posts WM_QUIT.
		if (now_ms >= m_lost.until_ms)
			m_quit = true;
		return;
	}
	// CConfirmationDialog's timeout: No.
	if (m_confirm.open && m_confirm.until_ms && now_ms >= m_confirm.until_ms)
		CloseConfirmation(false);
	// CCharacterSelect's frame (vtable +0xac, @0040f23b): with the confirmation dialog gone and the
	// first character button off (Delete's), SetButtonsEnabledState(1).
	if (m_screen == Screen::CharacterSelect && !m_confirm.open && !m_buttons_enabled)
		SetButtonsEnabledState(true);
	SinglePlayerFrame();
	std::vector<LoginSession::Event> events;
	m_session.Pump(0, events);
	if (!events.empty())
		HandleSessionEvents(events);

	std::vector<WorldSession::Event> world_events;
	m_world.Pump(0, world_events);
	if (!world_events.empty())
		HandleWorldEvents(world_events);

	std::vector<ZoneSession::Event> zone_events;
	m_zone.Pump(0, zone_events);
	if (!zone_events.empty())
		HandleZoneEvents(zone_events);
	if (m_lost.shown)
		return;
	BotFrame();
	if (m_screen == Screen::Zone)
		ChatServerGiveTime(); // DoMainLoop's
	WorldLoadingFrame(now_ms);
	LoadingFrame(now_ms);
	// /safelock's lock let go: the buttons let go of meanwhile. Locked with a button down, eqgame's
	// ProcessMouseEvent says so every time it runs (the button's state isn't read again).
	if (m_safelock.empty() && !m_locked_ups.empty()) {
		std::vector<InputEvent> ups = std::move(m_locked_ups);
		m_locked_ups.clear();
		for (const InputEvent &up : ups)
			if (up.type == InputEvent::Type::MouseUp ? m_left_down : m_right_down)
				OnEvent(up);
	}
	if (m_screen == Screen::Zone && !m_safelock.empty() && (m_left_down || m_right_down) && m_zone.Self().stance != 102)
		ChatOut(EqString(12095, "Interface locked.  Please use /safelock to unlock it."), ChatType::Default);
	if (m_zone_view && m_screen == Screen::Zone) {
		// Our movement, then OP_ClientUpdate (ZoneSession paces it like DoMainLoop): without control
		// of ourselves (stance 102, or StunnedState over 2: knocked out or dead) only stance 102's,
		// and not under 0x40be's freeze (DAT_007cf1e4).
		using UpdateMode = ZoneSession::UpdateMode;
		if (m_zone.Self().stance == 102)
			m_zone.SetUpdateMode(m_frozen_silent ? UpdateMode::None : UpdateMode::Frozen);
		else
			m_zone.SetUpdateMode(m_knocked_out || m_dead ? UpdateMode::None : UpdateMode::Normal);
		if (m_locate_vehicle_until_ms) // IFoundMyVehicle's wait: no update goes
			m_zone.SetUpdateMode(UpdateMode::None);
		int hour;
		float minute;
		if (m_zone.GameTime(hour, minute))
			m_zone_view->SetGameTime(hour, minute);
		// CreateInitialActors' horses once the models are in, and the horses UpdatePlayerVisibility
		// keeps unseen.
		m_mounts.SetView(m_zone_view.get());
		m_mounts.Frame();
		std::set<uint16_t> hidden = m_mounts.Hidden();
		hidden.insert(m_hidden_corpses.begin(), m_hidden_corpses.end()); // /hidecorpses
		// UpdatePlayerVisibility: a spawn of body type 0x40 or under (TargetType) that's invisible
		// to us (CDisplay_IsInvisible) isn't drawn, and its horse (ActorInfo's Mount) takes its
		// visibility: the rider's pass comes after the horse's, the horse being newer at the head of
		// pinstSpawnList. We aren't drawn either while invisible to ourselves, nor our horse.
		// The same pass hides a spawn gone quiet: a living player, or an NPC on the move, whose
		// last word (ActorInfo+0x19c+0xc: its spawn or position update; a rider's, its Mount's,
		// which the rider's updates stamp too) is over 12 s old, but races 72, 73 and 141. A
		// standing NPC is stamped each frame, so never; nor a spawn whose last update came with
		// ProcessUpdateStats' vehicle marker (IsMovingTimer), which EQMacEmu never sends. EQMacEmu
		// sends each player's position every 9 s for this (Client::Process' position_timer).
		uint16_t my_horse = m_mounts.MountOf(m_zone.MySpawnId()); // pinstCharSpawn: stamped each frame
		for (const auto &[id, spawn] : m_zone.Spawns()) {
			// Over 0x40 (the invisible men that say a zone's emotes, triggers): CreatePlayerActor hides
			// the actor as it's made (@004adf2c's end), its name sprite with it, and
			// UpdatePlayerVisibility passes it by, so it's never shown.
			if (spawn.body_type > 0x40) {
				hidden.insert(id);
				continue;
			}
			uint16_t horse = m_mounts.MountOf(id);
			bool gone = InvisibleToMe(spawn);
			if (!gone && id != my_horse && spawn.npc < 2 && spawn.hp > 0 && (spawn.npc != 1 || spawn.speed != 0) && spawn.race != 72 &&
			    spawn.race != 73 && spawn.race != 141) {
				uint64_t heard = spawn.updated_ms;
				if (horse)
					if (auto it = m_zone.Spawns().find(horse); it != m_zone.Spawns().end())
						heard = std::max(heard, it->second.updated_ms);
				gone = m_now_ms > heard && m_now_ms - heard > 12000;
			}
			if (gone) {
				hidden.insert(id);
				if (horse)
					hidden.insert(horse);
			}
		}
		const ZoneSpawn &self = m_zone.Self();
		bool self_hidden = self.body_type <= 0x40 && InvisibleToMe(self);
		if (self_hidden)
			if (uint16_t horse = m_mounts.MountOf(m_zone.MySpawnId()))
				hidden.insert(horse);
		m_zone_view->SetSelfHidden(self_hidden);
		m_zone_view->SetHiddenSpawns(std::move(hidden));
		m_zone_view->SetMounts(m_mounts.Riders());
		m_zone_view->UpdateSpawns(m_zone.Spawns(), m_zone.MySpawnId(), now_ms);
		// What we put on or took off (UpdatePlayerAppearance), and the light we carry.
		const ZoneSpawn &me = m_zone.Self();
		// ProcessControls' swings of auto attack (one puts the weapons back in our hands), then
		// DoPassageOfTime readying the hands and the Range button.
		MeleeControls();
		RangedPassageOfTime(now_ms);
		HungerAndThirst(now_ms);
		StunPassageOfTime(now_ms);
		DrunkPassageOfTime(now_ms);
		CampPassageOfTime();
		GmPassageOfTime();
		PoisonPassageOfTime(now_ms);
		BreathPassageOfTime(now_ms);
		KnockoutPassageOfTime();
		if (me.look_serial != m_my_look_serial || m_ranged_look) {
			if (me.look_serial != m_my_look_serial)
				m_held_slot = 0; // the wear change puts that hand's own item back
			m_my_look_serial = me.look_serial;
			m_ranged_look = false;
			render::CharacterAppearance look = PlayerAppearance(m_zone, m_last_attack == 11);
			// A hand's item put back on its own (the fishing pole's UpdateItemSlot).
			if (m_held_slot == Inventory::Primary || m_held_slot == Inventory::Secondary) {
				auto it = m_zone.Items().find(m_held_slot);
				look.equip[m_held_slot == Inventory::Primary ? 7 : 8] =
					it != m_zone.Items().end() && it->second.idfile.size() > 2
						? static_cast<uint16_t>(std::atoi(it->second.idfile.c_str() + 2))
						: 0;
			}
			if (m_zone.TorchOut())
				look.equip[8] = 13;
			m_zone_view->SetPlayer(look, me.walk_speed, me.run_speed);
		}
		// bodyEnvironmentChange: a flame goes out as our body goes in the water, and stays out.
		m_zone.SetBodyInWater(m_zone_view->Placed() && m_zone_view->BodyEnvironment() != render::Environment::Dry);
		m_zone_view->SetMyLight(m_zone.Self().light);
		m_zone_view->SetMyLevel(m_zone.Profile().level);
		m_zone_view->SetDebugDraw(m_debug.Drawing());
		VehiclePassageOfTime(now_ms);
		CameraControls(now_ms);
		MoveControls controls = ZoneControls();
		// Sitting (kneeling, lying...) nothing moves us, a jump included (ProcessControls takes the
		// keys only standing or crouching). Forward stands us up from sitting (ZoneEvent), and we go
		// at once.
		uint8_t stance = m_zone.Self().stance;
		if ((stance != 100 && stance != 111) || m_dead || m_stunned || m_locate_vehicle_until_ms) {
			controls.forward = controls.back = controls.left = controls.right = false;
			controls.strafe = controls.jump = false;
		}
		bool jumped = m_zone_view->Move(controls, now_ms, m_mouse_turn || m_mouse_pan);
		if (m_zone_view->Placed() && !m_locate_vehicle_until_ms)
			m_zone.SetMovement(m_zone_view->Movement());
		// The boat we steer (pinstCharSpawn): its own updates, with its id.
		m_zone.SetSteeredMovement(m_zone_view->Steered(), m_zone_view->SteeredMovement());
		switch (m_zone_view->TakeVehicleResult()) {
		case ZoneView::VehicleResult::Failed:
			m_zone.SetBoat(""); // MoveLocalPlayerToSafeCoords
			break;
		default:
			break;
		}
		if (m_zone_view->TakeHorseHeadChanged())
			m_buffs.RemoveAffect(113); // headEnvironmentChange with a Rider
		if (jumped)
			m_zone.Jump();
		if (m_zone_view->TakeUnderWorld())
			UnderTheWorld();
		// EQMissile::HitActor of a set-down Sentinel: print_chat_dsp_chat(0x108).
		for (uint16_t id : m_zone_view->TakeSentinelHits()) {
			auto spawn = m_zone.Spawns().find(id);
			if (id == m_zone.MySpawnId())
				ChatOut("You have triggered your sentinel.", 0x108);
			else if (spawn != m_zone.Spawns().end())
				ChatOut(spawn->second.DisplayName() + " has triggered your sentinel.", 0x108);
		}
		SwitchTouched(now_ms);
		if (m_zone_view->Crouching() != m_crouch_sent) {
			m_crouch_sent = !m_crouch_sent;
			m_zone.SetStance(m_crouch_sent ? 111 : 100);
		}
		if (m_zone_view->TakeArenaEntered()) // MovePlayer, at each arena region our feet come into
			ChatOut(EqString(12009, "You have entered an Arena (PvP) area."), ChatType::Default);
		std::string zone_line = m_zone_view->TakeZoneLine();
		if (!zone_line.empty())
			HandleZoneLine(zone_line);
		UpdateDeath(now_ms);
	}
	if (m_screen == Screen::Zone) {
		// DoPassageOfTime: /loadskin's reload (DAT_008092d9, ReloadUI with DAT_008092da).
		if (m_reload_ui && m_windows_built && !m_zoning) {
			m_reload_ui = false;
			ReloadUI(m_reload_ini);
		}
		Rect area = ScreenArea();
		m_windows.Update(now_ms, m_mouse_x - area.x, m_mouse_y - area.y);
		if (!m_dialog.open && !ZoneLoading())
			RepeatKeys(now_ms);
		m_window_state.busy = m_containers.Combining() || m_merchant.Busy() || m_loot.Busy() || m_ground.Busy() ||
		                      m_abilities.Busy();
		m_window_state.hot_buttons_refused = m_zone.Self().stance == 102 || ZoneAnswerWaiting();
		m_window_state.fv_rules = m_game_values.fv_rules;
		m_window_state.casting = m_spell_cast.CastingNonSong();
		HandleWindowClicks();
		m_bank.Frame(now_ms);
		m_merchant.Frame(now_ms);
		m_train.Frame(now_ms);
		m_raid_window.Frame(now_ms);
		m_bots_window.Frame(now_ms);
		m_quest_journal.Frame(now_ms);
		m_pet_window.Frame(now_ms);
		m_friends.Frame();
		m_inspect.Frame(now_ms);
		m_notes.Frame();
		m_tracking.Frame(now_ms);
		m_bazaar.Frame();
		m_bazaar_search.Frame();
		m_aa_window.Frame(now_ms);
		m_loot.Frame(now_ms);
		m_trade.Frame(now_ms);
		m_ground.Frame(now_ms);
		// The Destroy question gives up after its 10 s (ProcessNo).
		if (m_destroy_until_ms && (now_ms >= m_destroy_until_ms || !m_windows.Shown("ConfirmationDialogBox"))) {
			m_destroy_until_ms = 0;
			m_windows.Show("ConfirmationDialogBox", false);
		}
		// Another question's time running out is its No (CConfirmationDialog::Draw's ProcessNo).
		if (m_question.open && ((m_question.until_ms && now_ms >= m_question.until_ms) || !m_windows.Shown("ConfirmationDialogBox")))
			AnswerInGame(false);
		m_options.Frame(now_ms);
		m_alarm.Frame(); // CAlarmWnd::ProcessAlarmTrigger
		m_gems.Frame(); // CGemsGameWnd::ProcessGameState
		m_time_left.Frame(now_ms); // CTimeLeftWnd::OnProcessFrame
		FacePickFrame();
		m_help_window.Frame(now_ms);
		m_spell_book.Frame(now_ms);
		m_spell_cast.Frame(now_ms);
		m_abilities.Frame(now_ms);
		AutoAbilities();
		if (m_buffs.Frame(now_ms)) {
			m_mounts.Tick(); // ProcessAffects' SPA 113
			EyeOfZommTick();  // and SPA 67
		}
		if (m_zone_view) {
			m_zone_view->SetAutoAttack(m_attack);
			// Our LevitationState (Self().fly_mode: the zone's, msg_stat_change's 0x13, Levitate's,
			// RemovePCAffectex's, IDied's), and Vision1 and 2 from buffs and items (CanISeeInvis'
			// TotalSpellAffects). On a horse it's the horse's LevitationState: SetNoGrav(2) by
			// MountEQPlayer as we get on levitating, Levitate's as it lands and 0x13's on us;
			// RemovePCAffectex lets only us down, so it floats until we're off it.
			bool mounted = m_mounts.Mounted();
			if (!mounted)
				m_horse_levitation = 0;
			else if (!m_was_mounted && m_zone.Self().fly_mode == 2)
				m_horse_levitation = 2;
			m_was_mounted = mounted;
			m_zone_view->SetLevitation(mounted ? m_horse_levitation : m_zone.Self().fly_mode);
			m_zone_view->SetVisionBuffs(m_game_values.SpellTotal(65) > 0, m_game_values.SpellTotal(66) > 0);
			m_zone_view->SetSpeedModifier(m_buffs.SpeedModifier(m_zone.Self().run_speed, m_game_values.running));
			// EQPlayer::InitSneakMod: half the walk speed sneaking, a rogue's 0.1 more a level past 50.
			float sneak = 0;
			if (m_zone.Self().sneaking != 0) {
				const ZoneProfile &me = m_zone.Profile();
				sneak = 0.5f;
				if (me.class_id == 9 && me.level > 50)
					sneak += std::min(static_cast<float>(me.level - 50), 10.0f) * 0.1f;
			}
			m_zone_view->SetSneakModifier(sneak);
		}
		// DoPassageOfTime: auto attack goes off once we're not standing (ExecuteCmd 8), and the zone's
		// told whenever it's changed.
		if (m_attack && m_zone.Self().stance != 100)
			ToggleAutoAttack();
		if (m_attack != m_attack_sent && m_zone.GetState() == ZoneSession::State::InZone)
			m_attack_sent = m_zone.SendAutoAttack(m_attack) ? m_attack : m_attack_sent;
		if (m_zone.GetState() == ZoneSession::State::InZone) {
			// DoPassageOfTime: walking or running told as it changes (__RunWalkState, taken the
			// first time without telling); every 181 six-second ticks, SavePC.
			if (m_run_walk_state < 0)
				m_run_walk_state = m_run ? 1 : 0;
			else if (m_run_walk_state != (m_run ? 1 : 0)) {
				m_run_walk_state = m_run ? 1 : 0;
				m_zone.SetRunMode(m_run);
			}
			if (now_ms - m_save_tick_ms > 6000) {
				m_save_tick_ms = now_ms;
				if (++m_save_ticks > 180)
					SavePC(0xf, true);
				ProcessFatigue();
			}
			// DoMainLoop: [Defaults] TargetGroupBuff, if it's set, as we come in.
			if (!m_tgb_sent) {
				m_tgb_sent = true;
				if (!m_config.settings_ini.empty()) {
					IniFile ini;
					std::string tgb;
					if (ini.Load(m_config.settings_ini) && !(tgb = ini.Get("Defaults", "TargetGroupBuff")).empty())
						m_zone.TargetGroupBuff(static_cast<uint32_t>(atoi(tgb.c_str())));
				}
			}
		}
		// DoPassageOfTime: the social going's next line.
		std::string social_line = SocialStep(m_window_state, now_ms);
		if (!social_line.empty())
			InterpretCommand(social_line);
		m_game_values.running = m_run;
		m_game_values.attacking = m_attack;
		m_game_values.range_ready = m_range_ready;
		m_game_values.now_ms = now_ms;
		m_game_values.buff_timers = m_config.buff_timers;
		m_game_values.enhanced_item_info = m_config.enhanced_item_info && m_single_player;
		m_game_values.quest_items = QuestsAllowed();
		if (m_zone_view)
			m_game_values.heading = m_zone_view->Movement().heading;
		UpdateGameWindows(m_windows, m_game_values, m_window_state);
		CheckChatWindows();
		WindowMenuPicks();
		m_color_picker.Update();
		m_compass.Frame(m_windows, m_game_values.heading, m_zone.Profile().skills[40] /* Sense Heading */, now_ms);
		m_containers.Update(now_ms);
		if (m_windows.TakeChanged())
			SaveUiLayout();
	}

	if (m_screen == Screen::ServerSelect)
		m_banner.Advance(now_ms, m_dialog.open, m_text);
	if (m_screen == Screen::ServerSelect && !m_submitting && now_ms - m_last_list_request_ms > ServerListRefreshMs) {
		m_last_list_request_ms = now_ms;
		m_session.RequestServerList();
	}
	// RealRender_World's weather, in the world whether there's sound or not.
	if (m_screen == Screen::Zone && m_zone_view && m_zone_view->Loaded() && m_zone_view->Error().empty() &&
		m_zone_view->Placed())
		WeatherFrame(now_ms);
	SoundFrame(now_ms);
}

void FrontEnd::SoundFrame(uint64_t now_ms)
{
	if (!m_sound)
		return;
	bool world = m_screen == Screen::Zone && m_zone_view && m_zone_view->Loaded() && m_zone_view->Error().empty() &&
	             m_zone_view->Placed();
	if (world) {
		if (!m_main_loop_started) { // DoMainLoop
			m_main_loop_started = true;
			m_sound->SetMusicSelection(audio::EqSound::Opening, false);
		}
		// SetupEmitterEnvironment, every half second: day or night, covered or not; and
		// SetGenericEnvironment's ceiling (the client's every frame).
		bool surroundings = now_ms - m_sound_surroundings_ms >= 500;
		ZoneView::Hearing hearing = m_zone_view->SoundListener(surroundings);
		m_sound->SetListener({hearing.position.x, hearing.position.y, hearing.position.z},
			{hearing.forward.x, hearing.forward.y, hearing.forward.z});
		if (surroundings) {
			m_sound_surroundings_ms = now_ms;
			int hour;
			float minute;
			if (m_zone.GameTime(hour, minute))
				m_sound->SetNight(hour < 5 || hour > 18);
			using Environment = audio::EqSound::Environment;
			float ceiling = hearing.ceiling < 0 ? 1e6f : hearing.ceiling;
			m_sound->SetEnvironment(ceiling <= 20 ? Environment::LowCeiling
			                        : ceiling <= 500 && hearing.covered ? Environment::HighCeiling
			                                                            : Environment::Outside);
			m_sound->SetCovered(hearing.covered); // setSoundEmitterUnderwater: no rain or wind under cover
		}
	}
	// GiveTime runs at character select and in the world (not while a zone loads).
	if (world || m_screen == Screen::CharacterSelect || m_screen == Screen::CharacterCreate)
		m_sound->GiveTime(now_ms);
}

// ---------------------------------------------------------------- rendering

void FrontEnd::RenderStart(Canvas &canvas)
{
	canvas.Blit(m_art.Get("eqlstart.bmp"), 0, 0);

	// Two 640x13 overlay strips with the trademark lines, centered, near-white, 14px.
	const Image &strip = m_art.Get("eqlstart_overlay.bmp");
	const char *lines[2] = {"OVERALY1", "OVERLAY2"};
	const int ys[2] = {0x1bd, 0x1cb};
	for (int i = 0; i < 2; ++i) {
		canvas.Blit(strip, 0, ys[i], true);
		std::string text = m_strings.Get(lines[i]);
		TextSize size = m_text.Measure(text, FontSize::Normal);
		m_text.Draw(canvas, 320 - size.w / 2, ys[i] + 13 / 2 - size.h / 2, text, FontSize::Normal, Colors::Light);
	}

	for (const auto &button : m_start_buttons)
		button.Draw(canvas, m_text);
}

void FrontEnd::RenderLogin(Canvas &canvas, uint64_t now_ms)
{
	canvas.Blit(m_art.Get("eqklogin.bmp"), 0, 0);

	m_text.Draw(canvas, 0x19a, 0xf0, m_strings.Get("SISATEXT_TAB_HANDLE"), FontSize::Normal, Colors::Label);
	m_text.Draw(canvas, 400, 0x159, m_strings.Get("SISATEXT_TAB_PASSWORD"), FontSize::Normal, Colors::Label);
	m_user.Draw(canvas, m_text, now_ms);
	m_password.Draw(canvas, m_text, now_ms);

	m_connect.Draw(canvas, m_text);
	m_cancel.Draw(canvas, m_text);
	m_help.Draw(canvas, m_text);

	// displayStatusMessage: "Status:" in blue at (0x136, 400), the message in red 8px after it.
	if (!m_login_status.empty()) {
		std::string prefix = m_strings.Get("STATUS2");
		m_text.Draw(canvas, 0x136, 400, prefix, FontSize::Normal, Colors::Blue);
		int x = 0x136 + m_text.Measure(prefix, FontSize::Normal).w + 8;
		m_text.Draw(canvas, x, 400, m_login_status, FontSize::Normal, Colors::Red);
	}
}

void FrontEnd::RenderServerSelect(Canvas &canvas)
{
	canvas.Blit(m_art.Get("selserver.bmp"), 0, 0);
	m_banner.Draw(canvas, m_text);

	m_text.Draw(canvas, 0xd2, 0x52, m_strings.Get("SISATEXT_SERVER_NAME"), FontSize::Normal, Colors::Label);
	m_text.Draw(canvas, 0x14a, 0x52, m_strings.Get("SISATEXT_SERVER_PLAYERS"), FontSize::Normal, Colors::Label);
	m_sort_name.Draw(canvas);
	m_sort_population.Draw(canvas);

	m_names.Draw(canvas, m_text);
	m_statuses.Draw(canvas, m_text);
	int max_top = std::max(0, static_cast<int>(m_worlds.size()) - m_names.VisibleRows());
	m_scrollbar.Draw(canvas, m_names.top, max_top);
	if (m_worlds.size() > 0xf)
		m_text.Draw(canvas, 0x82, 0x139, m_strings.Get("SCROLL_FOR_MORE_SERVERS"), FontSize::Normal, Colors::Red);

	// The status bar under the list: an overlay strip with a centered message.
	const Image &overlay = m_art.Get("selserver_overlay.bmp");
	canvas.Blit(overlay, 0xf0, 0x168, true);
	if (m_submitting)
		m_text.Draw(canvas, 0x74, 0x16a, m_strings.Get("CONNECT_STATUS"), FontSize::Normal, Colors::Light);
	if (!m_overlay_message.empty()) {
		TextSize size = m_text.Measure(m_overlay_message, FontSize::Normal);
		m_text.Draw(canvas, 0xf0 + overlay.width / 2 - size.w / 2, 0x168 + overlay.height / 2 - size.h / 2, m_overlay_message,
			FontSize::Normal, Colors::Overlay);
	}

	m_exit.Draw(canvas, m_text);
	m_news.Draw(canvas, m_text);
	m_play.Draw(canvas, m_text);
}

void FrontEnd::SetGameResolution(int width, int height)
{
	m_game_width = std::max(width, static_cast<int>(Width));
	m_game_height = std::max(height, static_cast<int>(Height));
}

Rect FrontEnd::DialogArea() const
{
	return {(m_game_width - Width) / 2, (m_game_height - Height) / 2, Width, Height};
}

Rect FrontEnd::ScreenArea() const
{
	if (m_screen == Screen::Loading || m_screen == Screen::CharacterSelect || m_screen == Screen::CharacterCreate ||
	    m_screen == Screen::Zone)
		return {0, 0, m_game_width, m_game_height};
	return DialogArea();
}

void FrontEnd::RenderDialog(Canvas &canvas)
{
	const Image &image = m_art.Get(m_dialog.medium ? "dialogmedium.bmp" : "dialog.bmp");
	canvas.Blit(image, m_dialog.medium ? 0x55 : 0xaa, 0x32, true);

	Rect text_box = m_dialog.medium ? Rect{0x87, 100, 0x172, 0x113} : Rect{0xdc, 100, 200, 0x86};
	m_text.DrawWrapped(canvas, text_box, m_dialog.text, FontSize::Normal, Colors::Label);

	if (m_dialog.question) {
		m_dialog.yes.Draw(canvas, m_text);
		m_dialog.no.Draw(canvas, m_text);
	}
	else
		m_dialog.ok.Draw(canvas, m_text);
}

void FrontEnd::Render(Canvas &canvas, uint64_t now_ms)
{
	if (m_lost.shown) {
		// CEverQuest_DisplayScreen with the new UI: the screen cleared, the string in font 6 (Arial
		// 24 bold) across the whole screen, centered both ways (DrawWrappedText's 0x30), white.
		canvas.Fill({0, 0, canvas.Width(), canvas.Height()}, 0x000000);
		std::string text = EqString(m_lost.eqstr, m_lost.eqstr == 12354 ? "THE SERVER IS NOT RESPONDING."
		                                                                 : "YOU HAVE BEEN DISCONNECTED.");
		int height = SidlFontHeight(6), weight = SidlFontWeight(6);
		TextSize size = m_text.Measure(text, height, weight);
		m_text.Draw(canvas, (canvas.Width() - size.w) / 2, (canvas.Height() - size.h) / 2, text, height, 0xffffff, weight);
		return;
	}
	// The 640x480 screens sit in the middle of the window, black around them.
	Rect area = ScreenArea();
	if (area.w < canvas.Width() || area.h < canvas.Height())
		canvas.Fill({0, 0, canvas.Width(), canvas.Height()}, 0x000000);
	Canvas screen = canvas.Sub(area);
	m_screen_fills_window = area.x == 0 && area.y == 0 && area.w == canvas.Width() && area.h == canvas.Height();
	m_cursor_drawn = false;
	switch (m_screen) {
	case Screen::Start:
		RenderStart(screen);
		break;
	case Screen::Login:
		RenderLogin(screen, now_ms);
		break;
	case Screen::ServerSelect:
		RenderServerSelect(screen);
		break;
	case Screen::Loading:
		m_loading.Draw(screen, m_text); // EQ_LoadingS_draw
		break;
	case Screen::CharacterSelect:
		RenderCharacterSelect(screen, now_ms);
		break;
	case Screen::CharacterCreate:
		RenderCharacterCreate(screen, now_ms);
		break;
	case Screen::Zone:
		RenderZone(screen, now_ms);
		break;
	}

	if (m_screen == Screen::Start) {
		m_setup.Layout(canvas.Width(), canvas.Height(), &area, m_text);
		m_setup.Draw(canvas, m_text, now_ms);
		if (m_options_screen.IsOpen()) {
			canvas.DarkenAll();
			m_options_screen.Layout(canvas.Width(), canvas.Height(), m_text);
			m_options_screen.Draw(canvas, m_text, now_ms);
		}
	}

	if (m_dialog.open) {
		canvas.DarkenAll();
		Rect area = DialogArea();
		Canvas dialog = canvas.Sub(area);
		RenderDialog(dialog);
	}
	if (m_sp_notice.IsOpen()) {
		canvas.DarkenAll();
		m_sp_notice.Draw(canvas, m_text);
	}

	// The item or button on the cursor, over everything but the cursor (RenderZone's own, when it
	// drew them).
	if (m_cursor_drawn)
		return;
	if (m_screen == Screen::Zone && (m_ui_hidden || ZoneLoading()) && !m_dialog.open)
		return; // no DrawCursor either
	if (m_cursor_visible && !m_mouse_grabbed && m_screen == Screen::Zone && !m_dialog.open)
		DrawCursorAttachment(screen, m_text, m_windows, m_window_state, m_game_values, m_mouse_x - area.x,
			m_mouse_y - area.y, now_ms);
	// In the zone, the windows' own cursors while moving or sizing one (or over a border that sizes);
	// else eqgame's default on its own screens, eqmain's cursor.bmp on eqmain's and its dialog.
	bool eqgame_screen = (m_screen == Screen::CharacterSelect || m_screen == Screen::CharacterCreate ||
							 m_screen == Screen::Zone) && !m_dialog.open;
	if (m_cursor_visible && !m_mouse_grabbed &&
	    !(m_screen == Screen::Zone && !m_dialog.open && m_windows.DrawCursor(screen, m_mouse_x - area.x, m_mouse_y - area.y, now_ms)) &&
	    !(eqgame_screen && DrawDefaultCursor(screen, m_mouse_x - area.x, m_mouse_y - area.y, now_ms)))
		canvas.Blit(m_art.Get("cursor.bmp"), m_mouse_x, m_mouse_y, true);
}

bool FrontEnd::DrawDefaultCursor(Canvas &canvas, int x, int y, uint64_t now_ms) const
{
	const SidlAnimation *animation = m_ui.definitions ? m_ui.definitions->Animation("A_DefaultCursor") : nullptr;
	const SidlFrame *frame = animation && m_ui.textures ? animation->FrameAt(now_ms) : nullptr;
	const Image *image = frame ? m_ui.textures->Get(frame->texture) : nullptr;
	if (!image)
		return false;
	canvas.Stretch(*image, frame->source, {x - frame->hotspot_x, y - frame->hotspot_y, frame->source.w, frame->source.h});
	return true;
}

int FrontEnd::CursorSpeed() const
{
	if (m_screen != Screen::CharacterSelect && m_screen != Screen::CharacterCreate && m_screen != Screen::Zone)
		return 1; // eqmain's cursor
	bool pan = m_mouse_pan && m_zone_view && m_zone_view->View() == ZoneView::CameraView::Chase;
	return m_mouse_turn || pan ? 1 : std::max(m_mouse_speed, 1);
}

bool FrontEnd::MouseGrab(int &x, int &y) const
{
	if (!m_mouse_grabbed)
		return false;
	Rect area = ScreenArea();
	x = area.x + m_look_x;
	y = area.y + m_look_y;
	return true;
}

// ---------------------------------------------------------------- character select (eqgame)

namespace
{
	constexpr int CharacterButtons = 8; // EQUI_CharacterSelect.xml has Char1_Button .. Char8_Button

	std::string SlotButton(int slot)
	{
		return "Char" + std::to_string(slot + 1) + "_Button";
	}
}

void FrontEnd::HandleWorldEvents(const std::vector<WorldSession::Event> &events)
{
	using Type = WorldSession::Event::Type;
	for (const auto &event : events) {
		switch (event.type) {
		case Type::Approved:
			break;
		case Type::Characters:
			// From server select, DoLogin's InitWorld first (the global files, once a session); from
			// the world or character creation, character select at once.
			if (m_screen == Screen::Loading)
				break; // character select follows the files
			if (m_screen == Screen::CharacterSelect)
				RefreshCharacterButtons();
			else if (!m_world_models && !m_ui.eq_dir.empty())
				EnterWorldLoading();
			else
				EnterCharacterSelect();
			break;
		case Type::ZoneServer:
			m_entering_world = false;
			if (!m_zoning) {
				m_guild.EnteringGame(); // SetDefaultGameValues
				m_zone.ClearGmHolds();
				m_net_status = true;
			}
			m_zone.SetGuilds(m_world.Guilds(), m_world.GuildsPacket());
			if (!m_zone.Begin(m_world.ZoneAddress(), m_world.ZonePort(), m_world.EnteringCharacter())) {
				ShowLostConnection(false); // the zone connection never connected
				return;
			}
			EnterZoneScreen(m_zoning);
			break;
		case Type::ChatServer: {
			// HandleWorldMessage 0x8009: ChatServerConnect with its four fields.
			ChatService::Server server = ChatService::ParseServer(event.text);
			ChatServerConnect(server.host, server.port, server.player, server.key);
			break;
		}
		case Type::CharacterCreated: {
			// The new list is already in; character select starts on the new character.
			// HandleNameApprovalResponse(1): the dialog goes.
			m_creating = false;
			CloseConfirmation(false);
			const auto &slots = m_world.Characters();
			for (int i = 0; i < static_cast<int>(slots.size()); ++i)
				if (slots[i].name == event.text && !m_single_player)
					m_config.last_character = i;
			if (m_single_player)
				m_sp.playing = event.text;
			break;
		}
		case Type::CreateFailed:
			if (m_creating && m_creation) {
				// HandleNameApprovalResponse: "Name has been rejected", back to the first screen.
				m_creating = false;
				m_creation->NameRejected();
				ShowConfirmation(0x1d, 45000, m_creation->RejectedText());
			}
			else
				ShowMessage("Character creation failed: " + event.text);
			break;
		case Type::ZoneUnavailable:
			// 0x8005: back in character select, eqstr 1954 in the confirmation dialog (0x1d, 4 s).
			m_entering_world = false;
			if (m_charselect_view)
				m_charselect_view->SetUserLight(true);
			RefreshCharacterButtons();
			ShowConfirmation(0x1d, 4000, EqString(1954, "That zone is unavailable."));
			break;
		case Type::Error:
			m_entering_world = false;
			if (m_screen == Screen::ServerSelect || event.reason == WorldSession::Event::Reason::Refused) {
				// WorldAuthenticate from server select (eqmain's side of the handoff), a refused
				// login, or our own give-up on a character being made.
				ShowMessage(m_strings.Get("SISATEXT_LOSTCON") + "\n\n(" + event.text + ")", [this](bool) { EnterStart(); });
				break;
			}
			// Character select, creation, entering the world and zoning: DoCharacterSelection's,
			// DoCharacterCreation's, initializeNetworkGame's and ProcessGameLoop's connection_connected
			// going false (Discon.bmp), or their wait for the zone's address running out (Respond.bmp).
			Log("world: " + event.text);
			ShowLostConnection(event.reason == WorldSession::Event::Reason::NotResponding);
			return;
		}
	}
}

FrontEnd::~FrontEnd()
{
	JoinWorldLoader();
}

void FrontEnd::EnterWorldLoading()
{
	// CEverQuest::DoLogin: InitDDraw's DoLoadScreen(0) (a new EQ_LoadingS, no bar yet), then
	// InitWorld's global files (GlobalFroglok_chr, the global<race>_chr files, Global5..7_chr, the
	// equipment...), DoLoadScreenProgressBar at its steps. Zones after use them (SetWorldModels)
	// until we're back at the start screen.
	m_screen = Screen::Loading;
	m_loading.Reset();
	auto models = std::make_shared<render::CharacterModels>();
	m_world_models = models;
	{
		std::lock_guard<std::mutex> lock(m_world_load_mutex);
		m_world_load_percent = 0;
		m_world_load_what.clear();
		m_world_load_error.clear();
		m_world_load_done = false;
	}
	m_loading_percent = -1;
	std::string eq_dir = m_ui.eq_dir;
	bool velious = m_config.velious_textures;
	render::LuclinModels luclin = m_config.luclin_models;
	m_world_loader = std::thread([this, models, eq_dir, velious, luclin] {
		std::string error;
		bool ok = models->Open(eq_dir, error, true, velious, luclin, [this](int percent, const char *what) {
			std::lock_guard<std::mutex> lock(m_world_load_mutex);
			m_world_load_percent = std::max(1, percent);
			m_world_load_what = std::string("Loading ") + what;
		});
		std::lock_guard<std::mutex> lock(m_world_load_mutex);
		if (!ok)
			m_world_load_error = error.empty() ? "the global files didn't load" : error;
		m_world_load_done = true;
	});
}

void FrontEnd::WorldLoadingFrame(uint64_t now_ms)
{
	if (m_screen != Screen::Loading)
		return;
	int percent;
	std::string what, error;
	bool done;
	{
		std::lock_guard<std::mutex> lock(m_world_load_mutex);
		percent = m_world_load_percent;
		what = m_world_load_what;
		error = m_world_load_error;
		done = m_world_load_done;
	}
	if (percent != m_loading_percent || what != m_loading_what) {
		m_loading_percent = percent;
		m_loading_what = what;
		m_loading.SetProgress(percent, what, now_ms);
	}
	if (!done)
		return;
	JoinWorldLoader();
	if (!error.empty()) {
		// The zone tries them again, and says what went wrong there.
		Log("world models: " + error);
		m_world_models.reset();
	}
	m_loading_percent = -1;
	EnterCharacterSelect();
}

void FrontEnd::JoinWorldLoader()
{
	if (m_world_loader.joinable())
		m_world_loader.join();
}

void FrontEnd::EnterCharacterSelect()
{
	std::string error;
	if (!m_charselect.Build(*m_ui.definitions, "CharacterSelectWindow", error)) {
		m_world.Logout();
		ShowMessage(error, [this](bool) { EnterStart(); });
		return;
	}
	m_screen = Screen::CharacterSelect;
	m_submitting = false;
	m_entering_world = false;
	ChatServerDisconnect(); // DoCharacterSelection's @00524e0e
	if (m_config.char_select_anim_window && m_charselect_view && !m_anim_window) {
		auto window = std::make_unique<CharSelectAnimWindow>();
		window->SetAllAnimations(m_config.char_select_emotes);
		if (window->Build(*m_ui.definitions, error))
			m_anim_window = std::move(window);
		else
			Log("animations window: " + error);
	}
	m_anim_serial = 0;
	// CDisplay::InitDDraw starts the opening music when eqgame starts, and initializeNetworkGame
	// character select's whenever it's entered (the same eqtheme.mp3).
	if (m_sound) {
		if (!m_opening_played)
			m_sound->SetMusicSelection(audio::EqSound::Opening, true);
		m_opening_played = true;
		m_sound->SetMusicSelection(audio::EqSound::CharacterSelect, true);
	}

	// CCharacterSelect::AlternateBackgroundAvailable: Rotate starts checked, not exploring. The
	// buttons start on.
	if (auto *rotate = m_charselect.Find("Rotate_Button"))
		rotate->checked = true;
	if (m_charselect_view) {
		m_charselect_view->SetRotate(true);
		m_charselect_view->SetCloseUp(false);
		m_charselect_view->SetUserLight(true);
		if (m_charselect_view->Exploring())
			m_charselect_view->LeaveExplore();
	}
	m_exploring = false;
	m_buttons_enabled = true;
	if (m_explore_window.Empty() && !m_explore_window.Build(*m_ui.definitions, "ExploreModeWindow", error))
		Log("explore window: " + error);

	// SelectCharacter(1002): the remembered slot (LastCharSel), else the first; none when the first
	// is empty.
	m_selected_slot = -1;
	const auto &slots = m_world.Characters();
	auto filled = [&](int i) { return i >= 0 && i < CharacterButtons && i < static_cast<int>(slots.size()) && !slots[i].Empty(); };
	int last = m_config.last_character;
	if (m_single_player)
		m_selected_slot = SinglePlayerSlot(); // ours: its one slot, and LastCharSel left as it was
	else if (filled(last))
		m_selected_slot = last;
	else if (filled(0))
		m_selected_slot = 0;
	if (m_selected_slot >= 0 && !m_single_player)
		m_config.last_character = m_selected_slot;
	RefreshCharacterButtons();
}

int FrontEnd::SinglePlayerSlot() const
{
	// The character picked to play (or just made), else the account's first; -1: none yet.
	const auto &slots = m_world.Characters();
	int first = -1;
	for (int i = 0; i < static_cast<int>(slots.size()) && i < CharacterButtons; ++i) {
		if (slots[i].Empty())
			continue;
		if (slots[i].name == m_sp.playing)
			return i;
		if (first < 0)
			first = i;
	}
	return first;
}

void FrontEnd::RefreshCharacterButtons()
{
	const auto &slots = m_world.Characters();
	if (m_selected_slot >= 0 && (m_selected_slot >= static_cast<int>(slots.size()) || slots[m_selected_slot].Empty()))
		m_selected_slot = -1;
	// Ours: SINGLE PLAYER has one slot, the first button, for the character picked to play.
	const int sp_slot = m_single_player ? SinglePlayerSlot() : -1;
	if (m_single_player && m_selected_slot != sp_slot)
		m_selected_slot = sp_slot;

	// UpdateButtonNames: a character's name, or eqstr 1947 for an empty slot.
	std::string create = EqString(1947, "Create a New Character");
	for (int i = 0; i < CharacterButtons; ++i) {
		SidlWindow::Control *button = m_charselect.Find(SlotButton(i));
		if (!button)
			continue;
		const int slot = m_single_player ? sp_slot : i;
		bool filled = slot >= 0 && slot < static_cast<int>(slots.size()) && !slots[slot].Empty();
		button->visible = !m_single_player || i == 0;
		button->text = filled ? slots[slot].name : create;
		button->checked = filled && slot == m_selected_slot;
		button->enabled = m_buttons_enabled && !m_entering_world;
	}

	bool have_character = m_selected_slot >= 0 && !m_entering_world;
	if (auto *enter = m_charselect.Find("Enter_World_Button"))
		enter->enabled = m_buttons_enabled && have_character;
	if (auto *del = m_charselect.Find("Delete_Button"))
		del->enabled = m_buttons_enabled && have_character;
	if (auto *explore = m_charselect.Find("Explore_Button"))
		explore->enabled = m_buttons_enabled && !m_entering_world;
	if (auto *quit = m_charselect.Find("Quit_Button"))
		quit->enabled = !m_entering_world;

	if (m_charselect_view) {
		// SelectCharacter: the model takes the character's look, class, deity and zone; with none
		// selected it's "Newbie" (eqstr 4000), a level 1 warrior, looking as it did (at first
		// initializeNetworkGame's human man).
		render::CharacterAppearance appearance;
		uint8_t class_id = 1;
		uint16_t deity = 0;
		if (m_selected_slot >= 0) {
			const CharacterSlot &c = slots[m_selected_slot];
			appearance.race = c.race;
			appearance.gender = c.gender;
			appearance.face = c.face;
			appearance.class_id = static_cast<uint8_t>(c.class_id);
			appearance.hair_style = c.hair_style;
			appearance.hair_color = c.hair_color;
			appearance.beard = c.beard;
			appearance.beard_color = c.beard_color;
			appearance.eye_color1 = c.eye_color1;
			appearance.eye_color2 = c.eye_color2;
			for (int k = 0; k < render::EquipSlots; ++k) {
				appearance.equip[k] = c.equip[k];
				appearance.tint[k] = c.tint[k];
			}
			class_id = c.class_id;
			deity = c.deity;
		}
		else if (const render::CharacterAppearance *shown = m_charselect_view->Shown())
			appearance = *shown;
		else {
			appearance.race = 1;
			appearance.gender = 0;
		}
		if (m_selected_slot < 0)
			appearance.class_id = 1;
		m_charselect_view->SetCharacter(&appearance, class_id, deity);
	}
}

void FrontEnd::SetButtonsEnabledState(bool enabled)
{
	m_buttons_enabled = enabled;
	RefreshCharacterButtons();
}

void FrontEnd::SelectSlot(int slot)
{
	// CCharacterSelect::SelectCharacter: nothing while the selected one's button is off; exploring,
	// it leaves explore mode and comes back into it with the new character.
	const auto &slots = m_world.Characters();
	if (slot < 0 || slot >= CharacterButtons || !m_buttons_enabled)
		return;
	if (m_single_player) { // its one slot: the character picked to play
		if (slot != 0)
			return;
		slot = SinglePlayerSlot();
		if (slot < 0)
			slot = static_cast<int>(slots.size()); // none yet: make one
	}
	if (slot >= static_cast<int>(slots.size()) || slots[slot].Empty()) {
		// An empty slot is "Create New Character" (WndNotification).
		if (m_exploring)
			LeaveExplorationMode();
		RefreshCharacterButtons();
		EnterCharacterCreate();
		return;
	}
	bool exploring = m_exploring;
	if (exploring)
		LeaveExplorationMode();
	m_selected_slot = slot;
	if (!m_single_player)
		m_config.last_character = slot; // DoCharacterSelection writes LastCharSel when the selection changes
	RefreshCharacterButtons();
	if (exploring)
		EnterExplorationMode();
}

void FrontEnd::EnterWorldSelected()
{
	// CCharacterSelect::EnterWorld: with a character selected, the user light goes and
	// DoCharacterSelection sends the name (0x8001).
	const auto &slots = m_world.Characters();
	if (m_entering_world || m_selected_slot < 0 || m_selected_slot >= static_cast<int>(slots.size()))
		return;
	if (m_exploring)
		LeaveExplorationMode();
	if (m_world.EnterWorld(slots[m_selected_slot].name)) {
		m_entering_world = true;
		if (m_charselect_view)
			m_charselect_view->SetUserLight(false);
		RefreshCharacterButtons();
	}
}

void FrontEnd::DeleteSelected()
{
	// CCharacterSelect::DeleteCharacter (ProcessYes, category 0x1b): the character's option file
	// (CEverQuest_RemoveCharacterOptionFile: <name>_<server>.ini, our hot buttons and socials) and
	// 0x405a with the name; the world answers with the new list.
	const auto &slots = m_world.Characters();
	if (m_selected_slot < 0 || m_selected_slot >= static_cast<int>(slots.size()))
		return;
	std::string name = slots[m_selected_slot].name;
	if (!m_config.ui_dir.empty())
		std::remove((CharacterIniDir() + "/" + name + "_" + m_config.login_host.substr(0, 7) + ".ini").c_str());
	m_world.DeleteCharacter(name);
}

void FrontEnd::LeaveWorld()
{
	m_world.Logout();
	EnterStart();
}

std::string FrontEnd::CharacterNameTag(int slot) const
{
	// CDisplay::SetNameSpriteState with the character select window up: "%s [%d %s]\n%s" (name,
	// level, GetClassDesc, GetFullZoneName). Nobody selected: "Newbie", level 1, a warrior, in the
	// load zone.
	const auto &slots = m_world.Characters();
	if (slot >= 0 && slot < static_cast<int>(slots.size()) && !slots[slot].Empty()) {
		const CharacterSlot &c = slots[slot];
		return c.name + " [" + std::to_string(c.level) + " " + GameValues::ClassDesc(m_ui.eqstr, c.class_id) + "]\n" +
		       FullZoneName(c.zone, m_ui.eqstr);
	}
	uint32_t zone = m_charselect_view && m_charselect_view->ZoneName() == "load" ? 184 : 185;
	return EqString(4000, "Newbie") + " [1 " + GameValues::ClassDesc(m_ui.eqstr, 1) + "]\n" + FullZoneName(zone, m_ui.eqstr);
}

void FrontEnd::EnterExplorationMode()
{
	// CCharacterSelect::EnterExplorationMode: the window goes for ExploreModeWindow (its label the
	// character: eqstr 6681 "%1 [%2 %3] in %4"), the default camera, the other characters round us.
	if (!m_charselect_view || !m_charselect_view->Loaded())
		return;
	m_exploring = true;
	m_controls_ms = 0;
	std::vector<CharacterSelectView::ExploreCharacter> others;
	const auto &slots = m_world.Characters();
	for (int i = 0; i < CharacterButtons && i < static_cast<int>(slots.size()); ++i) {
		if (i == m_selected_slot || slots[i].Empty())
			continue;
		const CharacterSlot &c = slots[i];
		CharacterSelectView::ExploreCharacter other;
		other.slot = i;
		other.class_id = static_cast<uint8_t>(c.class_id);
		render::CharacterAppearance &a = other.appearance;
		a.race = c.race;
		a.gender = c.gender;
		a.face = c.face;
		a.class_id = other.class_id;
		a.hair_style = c.hair_style;
		a.hair_color = c.hair_color;
		a.beard = c.beard;
		a.beard_color = c.beard_color;
		a.eye_color1 = c.eye_color1;
		a.eye_color2 = c.eye_color2;
		for (int k = 0; k < render::EquipSlots; ++k) {
			a.equip[k] = c.equip[k];
			a.tint[k] = c.tint[k];
		}
		others.push_back(other);
	}
	m_charselect_view->EnterExplore(others);
	if (SidlWindow::Control *label = m_explore_window.Find("EXW_CharInfoLabel")) {
		std::string tag = CharacterNameTag(m_selected_slot);
		size_t newline = tag.find('\n');
		std::string first = tag.substr(0, newline);
		std::string name = first.substr(0, first.find(" ["));
		std::string inside = first.substr(first.find('[') + 1);
		inside = inside.substr(0, inside.size() - 1);
		std::string level = inside.substr(0, inside.find(' '));
		std::string class_desc = inside.substr(inside.find(' ') + 1);
		std::string zone = newline == std::string::npos ? "" : tag.substr(newline + 1);
		label->text = m_ui.eqstr ? m_ui.eqstr->Format(6681, {name, level, class_desc, zone})
		                         : name + " [" + level + " " + class_desc + "] in " + zone;
	}
	// CExploreModeWnd::Activate: CXWnd::Bottom (@00574a40) on EXW_ExploreModeWindow3, the hint box
	// (screen coordinates, RelativePosition false): Move(0, the screen's height, CXWndManager+0xc0,
	// less its own), to the bottom left corner. Only here: a resize later leaves it where it is.
	if (const SidlWindow::Control *hint = m_explore_window.Find("EXW_ExploreModeWindow3"); hint && hint->parent >= 0) {
		const Rect &parent = m_explore_window.Item(hint->parent).client; // Reposition's origin
		m_explore_window.Reposition("EXW_ExploreModeWindow3", 0 - parent.x, m_game_height - hint->rect.h - parent.y);
	}
}

void FrontEnd::LeaveExplorationMode()
{
	// LeaveExplorationMode: the explore window goes, the others too, the character back in place and
	// the window back.
	m_exploring = false;
	m_keys = HeldKeys{};
	m_autorun = false;
	m_mouse_turn = m_mouse_pan = m_mouse_grabbed = false;
	if (m_charselect_view)
		m_charselect_view->LeaveExplore();
}

void FrontEnd::ExploreCommand(int cmd, bool down)
{
	// ExecuteCmd from ProcessNewUICharacterSelectKeys: the keys held (let go here too), and while
	// exploring what needs no zone: the moves and Autorun, Jump, Run/walk, the look and zoom keys,
	// Center view, F9's view, Toggle mouse look, the clip plane and a screenshot. The rest find no
	// window, target or chat line to act on (InitGameUI and the chat manager come with the zone),
	// so they do nothing; mouse look's line (12372, 12373) has no chat window to go to.
	switch (cmd) {
	case KeyMap::Forward:
	case KeyMap::Back:
		(cmd == KeyMap::Forward ? m_keys.forward : m_keys.back) = down;
		if (down)
			m_autorun = false;
		return;
	case KeyMap::Right: m_keys.right = down; return;
	case KeyMap::Left: m_keys.left = down; return;
	case KeyMap::ZoomIn: m_keys.zoom_in = down; return;
	case KeyMap::ZoomOut: m_keys.zoom_out = down; return;
	case KeyMap::PitchUp:
		m_keys.pitch_up = down;
		if (down)
			m_keys.pitch_down = false, m_keys.pitch_down_speed = 0;
		else
			m_keys.pitch_up_speed = 0;
		return;
	case KeyMap::PitchDown:
		m_keys.pitch_down = down;
		if (down)
			m_keys.pitch_up = false, m_keys.pitch_up_speed = 0;
		else
			m_keys.pitch_down_speed = 0;
		return;
	default:
		break;
	}
	if (!down || !m_exploring || !m_charselect_view)
		return;
	switch (cmd) {
	case KeyMap::Autorun:
		m_autorun = !m_autorun;
		if (m_autorun)
			m_keys.back = false;
		break;
	case KeyMap::Jump:
		m_jump_requested = true;
		break;
	case KeyMap::RunWalk:
		m_run = !m_run;
		break;
	case KeyMap::CenterView:
		m_charselect_view->CenterView();
		m_keys.pitch_up = m_keys.pitch_down = false;
		m_keys.pitch_up_speed = m_keys.pitch_down_speed = 0;
		break;
	case KeyMap::ToggleCam:
		m_charselect_view->ToggleCamera();
		break;
	case KeyMap::MouseLook:
		SetMouseOption(OptionsWindow::Host::Mouse::MouseLook, !m_mouse_look);
		break;
	case KeyMap::ClipIn:
	case KeyMap::ClipOut:
		SetDisplayOption(OptionsWindow::Host::Display::ClipPlane,
			static_cast<float>(std::clamp(m_clip_slider + (cmd == KeyMap::ClipOut ? 1 : -1), 0, 20)));
		break;
	case KeyMap::ScreenCap:
		m_screenshot = true;
		break;
	default:
		break;
	}
}

void FrontEnd::ExploreEvent(const InputEvent &event)
{
	// ProcessNewUICharacterSelectKeys exploring: Escape leaves, Enter (or the keypad's) enters the
	// world, any other key goes through ProcessMovementKeys to ExecuteCmd, every command it's bound
	// to (ExploreCommand). The right button looks around (ProcessControls' mouse look), and the left
	// one held as well runs forward (CEverQuest_LMouseDown). A left click without the right on another
	// character selects it (LeftClickedOnPlayer) or uses a door (ClickedSwitch), and the wheel zooms
	// the camera (ours, as in a zone).
	switch (event.type) {
	case InputEvent::Type::Key:
		if (event.key == InputEvent::Key::Escape)
			LeaveExplorationMode();
		else if (event.key == InputEvent::Key::Enter)
			EnterWorldSelected();
		else if (event.scan != 0 && !event.repeat)
			for (int cmd : m_key_bindings.Down(KeyWithModifiers(event)))
				ExecuteCmd(cmd, true, 0);
		return;
	case InputEvent::Type::RightDown:
		m_look_x = event.x;
		m_look_y = event.y;
		m_mouse_turn = m_mouse_look; // CEverQuest_RMouseDown
		return;
	case InputEvent::Type::MouseDown:
	case InputEvent::Type::DoubleClick:
		m_mouse_pan = m_mouse_turn;
		m_world_click = !m_mouse_turn; // looking, letting go only stops the run (CEverQuest_LMouseUp)
		return;
	case InputEvent::Type::MouseMove:
		if (m_mouse_turn && m_charselect_view) {
			int moved_x = event.x - m_look_x, moved_y = event.y - m_look_y;
			if (moved_x == 0 && moved_y == 0)
				return; // the host putting the cursor back
			m_mouse_grabbed = true;
			float heading, degrees;
			MouseLook(moved_x, moved_y, heading, degrees);
			m_charselect_view->Turn(heading);
			m_charselect_view->Pitch(degrees);
		}
		return;
	case InputEvent::Type::Wheel:
		if (m_charselect_view)
			m_charselect_view->Zoom(event.wheel);
		return;
	case InputEvent::Type::MouseUp:
		// LMouseUp: CEverQuest_ClickedPlayer, else CEverQuest_ClickedSwitch.
		if (m_world_click && !m_mouse_turn && m_charselect_view) {
			int slot = m_charselect_view->PickCharacter(event.x, event.y);
			if (slot >= 0)
				SelectSlot(slot);
			else
				m_charselect_view->ClickDoor(event.x, event.y, m_now_ms);
		}
		return;
	default:
		return;
	}
}

void FrontEnd::CharacterSelectEvent(const InputEvent &event)
{
	// The confirmation dialog takes clicks on it; the rest go on as usual.
	if (ConfirmationEvent(event))
		return;
	if (m_exploring) {
		ExploreEvent(event);
		return;
	}
	if (event.type == InputEvent::Type::Key) {
		// ProcessNewUICharacterSelectKeys: Escape is Quit (ActivateBackButton), Enter enters the
		// world, Up and Down step through the characters round the ends (SelectCharacter 1001
		// and 1000).
		const auto &slots = m_world.Characters();
		auto filled = [&](int i) { return i >= 0 && i < CharacterButtons && i < static_cast<int>(slots.size()) && !slots[i].Empty(); };
		switch (event.key) {
		case InputEvent::Key::Up:
		case InputEvent::Key::Down: {
			if (m_single_player)
				break; // ours: one slot
			// 1001: the one before; from the first, the last filled slot (else 0). 1000: the one
			// after, or the first past the last or an empty one. Then none if the first is empty.
			int slot;
			if (event.key == InputEvent::Key::Up) {
				slot = m_selected_slot - 1;
				if (slot < 0) {
					slot = CharacterButtons - 1;
					while (slot > 0 && !filled(slot))
						--slot;
				}
			}
			else {
				slot = m_selected_slot + 1;
				if (slot > CharacterButtons - 1 || !filled(slot))
					slot = 0;
			}
			if (slot == 0 && !filled(0))
				slot = -1;
			if (!m_buttons_enabled || slot == m_selected_slot)
				break;
			m_selected_slot = filled(slot) ? slot : -1;
			if (m_selected_slot >= 0)
				m_config.last_character = m_selected_slot;
			RefreshCharacterButtons();
			break;
		}
		case InputEvent::Key::Enter:
			EnterWorldSelected();
			break;
		case InputEvent::Key::Escape:
			LeaveWorld();
			break;
		default:
			break;
		}
		return;
	}

	if (m_anim_window && event.IsMouse() && m_charselect_view && m_charselect_view->Loaded()) {
		switch (m_anim_window->OnMouse(event)) {
		case CharSelectAnimWindow::Action::ModeChanged:
			m_config.char_select_emotes = m_anim_window->AllAnimations(); // kept on exit (CharSelectEmotes)
			if (m_charselect_view)
				m_charselect_view->SetEmotes(m_config.char_select_emotes);
			return;
		case CharSelectAnimWindow::Action::Play:
			if (m_charselect_view)
				m_charselect_view->PlayAnimation(m_anim_window->Selected());
			return;
		case CharSelectAnimWindow::Action::None:
			break;
		}
	}

	std::string clicked = m_charselect.OnMouse(event);
	if (clicked.empty())
		return;

	for (int i = 0; i < CharacterButtons; ++i) {
		if (clicked == SlotButton(i)) {
			SelectSlot(i);
			if (event.type == InputEvent::Type::DoubleClick)
				EnterWorldSelected();
			return;
		}
	}
	if (clicked == "Enter_World_Button")
		EnterWorldSelected();
	else if (clicked == "Delete_Button") {
		// WndNotification: eqstr 10019 in the confirmation dialog (0x1b, 10 s), the buttons off.
		const auto &slots = m_world.Characters();
		if (m_selected_slot < 0 || m_selected_slot >= static_cast<int>(slots.size()))
			return;
		std::string name = slots[m_selected_slot].name;
		std::string text = m_ui.eqstr ? m_ui.eqstr->Format(10019, {name}) : "Are you absolutely sure you want to delete " + name + "?";
		ShowConfirmation(0x1b, 10000, text, [this](bool yes) {
			if (yes)
				DeleteSelected();
		});
		SetButtonsEnabledState(false);
	}
	else if (clicked == "Quit_Button")
		LeaveWorld();
	else if (clicked == "Explore_Button")
		EnterExplorationMode();
	else if (clicked == "Rotate_Button" && m_charselect_view) {
		if (auto *rotate = m_charselect.Find("Rotate_Button"))
			m_charselect_view->SetRotate(rotate->checked);
	}
}

void FrontEnd::RenderCharacterSelect(Canvas &canvas, uint64_t now_ms)
{
	// The zone and the selected character in 3D behind the window (CharacterSelectView).
	const auto &slots = m_world.Characters();
	if (m_exploring && m_charselect_view) {
		// ProcessControls, before the frame.
		MoveControls controls;
		controls.forward = m_keys.forward || m_autorun || (m_mouse_turn && m_mouse_pan); // both buttons, as in a zone
		controls.back = m_keys.back;
		controls.left = m_keys.left;
		controls.right = m_keys.right;
		controls.strafe = m_mouse_turn;
		controls.jump = m_jump_requested;
		controls.run = m_run;
		m_jump_requested = false;
		// The look and zoom keys held, as CameraControls in a zone: frame units of 50 ms, 12 at most.
		float units = m_controls_ms ? std::min((now_ms - m_controls_ms) * 0.02f, 12.0f) : 0;
		m_controls_ms = now_ms;
		constexpr float Degrees = 360.0f / 512;
		if (m_keys.pitch_up) {
			m_keys.pitch_up_speed = std::min(m_keys.pitch_up_speed + 1, 12);
			m_charselect_view->Pitch(m_keys.pitch_up_speed * units * Degrees);
		}
		if (m_keys.pitch_down) {
			m_keys.pitch_down_speed = std::min(m_keys.pitch_down_speed + 1, 12);
			m_charselect_view->Pitch(-m_keys.pitch_down_speed * units * Degrees);
		}
		if (m_keys.zoom_in)
			m_charselect_view->ZoomBy(-2 * units);
		if (m_keys.zoom_out)
			m_charselect_view->ZoomBy(2 * units);
		m_charselect_view->Explore(controls, now_ms);
	}
	bool scene = m_charselect_view && m_charselect_view->Loaded() && m_charselect_view->Error().empty();
	if (scene) {
		// TurnCharacterNameSpritesOn: the name sprites over the heads, ours and (exploring) the
		// others', drawn in the scene as the zone's are (CDisplay_SetNameSpriteTint's yellow, lit
		// by the room's ambient + 0.4). The extended nameplate distance as in a zone.
		std::vector<CharacterSelectView::NameSprite> sprites;
		auto add = [&](int slot, int shown) {
			std::string text = CharacterNameTag(shown);
			size_t newline = text.find('\n');
			CharacterSelectView::NameSprite sprite;
			sprite.slot = slot;
			sprite.lines[0] = NameLineTexture(text.substr(0, newline), now_ms);
			if (newline != std::string::npos)
				sprite.lines[1] = NameLineTexture(text.substr(newline + 1), now_ms);
			sprites.push_back(sprite);
		};
		add(-1, m_selected_slot);
		if (m_exploring)
			for (int slot = 0; slot < static_cast<int>(slots.size()); ++slot)
				if (slot != m_selected_slot && !slots[slot].Empty())
					add(slot, slot);
		float yon = m_config.extended_nameplates ? std::numeric_limits<float>::max() : NameSprite::YonClip;
		m_charselect_view->SetNameSprites(std::move(sprites), yon);
	}
	RenderScene(canvas, now_ms);
	if (!scene) {
		if (m_selected_slot >= 0 && m_selected_slot < static_cast<int>(slots.size())) {
			const CharacterSlot &c = slots[m_selected_slot];
			int center = (m_charselect.Bounds().Right() + canvas.Width()) / 2;
			auto centered = [&](int y, const std::string &line, int height, uint32_t color) {
				TextSize size = m_text.Measure(line, height);
				m_text.Draw(canvas, center - size.w / 2, y, line, height, color);
			};
			int top = canvas.Height() * 3 / 8;
			centered(top, c.name, 20, 0xffffff);
			centered(top + 30, "Level " + std::to_string(c.level) + " " + RaceName(c.race) + " " + ClassName(c.class_id), 14,
				0xd0d0d0);
			if (m_charselect_view && !m_charselect_view->Loaded())
				centered(canvas.Height() - 40, "Loading...", 12, 0x808080);
		}
	}
	if (m_entering_world)
		m_text.Draw(canvas, m_charselect.Bounds().Right() + 20, 20, "Entering world...", 14, 0xffffff);

	if (m_exploring)
		m_explore_window.Draw(canvas, m_text, *m_ui.textures, now_ms);
	else
		m_charselect.Draw(canvas, m_text, *m_ui.textures, now_ms);
	if (m_anim_window && scene && !m_exploring) {
		// The list follows the model shown: another character, or the same one rebuilt.
		if (m_anim_serial != m_charselect_view->ModelSerial() + 1) {
			m_anim_window->SetAnimations(m_charselect_view->Animations());
			m_anim_serial = m_charselect_view->ModelSerial() + 1;
		}
		m_anim_window->Place(canvas.Width(), canvas.Height());
		m_anim_window->Draw(canvas, m_text, *m_ui.textures, now_ms);
	}
	if (m_confirm.open)
		m_confirm.window.Draw(canvas, m_text, *m_ui.textures, now_ms);
}

// ---------------------------------------------------------------- character creation (eqgame)

void FrontEnd::EnterCharacterCreate()
{
	if (!m_creation) {
		auto creation = std::make_unique<CharacterCreation>(m_rules, m_ui.eqstr);
		std::string error;
		if (!creation->Build(*m_ui.definitions, error)) {
			ShowMessage(error);
			return;
		}
		m_creation = std::move(creation);
	}
	// DoNewCharacterCreation: CCharacterCreation::Activate over the character select scene.
	m_rules.SetServerType(m_world.ServerType());
	m_rules.SetStrictNames(m_world.StrictNames());
	m_creation->SetModels(m_charselect_view ? m_charselect_view->Models() : nullptr);
	m_creation->Activate(m_game_width, m_game_height, m_world.Expansions(),
		m_charselect_view ? m_charselect_view->Shown() : nullptr);
	m_creating = false;
	m_screen = Screen::CharacterCreate;
	ShowCreatedCharacter();
}

void FrontEnd::ReturnToCharacterSelect()
{
	m_screen = Screen::CharacterSelect;
	if (m_charselect_view) {
		m_charselect_view->SetCloseUp(false);
		const auto *rotate = m_charselect.Find("Rotate_Button");
		m_charselect_view->SetRotate(!rotate || rotate->checked);
	}
	RefreshCharacterButtons();
}

void FrontEnd::ShowCreatedCharacter()
{
	if (!m_charselect_view || !m_creation)
		return;
	render::CharacterAppearance appearance = m_creation->Appearance();
	appearance.class_id = static_cast<uint8_t>(m_creation->ClassId());
	m_charselect_view->SetCharacter(&appearance, m_creation->ClassId());
	m_charselect_view->SetRotate(m_creation->Rotate());
	m_charselect_view->SetCloseUp(m_creation->PickingFace(), m_creation->FaceCycling(), m_creation->FaceHasHair());
}

void FrontEnd::CharacterCreateEvent(const InputEvent &event)
{
	// Its messages are the confirmation dialog's (OK, category 0x1d), which takes clicks on it.
	if (ConfirmationEvent(event))
		return;
	if (m_creating)
		return;
	switch (m_creation->OnEvent(event)) {
	case CharacterCreation::Action::Back:
		ReturnToCharacterSelect();
		return;
	case CharacterCreation::Action::Message:
		ShowConfirmation(0x1d, m_creation->MessageMs(), m_creation->Message());
		break;
	case CharacterCreation::Action::Submit: {
		// SubmitNameToWorld: OP_ApproveName (eqstr 0x62c up for 45 s), then (approved) OP_CharacterCreate.
		NewCharacter character = m_creation->Character();
		if (m_world.CreateCharacter(character)) {
			m_creating = true;
			ShowConfirmation(0x1d, 45000, m_creation->SubmittingText());
		}
		else
			ShowConfirmation(0x1d, 45000, m_creation->RejectedText());
		break;
	}
	case CharacterCreation::Action::None:
		break;
	}
	ShowCreatedCharacter();
}

bool FrontEnd::ControlCenter(const std::string &screen_id, int &x, int &y) const
{
	const SidlWindow *window = m_screen == Screen::CharacterSelect && m_exploring  ? &m_explore_window
	                           : m_screen == Screen::CharacterSelect               ? &m_charselect
	                           : m_screen == Screen::CharacterCreate && m_creation ? &m_creation->Window()
	                                                                               : nullptr;
	if (m_confirm.open && m_confirm.window.Find(screen_id))
		window = &m_confirm.window;
	const SidlWindow::Control *control = window ? window->Find(screen_id) : nullptr;
	if (!control || !window->Shown(*control))
		return false;
	x = control->rect.x + control->rect.w / 2;
	y = control->rect.y + control->rect.h / 2;
	return true;
}

void FrontEnd::RenderScene(Canvas &canvas, uint64_t now_ms)
{
	bool scene = m_charselect_view && m_charselect_view->Loaded() && m_charselect_view->Error().empty();
	if (m_charselect_view && m_charselect_view->Loaded() && !m_charselect_view->Error().empty() && !m_scene_error_logged) {
		Log("character select scene: " + m_charselect_view->Error());
		m_scene_error_logged = true;
	}
	if (scene)
		m_charselect_view->Render(canvas, now_ms);
	else
		canvas.Fill({0, 0, canvas.Width(), canvas.Height()}, 0x000000);
}

void FrontEnd::RenderCharacterCreate(Canvas &canvas, uint64_t now_ms)
{
	RenderScene(canvas, now_ms);
	m_creation->Draw(canvas, m_text, *m_ui.textures, now_ms);
	if (m_confirm.open)
		m_confirm.window.Draw(canvas, m_text, *m_ui.textures, now_ms);
}

// ---------------------------------------------------------------- zone (eqgame's world display)

namespace
{
	constexpr uint32_t ZoneWhite = 0xffffff;
	constexpr uint32_t ZoneGrey = 0xa0a0a0;
}

void FrontEnd::BuildNameSprites(uint64_t now_ms)
{
	// The target's pulses a step a frame in eqgame, a cycle about every 300 ms; by the clock here,
	// whatever our frame rate.
	int pulse = static_cast<int>(now_ms % NameSprite::PulseMs * NameSprite::PulseSteps / NameSprite::PulseMs);
	uint16_t target = m_game_values.target;
	ZoneSpawn self = m_zone.Self();
	self.name = m_zone.Profile().name;
	const auto &spawns = m_zone.Spawns();
	std::vector<uint16_t> ids = m_zone_view->DrawnSpawns();
	ids.push_back(0); // us
	std::vector<ZoneView::NameSprite> sprites;
	for (uint16_t id : ids) {
		const ZoneSpawn *spawn = &self;
		bool targeted = target != 0 && (id == 0 ? target == m_zone.MySpawnId() : id == target);
		if (id != 0) {
			auto it = spawns.find(id);
			if (it == spawns.end())
				continue;
			spawn = &it->second;
		}
		// SetNameSpriteState's state: players' (us too) with Show PC Names, the rest with Show NPC Names.
		if (spawn->npc == 0 ? !m_pc_names : !m_npc_name_sprites)
			continue;
		// SetNameSpriteState hides the names of a few that lie about as scenery: a skeleton (race 60,
		// no owner) lying dead (16, D05), and it, a gargoyle (29), a mimic (52) or race 280 in their
		// 33 or 38 (P02, P07); race 244 always. Not players'.
		if (spawn->npc != 0 &&
			((spawn->race == 60 && spawn->pet_owner == 0) || spawn->race == 29 || spawn->race == 52 ||
				spawn->race == 280 || spawn->race == 244)) {
			int animation = m_zone_view->SpawnAnimation(id);
			if ((spawn->race == 60 && animation == 16) || animation == 33 || animation == 38 || spawn->race == 244)
				continue;
		}
		std::string text = NameSpriteText(*spawn, m_config.show_names, m_zone.Guilds(), m_ui.eqstr, targeted,
			m_zone.Profile().zone_id == 151);
		if (text.empty())
			continue;
		ZoneView::NameSprite sprite;
		sprite.id = id;
		size_t newline = text.find('\n');
		sprite.lines[0] = NameLineTexture(text.substr(0, newline), now_ms);
		if (newline != std::string::npos)
			sprite.lines[1] = NameLineTexture(text.substr(newline + 1), now_ms);
		sprite.color = NameSpriteColor(*spawn, m_world.ServerType());
		if (targeted)
			sprite.color = NameSpritePulse(sprite.color, pulse);
		sprites.push_back(sprite);
	}
	// Extended nameplate distance: as far as the zone is drawn (its actors are culled there).
	float yon = m_config.extended_nameplates ? std::numeric_limits<float>::max() : NameSprite::YonClip;
	m_zone_view->SetNameSprites(std::move(sprites), yon);
	// Lines not shown for a while go (their GPU copies with them).
	if (m_name_textures.size() > 256)
		for (auto it = m_name_textures.begin(); it != m_name_textures.end();)
			it = now_ms - it->second.used_ms > 10000 ? m_name_textures.erase(it) : std::next(it);
}

void FrontEnd::BuildPetMenus()
{
	m_game_values.player_pets = m_group.show_pets = true;
	m_pet_menus[0] = m_windows.AddMenu({});
	m_pet_menus[1] = m_windows.AddMenu({});
	UpdatePetMenus();
	m_windows.SetWindowMenu("PlayerWindow", m_pet_menus[0]);
	m_windows.SetWindowMenu("GroupWindow", m_pet_menus[1]);
}

void FrontEnd::UpdatePetMenus()
{
	for (int i = 0; i < 2; ++i) {
		if (m_pet_menus[i] < 0)
			continue;
		WindowManager::MenuItem window, separator, pets;
		window.text = EqString(6643, "Window");
		window.submenu = WindowManager::WindowMenu;
		separator.separator = true;
		pets.text = EqString(3126, "Pet Display");
		pets.id = 0x32;
		pets.checked = i == 0 ? m_game_values.player_pets : m_group.show_pets; // CheckMenuItem
		m_windows.SetMenu(m_pet_menus[i], {window, separator, pets});
	}
}

bool FrontEnd::PetMenuPick(const WindowManager::MenuPick &pick)
{
	// CPlayerWnd::WndNotification (@0042ef01) and CGroupWnd::WndNotification (@0041f20b): the flag
	// flipped and its check with it (the group window's gauges again at once, UpdateButtons; the
	// player window's PetHP at its next frame).
	if (pick.id != 0x32 || (pick.window != "PlayerWindow" && pick.window != "GroupWindow"))
		return false;
	bool &flag = pick.window == "PlayerWindow" ? m_game_values.player_pets : m_group.show_pets;
	flag = !flag;
	UpdatePetMenus();
	return true;
}

void FrontEnd::StorePetbars(IniFile &ini) const
{
	// Their own StoreIniInfo (@0041f4d4, @0042f0f9): Petbars as "true" or "false", then
	// CSidlScreenWnd's.
	if (m_windows.Find("PlayerWindow"))
		ini.SetBool("PlayerWindow", "Petbars", m_game_values.player_pets);
	if (m_windows.Find("GroupWindow"))
		ini.SetBool("GroupWindow", "Petbars", m_group.show_pets);
}

void FrontEnd::WindowMenuPicks()
{
	for (const WindowManager::MenuPick &pick : m_windows.TakeMenuPicks()) {
		const WindowManager::Settings *settings = m_windows.SettingsOf(pick.window);
		if (!settings)
			continue;
		std::string window = pick.window;
		if (PetMenuPick(pick))
			continue;
		if (pick.id != WindowManager::MenuTint && pick.id != WindowManager::MenuNormalAlpha &&
		    pick.id != WindowManager::MenuFadedAlpha) {
			ChatMenuPick(pick);
			continue;
		}
		if (pick.id == WindowManager::MenuTint) {
			m_color_picker.Activate(settings->tint, [this, window](uint32_t color) { m_windows.SetTint(window, color); });
			continue;
		}
		bool faded = pick.id == WindowManager::MenuFadedAlpha;
		int alpha = faded ? settings->fade_to : settings->alpha;
		AskQuantity(m_windows, m_window_state, 100, -1, -1, false, false,
			[this, window, faded](int value) {
				int alpha = std::min((value * 255 + 0x80) / 100, 255);
				if (faded)
					m_windows.SetFadeTo(window, alpha);
				else
					m_windows.SetAlpha(window, alpha);
			},
			alpha * 100 / 255);
	}
}

ZoneView::NameLine FrontEnd::NameLineTexture(const std::string &text, uint64_t now_ms)
{
	if (text.empty())
		return {};
	auto it = m_name_textures.find(text);
	if (it == m_name_textures.end()) {
		NameTexture made;
		made.texture = MakeNameLine(m_text, text, made.line);
		it = m_name_textures.emplace(text, std::move(made)).first;
	}
	it->second.used_ms = now_ms;
	return it->second.line;
}

void FrontEnd::EnterZoneScreen(bool zoning)
{
	m_screen = Screen::Zone;
	m_logged_out = false;
	m_switch_to.clear();
	if (!zoning) {
		m_hired = false;
		m_chats.Detach();
		m_chats.Main().Clear();
	}
	// CDisplay::StopWorldDisplay and CEverQuest_EnterZone. Home again in the zone we died in, whoever we had
	// targeted would still be there, by the same id.
	m_game_values.target = 0;
	m_debug.SelectTarget(0);
	m_time_of_day.clear();
	m_spell_book.Deactivate(); // a new zone starts standing, the book closed
	m_spell_cast.Reset();
	m_zone_view.reset();
	m_loading.Reset(); // a new EQ_LoadingS (CEverQuest_DoLoadScreen)
	m_loading_percent = -1;
	m_weather.Kill(m_sound.get()); // StopWorldDisplay
	m_zone_error_logged = false;
	m_debug.Reset();
	m_mouse_turn = m_mouse_pan = m_mouse_grabbed = false;
	m_keys = HeldKeys{};
	m_ui_hidden = false; // ProcessGameLoop: __ScreenMode 2 in the world
	m_hunger_ms = 0;     // a new ActorInfo: its UnknownTimer4 at 0
	m_inspect.Reset();
	m_tracking.Reset();
	m_air_tick_ms = m_breath_window_ms = 0; // a new ActorInfo and CBreathWnd timer
	m_poison_ms = 0;     // CEverQuest_EnterZone: DAT_00798604, DAT_00798608
	m_poison_item = 0;
	m_poison_waiting = false;
	m_autorun = false;
	m_jump_requested = m_crouch_sent = false;
	m_main_loop_started = false;
	m_tgb_sent = false;
	if (!zoning) {
		m_welcome = true; // DoCharacterSelection's DAT_007f6ffd
		m_windows.Reset(nullptr, nullptr, m_game_width, m_game_height);
		m_windows_built = false;
		m_window_state.ClearCursor();
	}
	if (m_sound) // DoCharacterSelection, entering the world
		m_sound->SetMusicSelection(audio::EqSound::CharacterSelect, false);
}

bool FrontEnd::StartReplay(const std::string &path, std::string &error)
{
	if (!m_zone.BeginReplay(path, error))
		return false;
	EnterZoneScreen();
	AddZoneLog("Replaying " + path + " (no server).", ZoneGrey);
	return true;
}

namespace
{
	// The windows eqgame has up on a first login, and the rest of what we build so far.
	struct ZoneWindow
	{
		const char *screen;
		bool shown;
	};
	constexpr ZoneWindow ZoneWindows[] = {
		{"PlayerWindow", true}, {"TargetWindow", true}, {"GroupWindow", true}, {"BuffWindow", true},
		{"CastSpellWnd", true}, {"HotButtonWnd", true}, {"SelectorWindow", true}, {"ActionsWindow", false},
		{"InventoryWindow", false}, {"OptionsWindow", false}, {"FriendsWindow", false}, {"PetInfoWindow", false},
		{"HelpWindow", false}, {"CompassWindow", false}, {"SocialEditWnd", false},
		{"SkillsWindow", false}, {"ItemDisplayWindow", false}, {"QuantityWnd", false}, {"SpellBookWnd", false},
		{ColorPicker::Screen, false}, {TextEntry::Screen, false},
		{"ConfirmationDialogBox", false}, {"CastingWindow", false}, {"BankWnd", false},
		{"MerchantWnd", false}, {"LootWnd", false}, {"TradeWnd", false}, {"GiveWnd", false},
		{"SkillsSelectWindow", false}, {"NoteWindow", false}, {"BookWindow", false}, {"TrainWindow", false},
		{RaidWindow::Screen, false}, {RaidWindow::OptionsScreen, false}, {AAWindow::Screen, false},
		{BazaarWindow::Screen, false}, {BazaarSearch::Screen, false}, {InspectWindow::Screen, false},
		{PlayerNotes::Screen, false}, {Tracking::Screen, false}, {"BreathWindow", false},
		{BugReport::Screen, false}, {Feedback::Screen, false}, {AlarmWindow::Screen, false},
		{LoadskinWindow::Screen, false}, {FacePick::Screen, false}, {VideoModesWindow::Screen, false},
		{GemsGame::Screen, false},
	};

	// The selector's buttons (EQUI_SelectorWnd.xml), in CSelectorWnd::CSelectorWnd's order (@00431f37):
	// the command each runs (its +0x158 on: 0x5d, 0x61, 0xc, 0x66, 0x65, 0x67, 0x5f, 0x5e, 0x68) and
	// the window it opens and closes, whose being up keeps the button down.
	struct SelectorToggle
	{
		const char *button, *screen;
		int cmd;
	};
	constexpr SelectorToggle SelectorToggles[] = {
		{"SELW_CastSpellToggleButton", "CastSpellWnd", KeyMap::ToggleSpellsWin},
		{"SELW_ActionsToggleButton", "ActionsWindow", KeyMap::ToggleMainMenuWin},
		{"SELW_InventoryToggleButton", "InventoryWindow", KeyMap::Inventory},
		{"SELW_PetInfoToggleButton", "PetInfoWindow", KeyMap::TogglePetInfoWin},
		{"SELW_FriendsToggleButton", "FriendsWindow", KeyMap::ToggleFriendsWin},
		{"SELW_OptionsToggleButton", "OptionsWindow", KeyMap::ToggleOptionsWin},
		{"SELW_HotboxToggleButton", "HotButtonWnd", KeyMap::ToggleHotboxWin},
		{"SELW_BuffToggleButton", "BuffWindow", KeyMap::ToggleBuffWin},
		{"SELW_HelpToggleButton", "HelpWindow", KeyMap::ToggleHelpWin},
	};
}

void FrontEnd::BuildZoneWindows(bool reload, bool use_ini)
{
	m_windows_built = true;
	// eqgame names the file after the character and the first 7 characters of the login
	// server's address (UI_Name_loginse.ini for loginserver.takproject.net).
	const std::string &name = m_zone.Profile().name;
	m_ui_layout_path.clear();
	if (!m_config.ui_dir.empty() && !name.empty())
		m_ui_layout_path = UiLayoutPath(name);
	const bool new_layout = StartUiLayout();
	// ProcessGameLoop's CDisplay::ReloadUI(1) as the main loop begins: InitNewUI with the
	// character's skin, the UI ini's (ReloadUI's own load is done by its caller).
	// A switch (ours) reads the skin again only when it's another.
	if (!reload && !m_ui_layout_path.empty() && !m_ui.eq_dir.empty() && !(m_switching && LayoutSkin() == m_skin_name))
		LoadSkin();
	if (!m_ui.definitions || !m_ui.textures)
		return;
	m_windows.SetStrings(m_ui.eqstr);
	m_windows.Reset(m_ui.definitions, m_ui.textures, m_game_width, m_game_height);
	m_retired_skin.reset(); // nothing's built from it now
	m_windows.SetValues(&m_game_values);
	m_game_values.eqstr = m_ui.eqstr;
	m_game_values.spells = m_ui.spells;
	m_game_values.fv_rules = m_world.FvRules();
	m_game_values.bag_open = [this](int16_t slot) { return m_containers.IsOpen(slot); };
	m_game_values.auto_identify = m_world.AutoIdentify();
	// The selector with our own buttons, for what this game has of them.
	const SelectorExtras::Selector selector = SelectorExtras::Make(*m_ui.definitions, *m_ui.textures, BotsAllowed(), QuestsAllowed());
	for (const auto &window : ZoneWindows) {
		std::string error;
		const bool added = std::strcmp(window.screen, "SelectorWindow") == 0
			? m_windows.Add(selector.screen, window.shown, &error, window.screen) != nullptr
			: m_windows.Add(window.screen, window.shown, &error) != nullptr;
		if (!added)
			Log("UI: " + error);
	}
	if (m_ui.bots)
		m_windows.Add(BotsWindow::Screen, false);
	if (m_single_player)
		m_windows.Add(QuestJournal::Screen, false);
	Containers::AddWindows(m_windows);
	// The sides their constructors let size them (CXWnd's 0x78).
	m_windows.SetResizeEdges("MerchantWnd", WindowManager::ResizeTop | WindowManager::ResizeBottom);
	m_windows.SetResizeEdges("LootWnd", WindowManager::ResizeTop | WindowManager::ResizeBottom);
	m_windows.SetResizeEdges("OptionsWindow", WindowManager::ResizeTop | WindowManager::ResizeBottom);
	m_windows.SetResizeEdges("SocialEditWnd", 0x44); // the sides (0x04 sizes nothing)
	m_hot_buttons_path.clear();
	m_log_path.clear();
	if (!reload) {
		m_window_state = GameWindowState{};
		DefaultSocials(m_window_state, m_ui.eqstr);
	}
	else {
		// DeactivateMainUI took the quantity window down.
		m_window_state.quantity_slot = m_window_state.quantity_coin = -1;
		m_window_state.quantity_done = nullptr;
	}
	m_window_state.eqstr = m_ui.eqstr;
	ReadViewport();
	if (!m_ui_layout_path.empty()) {
		std::string suffix = name + "_" + m_config.login_host.substr(0, 7) + ".ini";
		IniFile ini;
		bool have_layout = ini.Load(m_ui_layout_path);
		// CChatManager::CChatManager: the chat windows from [ChatManager]; then the layouts
		// (LoadIniInfo, skipped while DAT_0062a78c is 0), and CChatManager::Activate shows them all.
		BuildChats(have_layout ? &ini : nullptr);
		BuildPetMenus();
		for (int i = 0; i < 20; ++i) // CSocialEditWnd's constructor: the swatches' +0x18
			m_windows.SetFocusProxy("SocialEditWnd", "SEW_TC" + std::to_string(i) + "Button");
		if (have_layout && use_ini) {
			// Their own LoadIniInfo (@0042f05a, @0041f435): Petbars, then CSidlScreenWnd's.
			m_game_values.player_pets = ini.GetBool("PlayerWindow", "Petbars", m_game_values.player_pets);
			m_group.show_pets = ini.GetBool("GroupWindow", "Petbars", m_group.show_pets);
			int width = 0, height = 0;
			if (const char *at = new_layout ? std::strstr(m_config.default_ui, "XPos") : nullptr)
				std::sscanf(at, "XPos%dx%d", &width, &height); // the resolution it was made at
			m_windows.Load(ini, width, height);
			// A layout from before the selector's own buttons, with it at the right or the bottom: they'd be off the screen.
			const Rect at = m_windows.WindowRect("SelectorWindow");
			auto inside = [](int pos, int length, int more, int screen) {
				return more > 0 && pos + length - more <= screen ? std::max(0, std::min(pos, screen - length)) : pos;
			};
			const int x = inside(at.x, at.w, selector.wider, m_game_width), y = inside(at.y, at.h, selector.taller, m_game_height);
			if (x != at.x || y != at.y)
				m_windows.MoveTo("SelectorWindow", x, y);
		}
		m_chats.ShowAll();
		m_windows.Show("QuantityWnd", false); // only ever up for a stack
		m_windows.Show("SpellBookWnd", false); // open only while it's activated
		m_windows.Show("ConfirmationDialogBox", false);
		m_windows.Show("CastingWindow", false); // up only while we cast
		m_windows.Show(ColorPicker::Screen, false); // only while it's asked
		if (new_layout)
			SaveUiLayout(); // its places at this resolution
		Log("UI: " + std::to_string(m_windows.Count()) + " windows, layout " + m_ui_layout_path);
		// CEverQuest::CreateIniFilenames: the character's own ini is the layout's name without UI_.
		m_hot_buttons_path = CharacterIniDir() + "/" + suffix;
		m_log_path = m_config.ui_dir + "/eqlog_" + name + "_" + m_config.login_host.substr(0, 7) + ".txt";
		// Under eqgame's names, not in the EQ folder: the ini with the character's others, the log in ui_dir.
		// InitializeBazaarSearchFilePath: .\BZR_<name>_<server>.ini, the server the login host's
		// first 8 characters (or, for an eqworld host, 3 from its ninth); bazaarlog:
		// bzrlog_<3 from the ninth, cut at a '.'>_<name>.txt.
		const std::string &host = m_config.login_host;
		auto from_ninth = [&] {
			std::string s = host.size() > 8 ? host.substr(8, 3) : "";
			if (s.size() > 2 && s[2] == '.')
				s.resize(2);
			return s;
		};
		bool eqworld = host.size() >= 7 && Lower(host.substr(0, 7)) == "eqworld";
		m_bazaar.SetFiles(CharacterIniDir() + "/BZR_" + name + "_" + (eqworld ? from_ninth() : host.substr(0, 8)) + ".ini",
			m_config.ui_dir + "/bzrlog_" + from_ninth() + "_" + name + ".txt");
	}
	// CDisplay_ActivateMainUI, CCastSpellWnd::Activate: the spell gems are a caster's only.
	if (!IsSpellcaster(m_zone.Profile().class_id))
		m_windows.Show("CastSpellWnd", false);
	Abilities::Host abilities_host;
	abilities_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	abilities_host.target = [this] { return m_game_values.target; };
	abilities_host.attacking = [this] { return m_attack; };
	abilities_host.ruleset = [this] { return m_world.ServerType(); };
	abilities_host.casting = [this] { return m_spell_cast.Casting() && m_zone.Profile().class_id != 8; };
	abilities_host.stunned = [this] { return m_stunned; };
	abilities_host.attack_held = [this] { return AttackHeld(); };
	abilities_host.open_tracking = [this] { m_tracking.Activate(); };
	abilities_host.waiting = [this] { return m_spell_cast.Waiting() || ZoneAnswerWaiting(); };
	abilities_host.ability_ready = [this] { return m_spell_cast.AbilityReady(m_now_ms); };
	abilities_host.cast_ability = [this](int spell) { m_spell_cast.CastAbility(spell, m_now_ms); };
	abilities_host.hp = [this] { return m_game_values.CurHp(); };
	abilities_host.haste = [this] { return m_buffs.AttackSpeed(); };
	abilities_host.can_hit = [this](uint16_t id) { return CanIHitTarget(id); };
	abilities_host.melee_range = [this](uint16_t id) { return MeleeRange(id); };
	abilities_host.distance = [this](uint16_t id) { return GroundDistance(id); };
	abilities_host.heading = [this] { return m_zone.Profile().heading; };
	abilities_host.sense_heading = [this] { m_compass.SenseHeading(); };
	abilities_host.remove_affect = [this](int spa) { m_buffs.RemoveAffect(spa); };
	abilities_host.remove_affect_notify = [this](int spa) { m_buffs.RemoveAffect(spa, true); };
	abilities_host.total = [this](int spa) { return m_buffs.Total(spa, true); };
	abilities_host.skill = [this](int skill) { return m_game_values.Skill(skill); };
	abilities_host.mounted = [this] { return m_mounts.Mounted(); };
	abilities_host.has_affect = [this](int spa) { return m_buffs.HasAffect(spa); };
	abilities_host.hold_item = [this](int16_t slot) {
		m_held_slot = slot;
		m_ranged_look = true;
	};
	abilities_host.splash = [this](float x, float y, float z) {
		if (m_zone_view)
			m_zone_view->FishingSplash({x, y, z});
	};
	abilities_host.change_stance = [this](uint8_t stance) { ChangeStance(stance); };
	abilities_host.swimming = [this] { return m_zone_view && m_zone_view->Swimming(); };
	abilities_host.velocity = [this](float &x, float &y, float &z) {
		ZoneMovement m = m_zone_view ? m_zone_view->Movement() : ZoneMovement{};
		x = m.dx;
		y = m.dy;
		z = m.dz;
	};
	abilities_host.speed = [this] { return m_zone_view ? m_zone_view->Movement().speed : 0.0f; };
	abilities_host.animate = [this](int id, float speed) {
		if (m_zone_view)
			m_zone_view->PlayAnimation(id, speed);
	};
	abilities_host.hook_point = [this](float distance, float &x, float &y, float &z) {
		render::Vec3 at;
		if (!m_zone_view || !m_zone_view->FishingHook(distance, at))
			return false;
		x = at.x;
		y = at.y;
		z = at.z;
		return true;
	};
	abilities_host.sound_at = [this](float x, float y, float z, int slot) {
		if (m_zone_view)
			m_zone_view->PlaySoundAt(slot, {x, y, z});
	};
	m_abilities.Attach(m_windows, m_window_state, m_zone, m_ui.eqstr, std::move(abilities_host));
	if (!reload)
		m_abilities.Reset();
	// CFriendsWnd, and the friends and ignore lists (ProcessLocalPCIni) from the character's ini.
	Friends::Host friends_host;
	friends_host.text = [this](uint32_t id, const std::vector<std::string> &args, const std::string &fallback) {
		return FormatEqString(m_ui.eqstr, id, fallback, args);
	};
	friends_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	friends_host.player = [this](const std::string &name) -> const ZoneSpawn * {
		for (const auto &[id, spawn] : m_zone.Spawns())
			if (spawn.npc == 0 && Lower(spawn.name) == Lower(name))
				return &spawn;
		return nullptr;
	};
	friends_host.save = [this] { SaveCustom(); };
	friends_host.who = [this](const std::string &text) { Who(text); };
	friends_host.contact = [this](const std::string &text) { OpenChat(text); };
	m_friends.Attach(m_windows, std::move(friends_host));
	InspectWindow::Host inspect_host;
	inspect_host.text = [this](uint32_t id, const std::vector<std::string> &args, const std::string &fallback) {
		return FormatEqString(m_ui.eqstr, id, fallback, args);
	};
	inspect_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	inspect_host.save = [this] { SaveCustom(); };
	m_inspect.Attach(m_windows, m_zone, m_game_values, std::move(inspect_host));
	PlayerNotes::Host notes_host;
	notes_host.text = [this](uint32_t id, const std::string &fallback) { return EqString(id, fallback); };
	notes_host.chat = [this](const std::string &text) { ChatOut(text, 0x111); };
	notes_host.now = [] {
		std::time_t t = std::time(nullptr);
		const char *s = std::ctime(&t);
		return std::string(s ? s : "");
	};
	m_notes.Attach(m_windows, m_ui.eq_dir, std::move(notes_host));
	BugReport::Host bug_host;
	bug_host.text = [this](uint32_t id, const std::string &fallback) { return EqString(id, fallback); };
	bug_host.position = [this](float &y, float &x, float &z) {
		if (!m_zone_view)
			return false;
		const ZoneMovement &at = m_zone_view->Movement();
		y = at.y;
		x = at.x;
		z = at.z;
		return true;
	};
	bug_host.target = [this](BugReport::Target &target) {
		const ZoneSpawn *spawn = nullptr;
		if (m_game_values.target && m_game_values.target == m_zone.MySpawnId())
			spawn = &m_zone.Self();
		else if (auto it = m_zone.Spawns().find(m_game_values.target); m_game_values.target && it != m_zone.Spawns().end())
			spawn = &it->second;
		if (!spawn)
			return false;
		target.id = spawn->id;
		target.name = spawn->name;
		target.display = spawn->DisplayName();
		target.player = spawn->npc == 0;
		return true;
	};
	bug_host.name = [this] { return m_zone.Profile().name; };
	bug_host.minutes_played = [this] { return m_zone.MinutesPlayed(); };
	bug_host.send = [this](const std::vector<uint8_t> &body) { m_zone.SendBug(body); };
	m_bug_report.Attach(m_windows, std::move(bug_host));
	Feedback::Host feedback_host;
	feedback_host.name = [this] { return m_zone.Profile().name; };
	feedback_host.send = [this](const std::vector<uint8_t> &body) { m_zone.SendFeedback(body); };
	m_feedback.Attach(m_windows, std::move(feedback_host));
	AlarmWindow::Host alarm_host;
	alarm_host.text = [this](uint32_t id, const std::vector<std::string> &args, const std::string &fallback) {
		return FormatEqString(m_ui.eqstr, id, fallback, args);
	};
	alarm_host.show_setting = [this] {
		IniFile ini;
		return ini.Load(m_config.settings_ini) ? ini.Get("Defaults", "ShowAlarmWindow") : std::string();
	};
	alarm_host.save_setting = [this](const std::string &value) { SaveSetting("Defaults", "ShowAlarmWindow", value); };
	alarm_host.wave = [this](int wave) {
		if (m_sound)
			m_sound->PlayWave(wave);
	};
	alarm_host.tell = [this](const std::string &text) { TellInGame(text); };
	alarm_host.now = [] { return std::time(nullptr); };
	m_alarm.Attach(m_windows, std::move(alarm_host));
	m_help_window.Attach(m_windows, m_ui.eq_dir);
	m_stml_windows.Attach(m_windows, m_ui.eq_dir);
	Tracking::Host tracking_host;
	tracking_host.text = [this](uint32_t id, const std::vector<std::string> &args, const std::string &fallback) {
		return FormatEqString(m_ui.eqstr, id, fallback, args);
	};
	tracking_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	tracking_host.color = [this](int type) { return m_chat_colors.Get(type); };
	tracking_host.activity = [this] { return m_abilities.Activity(); };
	tracking_host.set_activity = [this](int activity) { m_abilities.SetActivity(activity); };
	tracking_host.invisible = [this](const ZoneSpawn &spawn) { return InvisibleToMe(spawn); };
	tracking_host.ridden = [this](uint16_t id) { return m_mounts.RiderOf(id) != 0; };
	tracking_host.group = [this] {
		std::vector<uint16_t> ids;
		if (m_group.InGroup())
			for (int i = 0; i < Group::Members; ++i)
				if (const ZoneSpawn *member = m_group.MemberSpawn(i))
					ids.push_back(member->id);
		return ids;
	};
	tracking_host.save = [this](const char *key, const std::string &value) { SaveSetting("Defaults", key, value); };
	m_tracking.Attach(m_windows, m_zone, std::move(tracking_host));
	BazaarWindow::Host bazaar_host;
	bazaar_host.color = [this](int type) { return m_chat_colors.Get(type); };
	bazaar_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	bazaar_host.ok_to_transact = [this] { return IsOkToTransact(); };
	m_bazaar.Attach(m_windows, m_zone, m_window_state, m_game_values, std::move(bazaar_host));
	BazaarSearch::Host search_host;
	search_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	search_host.face = [this](uint16_t id) { FaceSpawn(id); };
	search_host.ui_int = [this](const std::string &section, const std::string &key) {
		IniFile ini;
		if (!m_ini_storage || m_ui_layout_path.empty() || !ini.Load(m_ui_layout_path))
			return -1;
		return ini.GetInt(section, key, -1);
	};
	search_host.ui_save = [this](const std::string &section, const std::string &key, int value) {
		if (!m_ini_storage || m_ui_layout_path.empty())
			return;
		IniFile ini;
		ini.Load(m_ui_layout_path);
		ini.SetInt(section, key, value);
		if (!ini.Save(m_ui_layout_path))
			Log("UI: couldn't write " + m_ui_layout_path);
	};
	m_bazaar_search.Attach(m_windows, m_zone, std::move(search_host));
	Duel::Host duel_host;
	duel_host.text = [this](uint32_t id, const std::vector<std::string> &args, const std::string &fallback) {
		return FormatEqString(m_ui.eqstr, id, fallback, args);
	};
	duel_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	duel_host.ignored = [this](const std::string &name) { return m_friends.BeingIgnored(name); };
	if (!reload) {
		m_duel.Attach(m_zone, std::move(duel_host)); // CEverQuest::CEverQuest, SetDefaultGameValues
		m_friends.Load(IniFile{});
	}
	if (!m_hot_buttons_path.empty()) {
		IniFile custom;
		if (custom.Load(m_hot_buttons_path)) {
			if (!reload) {
				LoadHotButtons(custom, m_window_state);
				LoadSocials(custom, m_window_state);
				m_abilities.Load(custom);
				m_friends.Load(custom);
			}
			m_inspect.Load(custom); // the inspect window's own, which its Attach forgot
		}
	}
	// CDisplay_ActivateMainUI activates the compass if it was up; Toggle Compass (Alt+D) opens and
	// closes it.
	m_compass.Activate(m_zone.Profile().skills[40]);
	m_color_picker.Attach(m_windows);
	// CPetInfoWnd made; CDisplay_ActivateMainUI activates it if it was up (Update as it shows).
	PetWindow::Host pet_host;
	pet_host.eqstr = [this](uint32_t id, const std::string &fallback) { return EqString(id, fallback); };
	pet_host.chat = [this](const std::string &text) { ChatOut(text, ChatType::Default); };
	pet_host.target = [this] { return Target(); };
	pet_host.set_target = [this](uint16_t id) { SetTarget(id); };
	pet_host.position = [this] { return m_zone_view ? m_zone_view->Movement() : ZoneMovement{}; };
	pet_host.ability = [this](int id) { return id >= 0 && id < static_cast<int>(std::size(m_zone.Profile().aa_ranks)) ? static_cast<int>(m_zone.Profile().aa_ranks[id]) : 0; };
	m_pet_window.Attach(m_windows, m_zone, std::move(pet_host));
	// CRaidWnd and CRaidOptionsWnd made; CDisplay_ActivateMainUI activates the raid window if it was
	// up, for the raid's own (the options window only ever opens from it).
	RaidWindow::Host raid_window_host;
	raid_window_host.pick_color = [this](uint32_t color, std::function<void(uint32_t)> done) {
		m_color_picker.Activate(color, std::move(done));
	};
	// The class colors in the UI ini's [RaidWindow] (LoadStringFromUIIniFile, SaveToUIIniFile).
	raid_window_host.load = [this](const std::string &key) {
		IniFile ini;
		if (!m_ui_layout_path.empty())
			ini.Load(m_ui_layout_path);
		return ini.Get("RaidWindow", key);
	};
	raid_window_host.save = [this](const std::string &key, const std::string &value) {
		if (m_ui_layout_path.empty())
			return;
		IniFile ini;
		ini.Load(m_ui_layout_path);
		ini.Set("RaidWindow", key, value);
		if (!ini.Save(m_ui_layout_path))
			Log("UI: couldn't write " + m_ui_layout_path);
	};
	m_raid_window.Attach(m_windows, m_raid, m_game_values, std::move(raid_window_host));
	m_windows.Show(RaidWindow::OptionsScreen, false);
	if (m_windows.Shown(RaidWindow::Screen) && RaidAllowed())
		m_raid_window.Activate();
	else
		m_windows.Show(RaidWindow::Screen, false);
	AttachBotsWindow();
	AttachQuestJournal();
	// CAAWnd made (Init with our class's abilities); CDisplay_ActivateMainUI leaves it down.
	AAWindow::Host aa_host;
	aa_host.send = [this](const std::string &text) { m_zone.SendAltAdv(text); };
	aa_host.world_expansions = [this] { return m_world.Expansions(); };
	aa_host.set_percentage = [this](int percent) { m_zone.EditProfile().aa_percentage = static_cast<int8_t>(percent); };
	// Hotkey: the ability onto the cursor, as CCursorAttachment::Activate type 4 (not over an item or
	// coins on the cursor, as the other buttons' holds).
	aa_host.hotkey = [this](int id) {
		if (!m_zone.Items().count(Inventory::Cursor) && !Inventory::CursorMoneyType(m_zone.Profile()))
			AttachAltAbility(m_windows, m_window_state, id);
	};
	m_aa_window.Attach(m_windows, m_game_values, std::move(aa_host));
	m_windows.Show(AAWindow::Screen, false);
	m_windows.TakeChanged();
	SpellBook::Host host;
	host.change_stance = [this](uint8_t stance) { ChangeStance(stance); };
	host.moving_forward = [this] { return m_zone_view && m_zone_view->Movement().speed > 0; };
	host.mounted = [this] { return m_mounts.Mounted(); };
	host.mount_still = [this] { return m_zone_view && m_zone_view->Movement().speed == 0; };
	host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	host.auto_attack_off = [this] { AutoAttackOff(12371); }; // "Auto attack is off."
	SpellCast::Host cast_host;
	cast_host.target = [this] { return m_game_values.target; };
	cast_host.set_target = [this](uint16_t id) { m_game_values.target = id; };
	cast_host.can_see = [this](uint16_t id) { return CanSee(id); };
	cast_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	cast_host.total = [this](int spa) { return m_buffs.Total(spa, true); };
	cast_host.stunned = [this] { return m_stunned; };
	cast_host.buffs = &m_buffs;
	cast_host.ruleset = [this] { return m_world.ServerType(); };
	cast_host.aa_cast_modifier = [this](const SpellInfo &spell) {
		return AltAdv::CastingTimeModifier(m_game_values.AltAdvCharacter(), spell);
	};
	cast_host.others_busy = [this] {
		return m_containers.Combining() || m_merchant.Busy() || m_loot.Busy() || m_ground.Busy() || m_abilities.Busy() ||
		       m_poison_waiting;
	};
	cast_host.others_waiting = [this] {
		return m_merchant.Waiting() || m_train.Waiting() || m_loot.Waiting() || m_ground.Waiting() || m_poison_waiting;
	};
	cast_host.ok_to_transact = [this] { return IsOkToTransact(); };
	cast_host.end_invisibility = [this] { m_abilities.CastEndsInvisibility(); };
	m_spell_cast.Attach(m_windows, m_zone, m_ui.spells, m_ui.eqstr, std::move(cast_host));
	m_buffs.Attach(m_zone, m_ui.spells, m_ui.eqstr, [this](const std::string &text, int type) { ChatOut(text, type); });
	m_buffs.effects = [this](const SpellInfo &spell, int slot, int level, bool landed) {
		BuffEffect(spell, slot, level, landed);
	};
	m_buffs.allowed = [this](uint16_t caster, int spell) { return SpellAllowedToAttack(caster, spell); };
	m_buffs.grouped = [this](const std::string &name) { return m_group.IsAGroupMember(name); };
	m_buffs.ruleset = [this] { return m_world.ServerType(); };
	m_buffs.harmed = [this] {
		for (int spa : {12, 28, 29})
			m_buffs.RemoveAffect(spa);
		m_abilities.Hit();
	};
	Mounts::Host mounts_host;
	mounts_host.say = [this](uint32_t id, const std::string &fallback, int type) { ChatOut(EqString(id, fallback), type); };
	mounts_host.has_affect = [this](int spa) { return m_buffs.HasAffect(spa); };
	mounts_host.remove_affect = [this](int spa) { return m_buffs.RemoveAffect(spa); };
	m_mounts.Attach(m_zone, std::move(mounts_host));
	m_book.Attach(m_windows, m_text);
	m_game_values.buffs = &m_buffs;
	m_spell_book.Attach(m_windows, m_window_state, m_zone, m_game_values, m_spell_cast, m_ui.spells, m_ui.eqstr,
		std::move(host));
	if (!reload)
		m_spell_book.Reset();
	m_game_values.spell_book = &m_spell_book;
	m_game_values.spell_cast = &m_spell_cast;
	// No layout to read (no character name yet): the chat windows without one.
	if (!m_windows.Find(ChatManager::MainScreen)) {
		BuildChats(nullptr);
		m_chats.ShowAll();
	}
	m_text_entry.Attach(m_windows);
	auto bag_sound = [this](int wave) {
		if (m_sound)
			m_sound->PlayWave(wave);
	};
	Containers::Host bag_host;
	bag_host.sound = bag_sound;
	bag_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	m_containers.Attach(m_windows, m_zone, m_game_values, std::move(bag_host)); // the bag windows hidden
	BankWindow::Host bank_host;
	bank_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	bank_host.save = [this] { SavePC(0x19); };     // CBankWnd::Deactivate, LeaveBankMode
	bank_host.close_bags = [this] { m_containers.CloseAll(); };
	bank_host.music = [this](bool on) {
		if (m_sound)
			m_sound->SetMusicSelection(audio::EqSound::Bank, on);
	};
	bank_host.make_visible = [this] { m_abilities.MakeMeVisible(); };
	m_bank.Attach(m_windows, m_zone, m_window_state, m_game_values, m_ui.eqstr, std::move(bank_host)); // hidden too
	MerchantWindow::Host merchant_host;
	merchant_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	merchant_host.save = [this] { SavePC(0x14); }; // CMerchantWnd::Deactivate
	merchant_host.sound = bag_sound;
	merchant_host.close_bag = [this](int16_t slot) { m_containers.Close(slot); };
	merchant_host.clear_target = [this] { m_game_values.target = 0; }; // pinstTarget, not the zone's
	merchant_host.music = [this](bool on) {
		if (m_sound)
			m_sound->SetMusicSelection(audio::EqSound::Merchant, on);
	};
	m_merchant.Attach(m_windows, m_zone, m_window_state, m_game_values, std::move(merchant_host));
	TrainWindow::Host train_host;
	train_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	train_host.music = [this](bool on) {
		if (m_sound)
			m_sound->SetMusicSelection(audio::EqSound::Trainer, on);
	};
	train_host.clear_target = [this] { m_game_values.target = 0; }; // pinstTarget
	m_train.Attach(m_windows, m_zone, m_ui.eqstr, std::move(train_host));
	LootWindow::Host loot_host;
	loot_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	loot_host.save = [this] { SavePC(0x15); };     // CLootWnd::fn_releaseloot
	loot_host.sound = bag_sound;
	loot_host.change_stance = [this](uint8_t stance) { ChangeStance(stance); };
	loot_host.clear_target = [this] { m_game_values.target = 0; };
	loot_host.height = [this](uint16_t id) { return m_zone_view ? m_zone_view->CenterHeight(id) : 0.0f; };
	loot_host.dead = [this] { return m_dead; };
	loot_host.make_visible = [this] { m_abilities.MakeMeVisible(); };
	loot_host.zone_waiting = [this] { return ZoneAnswerWaiting(); };
	loot_host.on_vehicle = [this] { return m_zone_view && m_zone_view->Vehicle() != 0; };
	m_loot.Attach(m_windows, m_zone, m_window_state, m_game_values, std::move(loot_host));
	m_loot.loot_no_drop = m_config.loot_no_drop;
	TradeWindow::Host trade_host;
	trade_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	trade_host.save = [this] { SavePC(0x10); };    // CTradeWnd::CompleteTrade
	trade_host.set_target = [this](uint16_t id) { m_game_values.target = id; };
	trade_host.height = [this](uint16_t id) { return m_zone_view ? m_zone_view->CenterHeight(id) : 0.0f; };
	// msg_req_trade: busy too while auto attack's on.
	trade_host.ok_to_transact = [this] { return IsOkToTransact() && !m_attack; };
	trade_host.refusal = [this](const std::string &name) -> uint8_t {
		// msg_req_trade: 'b' with no one; 'c' with party members only, unless they're in ours.
		if (m_trade_with == 0)
			return 'b';
		if (m_trade_with == 1 && !(m_group.InGroup() && m_group.IsAGroupMember(name)))
			return 'c';
		return 0;
	};
	m_trade.Attach(m_windows, m_zone, m_window_state, m_game_values, std::move(trade_host));
	GroundItems::Host ground_host;
	ground_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	ground_host.open_inventory = [this] { m_windows.Show("InventoryWindow", true); };
	ground_host.world_container_open = [this] { return m_containers.WorldOpen(); };
	ground_host.open_world_container = [this](const ZoneWorldContainer &world) { m_containers.OpenWorld(world, m_now_ms); };
	m_ground.Attach(m_windows, m_zone, m_window_state, m_game_values, std::move(ground_host));
	m_ground.fast_drop = m_config.fast_drop;
	OptionsWindow::Host options_host;
	options_host.eqstr = [this](uint32_t id, const std::string &fallback) { return EqString(id, fallback); };
	options_host.chat = [this](const std::string &text, int type) { ChatOut(text, type); };
	options_host.saved = [this](int id, bool alternate, uint32_t key) { SaveKeyBinding(id, alternate, key); };
	options_host.reset = [this] { ResetKeyBindings(); };
	options_host.user_color = [this](int index) { return m_chat_colors.User(index); };
	options_host.save_color = [this](int index, uint32_t rgb) { SaveUserColor(index, rgb); };
	options_host.pick_color = [this](uint32_t color, std::function<void(uint32_t)> done) {
		m_color_picker.Activate(color, std::move(done));
	};
	options_host.general = [this](OptionsWindow::Host::General setting) { return GeneralOption(setting); };
	options_host.set_general = [this](OptionsWindow::Host::General setting, int value) {
		SetGeneralOption(setting, value);
	};
	options_host.display = [this](OptionsWindow::Host::Display setting) { return DisplayOption(setting); };
	options_host.set_display = [this](OptionsWindow::Host::Display setting, float value) {
		SetDisplayOption(setting, value);
	};
	options_host.mouse = [this](OptionsWindow::Host::Mouse setting) { return MouseOption(setting); };
	options_host.set_mouse = [this](OptionsWindow::Host::Mouse setting, int value) { SetMouseOption(setting, value); };
	options_host.filters = &m_filters;
	options_host.filters_changed = [this] { FiltersChanged(); };
	m_options.Attach(m_windows, m_key_bindings, std::move(options_host));
	LoadskinWindow::Host loadskin_host;
	loadskin_host.skins = [this] { return SidlSkinNames(m_ui.eq_dir); };
	loadskin_host.loadskin = [this](const std::string &text) { LoadSkin(text); };
	m_loadskin.Attach(m_windows, std::move(loadskin_host));
	VideoModesWindow::Host video_host;
	video_host.modes = m_ui.video_modes;
	video_host.current = [this] { return CurrentVideoMode(); };
	video_host.accept = [this](const VideoMode &mode) { ChangeVideoMode(mode, true); };
	m_video_modes.Attach(m_windows, m_ui.eqstr, std::move(video_host));
	// CGemsGameWnd made, its high scores read (chs.dat, in eqgame's folder: the UI ini's here).
	GemsGame::Host gems_host;
	gems_host.rand = [this] { return Rand(); };
	gems_host.sound = [this](int wave) {
		if (m_zone_view)
			m_zone_view->PlayActorSound(m_zone.MySpawnId(), wave);
	};
	gems_host.now_ms = [this] { return m_now_ms; };
	gems_host.name = [this] { return m_zone.Profile().name; };
	if (!m_config.ui_dir.empty())
		gems_host.scores_path = m_config.ui_dir + "/chs.dat";
	m_gems.Attach(m_windows, std::move(gems_host));
	// CTimeLeftWnd, made and activated only for a session length above 0 (DAT_00807dcc).
	if (!m_time_left.Made() && m_config.session_seconds > 0)
		m_time_left.Make(m_config.session_seconds, m_now_ms);
	KeyMapUpdated();
	m_windows.TakeChanged();
}

bool FrontEnd::StartUiLayout()
{
	if (m_ui_layout_path.empty() || !m_config.default_ui)
		return false;
	IniFile ini;
	if (ini.Load(m_ui_layout_path))
		return false;
	{
		std::ofstream file(m_ui_layout_path, std::ios::trunc);
		file << m_config.default_ui;
	}
	if (!ini.Load(m_ui_layout_path)) {
		Log("UI: couldn't write " + m_ui_layout_path);
		return false;
	}
	// Whoever it came from may have had no spells. BuildZoneWindows hides the gems of those who don't.
	ini.Set("CastSpellWnd", "Show", "1");
	ini.Save(m_ui_layout_path);
	Log("UI: a new layout, " + m_ui_layout_path);
	return true;
}

void FrontEnd::SaveUiLayout()
{
	if (m_ui_layout_path.empty())
		return;
	IniFile ini;
	ini.Load(m_ui_layout_path); // keep what we don't manage
	StorePetbars(ini);
	m_windows.Store(ini);
	m_chats.Store(ini); // CChatManager::Deactivate's [ChatManager]
	if (!ini.Save(m_ui_layout_path))
		Log("UI: couldn't write " + m_ui_layout_path);
}

std::string FrontEnd::LayoutSkin()
{
	// InitNewUI in the game: LoadStringFromUIIniFile("Main", "UISkin", "Default"), and
	// SaveToUIIniFile of what it got.
	if (m_ui_layout_path.empty())
		return m_skin_name;
	IniFile ini;
	ini.Load(m_ui_layout_path);
	std::string skin = ini.Get("Main", "UISkin", "Default");
	ini.Set("Main", "UISkin", skin);
	if (!ini.Save(m_ui_layout_path))
		Log("UI: couldn't write " + m_ui_layout_path);
	return skin;
}

void FrontEnd::LoadSkin()
{
	// ReloadUI's InitNewUI, then CXWndManager::IsAllValid: a window that asked for a child the skin
	// hasn't, eqstr 3146 in place of InitNewUI's own line.
	if (!UseSkin(LayoutSkin(), m_ui_message))
		return;
	std::vector<std::string> missing = MissingWindowChildren(*m_ui.definitions);
	if (missing.empty())
		return;
	for (const std::string &child : missing)
		Log("UI: Error: " + child);
	m_ui_message = EqString(3146, "Your XML files are not compatible with current EverQuest files, certain windows may "
	                              "not perform correctly.  Use \"/loadskin Default 1\" to load the EverQuest default skin.");
}

bool FrontEnd::UseSkin(const std::string &name, std::string &message)
{
	if (m_ui.eq_dir.empty())
		return false;
	auto skin = std::make_unique<SidlSkin>();
	std::string line, error;
	if (!LoadSidlSkin(m_ui.eq_dir, name, *skin, line, error, m_zone.Self().gm != 0)) {
		// InitNewUI: not even the default skin loads: a message box and the game ends.
		Log("UI: skin " + name + ": " + error);
		if (m_ui.fatal)
			m_ui.fatal("Error in XML", "Error in your GUI XML files.  Check Gnomebrew.log.");
		m_quit = true;
		return false;
	}
	if (skin->fell_back)
		Log("UI: skin " + name + ": " + error + "; the default skin instead");
	message = line;
	for (const auto &warning : skin->definitions->Warnings())
		Log("SIDL: " + warning);
	// Our own windows' screens, as the constructor adds them to the host's.
	if (m_config.char_select_anim_window && m_charselect_view)
		CharSelectAnimWindow::AddDefinitions(*skin->definitions);
	WindowManager::AddDefinitions(*skin->definitions);
	StmlWindows::AddDefinitions(*skin->definitions);
	if (m_ui.bots)
		BotsWindow::AddDefinitions(*skin->definitions);
	QuestJournal::AddDefinitions(*skin->definitions);
	m_ui.definitions = skin->definitions.get();
	m_ui.textures = skin->textures.get();
	m_retired_skin = std::move(m_skin);
	m_skin = std::move(skin);
	m_skin_name = name;
	ForgetSkinWindows();
	Log("UI: skin " + name);
	return true;
}

void FrontEnd::ForgetSkinWindows()
{
	// Character select's and creation's windows, built again from the new skin when next wanted
	// (character select's own is built each time it's entered).
	m_confirm.built = false;
	m_confirm.window = SidlWindow{};
	m_charselect = SidlWindow{};
	m_explore_window = SidlWindow{};
	m_anim_window.reset();
	m_creation.reset();
}

void FrontEnd::DeactivateMainUI()
{
	// CDisplay_DeactivateMainUI (@004a7705), each window's Deactivate (vtable 0x88), in its order;
	// the rest are only taken down, which building them again does. The confirmation dialog goes
	// with CleanUpNewUI, unanswered.
	m_question.open = false;
	m_question.answer = nullptr;
	m_rez_asking = false;
	m_destroy_until_ms = 0;
	m_gems.Deactivate();
	m_inspect.Deactivate();
	m_tracking.Deactivate();
	m_bazaar.Deactivate();
	m_bazaar_search.Deactivate();
	m_trade.Deactivate(); // the trade and give windows
	m_merchant.Deactivate();
	m_loot.Died(); // CLootWnd::DoorLoading_(1): Deactivate and fn_releaseloot
	m_bank.Deactivate(false);
	m_spell_book.Deactivate();
	m_train.Deactivate();
	DeactivateFacePick();
}

void FrontEnd::ActivateMainUI()
{
	// CDisplay_ActivateMainUI: the help window's page, the alarm window, and the line InitNewUI
	// or ReloadUI left (DAT_0063b3c4, never cleared) in the chat, red (print_chat_dsp_chat 0xd).
	m_help_window.SetFile(HelpWindow::File);
	m_alarm.Activate();
	if (!m_ui_message.empty())
		ChatOut(m_ui_message, ChatType::Red);
}

VideoMode FrontEnd::CurrentVideoMode() const
{
	VideoMode mode = m_ui.video_mode ? m_ui.video_mode() : VideoMode{};
	mode.width = m_game_width;
	mode.height = m_game_height;
	return mode;
}

void FrontEnd::ChangeVideoMode(const VideoMode &mode, bool confirm)
{
	// CVideoModesWnd::WndNotification's Accept: the mode we're in kept, DeactivateMainUI, and the
	// switch (the host's, between frames). RestoreOldMode is the same with the kept mode and no
	// question after.
	if (m_mode_request.pending || (confirm && m_mode_request.asking))
		return;
	if (confirm)
		m_old_mode = CurrentVideoMode();
	DeactivateMainUI();
	m_mode_request.pending = true;
	m_mode_request.confirm = confirm;
	m_mode_request.mode = mode;
}

void FrontEnd::VideoModeChanged(const VideoMode &mode)
{
	// CXWndManager's ScreenWidth and ScreenHeight, ReadViewportSettingFromINI, the mode written to
	// the ini ([VideoMode] in eqclient.ini, our [Display]), UpdateCameraAfterModeSwitch (the view
	// takes its rectangle's aspect each frame), ActivateMainUI, and for Accept the 15 s question.
	SetGameResolution(mode.width, mode.height);
	m_windows.SetScreenSize(m_game_width, m_game_height);
	m_retained_ui.Invalidate();
	if (m_windows_built)
		ReadViewport();
	SaveSetting("Display", "Width", m_game_width);
	SaveSetting("Display", "Height", m_game_height);
	if (m_screen == Screen::Zone) // not the OPTIONS screen's, before there's a game
		ActivateMainUI();
	bool confirm = m_mode_request.confirm;
	m_mode_request.confirm = false;
	if (!confirm)
		return;
	// CConfirmationDialog::Activate(0x1f, 15000, 6682): No, or no answer, is RestoreOldMode.
	m_mode_request.asking = AskInGame(EqString(6682, "Do you want to use this mode? (You have 15 seconds to decide.)"),
		15000, [this](bool yes) {
			m_mode_request.asking = false;
			if (!yes)
				ChangeVideoMode(m_old_mode, false);
		});
}

void FrontEnd::ReloadUI(bool use_ini)
{
	// CDisplay::ReloadUI (@004a1465), DAT_0062a78c (the windows' settings read from the UI ini and
	// written to it: LoadIniInfo, StoreIniInfo) set to use_ini while it runs. DeactivateMainUI keeps
	// them, and CChatManager::Deactivate its [ChatManager], which nothing gates.
	if (!m_windows_built || !m_ui.definitions)
		return;
	m_ini_storage = use_ini;
	if (!m_ui_layout_path.empty()) {
		IniFile ini;
		ini.Load(m_ui_layout_path);
		if (use_ini) {
			StorePetbars(ini);
			m_windows.Store(ini);
		}
		m_chats.Store(ini);
		if (!ini.Save(m_ui_layout_path))
			Log("UI: couldn't write " + m_ui_layout_path);
	}
	DeactivateMainUI();
	m_chats.Cleanup(); // CleanUpNewUI's CDisplay_CleanGameUI: the chat windows and what they held
	// CleanUpNewUI, InitNewUI (the UI ini's skin, read from disk again even when it's the same),
	// and InitializeGameUserInterface.
	LoadSkin();
	BuildZoneWindows(true, use_ini);
	ActivateMainUI();
	m_ini_storage = true;
}

void FrontEnd::SetChatFont(int font)
{
	// CChatWindow::SetChatFont on the active window, kept as CChatManager::Deactivate keeps it
	// ([ChatManager] ChatWindow<n>_FontStyle in the UI ini).
	ActiveChat().SetFont(font);
	SaveUiLayout();
}

void FrontEnd::SaveCustom()
{
	m_window_state.hot_buttons_changed = m_window_state.socials_changed = false;
	if (m_hot_buttons_path.empty())
		return;
	IniFile ini;
	ini.Load(m_hot_buttons_path); // keep the rest of the character's ini
	StoreHotButtons(ini, m_window_state);
	StoreSocials(ini, m_window_state);
	m_abilities.Store(ini);
	m_friends.Store(ini);
	m_inspect.Store(ini);
	if (!ini.Save(m_hot_buttons_path))
		Log("UI: couldn't write " + m_hot_buttons_path);
}

void FrontEnd::SaveDebugSettings()
{
	if (m_config.settings_ini.empty())
		return;
	IniFile ini;
	ini.Load(m_config.settings_ini); // keep the host's settings
	m_debug.Store(ini);
	if (!ini.Save(m_config.settings_ini))
		Log("debug menu: couldn't write " + m_config.settings_ini);
}

bool FrontEnd::BuffSpellInfo(const std::string &control, const std::string &window)
{
	// CBuffWindow::HandleSpellInfoDisplay: a buff of a spell we know toggles the item display with
	// the spell's name and icon only (SetSpell's second argument 0).
	if (window != "BuffWindow" || control.rfind("Buff", 0) != 0)
		return false;
	int slot = std::atoi(control.c_str() + 4);
	if (m_buffs.SlotSpell(slot))
		ToggleSpellDisplay(m_windows, m_game_values, m_window_state, m_buffs.Slot(slot).spell, false);
	return true;
}

void FrontEnd::DestroyHeld()
{
	// CInventoryWnd_DestroyHeld (@00421637): with FastItemDestroy off, the confirmation dialog
	// (category 5, 10 s) asks about the item on the cursor (eqstr 2043) or the coins (2061).
	const ZoneProfile &me = m_zone.Profile();
	auto held = m_zone.Items().find(Inventory::Cursor);
	if (m_fast_item_destroy) {
		DestroyHeldItemOrMoney();
		return;
	}
	std::string question;
	if (held != m_zone.Items().end())
		question = FormatEqString(m_ui.eqstr, 2043, "Are you absolutely sure you want to destroy your %1?", {held->second.name});
	else if (Inventory::CursorMoneyType(me))
		question = EqString(2061, "Are you absolutely sure you want to destroy the money you are holding?");
	else
		return;
	SidlWindow *dialog = m_windows.Find("ConfirmationDialogBox");
	if (!dialog || m_windows.Shown("ConfirmationDialogBox"))
		return;
	for (const char *id : {"Yes_Button", "No_Button"})
		if (SidlWindow::Control *button = dialog->Find(id))
			button->visible = true;
	if (SidlWindow::Control *ok = dialog->Find("OK_Button"))
		ok->visible = false;
	if (SidlWindow::Control *text = dialog->Find("TextOutput")) {
		text->text = question;
		text->scroll_pos = 0;
	}
	const Rect &r = dialog->Bounds();
	m_windows.MoveTo("ConfirmationDialogBox", (m_windows.ScreenWidth() - r.w) / 2, (m_windows.ScreenHeight() - r.h) / 2);
	m_windows.Show("ConfirmationDialogBox", true);
	m_windows.Raise("ConfirmationDialogBox");
	m_destroy_until_ms = m_now_ms + 10000;
}

bool FrontEnd::AskInGame(const std::string &text, uint32_t timeout_ms, std::function<void(bool)> answer, bool ok_only)
{
	SidlWindow *dialog = m_windows.Find("ConfirmationDialogBox");
	if (!dialog || m_windows.Shown("ConfirmationDialogBox"))
		return false;
	for (const char *id : {"Yes_Button", "No_Button"})
		if (SidlWindow::Control *button = dialog->Find(id))
			button->visible = !ok_only;
	if (SidlWindow::Control *ok = dialog->Find("OK_Button"))
		ok->visible = ok_only;
	if (SidlWindow::Control *output = dialog->Find("TextOutput")) {
		output->text = text;
		output->scroll_pos = 0;
	}
	const Rect &r = dialog->Bounds();
	m_windows.MoveTo("ConfirmationDialogBox", (m_windows.ScreenWidth() - r.w) / 2, (m_windows.ScreenHeight() - r.h) / 2);
	m_windows.Show("ConfirmationDialogBox", true);
	m_windows.Raise("ConfirmationDialogBox");
	m_question.open = true;
	m_question.until_ms = timeout_ms ? m_now_ms + timeout_ms : 0;
	m_question.answer = std::move(answer);
	return true;
}

void FrontEnd::TellInGame(const std::string &text)
{
	if (m_question.open)
		AnswerInGame(false);
	if (m_destroy_until_ms) {
		m_destroy_until_ms = 0;
		m_windows.Show("ConfirmationDialogBox", false);
	}
	m_spell_book.CancelConfirmation();
	m_loot.CancelConfirmation();
	m_ground.CancelConfirmation();
	AskInGame(text, 0, nullptr, true);
}

void FrontEnd::AnswerInGame(bool yes)
{
	if (!m_question.open)
		return;
	m_question.open = false;
	m_windows.Show("ConfirmationDialogBox", false);
	auto answer = std::move(m_question.answer);
	m_question.answer = nullptr;
	if (answer)
		answer(yes);
}

void FrontEnd::DestroyHeldItemOrMoney()
{
	// EQ_PC::DestroyHeldItemOrMoney (@004d0d88): the item on the cursor goes (OP_MoveItem from the
	// cursor to -1, no count), or the biggest coin's pile (OP_MoveCoin from the cursor to -1) and
	// every coin on the cursor with it.
	std::map<int16_t, ZoneItem> &items = m_zone.EditItems();
	if (auto held = items.find(Inventory::Cursor); held != items.end()) {
		items.erase(held);
		m_zone.MoveItem(Inventory::Cursor, -1, 0);
		return;
	}
	ZoneProfile &me = m_zone.EditProfile();
	int32_t coins[4] = {me.cursor_copper, me.cursor_silver, me.cursor_gold, me.cursor_platinum};
	for (int coin = 3; coin >= 0; --coin)
		if (coins[coin] > 0) {
			m_zone.MoveCoin(0, -1, coin, coin, coins[coin]);
			me.cursor_platinum = me.cursor_gold = me.cursor_silver = me.cursor_copper = 0;
			return;
		}
}

void FrontEnd::DrawBuffTooltips(Canvas &canvas, int mouse_x, int mouse_y)
{
	// CBuffWindow::PostDraw (@004095fe): with the mouse over the buff window, each button's tooltip
	// by its top right, 5 in, each column's a little further left than the last (its number times
	// the button's width over the columns) and down 15 a column, back up every third.
	if (m_windows.ScreenAt(mouse_x, mouse_y) != "BuffWindow")
		return;
	const SidlWindow *wnd = m_windows.Find("BuffWindow");
	const SidlWindow::Control *first = wnd ? wnd->Find("Buff0") : nullptr;
	if (!first || wnd->Minimized())
		return;
	const Rect &c = wnd->Root().client;
	int w = first->def->rect.w + 1, h = first->def->rect.h + 1;
	int columns = c.w / w, rows = c.h / h;
	if (columns <= 0)
		return;
	int step = w / columns, n = 0;
	for (int column = 0; column < columns; ++column)
		for (int row = 0; row < rows && n < Buffs::Slots; ++row, ++n) {
			const SidlWindow::Control *button = wnd->Find("Buff" + std::to_string(n));
			if (button && !button->tooltip.empty())
				m_windows.DrawTooltip(canvas, m_text, button->tooltip, button->def->font,
					button->rect.Right() - column * step - 5, (column % 3) * 15 + button->rect.y, false);
		}
}

void FrontEnd::HandleWindowClicks()
{
	// Nothing goes on the cursor over an item or coins (CCursorAttachment::IsOkToActivate).
	for (const auto &hold : m_windows.TakeHolds())
		if (hold.window != InspectWindow::Screen && !m_zone.Items().count(Inventory::Cursor) &&
		    !Inventory::CursorMoneyType(m_zone.Profile())) {
			// CInvSlot::HandleLButtonHeld: an inventory slot's item hot button (0..29).
			if (int slot = InvSlotAt(m_windows, hold.window, hold.control); slot >= 0) {
				AttachItemSlot(m_windows, m_window_state, slot);
				continue;
			}
			GameWindowHold(m_windows, m_window_state, hold.window, hold.control);
		}
	for (const auto &click : m_windows.TakeRightClicks()) {
		// The inspect window's slots (8000..8030) take nothing (CInvSlot::HandleRButtonUp).
		if (click.window == InspectWindow::Screen)
			continue;
		if (m_spell_book.RightClick(click.window, click.control))
			continue;
		if (m_bazaar_search.RightClick(click.window, click.control)) // CListWnd's 3 on a result
			continue;
		if (m_abilities.RightClick(click.window, click.control)) // the skill select window
			continue;
		// A corpse's slot: into the inventory (RequestLootSlot's auto loot).
		if (m_loot.RightClick(click.window, click.control, m_now_ms))
			continue;
		// CInvSlot::HandleRButtonUp: a bag's window opens or closes, with no Shift, Ctrl or Alt
		// down, nothing waiting on the zone and no spell being cast (but a bard's song).
		// Under 1000, a common item in the cursor, worn or general slots is eaten, drunk or clicked
		// (CInvSlot_DoDrinkEatPoison).
		if (int slot = InvSlotAt(m_windows, click.window, click.control); slot >= 0) {
			ItemSlotRightClick(slot, click.shift, click.ctrl, click.alt);
			continue;
		}
		// DoHotButtonRightClick on an AA ability: CAAWnd::Activate and ShowAbility.
		if (int id = HotButtonAltAbility(m_window_state, click.window, click.control); id >= 0) {
			m_aa_window.Activate();
			m_aa_window.ShowAbility(id);
			continue;
		}
		// DoHotButtonRightClick: an item's slot right clicked, a spell gem's gem (forgotten).
		WindowButton action = GameWindowRightClick(m_windows, m_window_state, click.window, click.control);
		if (action.item_slot >= 0)
			ItemSlotRightClick(action.item_slot, false, false, false);
		else if (action.window == "CastSpellWnd")
			m_spell_book.RightClick(action.window, action.control);
		else if (action.window == "ActionsWindow")
			m_abilities.RightClick(action.window, action.control);
	}
	// The right button held: a slot's item, a book slot's, a gem's or a buff's spell in the item
	// display; let go, it closes (WndNotification's 0x17 and 0x19).
	// A spell hot button's gem: its gem's (CHotButtonWnd::WndNotification's 0x17 and 0x19).
	auto as_gem = [this](WindowManager::Click c) {
		if (c.window == "HotButtonWnd" && c.control.rfind("HB_SpellGem", 0) == 0) {
			int n = std::atoi(c.control.c_str() + 11) - 1;
			const HotButton &b = m_window_state.hot_buttons[m_window_state.hot_button_page * HotButtonsPerPage + std::clamp(n, 0, 9)];
			if (n >= 0 && n < HotButtonsPerPage && b.type == HotButton::Spell)
				return WindowManager::Click{"CastSpellWnd", "CSPW_Spell" + std::to_string(b.value)};
		}
		return c;
	};
	for (auto hold : m_windows.TakeRightHolds()) {
		hold = as_gem(hold);
		if (m_spell_book.RightHold(hold.window, hold.control) || BuffSpellInfo(hold.control, hold.window))
			continue;
		ShowItemDisplay(m_windows, m_game_values, m_window_state, hold.window, hold.control);
	}
	for (auto release : m_windows.TakeRightReleases()) {
		release = as_gem(release);
		if (m_spell_book.RightRelease(release.window, release.control) || BuffSpellInfo(release.control, release.window))
			continue;
		GameWindowRightRelease(m_windows, release.window, release.control);
	}
	for (WindowManager::Click click : m_windows.TakeClicks()) {
		if (m_quest_journal.Click(click.window, click.control)) // its links are an STML box's too
			continue;
		if (m_stml_windows.Click(click.window, click.control)) // a link in an STML box
			continue;
		if (click.window == "SkillsSelectWindow" && m_abilities.Click(click.window, click.control, m_now_ms))
			continue;
		if (m_color_picker.Click(click.window, click.control))
			continue;
		// The inspect window's Done; its slots do nothing, Alt or not (CInvSlot::HandleLButtonUp).
		if (m_inspect.Click(click.window, click.control) || m_tracking.Click(click.window, click.control))
			continue;
		// The Options window's keyboard page, and the question about its defaults.
		if (m_options.Click(click.window, click.control, m_now_ms))
			continue;
		// Alt+click on a slot shows its item and does nothing else (CInvSlot::HandleLButtonUp).
		if (click.alt && ShowItemDisplay(m_windows, m_game_values, m_window_state, click.window, click.control))
			continue;
		// Shift+click on an item while typing in the chat links it there, with nothing on the
		// cursor (ours; eqgame links from the item display's icon only).
		if (click.shift && m_chats.Typing() && !m_zone.Items().count(Inventory::Cursor))
			if (const ZoneItem *item = SlotItem(m_windows, m_game_values, click.window, click.control)) {
				m_chats.Typing()->AddItemTag(item->id, item->name);
				continue;
			}
		// The item display's icon links its item in the chat (CItemDisplayWnd::WndNotification).
		if (click.window == "ItemDisplayWindow" && click.control == "IconButton") {
			// CEditWnd::AddItemTag on the active window's input (GetActiveChatWindow).
			if (m_window_state.display_item.id && ActiveChat().Attached()) {
				m_windows.Show(m_chats.Active().screen, true);
				ActiveChat().AddItemTag(m_window_state.display_item.id, m_window_state.display_item.name);
			}
			continue;
		}
		// A corpse's slots and Done, and the confirmation dialog when it's asking about a NO DROP
		// item, or about dropping one on the ground.
		if (m_loot.Click(click.window, click.control, m_now_ms) || m_ground.Click(click.window, click.control))
			continue;
		// The inventory's Destroy, and the confirmation dialog asking about it.
		if (click.window == "InventoryWindow" && click.control == "IW_Destroy") {
			DestroyHeld();
			continue;
		}
		if (click.window == "ConfirmationDialogBox" && m_question.open) {
			if (click.control == "Yes_Button" || click.control == "No_Button" || click.control == "OK_Button")
				AnswerInGame(click.control == "Yes_Button");
			continue;
		}
		if (click.window == "ConfirmationDialogBox" && m_destroy_until_ms) {
			if (click.control == "Yes_Button") // ProcessYes's 5
				DestroyHeldItemOrMoney();
			if (click.control == "Yes_Button" || click.control == "No_Button" || click.control == "OK_Button") {
				m_destroy_until_ms = 0;
				m_windows.Show("ConfirmationDialogBox", false);
			}
			continue;
		}
		// The spellbook, the gems and the confirmation dialog.
		if (m_spell_book.Click(click.window, click.control, click.alt, m_now_ms))
			continue;
		// A bag window's Done and Combine, the bank's Done, the merchant's Buy, Sell and Done.
		if (m_containers.Click(click.window, click.control) || m_bank.Click(click.window, click.control) ||
		    m_merchant.Click(click.window, click.control, click.shift, click.ctrl) || m_train.Click(click.window, click.control) ||
		    m_raid_window.Click(click.window, click.control) || m_aa_window.Click(click.window, click.control) ||
		    m_pet_window.Click(click.window, click.control) || m_friends.Click(click.window, click.control) ||
		    m_text_entry.Click(click.window, click.control) || m_bug_report.Click(click.window, click.control) ||
		    m_feedback.Click(click.window, click.control) || m_alarm.Click(click.window, click.control) ||
		    m_help_window.Click(click.window, click.control) || m_loadskin.Click(click.window, click.control) ||
		    m_video_modes.Click(click.window, click.control) || FacePickClick(click.window, click.control) ||
		    m_gems.Click(click.window, click.control) || m_bots_window.Click(click.window, click.control))
			continue;
		// CInventoryWnd::WndNotification: the Alt. Adv. button opens the AA window, or closes it.
		if (click.window == "InventoryWindow" && click.control == "IW_AltAdvBtn") {
			m_aa_window.Toggle();
			continue;
		}
		// The bazaar window's slots (7000..7079: ProcessBazaarItemSelection), its buttons, and the
		// search window's.
		if (m_bazaar.SlotClick(click.window, click.control) ||
		    m_bazaar.Click(click.window, click.control, click.shift, click.ctrl) ||
		    m_bazaar_search.Click(click.window, click.control))
			continue;
		// While a merchant's up, a slot anywhere is picked to buy or sell (CInvSlot::HandleLButtonUp),
		// but not while we cast (the slots do nothing then: InventoryClick).
		if (!m_window_state.casting && m_merchant.SlotClick(click.window, click.control))
			continue;
		// The trade and give windows' buttons.
		if (m_trade.Click(click.window, click.control))
			continue;
		// The inventory's slots and character view, the money buttons, and the quantity window's Accept.
		InventoryClickResult moved;
		m_window_state.world_container = m_containers.World();
		if (MoneyClick(m_windows, m_window_state, m_zone, click.window, click.control, click.shift, click.ctrl, moved) ||
		    InventoryClick(m_windows, m_window_state, m_zone, click.window, click.control, click.shift, click.ctrl, moved)) {
			if (moved.sound && m_sound)
				m_sound->PlayWave(0x92);
			if (moved.coin_sound && m_sound)
				m_sound->PlayWave(0x8a);
			if (moved.message)
				ChatOut(EqString(moved.message, Inventory::MessageText(moved.message)), moved.message_color);
			if (moved.trade_changed)
				m_trade.ItemChanged();
			if (moved.close_bag >= 0)
				m_containers.Close(moved.close_bag);
			// The quantity window's edit box takes the keys from the others.
			if (m_windows.Shown("QuantityWnd")) {
				if (ChatWindow *chat = m_chats.Typing())
					chat->Close();
				if (SidlWindow *social_editor = m_windows.Find("SocialEditWnd"))
					social_editor->Focus("");
			}
			continue;
		}
		// CNoteWnd's Done.
		if (m_book.Click(click.window, click.control))
			continue;
		if (click.window == "NoteWindow" && click.control == "DoneButton") {
			m_windows.Show("NoteWindow", false);
			continue;
		}
		// CGroupWnd::WndNotification: Follow, Invite, and Disband or Decline.
		if (click.window == "GroupWindow") {
			if (click.control == "FollowButton")
				m_group.Accept();
			else if (click.control == "InviteButton")
				m_group.Invite();
			else if (click.control == "DisbandButton" || click.control == "DeclineButton")
				m_group.Disband();
		}
		// A gauge clicked: setTargetBasedOnIndex by its EQType (us, a member, a pet).
		if (SidlWindow *wnd = m_windows.Find(click.window))
			if (const SidlWindow::Control *gauge = wnd->Find(click.control); gauge && gauge->def->type == "Gauge") {
				m_group.TargetByGauge(gauge->def->eq_type);
				continue;
			}
		// CBuffWindow::WndNotification: a buff clicked comes off; with Alt its spell shows.
		if (click.window == "BuffWindow" && click.control.rfind("Buff", 0) == 0) {
			if (m_alt_down || click.alt)
				BuffSpellInfo(click.control, click.window);
			else
				m_buffs.ClickOff(std::atoi(click.control.c_str() + 4));
			continue;
		}
		// A hot button holding one of the Actions window's buttons does what that button does; one
		// of the pet window's, the pet window's notification for it, enabled or not.
		WindowButton action = GameWindowClick(m_windows, m_window_state, click.window, click.control);
		if (HotButtonAction(action))
			continue;
		// CSelectorWnd::WndNotification (@00432245): a button runs its command as its key would
		// (ExecuteCmd(id, 1, 0): Help back to help.html, Inventory refused while the mouse turns us
		// or a transaction waits), then the selector comes to the top.
		if (click.window == "SelectorWindow") {
			for (const auto &toggle : SelectorToggles)
				if (click.control == toggle.button) {
					ExecuteCmd(toggle.cmd, true, 0);
					m_windows.Raise("SelectorWindow");
				}
			// Ours, as /bot and /journal.
			if (click.control == SelectorExtras::Bots && BotsAllowed()) {
				m_bots_window.Toggle();
				m_windows.Raise("SelectorWindow");
			}
			else if (click.control == SelectorExtras::Journal && QuestsAllowed()) {
				m_quest_journal.Toggle();
				m_windows.Raise("SelectorWindow");
			}
		}
		if (click.window == "ActionsWindow")
			ActionsClick(click.control);
	}
	if (m_abilities.TakeChanged() | m_window_state.hot_buttons_changed | m_window_state.socials_changed)
		SaveCustom();
	// The selector's buttons stay down while their window is open.
	if (SidlWindow *selector = m_windows.Find("SelectorWindow")) {
		auto down = [&](const char *name, const char *screen) {
			if (SidlWindow::Control *button = selector->Find(name))
				button->checked = m_windows.Shown(screen);
		};
		for (const auto &toggle : SelectorToggles)
			down(toggle.button, toggle.screen);
		down(SelectorExtras::Bots, BotsWindow::Screen);
		down(SelectorExtras::Journal, QuestJournal::Screen);
	}
}

bool FrontEnd::HotButtonAction(const WindowButton &action)
{
	if (action.refused) {
		ChatOut(EqString(12084, "You can't use that command right now..."), 0x111);
		return true;
	}
	if (action.item_slot >= 0) {
		ItemSlotRightClick(action.item_slot, false, false, false);
		return true;
	}
	if (action.window == PetWindow::Screen) {
		m_pet_window.Press(PetWindow::ButtonIndex(action.control));
		return true;
	}
	if (action.window == "CastSpellWnd") {
		m_spell_book.Click(action.window, action.control, false, m_now_ms);
		return true;
	}
	if (!action.empty()) {
		ActionsClick(action.control);
		return true;
	}
	return false;
}

void FrontEnd::ItemSlotRightClick(int slot, bool shift, bool ctrl, bool alt)
{
	// CInvSlot::HandleRButtonUp: a bag's window opens or closes, with no Shift, Ctrl or Alt down,
	// nothing waiting on the zone and no spell being cast (but a bard's song). Under 1000, a common
	// item in the cursor, worn or general slots is eaten, drunk or clicked (CInvSlot_DoDrinkEatPoison).
	if (shift || ctrl || alt || m_window_state.busy || (m_spell_cast.Casting() && m_zone.Profile().class_id != 8))
		return;
	auto it = m_zone.Items().find(static_cast<int16_t>(slot));
	if (it == m_zone.Items().end())
		return;
	const ZoneItem *item = &it->second;
	if (item->item_class == 1)
		m_containers.Toggle(static_cast<int16_t>(slot));
	else if (item->item_class == 2 && slot < 1000)
		ReadNote(*item, static_cast<int16_t>(slot));
	else if (item->item_class == 0 && slot < 31) {
		ZoneItem copy = *item; // what it was: eating may take the last of it
		DoDrinkEatPoison(copy, static_cast<int16_t>(slot));
	}
}

void FrontEnd::ActionsClick(const std::string &control)
{
	// The abilities and combat pages' skill buttons (and their hot buttons).
	if (m_abilities.Click("ActionsWindow", control, m_now_ms))
		return;
	// The Actions window's main page: what the slash commands do.
	if (control == "AMP_CampButton")
		StartCamp(); // CEverQuest::Camp itself: none of /camp's allowslashcommand
	else if (control == "AMP_SitButton" || control == "AMP_StandButton")
		Sit();
	else if (control == "AMP_RunButton" || control == "AMP_WalkButton") {
		m_run = control == "AMP_RunButton";
		AddZoneLog(m_run ? "You are now running." : "You are now walking.", ZoneGrey);
	}
	// The combat page's Attack button (CombatPageWndNotification: ExecuteCmd 8).
	else if (control == "ACP_MeleeAttackButton")
		ToggleAutoAttack();
	else if (control == "ACP_RangeAttackButton")
		RangeAttackButton();
	// MainPageWndNotification: Invite only when not invited, Follow only when invited, Disband.
	else if (control == "AMP_InviteButton") {
		if (!m_group.Invited())
			m_group.Invite();
	}
	else if (control == "AMP_FollowButton") {
		if (m_group.Invited())
			m_group.Accept();
	}
	else if (control == "AMP_DisbandButton")
		m_group.Disband();
	else if (control == "AMP_WhoButton")
		Who(""); // MainPageWndNotification (not while DAT_00798560, a flag not known)

}

void FrontEnd::AddZoneLog(const std::string &text, uint32_t color)
{
	std::string line = PercentConvert(text);
	m_chats.Main().Add(line, color);
	EqLog(line);
}

void FrontEnd::EqLog(const std::string &text)
{
	// eqlog (@005240dc), from print_chat_dsp_chat while /log is on: "[" ctime "] ", the line with
	// its item tags as their names (ConvertItemTags), "\n", appended.
	if (!m_config.log || m_log_path.empty())
		return;
	std::time_t now = std::time(nullptr);
	std::string stamp = std::ctime(&now);
	if (!stamp.empty() && stamp.back() == '\n')
		stamp.pop_back();
	if (FILE *file = std::fopen(m_log_path.c_str(), "a")) {
		std::string line = "[" + stamp + "] " + ShowItemTags(text) + "\n";
		std::fwrite(line.data(), 1, line.size(), file);
		std::fclose(file);
	}
}

void FrontEnd::ChatOut(const std::string &text, int type, bool log)
{
	// print_chat_dsp_chat: DoPercentConvert first; its third argument says whether eqlog has it.
	std::string line = PercentConvert(text);
	m_chats.Add(line, m_chat_colors.Get(type), type); // ProcessChatMessage: to its kind's window
	if (log)
		EqLog(line);
}

void FrontEnd::SetTarget(uint16_t id, bool command)
{
	if (!command)
		m_game_values.target = id;
	m_debug.SelectTarget(id);
	m_zone.SetTarget(id, command);
}

bool FrontEnd::InvisibleToMe(const ZoneSpawn &spawn) const
{
	// CDisplay_IsInvisible: a player or an NPC alive: an untargetable body type is, and one
	// invisible (VisibilityState 1) is unless we see invisible (EQ_Character::CanISeeInvis: SPA
	// 13 on us, with the worn items'), and then a GM's is to all but GMs.
	if (spawn.npc >= 2 || spawn.hp <= 0)
		return false;
	if (spawn.body_type > 0x40)
		return true;
	if (spawn.invis != 1)
		return false;
	if (m_game_values.SpellTotal(13) <= 0)
		return true;
	return spawn.gm != 0 && m_zone.Self().gm == 0;
}

void FrontEnd::BuffEffect(const SpellInfo &spell, int slot, int level, bool landed)
{
	// HitBySpell's effects of ours as a spell lands (its loop over them), and RemovePCAffectex's as
	// a buff fades. Levitation and vision are the frame's (from the buffs on us).
	const ZoneBuff *buff = slot >= 0 ? &m_buffs.Slot(slot) : nullptr;
	for (int i = 0; i < 12; ++i) {
		int spa = spell.spas[i];
		if (landed) {
			switch (spa) {
			case 57: // EQ_Character::Levitate: SetNoGrav(2) on us and our horse, the zone told (0x13)
				m_zone.EditSelf().fly_mode = 2;
				if (m_mounts.Mounted())
					m_horse_levitation = 2;
				m_zone.SendAppearance(0x13, 2);
				break;
			case 20: case 34: // blindness: ActorInfo+0x18d
				SetBlind(true);
				break;
			case 25: // a spell with no duration only (a buff's effect does nothing as it lands)
				if (slot < 0)
					SpellBind(m_buffs.LandingCaster());
				break;
			case 26:
				if (slot < 0)
					SpellGate();
				break;
			case 42:
				if (slot < 0)
					SpellShadowStep(m_buffs.OurValue(spell, level, i, nullptr));
				break;
			case 83: case 88: case 145:
				if (slot < 0)
					SpellTeleport(spell, spa, m_buffs.LandingCaster());
				break;
			case 22: // charm, by another: EQPlayer::HandoverControlToZoneserver (the zone's
				// OP_FreezeClientControl does the rest)
				if (m_buffs.CasterOf(slot) != m_zone.MySpawnId())
					ChatOut(EqString(1461, "You lose control of yourself!"), ChatType::Default);
				break;
			case 23: // fear
				ChatOut(EqString(1461, "You lose control of yourself!"), ChatType::Default);
				break;
			case 12: case 28: case 29:
				m_abilities.UpdateMyVisibleStatus();
				break;
			case 56: // True North: Heading and MovementSpeedHeading 0, ours and our horse's (a buff's too)
				if (m_zone_view)
					m_zone_view->FaceNorth();
				break;
			case 73: // Bind Sight: our target's eyes, or with none 214 and the buff cleared
				if (m_game_values.target == 0) {
					ChatOut(EqString(214, "You must first select a target for this spell!"), 0x121);
					if (slot >= 0)
						m_buffs.Erase(slot);
					return;
				}
				SetViewActorByName(m_game_values.target);
				break;
			case 77:
				LocateCorpse();
				break;
			// The rest of HitBySpell's no-duration branches.
			case 38:
				if (slot < 0)
					SpellDetectMagic();
				break;
			case 51:
				if (slot < 0)
					SpellSenseTraps();
				break;
			case 52: case 53: case 54:
				if (slot < 0)
					SpellSense(spa);
				break;
			case 61:
				if (slot < 0)
					SpellIdentify();
				break;
			case 62:
				if (slot < 0)
					SpellItemStats();
				break;
			case 72:
				if (slot < 0)
					SpellPreserveCorpse();
				break;
			case 74: // feign death: ChangeStance(0x73)
				if (slot < 0)
					ChangeStance(115);
				break;
			case 81:
				if (slot < 0)
					SpellRezzRequest(spell, m_buffs.OurValue(spell, level, i, nullptr));
				break;
			case 58: {
				// EQ_Character::eqspa_change_form (@004ca8b2), as a buff lands. The form itself is
				// only put on here offline (SpawnId 0); online the zone's OP_Illusion brings it. Into
				// race 142 or 143 with no zone object of their kind near (GetNearestActorTag's type 7
				// or 8): the buff's slot emptied and the rest of HitBySpell skipped.
				int race = m_buffs.OurValue(spell, level, i, buff);
				if (slot >= 0 && m_zone.Profile().become_npc) // +0xd14: no form, the slot kept
					return;
				std::string object;
				if (slot >= 0 && (race == 142 || race == 143) && m_zone_view && m_zone_view->Loaded() &&
				    !m_zone_view->NearestActorTag(m_zone.MySpawnId(), static_cast<uint16_t>(race), object)) {
					m_buffs.Erase(slot);
					return;
				}
				break;
			}
			case 87: // the lens (SetViewAngle)
				if (m_zone_view)
					m_zone_view->SetViewAngle(static_cast<float>(m_buffs.OurValue(spell, level, i, buff)));
				break;
			default:
				break;
			}
			continue;
		}
		switch (spa) {
		case 57: // RemovePCAffectex: no levitation left on us (EQPlayer::Levitating), back to the ground
			if (!m_buffs.HasAffect(57))
				m_zone.EditSelf().fly_mode = 0;
			break;
		case 12: case 28: case 29:
			m_abilities.UpdateMyVisibleStatus();
			break;
		case 31: // a mez gone
			StunRelated();
			break;
		case 20: // blindness gone (34's stays until the next zone, as in RemovePCAffectex)
			SetBlind(false);
			break;
		case 13: // seeing invisible gone: a target now unseen isn't ours
			if (m_game_values.target != 0 && m_game_values.target != m_zone.MySpawnId())
				if (auto it = m_zone.Spawns().find(m_game_values.target); it != m_zone.Spawns().end() && InvisibleToMe(it->second))
					m_game_values.target = 0;
			break;
		case 65: case 66: // InitInnates, then TurnInfravisionEffectOff
			if (m_zone_view)
				m_zone_view->TurnInfravisionEffectOff();
			break;
		case 67:
			// The Eye of Zomm: headEnvironmentChange of pinstCharSpawn to our own head's water, then
			// pinstCharSpawn our horse or us again, whatever it was (a boat's helm let go too, the
			// zone not told), and our own eyes (SetViewActorByName) only off a horse.
			if (m_zone_view) {
				m_zone_view->EyeHeadToOurs();
				if (m_zone_view->Steered())
					m_zone_view->Steer(0);
			}
			if (!m_mounts.Mounted())
				SetViewActorByName(m_zone.MySpawnId());
			break;
		case 73: // back to our own eyes (SetViewActorByName of our name)
			SetViewActorByName(m_zone.MySpawnId());
			break;
		case 87:
			if (m_zone_view)
				m_zone_view->ResetViewAngle();
			break;
		default:
			break;
		}
	}
}

void FrontEnd::SpellBind(uint16_t caster_id)
{
	// HitBySpell's SPA 25 (Bind Affinity), on us as a player. In a no-bind zone
	// (EQWorldData::IsNoBindZone) 105, color 0x121. Cast by us or a GM: with FV's rules, or a city
	// (time type 1: the original world's zones only, the deity team servers' every zone), anywhere
	// a GM's, any zone of the original world, time types 2..4 and InSpecialBindSpot: bound here and
	// SavePC (0, 1, 0xe); else 259. Cast by another: time types 2..4 or InSpecialBindSpot, bound
	// here (no save); else 259. The zone binds us as its own rules say too.
	const ZoneProfile &me = m_zone.Profile();
	uint32_t zone = me.zone_id;
	if (NoBindZone(zone)) {
		ChatOut(EqString(105, "You cannot seem to develop an affinity for this place. Try a city."), 0x121);
		return;
	}
	auto caster = m_zone.Spawns().find(caster_id);
	bool gm = caster != m_zone.Spawns().end() && caster->second.gm != 0;
	bool ours = caster_id == m_zone.MySpawnId();
	if (ours)
		gm = m_zone.Self().gm != 0;
	uint8_t time_type = m_zone.Info().time_type;
	bool city = time_type == 2 || time_type == 3 || time_type == 4;
	ZoneMovement here = m_zone_view ? m_zone_view->Movement() : ZoneMovement{};
	auto bind = [&] {
		m_zone.SetBind(zone, here.x, here.y, here.z);
	};
	if (ours || gm) {
		int expansion = 1;
		if (!m_world.FvRules()) {
			if (time_type == 1)
				expansion = 0;
			else {
				expansion = ZoneExpansion(zone);
				if (m_world.ServerType() == 4)
					expansion = 1;
			}
		}
		if (gm || expansion == 0 || city || InSpecialBindSpot(zone, here.x, here.y, here.z)) {
			bind();
			SavePC(0xe);
			return;
		}
	}
	else if (city || InSpecialBindSpot(zone, here.x, here.y, here.z)) {
		bind();
		return;
	}
	ChatOut(EqString(259, "You cannot seem to develop an affinity for this place. Try a city."), 0x121);
}

bool FrontEnd::InSpecialBindSpot(uint32_t zone, float x, float y, float z)
{
	// EQ_Character::InSpecialBindSpot (@004cadbc): the places in a few zones a bind takes outside a
	// city, by the server's y, x (and z), each bound open or closed as eqgame compares.
	switch (zone) {
	case 0x6e: return y > 5270 && y < 5365 && x > 325 && x < 510;     // Iceclad
	case 0x5c: return y > -2250 && y < -2100 && x > 1180 && x < 1560; // Frontier Mountains
	case 0x4e: return y > -2250 && y < -1200 && x > -550 && x < 275;  // Field of Bone
	case 0xd: return y > -720 && y < -550 && x > -260 && x < -73;     // North Karana
	case 0x54: return y > -4410 && y < -2397 && x > 1194 && x < 3492; // Firiona Vie
	case 0x5d: return y > 2344 && y < 3538 && x > 2011 && x < 3852;   // Overthere
	case 0x72: // Skyshrine
		if (y >= -320 && y <= 535 && x >= -930 && x <= -200 && z >= -10 && z <= 60)
			return true;
		return y >= 535 && y <= 1000 && x >= -800 && x <= -200 && z >= -10 && z <= 120;
	case 0x71: // Kael Drakkel
		if (y >= -176 && y <= 17 && x >= -657 && x <= -603)
			return true;
		return y >= -287 && y <= -102 && x >= 3139 && x <= 3196;
	default:
		return false;
	}
}

void FrontEnd::SpellGate()
{
	// HitBySpell's SPA 26, on us as a player: under 98 of 100 (RandNbr % 100 + 1), off any boat
	// and at our bind (ZoneEnter too), the wave 0x89; in this zone onto the floor there
	// (GetPlayerFloorHeight, UpdatePlayerActor), else MoveToZone(ZoneBoundId, "gate spell", 0, 6).
	// Otherwise "Your gate is too unstable, and collapses." (260, 0x121). The zone leaves our gate
	// to us.
	if (!m_zone_view)
		return;
	if (std::rand() % 100 + 1 >= 98) {
		ChatOut(EqString(260, "Your gate is too unstable, and collapses."), 0x121);
		return;
	}
	const ZoneProfile &me = m_zone.Profile();
	m_zone.SetBoat("");
	ZoneMovement here = m_zone_view->Movement();
	m_zone_view->SpellMove(me.bind_x, me.bind_y, me.bind_z, here.heading, me.bind_zone == me.zone_id);
	if (m_sound)
		m_sound->PlayWave(0x89);
	if (me.bind_zone != me.zone_id)
		MoveToZone(me.bind_zone, 6);
}

void FrontEnd::SpellShadowStep(int value)
{
	// HitBySpell's SPA 42: up to 10001 tries of a random heading and a distance of 4 (the value
	// under 0) or 4 + RandNbr % (value + 2), from our place at our height; the first
	// CDisplay::IsValidTeleport one is ours, the wave 0x89, onto the floor there; none, "Nothing
	// happens." (12399, 0x111).
	if (!m_zone_view)
		return;
	ZoneMovement here = m_zone_view->Movement();
	for (int tries = 0; tries <= 10000; ++tries) {
		float distance = value + 5 < 5 ? 4.0f : static_cast<float>(std::rand() % (value + 2) + 4);
		float heading = static_cast<float>(std::rand() % 512);
		float a = render::HeadingToRadians(heading);
		float y = std::cos(a) * distance + here.y;
		float x = std::sin(a) * distance + here.x;
		if (!m_zone_view->ValidTeleport(x, y, here.z, heading, distance))
			continue;
		if (m_sound)
			m_sound->PlayWave(0x89);
		m_zone_view->SpellMove(x, y, here.z, here.heading, true);
		return;
	}
	ChatOut(EqString(12399, "Nothing happens."), 0x111);
}

void FrontEnd::SpellTeleport(const SpellInfo &spell, int spa, uint16_t caster)
{
	// HitBySpell's SPA 83, 88 and 145, on us as a player. Succor's (88) fails 1 time in 100
	// (RandNbr % 100 + 1 == 1), quietly. Decession (2558) and Greater Decession (3244) only from a
	// member of our group (EQ_PC::IsAGroupMember). With a zone named: off any boat, at its base
	// values (y, x, z and the heading), the zone's id (GetIndexFromZoneName); the evacuations to
	// "same" (2558, 1567, 1626, 1627, 1628, 2771, 2183, 1566, 2184, 3244, 3073) at the zone's safe
	// point, heading 0, and MoveToZone(this zone, "portal spell", 0, 7). Then the wave 0x89: in this
	// zone onto the floor there (not for spell 1476), else MoveToZone(that zone, "portal spell", 0,
	// 7).
	if (!m_zone_view)
		return;
	if (spa == 88 && std::rand() % 100 + 1 == 1)
		return;
	int id = spell.id;
	if (id == 2558 || id == 3244) {
		auto it = m_zone.Spawns().find(caster);
		std::string name = caster == m_zone.MySpawnId() ? m_zone.Profile().name : it != m_zone.Spawns().end() ? it->second.name : "";
		if (!m_group.IsAGroupMember(name))
			return;
	}
	if (spell.teleport_zone.empty())
		return;
	const ZoneProfile &me = m_zone.Profile();
	m_zone.SetBoat("");
	float y = spell.base[0], x = spell.base[1], z = spell.base[2], heading = spell.base[3];
	uint32_t zone = ZoneIdFromShortName(spell.teleport_zone);
	static const int Evacuations[] = {2558, 1567, 1626, 1627, 1628, 2771, 2183, 1566, 2184, 3244, 3073};
	std::string lower = spell.teleport_zone;
	for (char &c : lower)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	bool same = lower == "same"; // stricmp with DAT_0060715c
	if (same && std::find(std::begin(Evacuations), std::end(Evacuations), id) != std::end(Evacuations)) {
		zone = me.zone_id;
		const ZoneInfo &info = m_zone.Info();
		x = info.safe_x;
		y = info.safe_y;
		z = info.safe_z;
		heading = 0;
		MoveToZone(zone, 7);
	}
	if (m_sound)
		m_sound->PlayWave(0x89);
	if (zone == me.zone_id) {
		m_zone_view->SpellMove(x, y, z, heading, id != 1476);
		return;
	}
	m_zone_view->SpellMove(x, y, z, heading, false);
	MoveToZone(zone, 7);
}

void FrontEnd::SwitchTouched(uint64_t now_ms)
{
	// CDisplay::MovePlayer's EQPlayer::TouchingSwitch for us (ZoneDoors::Touching): a switch's use
	// goes to the zone as a click would (OP_ClickDoor, with who's using it), a trap is IWasHit
	// (our invisibility, hide and sneak gone; the zone hurts us).
	if (!m_zone_view)
		return;
	auto held = m_zone.Items().find(Inventory::Cursor);
	uint16_t cursor = held != m_zone.Items().end() ? held->second.id : 0xffff;
	ZoneDoors::Touch touch =
		m_zone_view->TouchSwitch(m_zone.MySpawnId(), cursor, m_zone.Profile().zone_id, now_ms, std::rand() % 100 + 1,
			m_zone.ZonePoints());
	switch (touch.kind) {
	case ZoneDoors::Touch::Kind::Ask:
		m_zone.ClickDoor(touch.id, touch.item, touch.skill, touch.spawn);
		break;
	case ZoneDoors::Touch::Kind::TooFar:
		ChatOut(EqString(1462, "You can't reach that, get closer."), ChatType::Default);
		break;
	case ZoneDoors::Touch::Kind::Trap:
		Log("TouchingSwitch: a trap, IWasHit");
		m_abilities.Hit();
		for (int spa : {12, 28, 29})
			m_buffs.RemoveAffect(spa);
		break;
	default:
		break;
	}
}

void FrontEnd::SetBlind(bool blind)
{
	m_blind = blind;
	if (m_zone_view)
		m_zone_view->SetBlind(blind);
}

void FrontEnd::EyeOfZommTick()
{
	// ProcessAffects' SPA 67, each 6 s tick for each buff of it: "Eye_of_<our name>"
	// (EQPlayer_get_player_partial_name) is pinstCharSpawn, the keys driving it (what we steered
	// stopped), and the camera sees from it (SetViewActorByName of its name).
	if (!m_zone_view)
		return;
	for (int slot = 0; slot < Buffs::Slots; ++slot) {
		const SpellInfo *spell = m_buffs.SlotSpell(slot);
		if (!spell || m_buffs.Slot(slot).type < 2 || !spell->HasSpa(67))
			continue;
		uint16_t eye = m_zone.PlayerByPartialName("Eye_of_" + m_zone.Profile().name.substr(0, 0x17));
		auto it = m_zone.Spawns().find(eye);
		if (it == m_zone.Spawns().end())
			continue;
		m_zone_view->Steer(eye, it->second.fly_mode);
		SetViewActorByName(eye);
	}
}

void FrontEnd::HandleSpecialPCAffects()
{
	// EQ_Character::HandleSpecialPCAffects(1), as EQPlayer::EQPlayer makes us in a zone: the buffs
	// that last only in the zone they were cast in go (the Eye of Zomm 67, mez 31, an illusion 58,
	// charm 22, fear 23, Bind Sight 73, 64), but an enchanter's illusion with Permanent Illusion (AA
	// 0x37); the rest do what they do as they land (levitation and vision are the frame's, the
	// movement rate SpeedModifier's): the lens of SPA 87.
	const ZoneProfile &me = m_zone.Profile();
	bool permanent = me.class_id == 14 && me.aa_ranks[0x37] != 0;
	SetBlind(false); // a new ActorInfo
	for (int slot = 0; slot < Buffs::Slots; ++slot) {
		const SpellInfo *spell = m_buffs.SlotSpell(slot);
		if (!spell)
			continue;
		bool zone_only = false;
		for (int spa : {67, 31, 58, 22, 23, 73, 64})
			zone_only |= spell->HasSpa(spa);
		if (zone_only) {
			if (permanent && spell->HasSpa(58))
				continue; // eqspa_change_form keeps it (the zone's OP_Illusion does the form)
			m_buffs.RemoveAffect(spell->spas[0]);
			continue;
		}
		BuffLook(slot);
	}
}

void FrontEnd::BuffLook(int slot)
{
	const SpellInfo *spell = m_buffs.SlotSpell(slot);
	if (!spell)
		return;
	if (spell->HasSpa(34) || spell->HasSpa(20))
		SetBlind(true);
	for (int i = 0; i < 12; ++i)
		if (spell->spas[i] == 87 && m_zone_view)
			m_zone_view->SetViewAngle(static_cast<float>(m_buffs.OurValue(*spell, m_buffs.Slot(slot).level, i, &m_buffs.Slot(slot))));
}

void FrontEnd::SetViewActorByName(uint16_t id)
{
	// CDisplay::SetViewActorByName (@004b3527): the spawn's view actor (EQPlayer_get_player of its
	// name); nobody there, "I can't find a player named %1!" (1276); already it, nothing; from our
	// own, quietly; else back to us "Returning to your own perspective." (1275) or "Successful
	// change to %1's perspective." (1277), color 13.
	if (!m_zone_view)
		return;
	uint16_t me = m_zone.MySpawnId();
	auto it = m_zone.Spawns().find(id);
	std::string name = id == me ? m_zone.Profile().name : it != m_zone.Spawns().end() ? it->second.name : "";
	if (id != me && (it == m_zone.Spawns().end() || !m_zone_view->CanViewFrom(id))) {
		ChatOut(FormatEqString(m_ui.eqstr, 1276, "I can't find a player named %1!", {name}), 13);
		return;
	}
	uint16_t current = m_zone_view->ViewActor();
	uint16_t next = id == me ? 0 : id;
	if (current == next)
		return;
	m_zone_view->SetViewActor(next);
	if (current == 0)
		return;
	if (next == 0)
		ChatOut(EqString(1275, "Returning to your own perspective."), 13);
	else
		ChatOut(FormatEqString(m_ui.eqstr, 1277, "Successful change to %1's perspective.", {TrimName(name)}), 13);
}

void FrontEnd::LocateCorpse()
{
	// EQ_Character::eqspa_locate_corpse (@004cac8a): with no target, the nearest corpse
	// (FindClosest(0): 10000 at most); with one, "Finding Target Player corpse..." (12445) and the
	// first corpse whose name starts with the target's. Found: our target, faced (and our horse),
	// "You sense a corpse in this direction." (1563, 0x108); else 12446 (a target) or 12447 (none).
	uint16_t found = 0;
	const ZoneProfile &me = m_zone.Profile();
	if (m_game_values.target == 0) {
		float best = 10000;
		for (const auto &[id, spawn] : m_zone.Spawns()) {
			if (spawn.npc != 2 && spawn.npc != 3)
				continue;
			float dx = spawn.x - me.x, dy = spawn.y - me.y, dz = spawn.z - me.z;
			float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
			if (distance < best) {
				best = distance;
				found = id;
			}
		}
	}
	else {
		ChatOut(EqString(12445, "Finding Target Player corpse..."), 0x108);
		std::string want;
		if (auto it = m_zone.Spawns().find(m_game_values.target); it != m_zone.Spawns().end())
			want = it->second.name;
		else if (m_game_values.target == m_zone.MySpawnId())
			want = me.name;
		for (const auto &[id, spawn] : m_zone.Spawns()) {
			if ((spawn.npc != 2 && spawn.npc != 3) || spawn.name.size() < want.size())
				continue;
			bool same = true;
			for (size_t c = 0; c < want.size() && same; ++c)
				same = std::tolower(static_cast<unsigned char>(want[c])) == std::tolower(static_cast<unsigned char>(spawn.name[c]));
			if (same) {
				found = id;
				break;
			}
		}
	}
	if (found != 0) {
		m_game_values.target = found;
		FaceSpawn(found);
		ChatOut(EqString(1563, "You sense a corpse in this direction."), 0x108);
		return;
	}
	ChatOut(m_game_values.target == 0 ? EqString(12447, "You don't sense any corpses.")
	                                  : EqString(12446, "You don't sense any corpses of that name."),
		0x121);
}

uint16_t FrontEnd::FindClosest(int a, int b, int c) const
{
	const ZoneProfile &me = m_zone.Profile();
	uint16_t self = m_zone.MySpawnId();
	uint16_t found = 0;
	float best = 10000;
	for (const auto &[id, spawn] : m_zone.Spawns()) {
		if (spawn.npc != 1 || (spawn.body_type != a && spawn.body_type != b && spawn.body_type != c))
			continue;
		bool ridden = false; // ActorInfo's Rider: a horse someone's on
		for (const auto &[rider, horse] : m_mounts.Riders())
			ridden = ridden || horse == id;
		if (ridden || spawn.pet_owner == self)
			continue;
		if (spawn.pet_owner != 0)
			if (auto owner = m_zone.Spawns().find(spawn.pet_owner); owner != m_zone.Spawns().end() && owner->second.npc == 0)
				continue;
		float dx = spawn.x - me.x, dy = spawn.y - me.y, dz = spawn.z - me.z;
		float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
		if (distance < best) {
			best = distance;
			found = id;
		}
	}
	return found;
}

void FrontEnd::SpellSense(int spa)
{
	// HitBySpell's 52 (undead: TargetType 3, 8 or 12, 12471), 53 (summoned: 27, 8 or 28, 12473) and
	// 54 (animal: 21, 12472): FindClosest's NPC becomes our target and we face it (our horse too),
	// the line in color 0x108; none, "You don't sense anything." (12474, 0x121).
	int a = 21, b = -1, c = -1;
	uint32_t id = 12472;
	const char *fallback = "You sense an animal in this direction.";
	if (spa == 52) {
		a = 3, b = 8, c = 12, id = 12471;
		fallback = "You sense undead in this direction.";
	}
	else if (spa == 53) {
		a = 27, b = 8, c = 28, id = 12473;
		fallback = "You sense a summoned being in this direction.";
	}
	uint16_t found = FindClosest(a, b, c);
	if (found == 0) {
		ChatOut(EqString(12474, "You don't sense anything."), 0x121);
		return;
	}
	m_game_values.target = found;
	FaceSpawn(found);
	ChatOut(EqString(id, fallback), 0x108);
}

void FrontEnd::SpellSenseTraps()
{
	// HitBySpell's 51: the first trap switch in the list (ZoneDoors::FirstTrap) faced (our horse
	// too), "You sense a trap in this direction." (12475); none, 12476. Both color 0x10e.
	float y = 0, x = 0;
	if (m_zone_view && m_zone_view->FirstTrap(y, x)) {
		FacePoint(x, y);
		ChatOut(EqString(12475, "You sense a trap in this direction."), 0x10e);
		return;
	}
	ChatOut(EqString(12476, "You don't sense any traps."), 0x10e);
}

void FrontEnd::SpellDetectMagic()
{
	// HitBySpell's 38: nothing on the cursor, 12452; a common item with its magic flag, 12451; any
	// other, 1562. CEverQuest_dsp_chat: color 0x111.
	auto it = m_zone.Items().find(0);
	std::string line = EqString(12452, "You are not holding an item!");
	if (it != m_zone.Items().end()) {
		line = EqString(1562, "The item you are holding does not appear to be magical.");
		if (it->second.item_class == 0 && (it->second.magic & 1))
			line = EqString(12451, "The item you are holding is magical.");
	}
	ChatOut(line, 0x111);
}

void FrontEnd::SpellIdentify()
{
	// HitBySpell's 61: the cursor item's lore text past its marks ("Item Lore: %s.", the exe's own,
	// color 0x108); a book's also says "This item appears to be written in %1." (12450, its language,
	// 0x111) first. Nothing on the cursor: nothing (its "You are not holding an item!" isn't said).
	auto it = m_zone.Items().find(0);
	if (it == m_zone.Items().end())
		return;
	const ZoneItem &item = it->second;
	// The first mark (~ * # & !) skipped, and a second after it (the exe checks the second against
	// '!' by the first character, so a lore starting with '!' skips two).
	auto mark = [](char c) { return c == '~' || c == '*' || c == '#' || c == '&' || c == '!'; };
	size_t start = 0;
	if (!item.lore.empty() && mark(item.lore[0])) {
		start = 1;
		char second = item.lore.size() > 1 ? item.lore[1] : 0;
		if (second == '~' || second == '*' || second == '#' || second == '&' || item.lore[0] == '!')
			start = 2;
	}
	std::string lore = start < item.lore.size() ? item.lore.substr(start) : "";
	if (item.item_class == 2)
		ChatOut(FormatEqString(m_ui.eqstr, 12450, "This item appears to be written in %1.",
			{EqString(LanguageNameId(static_cast<int8_t>(item.book_language)), "")}), 0x111);
	ChatOut("Item Lore: " + lore + ".", 0x108);
}

void FrontEnd::SpellItemStats()
{
	// HitBySpell's 62 (all CEverQuest_dsp_chat, color 0x111): nothing on the cursor, 12452. Else a
	// line of dashes; for a common item its name, dashes, its skill (12453, EQPlayer_SkillUsed's,
	// not for hand to hand), DMG and AC (12454; 12455 without AC; 12456 without DMG, AC even 0),
	// then the stats that aren't 0 run together, a line said whenever more than three are in it:
	// STR, DEX, STA, CHA, WIS, INT, AGI, HP, MANA, SV FIRE, SV DISEASE, SV COLD, SV MAGIC and SV
	// POISON (12457..12470, each with its own trailing spaces); then dashes again.
	auto it = m_zone.Items().find(0);
	if (it == m_zone.Items().end()) {
		ChatOut(EqString(12452, "You are not holding an item!"), 0x111);
		return;
	}
	const ZoneItem &item = it->second;
	const char *dashes = "-------------------";
	ChatOut(dashes, 0x111);
	if (item.item_class == 0) {
		ChatOut(item.name, 0x111);
		ChatOut(dashes, 0x111);
		int skill = GameValues::SkillUsed(item.item_type);
		if (skill != 28)
			ChatOut(FormatEqString(m_ui.eqstr, 12453, "Skill: %1", {SkillName(m_ui.eqstr, skill)}), 0x111);
		std::string damage = std::to_string(item.damage), ac = std::to_string(item.ac);
		if (item.damage == 0)
			ChatOut(FormatEqString(m_ui.eqstr, 12456, "AC: %1", {ac}), 0x111);
		else if (item.ac == 0)
			ChatOut(FormatEqString(m_ui.eqstr, 12455, "DMG: %1", {damage}), 0x111);
		else
			ChatOut(FormatEqString(m_ui.eqstr, 12454, "DMG: %1   AC: %2", {damage, ac}), 0x111);
		std::string line;
		int count = 0;
		auto stat = [&](int value, uint32_t id, const char *fallback) {
			if (value == 0)
				return;
			line += FormatEqString(m_ui.eqstr, id, fallback, {std::to_string(value)});
			++count;
		};
		auto flush = [&](bool reset) {
			if (count > 3) {
				ChatOut(line, 0x111);
				line.clear();
				if (reset)
					count = 0;
			}
		};
		stat(item.str, 12457, "STR: %1    ");
		stat(item.dex, 12458, "DEX: %1   ");
		stat(item.sta, 12459, "STA: %1    ");
		flush(true);
		stat(item.cha, 12460, "CHA: %1    ");
		flush(true);
		stat(item.wis, 12461, "WIS: %1    ");
		flush(true);
		stat(item.int_, 12462, "INT: %1    ");
		flush(true);
		stat(item.agi, 12463, "AGI: %1    ");
		flush(true);
		stat(item.hp, 12464, "HP: %1    ");
		flush(true);
		stat(item.mana, 12465, "MANA: %1    ");
		flush(true);
		stat(item.fr, 12466, "SV FIRE: %1    ");
		flush(true);
		stat(item.dr, 12467, "SV DISEASE: %1    ");
		flush(true);
		stat(item.cr, 12468, "SV COLD: %1    ");
		flush(true);
		stat(item.mr, 12469, "SV MAGIC: %1    ");
		flush(false); // the exe doesn't start the count again here
		stat(item.pr, 12470, "SV POISON: %1    ");
		if (!line.empty())
			ChatOut(line, 0x111);
	}
	ChatOut(dashes, 0x111);
}

void FrontEnd::SpellPreserveCorpse()
{
	// HitBySpell's 72: a corpse target (Type 2 or 3) has MSG_PRESERVE_CORPSE sent with its id and
	// "%1 looks as if it's been freshened up a bit." (12449, its name, 0x111); else "Nothing
	// happens." (12399, 0x111).
	auto it = m_zone.Spawns().find(m_game_values.target);
	if (m_game_values.target == 0 || it == m_zone.Spawns().end() || it->second.npc < 2) {
		ChatOut(EqString(12399, "Nothing happens."), 0x111);
		return;
	}
	m_zone.PreserveCorpse(it->first);
	ChatOut(FormatEqString(m_ui.eqstr, 12449, "%1 looks as if it's been freshened up a bit.", {it->second.name}), 0x111);
}

void FrontEnd::SpellRezzRequest(const SpellInfo &spell, int value)
{
	// HitBySpell's 81, on us as a player: a corpse target (Type 2 or 3) has OP_RezzRequest sent for
	// it, nothing said.
	auto it = m_zone.Spawns().find(m_game_values.target);
	if (m_game_values.target == 0 || it == m_zone.Spawns().end() || it->second.npc < 2)
		return;
	const ZoneSpawn &corpse = it->second;
	m_zone.RezzRequest(it->first, corpse.y, corpse.x, corpse.z, value, static_cast<int16_t>(spell.id), corpse.name);
}

uint16_t FrontEnd::NearestInView(float range, bool npc) const
{
	if (!m_zone_view)
		return 0;
	uint16_t best = 0;
	float best_distance = 0;
	uint16_t me = m_zone.MySpawnId();
	for (const ZoneView::ViewedSpawn &seen : m_zone_view->SpawnsInView(range)) {
		auto it = m_zone.Spawns().find(seen.id);
		if (seen.id == me || it == m_zone.Spawns().end())
			continue;
		const ZoneSpawn &spawn = it->second;
		if (spawn.npc != (npc ? 1 : 0))
			continue;
		if (npc && spawn.pet_owner) {
			// Not a player's pet (ours included).
			auto owner = m_zone.Spawns().find(spawn.pet_owner);
			if (spawn.pet_owner == me || (owner != m_zone.Spawns().end() && owner->second.npc == 0))
				continue;
		}
		// Heard from in the last 12 seconds, moving, or an NPC standing still; not invisible to us;
		// for an NPC, not a horse with a rider (ActorInfo's Rider).
		bool current = m_now_ms - spawn.updated_ms < 12001 || spawn.speed != 0 || npc;
		if (!current || InvisibleToMe(spawn) || (npc && m_mounts.RiderOf(seen.id)))
			continue;
		if (seen.from_camera <= range && (!best || seen.from_camera < best_distance) && seen.camera_clear) {
			best = seen.id;
			best_distance = seen.from_camera;
		}
	}
	return best;
}

void FrontEnd::TargetNearest(bool npc)
{
	uint16_t id = NearestInView(500, npc);
	if (!id)
		return;
	const ZoneSpawn &spawn = m_zone.Spawns().at(id);
	// ExecuteCmd 29: an NPC of an untargetable body type (11, 60, 65, 67) below race 2253 leaves
	// the target as it was. A horse (race 216) with a Rider gives its rider.
	if (npc && spawn.race < 0x8cd &&
		(spawn.body_type == 11 || spawn.body_type == 60 || spawn.body_type == 65 || spawn.body_type == 67))
		return;
	if (uint16_t rider = spawn.race == 216 ? m_mounts.RiderOf(id) : 0)
		id = rider;
	SetTarget(id);
}

void FrontEnd::CycleNearestTarget()
{
	// Zeal's CycleTarget::get_next_ent(250, NPC): three seconds since the last press starts again
	// at the nearest.
	if (!m_zone_view)
		return;
	if (m_now_ms - m_cycle_ms > 3000)
		m_cycle_index = -1;
	m_cycle_ms = m_now_ms;
	uint16_t me = m_zone.MySpawnId();
	struct Near
	{
		uint16_t id;
		float distance;
	};
	std::vector<Near> near;
	for (const ZoneView::ViewedSpawn &seen : m_zone_view->SpawnsInView(250)) {
		auto it = m_zone.Spawns().find(seen.id);
		if (seen.id == me || it == m_zone.Spawns().end())
			continue;
		const ZoneSpawn &spawn = it->second;
		// get_world_visible_actor_list(250, true): within 250 of us, level, not invisible to us,
		// and a line to it from our head or feet.
		if (spawn.npc != 1 || spawn.level == 0 || seen.from_me_2d > 250 || !seen.me_clear || InvisibleToMe(spawn))
			continue;
		// is_a_mount: not a horse a player rides (ActorInfo's Rider of Type 0).
		if (uint16_t rider = m_mounts.RiderOf(seen.id)) {
			auto ridden_by = m_zone.Spawns().find(rider);
			if (ridden_by != m_zone.Spawns().end() && ridden_by->second.npc == 0)
				continue;
		}
		// A pet only of an NPC or an NPC's corpse (or of no one we know): Zeal's EntityTypes NPC (1)
		// and NPCCorpse (2), what EQMacEmu sends and IDied makes.
		if (spawn.pet_owner) {
			auto owner = m_zone.Spawns().find(spawn.pet_owner);
			bool npc_owner = owner != m_zone.Spawns().end() && (owner->second.npc == 1 || owner->second.npc == 2);
			if (spawn.pet_owner == me || (owner != m_zone.Spawns().end() && !npc_owner))
				continue;
		}
		near.push_back({seen.id, seen.from_me});
	}
	if (near.empty())
		return;
	std::stable_sort(near.begin(), near.end(), [](const Near &a, const Near &b) { return a.distance < b.distance; });
	auto advance = [&] {
		if (++m_cycle_index >= static_cast<int>(near.size()))
			m_cycle_index = 0;
	};
	advance();
	if (near[m_cycle_index].id == m_game_values.target)
		advance();
	SetTarget(near[m_cycle_index].id);
}

void FrontEnd::ToggleTarget()
{
	if (m_chats.Typing()) // UI_ChatInputCheck() == 2
		return;
	uint16_t me = m_zone.MySpawnId();
	if (m_game_values.target == me) {
		if (m_toggle_target && m_zone.Spawns().count(m_toggle_target))
			SetTarget(m_toggle_target);
		return;
	}
	if (m_game_values.target)
		m_toggle_target = m_game_values.target;
	SetTarget(me);
}

void FrontEnd::AnswerTellAfk(const std::string &sender, const std::string &text)
{
	// msg_new_text's tells (channels 7 and 14) while we're AFK: a tell back (OP_ChannelMessage 7)
	// with "AFK Message: " (eqstr 1418) and /afk's message, or eqstr 1419 without one; not to a
	// tell that's someone's answer (starting with 1417 or 1418), so two AFK players don't loop.
	// It goes in CEverQuest_GetCurrentLanguage's language with our skill in it, not less
	// Drunkness / 4 as SendNewText's lines are (a GM's 100).
	if (!m_zone.Self().afk)
		return;
	std::string sorry = EqString(1417, "Sorry, I am A.F.K."), label = EqString(1418, "AFK Message: ");
	if (text.compare(0, sorry.size(), sorry) == 0 || text.compare(0, label.size(), label) == 0)
		return;
	m_zone.SendChannel(7, sender,
		m_afk_message.empty() ? EqString(1419, "Sorry, I am A.F.K. (Away From Keyboard) right now.") : label + m_afk_message,
		false);
}

void FrontEnd::AddNameToTellList(const std::string &name)
{
	auto same = [&](const std::string &other) { return Lower(other) == Lower(name); };
	m_tell_list.erase(std::remove_if(m_tell_list.begin(), m_tell_list.end(), same), m_tell_list.end());
	m_tell_list.insert(m_tell_list.begin(), name);
	if (m_tell_list.size() > 50)
		m_tell_list.resize(50);
	m_tell_index = 0;
}

void FrontEnd::CycleReply(bool back)
{
	ChatWindow *chat = m_chats.Typing();
	if (!chat)
		return;
	// The line's start picks the command: eqstr 13974 "/tell", 14202 "/rtarget", or ";tell".
	std::string line = Lower(chat->InputText());
	std::string tell = Lower(EqString(13974, "/tell")), rtarget = Lower(EqString(14202, "/rtarget"));
	std::string command;
	if (line.compare(0, tell.size(), tell) == 0)
		command = EqString(13974, "/tell");
	else if (line.compare(0, rtarget.size(), rtarget) == 0)
		command = EqString(14202, "/rtarget");
	else if (line.compare(0, 5, ";tell") != 0)
		return;
	if (m_tell_list.empty()) {
		// CycleNamesInTellList, then ExecuteCmd: eqstr 12364 (12365 for /rtarget).
		uint32_t id = command == EqString(14202, "/rtarget") ? 12365 : 12364;
		ChatOut(EqString(id, id == 12364 ? "You have not received any tells, so you cannot reply."
		                                 : "You have not received any tells, so you cannot use reply target."),
			ChatType::Default);
		return;
	}
	int count = static_cast<int>(m_tell_list.size());
	m_tell_index = back ? (m_tell_index > 0 ? m_tell_index - 1 : count - 1) : (m_tell_index + 1 < count ? m_tell_index + 1 : 0);
	const std::string &name = m_tell_list[m_tell_index];
	// "/rtarget <name> "; otherwise "/tell <name> ", or the chat server's ";tell <name> " for a
	// name with a dot (another server's).
	if (command == EqString(14202, "/rtarget"))
		chat->Open(command + " " + name + " ");
	else if (name.find('.') != std::string::npos)
		chat->Open(";tell " + name + " ");
	else
		chat->Open(EqString(13974, "/tell") + " " + name + " ");
}

void FrontEnd::OpenChatLine(const std::string &text)
{
	// The active chat window's input box set to it and given the focus.
	if (!ActiveChat().Attached())
		return;
	OpenChat(text);
	m_chat_opened_by_key = true;
}

void FrontEnd::DoDrinkEatPoison(const ZoneItem &item, int16_t slot)
{
	// CInvSlot_DoDrinkEatPoison (@004223ca): by the item's type, food (14), drink (15), alcohol (38),
	// a poison (42), else its click effect.
	auto text = [this](uint32_t id, const char *fallback, const std::vector<std::string> &args = {}) {
		return FormatEqString(m_ui.eqstr, id, fallback, args);
	};
	ZoneProfile &me = const_cast<ZoneProfile &>(m_zone.Profile());
	switch (item.item_type) {
	case 42:
		ApplyPoison(item.id);
		return;
	case 14:
	case 15: {
		bool food = item.item_type == 14;
		int32_t &level = food ? me.hunger : me.thirst;
		if (level > 5999) {
			ChatOut(food ? text(12074, "You could not possibly eat any more, you would explode!")
			             : text(12077, "You could not possibly drink any more, you would explode!"),
				ChatType::Default);
			return;
		}
		ChatOut(food ? text(12075, "You take a bite out of a %1.", {item.name}) : text(12078, "You take a drink from an %1.", {item.name}),
			ChatType::Default);
		level = std::min(level + item.cast_time * 100 / 2, 6000);
		if (!food && m_sound)
			m_sound->PlayWave(0x95);
		ChatOut(food ? text(12076, "Ahhh. That was tasty.") : text(12079, "Ahhh. That was refreshing."), ChatType::Default);
		m_zone.Consume(slot, food ? 1 : 2);
		return;
	}
	case 38: {
		if (me.drunk > 199) {
			ChatOut(text(12080, "You could not possibly consume more alcohol or become more intoxicated!"), ChatType::Default);
			return;
		}
		ChatOut(text(12081, "Glug, glug, glug...  You take a swig of %1.", {item.name}), ChatType::Default);
		// Alcohol Tolerance (66) takes the edge off: a roll under the skill (and under 96) of 40.
		int more = 40;
		if (Skills::HasSkill(me, 66) != 0) {
			int roll = std::rand() % 100 + 1;
			int skill = me.skills[66];
			if (roll <= skill && roll < 96 && skill > 0)
				more = roll * 40 / skill;
		}
		me.drunk = static_cast<int16_t>(std::min(me.drunk + more, 200));
		m_zone.DeleteCharge(slot);
		ChatOut(text(12079, "Ahhh. That was refreshing."), ChatType::Default);
		return;
	}
	default:
		break;
	}
	// A click effect: an item that has one (EffectType2), not while singing for a bard's own kinds
	// (12082), not a worn one, not while casting.
	if (item.stackable < 2 || item.effect_type2 == 0)
		return;
	int8_t kind = item.effect_type2;
	if (me.class_id == 8 && (kind == 2 || kind == 4 || kind == 1) && m_spell_cast.Casting()) {
		ChatOut(text(12082, "You must stop singing to cast this spell!"), ChatType::Spells);
		return;
	}
	if (kind == 2 || m_spell_cast.Casting())
		return;
	if (m_spell_cast.CastItem(item, slot, m_now_ms) && item.item_type == 21 && m_sound)
		m_sound->PlayWave(0x95); // a potion
}

bool FrontEnd::AutoEat(bool food)
{
	// EQ_Character::AutoEat (@004c3988): the first drink (15) or food (14) in the general slots,
	// the slot itself and then its bag's, goes to the zone (OP_Consume {slot, -1, -1, 1 food or 2
	// drink}) and one comes off it here.
	const auto &items = m_zone.Items();
	int type = food ? 14 : 15;
	auto is = [&](int16_t slot) {
		auto it = items.find(slot);
		return it != items.end() && it->second.item_class == 0 && it->second.item_type == type;
	};
	for (int16_t s = Inventory::FirstGeneral; s <= Inventory::LastGeneral; ++s) {
		auto it = items.find(s);
		if (it == items.end())
			continue;
		int16_t slot = -1;
		if (is(s))
			slot = s;
		else if (it->second.item_class == 1)
			for (int n = 0; n < it->second.bag_slots && slot < 0; ++n)
				if (is(Inventory::BagSlot(s, n)))
					slot = Inventory::BagSlot(s, n);
		if (slot >= 0) {
			m_zone.Consume(slot, food ? 1 : 2, false);
			return true;
		}
	}
	return false;
}

void FrontEnd::YelledForHelp(uint16_t id)
{
	auto it = m_zone.Spawns().find(id);
	if (it == m_zone.Spawns().end())
		return;
	const ZoneSpawn &them = it->second;
	const ZoneProfile &me = m_zone.Profile();
	// get_bearing to them (as auto follow's), and CDisplay_HeadingDiff against our heading: d the
	// way round that's shorter (0..256), `diff` its sign before the wrap.
	float degrees = std::atan2(them.x - me.x, them.y - me.y) * 180.0f / 3.14159265f;
	if (degrees < 0)
		degrees += 360;
	float bearing = degrees * 511.5f / 360.0f;
	float heading = me.heading;
	float low = std::min(heading, bearing), high = std::max(heading, bearing);
	float d = high - low, diff = d;
	if (d > 256) {
		diff = d - 512;
		d = 512 - d;
	}
	bool right = (heading < bearing && diff < 0) || (bearing < heading && diff > 0);
	uint32_t text;
	if (d >= 0 && d <= 32)
		text = 12907; // straight ahead
	else if (d > 224 && d <= 256)
		text = 12908; // behind
	else if (d <= 96)
		text = right ? 12909 : 12912;
	else if (d <= 160)
		text = right ? 12910 : 12913;
	else if (d <= 224)
		text = right ? 12911 : 12914;
	else
		return;
	static const char *const fallbacks[] = {"%1 yells for help from straight ahead of you", "%1 yells for help from behind you",
		"%1 yells for help from ahead and to the right of you", "%1 yells for help from off to the right of you",
		"%1 yells for help from behind you and to the right", "%1 yells for help from ahead and to the left of you",
		"%1 yells for help from off to the left of you", "%1 yells for help from behind you and to the left"};
	ChatOut(FormatEqString(m_ui.eqstr, text, fallbacks[text - 12907], {them.DisplayName()}), 0x11a);
}

void FrontEnd::ReleaseZoneWaits()
{
	m_spell_cast.ReleaseWaits();
	m_abilities.ReleaseWaits();
	m_ground.ReleaseWaits();
	m_containers.CombineAnswered();
	m_merchant.ReleaseWaits();
	m_loot.ReleaseWaits();
	m_train.ReleaseWaits();
	m_poison_waiting = false;
	m_window_state.busy = false;
}

bool FrontEnd::ZoneAnswerWaiting() const
{
	return m_window_state.busy || m_spell_cast.Waiting() || m_merchant.Waiting() || m_train.Waiting() ||
	       m_loot.Waiting() || m_ground.Waiting() || m_poison_waiting;
}

void FrontEnd::SavePC(uint8_t why, bool tell)
{
	// CEverQuest::SavePC: not dead nor out of the world; while the zone's answer to something is
	// waited on, the next six-second tick tries again (DAT_007cd847 = 0xb5).
	if (m_dead || m_zone.GetState() != ZoneSession::State::InZone || m_game_values.CurHp() < 1)
		return;
	if (ZoneAnswerWaiting()) {
		m_save_ticks = 181;
		return;
	}
	m_zone.SavePC(why);
	m_save_ticks = 0;
	if (tell && m_zone.Profile().deity != 20000) // CEverQuest_dsp_chat
		ChatOut(FormatEqString(m_ui.eqstr, 12322, "%1 saved.", {m_zone.Profile().name}), 0x111);
}

int FrontEnd::TakeFallDamage(float fall)
{
	// EQ_Character::TakeFallDamage (@004bfe16): the fall, plus a hundredth of what we carry
	// (cur_encumbrance), less 1.5; 10 damage a unit of it, 20000 past 9. Safe fall takes its skill
	// off (Acrobatics, AA 0x7a, adds 10, 20 or 30% of it) and tells the zone either way. None on a
	// horse (ActorInfo's Mount) under 200, nor in the Bazaar (zone 151).
	const ZoneProfile &me = m_zone.Profile();
	float over = static_cast<int16_t>(m_game_values.Weight()) * 0.01f + fall - 1.5f;
	int damage = 0;
	if (over >= 9)
		damage = 20000;
	else if (over > 0) {
		damage = static_cast<int16_t>(over * 10);
		if (damage > 0 && Skills::HasSkill(me, 39) != 0) {
			int16_t safe_fall = std::max<int16_t>(me.skills[39], 0);
			if (int rank = me.aa_ranks[0x7a]; rank >= 1 && rank <= 3)
				safe_fall = static_cast<int16_t>(safe_fall + rank * 10 * safe_fall / 100);
			damage -= safe_fall;
			m_zone.SafeFallSuccess();
		}
		damage = std::max(damage, 0);
	}
	if (m_mounts.Mounted() && damage < 200)
		damage = 0;
	if (me.zone_id == 151)
		damage = 0;
	if (damage <= 0 || m_dead)
		return 0;
	ApplyDamage(0xfc, damage);
	return damage;
}

void FrontEnd::ApplyDamage(uint8_t type, int damage)
{
	// EQ_Character::ApplyDamage (@004c0150), as its three callers have it: on us from no one, no
	// spell, reported (its fourth argument 1) and runes counting (its sixth 1). Its stun (a bash or
	// kick from an attacker) and the damage shield sums it throws away don't come into it.
	const ZoneProfile &me = m_zone.Profile();
	// Nothing dead (StunnedState 4), without control of ourselves (stance 102) or linkdead, nor for
	// races 141, 72, 73 and 114.
	if (m_dead || m_zone.Self().stance == 102 || m_zone.Self().linkdead)
		return;
	if (me.race == 0x8d || me.race == 0x48 || me.race == 0x49 || me.race == 0x72)
		return;
	// Divine aura (SPA 40): -5, which goes no further.
	if (m_buffs.Total(40, true) > 0)
		damage = -5;
	// Already past dying (under -10, under 1 for deity 20000): nothing.
	int least = me.deity != 20000 ? -10 : 1;
	if (m_game_values.CurHp() < least || damage < 1)
		return;
	// OP_EnvDamage for the environment's own (0xf4, 0xf6, 0xfa..0xfd); "You were hit by non-melee
	// for %1 damage." (12481) for all but a melee type.
	if (type == 0xf4 || type == 0xf6 || (type > 0xf9 && type < 0xfe))
		m_zone.ReportEnvDamage(type, damage);
	ChatOut(FormatEqString(m_ui.eqstr, 12481, "You were hit by non-melee for %1 damage.", {std::to_string(damage)}), 0x11b);
	// Mesmerized (SPA 31): it breaks (RemovePCAffectex's StunRelated), and StunRelated again.
	if (int slot = m_buffs.AffectSlot(31); slot >= 0) {
		m_buffs.RemoveSlot(slot);
		StunRelated();
	}
	// Spinning (SPA 64): one chance in 10 to break it; Whirl till you hurl (303) by our level (1 in
	// 1 from 40, 2 from 31, 12 from 25), Dyn's Dizzying Draught (619) 1 in 20.
	if (int slot = m_buffs.AffectSlot(64); slot >= 0) {
		int chance = 10;
		int16_t spell = m_buffs.Slot(slot).spell;
		if (spell == 0x12f)
			chance = me.level >= 40 ? 1 : me.level >= 31 ? 2 : me.level > 24 ? 12 : 10;
		else if (spell == 0x26b)
			chance = 20;
		if (chance - 1 < 1 || Rand() % chance == 0) { // EQ_Character_generateRandomNumberInRange
			m_buffs.RemoveSlot(slot);
			StunRelated();
		}
	}
	// A rune (SPA 55; a spell's damage, 0xe7, magic runes too, SPA 78) takes it but for a fall,
	// drowning and lava: its counters less the damage; what's left over goes on as the damage and the
	// rune fades, else -6 (all of it absorbed).
	if (type != 0xfc && type != 0xfb && type != 0xfa) {
		int slot = m_buffs.AffectSlot(55);
		if (slot < 0 && type == 0xe7)
			slot = m_buffs.AffectSlot(78);
		while (slot >= 0 && damage >= 1) {
			do {
				int left = static_cast<int16_t>(m_buffs.Slot(slot).counters) - damage;
				left = std::max(left, -0x7fff);
				m_buffs.SetCounters(slot, static_cast<uint16_t>(static_cast<int16_t>(left)));
				if (left < 1) {
					damage = std::abs(static_cast<int16_t>(left));
					m_buffs.RemoveSlot(slot);
				}
				else
					damage = -6;
				slot = m_buffs.AffectSlot(55);
			} while (slot >= 0 && damage >= 1);
			if (type == 0xe7)
				slot = m_buffs.AffectSlot(78);
		}
	}
	// ModifyCurHP (ours through the hit's report below); past -10 HP (1 for deity 20000) our death
	// (SendDeathMessage, the type as the skill) in place of OP_Damage and ReportSuccessfulHit's line
	// and sound, which here are an incoming hit's. KnockoutPassageOfTime knocks us out under 1.
	int hp = m_game_values.CurHp() - (damage == -6 ? 0 : damage);
	if (hp <= least) {
		SendDeathMessage(0, -1, type, damage);
		return;
	}
	m_zone.ReportDamage(type, damage);
	ZoneCast hit;
	hit.target = m_zone.MySpawnId();
	hit.type = type;
	hit.spell = -1;
	hit.damage = damage;
	ApplyCombat(m_combat.Damaged(hit, m_zone, m_game_values.target, m_game_values.CurHp()));
}

void FrontEnd::ProcessEnvironment()
{
	// EQ_Character::ProcessEnvironment (@004c0e32), each second (DoPassageOfTime) for us alive: our
	// body in lava (SwimmingWaterType 7; 3 never comes from the zone's regions) burns, 50 (200 in
	// zones 217 and 212) less a third of our fire resist, or in zone 200 rots, 100 less a third of
	// our disease resist (type 0xf4); in Velious water (8; 4 never comes) we freeze, 50 less a third
	// of our cold resist (0xf6). Never under 10. Type 0xfa for the burning.
	if (!m_zone_view)
		return;
	uint8_t water = static_cast<uint8_t>(m_zone_view->BodyEnvironment());
	if (water <= 2 || water == 5)
		return;
	const ZoneProfile &me = m_zone.Profile();
	int base = 0;
	int damage = 0;
	uint8_t type = 0xfa;
	if (water == 3 || water == 7) {
		damage = me.zone_id == 217 || me.zone_id == 212 ? 200 : 50;
		if (me.zone_id == 200) {
			type = 0xf4;
			damage = static_cast<int16_t>(100 - m_game_values.Resist(13, base) / 3);
		}
		else
			damage = static_cast<int16_t>(damage - m_game_values.Resist(14, base) / 3);
		damage = std::max(damage, 10);
	}
	if (water == 4 || water == 8) {
		type = 0xf6;
		damage = std::max<int>(static_cast<int16_t>(50 - m_game_values.Resist(15, base) / 3), 10);
	}
	if (damage > 0)
		ApplyDamage(type, damage);
}

bool FrontEnd::CanIBreathe() const
{
	const ZoneProfile &me = m_zone.Profile();
	bool head_dry = !m_zone_view || static_cast<uint8_t>(m_zone_view->HeadEnvironment()) < 5;
	if ((head_dry && !NoAirZone(me.zone_id)) || me.deity == 20000 || me.race == 74 || me.race == 24 || me.race == 35)
		return true;
	return m_buffs.Total(14, true) > 0; // water breathing
}

int FrontEnd::MaxAirSupply() const
{
	// (STA - 30) * Innate Lung Capacity's 100, 110, 125 or 150 percent / 100, from 10 to that
	// percent; an Iksar's 127.
	const ZoneProfile &me = m_zone.Profile();
	int base = 0;
	int16_t sta = static_cast<int16_t>(m_game_values.Stat(6, base));
	int percent = 100;
	switch (me.aa_ranks[0x10]) {
	case 1: percent = 110; break;
	case 2: percent = 125; break;
	case 3: percent = 150; break;
	default: break;
	}
	if (me.race == 128)
		return 127;
	int16_t air = static_cast<int16_t>(static_cast<int16_t>(sta - 30) * percent / 100);
	if (air < 10)
		return 10;
	return std::min<int>(air, percent);
}

void FrontEnd::BreathPassageOfTime(uint64_t now_ms)
{
	if (m_zone.GetState() != ZoneSession::State::InZone)
		return;
	int max = MaxAirSupply();
	if (m_air < 0) // no profile's yet
		m_air = max;
	if (now_ms - m_air_tick_ms > 1000) {
		m_air_tick_ms = now_ms;
		// ProcessAirSupply, for us alive (Type 0): breathing fills it; else one off a tick, and with
		// none left an eighth of our max HP as drowning's damage (0xfb).
		if (!m_dead) {
			if (CanIBreathe())
				m_air = max;
			else if (m_air < 1) {
				m_air = 0;
				int16_t damage = static_cast<int16_t>(static_cast<double>(m_game_values.MaxHp()) * 0.125);
				if (damage > 0)
					ApplyDamage(0xfb, damage);
			}
			else
				--m_air;
			ProcessEnvironment(); // DoPassageOfTime: right after ProcessAirSupply
		}
	}
	m_game_values.air_supply = m_air;
	m_game_values.max_air_supply = max;
	// UpdateBreathIndicator: past 500 ms, the window shown while we can't breathe, hidden once we can.
	if (now_ms > m_breath_window_ms + 500) {
		bool breathe = CanIBreathe();
		bool shown = m_windows.Shown("BreathWindow");
		if (!breathe && !shown)
			m_windows.Show("BreathWindow", true);
		else if (breathe && shown)
			m_windows.Show("BreathWindow", false);
		m_breath_window_ms = now_ms;
	}
}

void FrontEnd::StunMe(int32_t duration_ms)
{
	// Never under divine aura (SPA 40). Under a second is a second for a player (so the zone's 0,
	// Client::UnStun, stuns us a second unless we're stunned already). Only when the stun timer is
	// clear: the drugged room (SetSpecialEnvironment 0x17), our speed 0 (no control from here) and
	// "You are stunned!" (12479).
	if (m_buffs.Total(40, true) > 0)
		return;
	if (duration_ms < 1000)
		duration_ms = 1000;
	if (m_stun_until_ms != 0)
		return;
	m_stun_until_ms = m_now_ms + static_cast<uint32_t>(duration_ms);
	m_stunned = true;
	if (m_sound)
		m_sound->SetSpecialEnvironment(23);
	ChatOut(EqString(12479, "You are stunned!"), 0x111);
}

void FrontEnd::StunPassageOfTime(uint64_t now_ms)
{
	// DoPassageOfTime: the timer past, StunnedState 0, "You are unstunned." (12498) and
	// SetGenericEnvironment.
	if (m_stun_until_ms == 0 || m_stun_until_ms >= now_ms)
		return;
	m_stun_until_ms = 0;
	m_stunned = false;
	ChatOut(EqString(12498, "You are unstunned."), 0x111);
	if (m_sound)
		m_sound->SetGenericEnvironment();
}

void FrontEnd::DrunkPassageOfTime(uint64_t now_ms)
{
	// EQ_Character::DoPassageOfTime, more than 6 s since the last time (the first at once): a point
	// of Drunkness off. Under 40 after that, the stagger off and SetGenericEnvironment; else the
	// stagger by how drunk we are (DrunkMovementModifier 0.35 + Drunkness / 4 * 0.01,
	// DrunkMovementSize Drunkness / 8 + 1) and SetSpecialEnvironment, the drugged room. Either one
	// puts back what being stunned or underwater set. Past 99, MovementSpeedX and Y nudged off 0.
	// Over 69 keeps us in first person (CameraControls' DrunkView). Not dead (Type 0 only).
	if (m_dead || m_zone.GetState() != ZoneSession::State::InZone || !m_zone_view)
		return;
	if (now_ms - m_drunk_ms <= 6000)
		return;
	m_drunk_ms = now_ms;
	ZoneProfile &me = const_cast<ZoneProfile &>(m_zone.Profile());
	if (me.drunk > 0) {
		--me.drunk;
		if (me.drunk < 40) {
			m_zone_view->SetDrunkMovement(false, 0.35f, 1);
			if (m_sound)
				m_sound->SetGenericEnvironment();
		}
		else {
			m_zone_view->SetDrunkMovement(true, (me.drunk >> 2) * 0.01f + 0.35f, (me.drunk >> 3) + 1);
			if (m_sound)
				m_sound->SetSpecialEnvironment(23);
		}
	}
	if (me.drunk > 99)
		m_zone_view->DrunkNudge();
}

void FrontEnd::ProcessFatigue()
{
	// EQ_PC::ProcessFatigue (@004d0424), DoPassageOfTime's every 6 s: up 1 starving or parched (the
	// profile's hunger or thirst 0), up 1 running (DAT_0079856d) and moving, up 1 in water
	// (SwimmingWaterType 5..10); then, fed and watered with it where the last tick left it, down 10
	// (to 0 under 11). DAT_0063dea4, the last, starts 0 and lasts the run. (Under DAT_00798560 or
	// DAT_00798620 it's 0; nothing sets them.)
	ZoneProfile &me = m_zone.EditProfile();
	auto set = [&](int value) { me.fatigue = static_cast<int8_t>(std::clamp(value, 0, 100)); }; // SetFatigue
	bool swimming = m_zone_view && render::Swimming(m_zone_view->BodyEnvironment());
	bool fed = me.hunger != 0 && me.thirst != 0;
	if (!fed || m_run || swimming) {
		if (!fed)
			set(me.fatigue + 1);
		if (m_run && m_zone_view && m_zone_view->Movement().speed != 0)
			set(me.fatigue + 1);
		if (swimming)
			set(me.fatigue + 1);
	}
	if (me.fatigue == m_last_fatigue && me.hunger > 0 && me.thirst > 0)
		set(me.fatigue < 11 ? 0 : me.fatigue - 10);
	m_last_fatigue = me.fatigue;
}

bool FrontEnd::MoveToZone(uint32_t zone, int32_t reason)
{
	// CEverQuest::MoveToZone_2 (@005460b5): nothing without control of ourselves (stance 102).
	// IsZoneAvailable (@00545e59): Paineel (75) without paineel.s3d in the folder says 12384 and is
	// refused there and then; else the zone's asked (OP_ZoneChange) and its answer comes back as
	// ZoneApproved or ZoneDenied.
	if (m_zone.Self().stance == 102)
		return false;
	if (zone == 75 && !m_ui.eq_dir.empty() && !std::filesystem::exists(m_ui.eq_dir + "/paineel.s3d")) {
		ChatOut(EqString(12384, "You may not zone there, you do not have the required files."), ChatType::Red);
		ZoneRefused(0);
		return false;
	}
	return m_zone.RequestZoneChange(zone, reason);
}

void FrontEnd::ZoneRefused(int32_t why)
{
	// MoveToZone_2, IsZoneAvailable not 1 (ZoneSession gives a deity 20000 one 0): dead (StunnedState
	// 4: going home), or with a name with an apostrophe in it (@00546057), "Your Home Zone is
	// unavailable, going back to Character Selection Screen!" and OP_Logout, no camp.
	const std::string &name = m_zone.Profile().name;
	if (m_dead || name.find('\'') != std::string::npos) {
		m_logout_text = "Your Home Zone is unavailable, going back to Character Selection Screen!";
		ChatOut(m_logout_text, ChatType::Red);
		m_zone.LogoutNow();
		return;
	}
	// Why, in red; for any other answer the zone we're in: under its GetMinLevel 12385 (dsp_chat's
	// own color), not one the table knows 12386, else nothing.
	uint32_t id = why == -7 ? 252 : why == -2 ? 5049 : why == -3 ? 5050 : why == -6 ? 5052 : why == -1 ? 5051 : 0;
	if (id != 0)
		ChatOut(EqString(id, "You can't enter that zone right now."), ChatType::Red);
	else {
		uint32_t here = m_zone.Profile().zone_id;
		if (ShortZoneName(here).empty())
			ChatOut(EqString(12386, "That zone is currently down, moving you to safe point within your current zone."),
				ChatType::Red);
		else if (m_zone.Profile().level < ZoneMinLevel(here))
			ChatOut(EqString(12385, "Your will is not strong enough to leave the material plane."), ChatType::Default);
	}
	// Off any boat (+0xcb4), back to the zone's safe point (ZoneEnter there too,
	// CDisplay_MoveLocalPlayerToSafeCoords), and SavePC(0x20) from there.
	m_zone.EditProfile().boat.clear();
	if (m_zone_view) {
		const ZoneInfo &info = m_zone.Info();
		m_zone_view->SetPlayerPosition(info.safe_x, info.safe_y, info.safe_z, m_zone_view->Movement().heading);
		m_zone.SetMovement(m_zone_view->Movement()); // ZoneEnter, as SavePC takes it
	}
	SavePC(0x20);
}

bool FrontEnd::AttackRefused()
{
	// StunnedState 7 refuses too, but nothing in eqgame sets it.
	if (m_stunned) {
		ChatOut(EqString(125, "You can't attack while stunned!"), 0xd);
		return true;
	}
	return AttackHeld();
}

void FrontEnd::HungerAndThirst(uint64_t now_ms)
{
	// EQ_Character::ProcessHungerandThirst (@004c0f62), from DoPassageOfTime. The zone digests
	// (OP_Stamina); this eats and drinks for us when we get low and says how we're doing.
	ZoneProfile &me = const_cast<ZoneProfile &>(m_zone.Profile());
	// DoPassageOfTime runs once we are in the world: not before the zone has us.
	if (m_dead || m_zone.GetState() != ZoneSession::State::InZone)
		return;
	if (m_zone.Self().gm || me.deity == 20000) {
		me.hunger = me.thirst = 32000;
		return;
	}
	bool sustained = m_buffs.Total(115, true) != 0; // SPA 115, Song of Sustenance's
	if (sustained) {
		me.hunger = std::max(me.hunger, 3500);
		me.thirst = std::max(me.thirst, 3500);
	}
	// A Bazaar trader (ActorInfo's IsTrader) neither eats nor is told.
	if (m_zone.Self().trader)
		return;
	// 46 s (a monk's 92 s) since the last time; it starts at zero, so the first is as we come in.
	// Innate Metabolism (GetAbility 0xf) stretches it 110, 125 or 150% more.
	uint64_t every = me.class_id == 7 ? 92000 : 46000;
	if (int rank = me.aa_ranks[0xf]; rank != 0) {
		uint64_t percent = rank == 1 ? 0x6e : rank == 2 ? 0x7d : rank == 3 ? 0x96 : 0;
		every += percent * every / 100;
	}
	if (now_ms - m_hunger_ms <= every)
		return;
	auto text = [this](uint32_t id, const char *fallback) { return FormatEqString(m_ui.eqstr, id, fallback, {}); };
	// Not while the zone's answer to something is waiting (DAT_007d0254, DAT_007d0258). On a horse
	// (ActorInfo's Mount) the mount's versions.
	bool waiting = ZoneAnswerWaiting();
	bool mounted = m_mounts.Mounted();
	if (me.thirst < 3000 && !waiting && !AutoEat(false))
		ChatOut(mounted ? text(12484, "You and your mount are thirsty.") : text(12485, "You are thirsty."),
			ChatType::Default);
	if (me.hunger < 3000 && !waiting && !AutoEat(true))
		ChatOut(mounted ? text(12486, "You and your mount are hungry.") : text(12487, "You are hungry."),
			ChatType::Default);
	m_hunger_ms = now_ms;
	if (sustained)
		return;
	// CalculateHungerThirstStatus (@004c3bfa): the charges of food and drink in the general slots
	// and their bags; none 1 (4 for drink), one 2 (8).
	int food = 0, drink = 0;
	const auto &items = m_zone.Items();
	auto count = [&](int16_t slot) {
		auto it = items.find(slot);
		if (it == items.end() || it->second.item_class != 0)
			return;
		if (it->second.item_type == 14)
			food += static_cast<uint8_t>(it->second.charges);
		if (it->second.item_type == 15)
			drink += static_cast<uint8_t>(it->second.charges);
	};
	for (int16_t s = Inventory::FirstGeneral; s <= Inventory::LastGeneral; ++s) {
		auto it = items.find(s);
		if (it == items.end())
			continue;
		count(s);
		if (it->second.item_class == 1)
			for (int n = 0; n < it->second.bag_slots; ++n)
				count(Inventory::BagSlot(s, n));
	}
	int status = food == 0 ? 1 : food < 2 ? 2 : 0;
	status += drink == 0 ? 4 : drink < 2 ? 8 : 0;
	static const std::pair<uint32_t, const char *> Says[] = {
		{0, nullptr},
		{12488, "You are out of food."},
		{12489, "You are low on food."},
		{0, nullptr},
		{12490, "You are out of drink."},
		{12491, "You are out of food and drink."},
		{12492, "You are out of drink and low on food."},
		{0, nullptr},
		{12493, "You are low on drink."},
		{12494, "You are out of food and low on drink."},
		{12495, "You are low on food and drink."},
	};
	if (Says[status].first)
		ChatOut(text(Says[status].first, Says[status].second), ChatType::Default);
}

void FrontEnd::ReadNote(const ZoneItem &item, int16_t slot)
{
	// A note (type 0): CNoteWnd's Deactivate, then CheckNote; a book's: CBookWnd's, then CheckBook.
	std::string which = std::to_string(slot) + ":" + item.name;
	if (item.book_type != 0) {
		if (!m_book.Check(which, item.name))
			return;
	}
	else {
		m_windows.Show("NoteWindow", false);
		if (m_note_shown == which) {
			m_note_shown.clear();
			return;
		}
		m_note_shown = which;
		m_note_title = item.name;
	}
	m_zone.ReadBook(item.book_type, item.book_file);
}

void FrontEnd::BookText(int type, const std::string &text)
{
	if (type == 1)
		m_book.SetBook(text);
	if (type != 0)
		return;
	SidlWindow *note = m_windows.Find("NoteWindow");
	if (!note)
		return;
	// CNoteWnd::SetNote: the window named for the note, the text black (<c "#000000">...</c>).
	note->Root().text = m_note_title;
	if (SidlWindow::Control *display = note->Find("Note")) {
		display->text = "<c \"#000000\">" + text + "</c>";
		display->scroll_pos = 0;
	}
	m_windows.Show("NoteWindow", true);
	m_windows.Raise("NoteWindow");
}

void FrontEnd::Follow()
{
	auto text = [this](uint32_t id, const char *fallback, const std::vector<std::string> &args = {}) {
		return FormatEqString(m_ui.eqstr, id, fallback, args);
	};
	const ZoneSpawn *target = m_game_values.Target();
	uint32_t refused = 0;
	const char *why = "";
	if (!target || target->npc != 0)
		refused = 13225, why = "You must first target a group member to auto-follow.";
	else if (target->id == m_zone.MySpawnId())
		refused = 13226, why = "You can't auto-follow yourself.";
	else if (!m_group.IsAGroupMember(target->name))
		refused = 13225, why = "You must first target a group member to auto-follow.";
	else if (m_buffs.SpeedModifier(m_zone.Self().run_speed) < -1000) // MovementSpeedModifier: rooted
		refused = 13227, why = "You cannot move right now, how could you follow?";
	else if (m_zone.Self().stance == 102 || m_zone.Self().linkdead) {
		ChatOut(text(13228, "You are not yourself right now, you cannot follow."), ChatType::Default);
		return;
	}
	else if (m_zone.Self().stance != 100)
		refused = 13229, why = "Stand up first!";
	if (refused != 0) {
		ChatOut(text(refused, why), ChatType::Default);
		return;
	}
	ChatOut(text(13230, "You will now auto-follow %1.", {target->DisplayName()}), ChatType::Default);
	ChatOut(text(13231, "*WARNING*: Do NOT use around lava, water, cliffs, or other dangerous areas because you WILL fall into them. You have been warned."),
		ChatType::Red);
	ChatOut(text(13232, "Also, auto-follow works best in wide open areas with low lag.  Twisty areas, lag, and other factors may cause auto-follow to fail."),
		ChatType::Red);
	m_following = target->id;
}

void FrontEnd::TurnOffAutoFollow(bool say)
{
	if (m_following == 0)
		return;
	m_autorun = false;
	m_run = true;
	auto it = m_zone.Spawns().find(m_following);
	if (say && it != m_zone.Spawns().end())
		ChatOut(FormatEqString(m_ui.eqstr, 12694, "You are no longer auto-following %1.", {it->second.DisplayName()}),
			ChatType::Default);
	m_following = 0;
}

void FrontEnd::FollowPlayerAI()
{
	if (m_following == 0 || !m_zone_view)
		return;
	auto it = m_zone.Spawns().find(m_following);
	if (it == m_zone.Spawns().end()) {
		// ~EQPlayer: whoever followed them stops, without a word.
		TurnOffAutoFollow(false);
		return;
	}
	const ZoneSpawn &them = it->second;
	if (them.stance == 120) {
		ChatOut(FormatEqString(m_ui.eqstr, 12692, "%1 is dead, cancelling auto-follow.", {them.name}), ChatType::Default);
		TurnOffAutoFollow();
		m_zone_view->Halt();
		return;
	}
	// `this` is pinstCharSpawn: us, or the horse we ride (Movement is either's), which
	// ProcessControls hands our Following. Theirs, riding, is still them, on the saddle (/follow's own
	// Mount as Following doesn't last: ours is the one copied).
	ZoneMovement me = m_zone_view->Movement();
	render::Vec3 at{them.y, them.x, them.z}; // WLD x is the server's y
	m_zone_view->SpawnPosition(them.id, at);
	float dx = at.y - me.x, dy = at.x - me.y;
	float distance = std::hypot(dx, dy); // CDisplay_TrueDistance, its last argument 0: across the ground
	if (distance > 200) {
		ChatOut(FormatEqString(m_ui.eqstr, 12693, "%1 is too far away, cancelling auto-follow.", {them.DisplayName()}),
			ChatType::Default);
		TurnOffAutoFollow();
		m_zone_view->Halt();
		return;
	}
	float lift = m_zone_view->CenterHeight(them.id) + m_zone_view->CenterHeight(m_zone.MySpawnId());
	// get_bearing: atan2 of the x and y differences, in degrees, as 511.5ths of a turn.
	float degrees = std::atan2(dx, dy) * 180.0f / 3.14159265f;
	if (degrees < 0)
		degrees += 360;
	float bearing = degrees * 511.5f / 360.0f;
	// CastRay from them (1 higher for races 8, 11 and 12) to us, or to our horse.
	if (them.race == 8 || them.race == 11 || them.race == 12)
		at.z += 1;
	if (m_zone_view->CanSee(at, {me.y, me.x, me.z})) {
		float heading = me.heading, turned = bearing;
		if (distance >= 20) {
			// CDisplay_HeadingDiff: the way round that's shorter, at most 4 a frame (9 past a quarter turn).
			float low = std::min(heading, bearing), high = std::max(heading, bearing);
			float diff = high - low, signed_diff = diff;
			if (diff > 256) {
				signed_diff = diff - 512;
				diff = 512 - diff;
			}
			if (diff >= 1) {
				float step = diff < 4 ? diff : diff <= 128 ? 4.0f : 9.0f;
				if ((heading < bearing && signed_diff < 0) || (bearing < heading && signed_diff > 0))
					turned = heading - step;
				else
					turned = heading + step;
				while (turned >= 512)
					turned -= 512;
				while (turned < 0)
					turned += 512;
			}
		}
		m_zone_view->Turn(turned - heading);
	}
	if (distance < lift + 15) {
		m_autorun = false;
		m_zone_view->Halt();
		return;
	}
	const ZoneMovement now = m_zone_view->Movement();
	// process_physics keeps a rider's own MovementSpeed at 0: the horse has it.
	const float their_speed = m_mounts.MountOf(them.id) ? 0 : them.speed;
	if (distance < lift + 30 && (their_speed < now.speed || now.speed == 0))
		m_run = false;
	else
		m_run = true;
	m_autorun = true;
}

void FrontEnd::UpdateDeath(uint64_t now_ms)
{
	if (!m_dead || m_zoning || m_death_ms == UINT64_MAX)
		return;
	if (m_death_ms == 0) {
		// CDisplay::MovePlayer: a corpse whose DeathTimer isn't going yet starts it.
		m_death_ms = now_ms > 1 ? now_ms : 2;
		return;
	}
	if (m_death_ms == 1) {
		// PrepareLocalPCForRepop (the options saved, EQ_PC::PrepareForRepop: in a group our
		// invitation dropped (SetInvited 0), in a raid SetTargetRaidPlayer(0) and ResetFromDeath, a
		// corpse we were looting let go (OP_EndLootRequest); the rest is what the next zone's profile
		// gives back), then MoveToZone(ZoneBoundId, "repop_to_home_at_death", 1, 10) and
		// CDisplay_SwitchToDefaultCameraMode.
		if (m_group.InGroup())
			m_group.DropInvitation();
		m_raid.Died();
		m_loot.Deactivate();
		m_duel.Reset(); // EQ_PC::ResetPlayerStats
		// EQ_PC::PrepareForRepop: sober (the zone zeroes its intoxication too) and
		// SetGenericEnvironment.
		const_cast<ZoneProfile &>(m_zone.Profile()).drunk = 0;
		if (m_sound)
			m_sound->SetGenericEnvironment();
		if (MoveToZone(m_zone.Profile().bind_zone, 10))
			m_death_ms = UINT64_MAX;
		if (m_zone_view) {
			m_zone_view->ResetViewAngle(); // EQ_PC::PrepareForRepop: the overhead view's lens
			m_zone_view->SwitchToDefaultCamera();
		}
		return;
	}
	if (now_ms - m_death_ms > 2000) {
		ChatOut(EqString(539, "Returning to home point, please wait..."), ChatType::Red);
		m_death_ms = 1;
	}
}

void FrontEnd::ReportDeath(const ZoneSession::Event &event)
{
	// CEverQuest::ReportDeath: the duel with them is over, whoever it was with goes (the trade,
	// the merchant, the bank), our target with auto attack, then the killing blow and the death
	// are told.
	uint16_t victim = event.cast.target;
	m_duel.Died(victim, event.cast.caster, event.text);
	if (m_trade.Active() && m_trade.Target() == victim)
		m_trade.Deactivate();
	if (victim == m_merchant.Merchant())
		m_merchant.Deactivate();
	if (victim == m_bank.Banker())
		m_bank.Deactivate(false);
	if (victim != 0 && victim == m_train.Guildmaster()) // CEverQuest_LeaveGuildMaster
		m_train.Deactivate();
	m_tracking.SpawnGone(victim); // the spawn tracked lost (12102); out of the window's list
	if (victim == m_game_values.target) {
		SetTarget(0);
		SetAutoAttack(false);
	}
	// In a group, a member dying keeps their place in pinstGroup with HpCurrent -11.
	if (m_group.InGroup())
		for (int i = 0; i < Group::Members; ++i)
			if (const ZoneSpawn *member = m_group.MemberSpawn(i); member && member->id == victim) {
				m_group.MemberDied(i, victim);
				m_zone.SetSpawnHp(victim, -11);
			}
	if (victim == m_zone.MySpawnId())
		IDied();
	Combat::Report report = m_combat.Died(event, m_zone, m_game_values.target, m_game_values.CurHp());
	if (event.cast.type == 231) {
		std::vector<SpellCasting::Line> lines;
		std::vector<SpellCasting::Animation> animations;
		SpellCasting(m_ui.spells, m_ui.eqstr, &m_filters, GroupSpawns()).DeathBlow(event.cast, report.told, m_zone, lines, animations);
		for (const SpellCasting::Line &line : lines)
			ChatOut(line.text, line.type);
	}
	ApplyCombat(report);
	// EQPlayer::IDied, after the death's told: the spawn becomes its corpse, named for it (ours too:
	// the rest of ours is IDied()).
	m_zone.BecomeCorpse(victim, static_cast<uint16_t>(event.value));
}

bool FrontEnd::CanSee(uint16_t spawn) const
{
	auto it = m_zone.Spawns().find(spawn);
	if (!m_zone_view || it == m_zone.Spawns().end())
		return true; // ourselves, or nothing to look through yet
	const ZoneProfile &me = m_zone.Profile();
	const ZoneSpawn &them = it->second;
	uint16_t race = m_zone.Self().race;
	float up = race == 8 || race == 11 || race == 12 ? 1.0f : 0.0f;
	return m_zone_view->CanSee({me.y, me.x, me.z + up}, {them.y, them.x, them.z});
}

bool FrontEnd::SeesTarget() const
{
	auto it = m_zone.Spawns().find(Target());
	if (!m_zone_view || it == m_zone.Spawns().end())
		return true; // ourselves, or nothing to look through yet
	auto up = [](uint16_t race) { return race == 8 || race == 11 || race == 12 ? 1.0f : 0.0f; };
	const ZoneProfile &me = m_zone.Profile();
	const ZoneSpawn &them = it->second;
	return m_zone_view->CanSee({me.y, me.x, me.z + up(m_zone.Self().race)}, {them.y, them.x, them.z + up(them.race)});
}

void FrontEnd::ChangeStance(uint8_t stance)
{
	uint8_t was = m_zone.Self().stance;
	if (stance == was || m_zone.GetState() != ZoneSession::State::InZone)
		return;
	// EQPlayer::ChangeStance: no sitting on a horse; lying down gets off it, the buff with it.
	if (!m_mounts.StanceChange(m_zone.MySpawnId(), stance))
		return;
	if (m_zone.CampRemainingMs() != 0) { // any change of ours calls a camp off
		m_zone.CancelCamp();
		ChatOut(EqString(12290, "You abandon your preparations to camp."), 0x111);
	}
	if (m_poison_ms != 0) { // and a poison being applied
		ChatOut(EqString(12497, "Your attempt to apply poison has been cancelled."), 0x111);
		m_poison_ms = 0;
		m_poison_item = 0;
	}
	m_zone.SetStance(stance);
	if (m_zone_view) {
		m_zone_view->SetStance(stance);
		if (stance != 111) {
			m_zone_view->StopDucking();
			m_crouch_sent = false;
		}
	}
	if (stance == 110)
		m_sat_ms = m_now_ms; // UnknownTimer5
	if (was == 110)
		m_spell_book.StoodUp();
}

void FrontEnd::LeftClickedOnPlayer(uint16_t spawn)
{
	auto it = m_zone.Spawns().find(spawn);
	bool untargetable = false;
	if (it != m_zone.Spawns().end() && it->second.race < 0x8cd) {
		int16_t body = it->second.body_type;
		untargetable = body == 11 || body == 65 || body == 67 || body == 60;
	}
	if (!untargetable)
		SetTarget(spawn);
	if (m_zone.Items().count(Inventory::Cursor) || Inventory::CursorMoneyType(m_zone.Profile()))
		m_trade.DropOnPlayer(spawn);
}

void FrontEnd::UseCenterScreen()
{
	// ExecuteCmd 14 (the new UI's branch): the middle of the 3D view. Whoever's there, as the left
	// button does, then with no target or an NPC's, as the right one does too; with nobody, only a
	// door or switch (no ground item or ladder, nothing held dropped).
	if (!m_zone_view)
		return;
	const Rect view = m_viewport_set ? m_viewport : Rect{0, 0, m_game_width, m_game_height};
	int x = (view.x + view.Right()) / 2, y = (view.y + view.Bottom()) / 2;
	uint16_t id = m_zone_view->PickSpawn(x, y, m_zone.MySpawnId());
	if (!id) {
		ClickedSwitch(x, y);
		return;
	}
	LeftClickedOnPlayer(id);
	auto target = m_zone.Spawns().find(m_game_values.target);
	if (m_game_values.target == 0 || (target != m_zone.Spawns().end() && target->second.npc == 1))
		RightClickedOnPlayer(id);
}

void FrontEnd::WorldClick(int x, int y)
{
	if (uint16_t id = m_zone_view->PickSpawn(x, y, m_zone.MySpawnId())) {
		LeftClickedOnPlayer(id);
		m_group.Clicked(id); // EQ_3DView_MouseUp: a member clicked is the one selected
		return;
	}
	if (!m_trade.Active()) {
		bool held = m_zone.Items().count(Inventory::Cursor) != 0;
		// What's held goes on the ground (the coins nowhere) only with the click in the 3D view.
		const Rect &v = m_viewport;
		bool inside = !m_viewport_set || (x >= v.x && y >= v.y && x <= v.Right() && y <= v.Bottom());
		if (held && inside && m_ground.DropRequest(m_now_ms))
			return;
		if (!held && inside && Inventory::CursorMoneyType(m_zone.Profile()))
			return;
		uint32_t drop_id = 0;
		if (!held && !m_containers.WorldOpen() && m_zone_view->PickGroundItem(x, y, m_zone.MySpawnId(), drop_id) && m_ground.PickUp(drop_id))
			return;
	}
	// No switch: CEverQuest_ClickedObject, which gets on a ladder (CDisplay::GetOnActor).
	if (!ClickedSwitch(x, y) && m_zone_view->ClickLadder(x, y) == 1)
		ChatOut(EqString(12008, "You are too far away from the ladder, get closer."), 0x111);
}

bool FrontEnd::ClickedSwitch(int x, int y)
{
	// CEverQuest_ClickedSwitch (@00547034): a trap takes our Disarm Traps skill and nothing held;
	// else what's on the cursor goes with the click: lockpicks (item type 12) with our Pick Lock
	// skill, an item of type 39 with its HouseLockID, a key (33), a container, a book or any other
	// item with skill 0.
	const ZoneProfile &me = m_zone.Profile();
	ZoneDoors::Held held;
	held.disarm = static_cast<int16_t>(Skills::HasSkill(me, 17));
	if (auto cursor = m_zone.Items().find(Inventory::Cursor); cursor != m_zone.Items().end()) {
		const ZoneItem &item = cursor->second;
		held.item = item.id;
		if (item.item_class == 0 && item.item_type == 12)
			held.skill = static_cast<int16_t>(Skills::HasSkill(me, 35));
		else if (item.item_class == 0 && item.item_type == 39)
			held.skill = item.house_lock;
	}
	uint8_t door = 0;
	uint16_t item = 0xffff;
	int16_t skill = 0;
	switch (m_zone_view->ClickDoor(x, y, held, door, item, skill)) {
	case ZoneDoors::Use::Ask:
		m_zone.ClickDoor(door, item, skill);
		return true;
	case ZoneDoors::Use::TooFar:
		// EQSwitch::UseSwitch: 1462 through CEverQuest_dsp_chat (0x111).
		ChatOut(EqString(1462, "You can't reach that, get closer."), ChatType::Default);
		return true;
	case ZoneDoors::Use::Nothing:
		break;
	}
	return false;
}

void FrontEnd::FaceSpawn(uint16_t id)
{
	// EQPlayer::FacePlayer: our heading turned to get_bearing's to them.
	auto it = m_zone.Spawns().find(id);
	if (it != m_zone.Spawns().end())
		FacePoint(it->second.x, it->second.y);
}

void FrontEnd::FacePoint(float x, float y)
{
	if (!m_zone_view)
		return;
	ZoneMovement me = m_zone_view->Movement();
	float degrees = std::atan2(x - me.x, y - me.y) * 180.0f / 3.14159265f;
	if (degrees < 0)
		degrees += 360;
	m_zone_view->Turn(degrees * 511.5f / 360.0f - me.heading);
}

bool FrontEnd::IsOkToTransact() const
{
	// On a boat (ActorInfo's AttachedEntity) that's the whole of it: a rowboat (race 141) is fine
	// whatever else goes on, a ship, a launch or the ghost ship never is.
	if (uint16_t boat = m_zone_view ? m_zone_view->Vehicle() : 0) {
		auto it = m_zone.Spawns().find(boat);
		return it != m_zone.Spawns().end() && it->second.race == 141;
	}
	// Our DeathTimer not running and our deity not 20000.
	if (DeathTimerRunning() || m_zone.Profile().deity == 20000)
		return false;
	// Not camping, nothing waited on from the zone by any window, a spell or an ability (DAT_007d0254,
	// DAT_007d0258), no world container (pWorldItems), spellbook, bank, merchant, trainer, corpse,
	// trade or bazaar window.
	return m_zone.CampRemainingMs() == 0 && !m_spell_cast.AnyWait() && !m_spell_book.Activated() &&
	       !m_bank.Active() && !m_bazaar.Active() && !m_merchant.Active() && !m_train.Active() &&
	       !m_loot.Active() && !m_trade.Active() && !m_containers.WorldOpen();
}

void FrontEnd::RightClickedOnPlayer(uint16_t spawn)
{
	if (!IsOkToTransact())
		return;
	// Ourselves goes straight to the inspect.
	if (spawn == m_zone.MySpawnId()) {
		InspectClicked(spawn);
		return;
	}
	auto it = m_zone.Spawns().find(spawn);
	if (it == m_zone.Spawns().end())
		return;
	const ZoneSpawn &who = it->second;
	// A corpse: CEverQuest_LootCorpse; out of reach, it's considered as anyone is.
	if (who.npc >= 2 && m_loot.LootCorpse(spawn))
		return;
	constexpr int Banker = 16, Merchant = 32;
	// EQ_3DView_MouseUp: a merchant, a banker, our guildmaster and /consider do nothing while our
	// DeathTimer runs.
	const bool dead = DeathTimerRunning();
	if (who.npc < 2 && who.class_id == Merchant) {
		if (m_zone.SpawnDistance(spawn) <= 20) {
			if (dead)
				return;
			m_abilities.MakeMeVisible();
			AutoAttackOff(1466); // "Auto attack off."
			m_merchant.Request(spawn);
			return;
		}
	}
	else if (who.race == 141 && who.npc == 1) {
		// A boat: the one we steer, we let go of (pinstCharSpawn us again, it stops); the one we
		// stand on, we ask for its helm (the zone's answer makes it ours).
		if (!m_zone_view)
			return;
		if (m_zone_view->Steered() == spawn) {
			m_zone.ControlBoat(spawn, false);
			m_zone_view->Steer(0);
		}
		else if (m_zone_view->Vehicle() == spawn)
			m_zone.ControlBoat(spawn, true);
		return;
	}
	if (who.npc < 2 && who.class_id == Banker && m_zone.SpawnDistance(spawn) <= 20) {
		if (dead)
			return;
		m_bank.Activate(spawn);
		if (m_bank.Active()) // CBankWnd::Activate, after the banker's welcome
			AutoAttackOff(1466);
		return;
	}
	// A Bazaar trader (ActorInfo's IsTrader; not a banker or guildmaster) within 20: its shop asked
	// (OP_TraderShop), waiting as for a merchant. eqgame says 1468 instead for one with a customer,
	// by an ActorInfo field nothing in eqgame sets.
	if (who.npc < 2 && (who.class_id < 17 || who.class_id > 31) && who.trader && m_merchant.Merchant() == 0 &&
		m_zone.SpawnDistance(spawn) <= 20) {
		if (dead)
			return;
		m_abilities.MakeMeVisible();
		AutoAttackOff(1466); // "Auto attack off."
		m_merchant.RequestTrader(spawn);
		return;
	}
	// A guildmaster (17..31): our class's (ours + 16) is asked to train us, with none training us
	// already; another's turns us away. Either way, /consider follows.
	if (who.npc < 2 && who.class_id >= 17 && who.class_id <= 31 && m_zone.SpawnDistance(spawn) <= 20) {
		const ZoneProfile &me = m_zone.Profile();
		if (me.class_id + 16 == who.class_id) {
			if (dead)
				return;
			if (m_train.Guildmaster() == 0) {
				m_abilities.MakeMeVisible();
				AutoAttackOff(1466); // "Auto attack off."
				m_train.Request(spawn);
			}
		}
		else
			ChatOut(FormatEqString(m_ui.eqstr, 1467, "You are not a member of the %1 class guild.  Begone.",
			            {GameValues::ClassDesc(m_ui.eqstr, who.class_id - 16)}),
				10);
	}
	// A spawn of race under 0x8cd with TargetType (body type) 11, 65, 67 or 60 stops here: no
	// /consider and no inspect.
	if (who.race < 0x8cd &&
		(who.body_type == 11 || who.body_type == 65 || who.body_type == 67 || who.body_type == 60))
		return;
	// Anything else: _consider with nothing typed, which considers our target (not who was clicked).
	if (!dead)
		InterpretCommand("/consider");
	InspectClicked(spawn);
}

void FrontEnd::InspectClicked(uint16_t spawn)
{
	// RightClickedOnPlayer's end: CEverQuest_doInspect with nothing on the cursor, /inspect on and
	// our deity not 20000.
	if (m_zone.Items().count(Inventory::Cursor) || !m_inspect_others || m_zone.Profile().deity == 20000)
		return;
	m_inspect.DoInspect(spawn);
}

void FrontEnd::VehiclePassageOfTime(uint64_t now_ms)
{
	if (!m_zone_view || m_zone.GetState() != ZoneSession::State::InZone)
		return;
	// ProcessControls: steering a race 141 boat we're no longer on, we let go of it.
	if (uint16_t steered = m_zone_view->Steered(); steered && m_zone_view->SteeringBoat() && m_zone_view->Vehicle() != steered) {
		auto boat = m_zone.Spawns().find(steered);
		if (boat == m_zone.Spawns().end() || boat->second.race == 141) {
			m_zone.ControlBoat(steered, false);
			m_zone_view->Steer(0);
		}
	}
	// IFoundMyVehicle gives up after 60 s: "I can't find the %s. Sending player to safe point."
	if (m_locate_vehicle_until_ms && now_ms >= m_locate_vehicle_until_ms) {
		m_locate_vehicle_until_ms = 0;
		m_zone.SetLocatingVehicle(false);
		const ZoneInfo &info = m_zone.Info();
		m_zone_view->MoveToSafePoint(info.safe_x, info.safe_y, info.safe_z);
		m_zone.SetBoat("");
	}
	// The wait holds DoPassageOfTime too.
	if (m_locate_vehicle_until_ms || !m_zone_view->Placed() || now_ms - m_boat_tick_ms <= 1000)
		return;
	m_boat_tick_ms = now_ms;
	// DoPassageOfTime: the boat's name is the profile's while we're on it; two seconds off, cleared.
	auto boat = m_zone.Spawns().find(m_zone_view->Vehicle());
	bool off = false;
	if (boat == m_zone.Spawns().end()) {
		if (++m_boat_off_ticks > 1) {
			m_boat_off_ticks = 0;
			m_zone.SetBoat("");
			off = true;
		}
	}
	else {
		m_zone.SetBoat(boat->second.name);
		m_boat_off_ticks = 0;
	}
	if (boat != m_zone.Spawns().end()) {
		if (!m_boarded)
			m_zone.BoardBoat(boat->second.name);
		m_boarded = true;
	}
	else if (off) {
		if (m_boarded)
			m_zone.LeaveBoat();
		m_boarded = false;
	}
}

uint16_t FrontEnd::VehicleSpawn(const std::string &boat) const
{
	// CEverQuest_StripShipName (digits and '#' out) and EQPlayer_get_player_partial_name (the
	// shortest name starting so, trimName'd both ways, case aside).
	ZoneSpawn wanted_spawn;
	wanted_spawn.name = boat;
	std::string wanted = wanted_spawn.DisplayName();
	auto starts = [&](const std::string &name) {
		if (wanted.empty() || name.size() < wanted.size())
			return false;
		for (size_t i = 0; i < wanted.size(); ++i)
			if (std::tolower(static_cast<unsigned char>(name[i])) != std::tolower(static_cast<unsigned char>(wanted[i])))
				return false;
		return true;
	};
	uint16_t found = 0;
	size_t found_length = 0;
	for (const auto &[id, spawn] : m_zone.Spawns()) {
		if (!starts(spawn.DisplayName()))
			continue;
		if (!found || spawn.name.size() < found_length) {
			found = id;
			found_length = spawn.name.size();
		}
	}
	return found;
}

void FrontEnd::FindMyVehicle()
{
	// DoMainLoop: the profile's boat (VehicleSpawn), ZoneEnter in its frame.
	const ZoneProfile &me = m_zone.Profile();
	m_locate_vehicle_until_ms = 0;
	m_zone.SetLocatingVehicle(false);
	if (me.boat.empty() || !m_zone_view)
		return;
	if (uint16_t found = VehicleSpawn(me.boat)) {
		m_zone_view->PutOnVehicle(found, me.x, me.y, me.z, me.heading);
		return;
	}
	// IFoundMyVehicle: "SENDING OUT A MSG_LOCATE_VEHICLE", and up to 60 s for the answer (0x40a2),
	// the game held meanwhile: the loading screen stays (ZoneLoading), we don't move or send our
	// position, and a save keeps ZoneEnter as it came; the zone's messages go on (ProcessMBox).
	m_zone.LocateVehicle(me.boat);
	m_zone.SetLocatingVehicle(true);
	m_locate_vehicle_until_ms = m_now_ms + 60000;
}

void FrontEnd::Sit()
{
	// Standing (or crouching) sits; anything else stands.
	uint8_t stance = m_zone.Self().stance;
	if (stance == 100 || stance == 111)
		ChangeStance(110);
	else
		ChangeStance(100);
}

void FrontEnd::SetAutoAttack(bool on)
{
	m_attack = on;
	if (m_sound)
		m_sound->SetMusicSelection(audio::EqSound::Combat, on && m_config.combat_music);
}

void FrontEnd::ToggleAutoAttack()
{
	if (m_screen != Screen::Zone)
		return;
	if (m_spell_book.Activated() && !m_attack) {
		ChatOut(EqString(9027, "You can't attack with your spell book open."), ChatType::Red);
		return;
	}
	if (m_merchant.Active() || m_bank.Active() || m_train.Guildmaster() != 0)
		return; // pinstActiveMerchant, pinstActiveBanker, pinstActiveGMaster
	uint8_t stance = m_zone.Self().stance;
	if (stance == 100 || m_attack) {
		SetAutoAttack(!m_attack);
		ChatOut(m_attack ? EqString(12370, "Auto attack is on.") : EqString(12371, "Auto attack is off."), ChatType::Red);
	}
	else if (stance == 102)
		ChatOut(EqString(12368, "You do not have control of yourself right now."), ChatType::Red);
	else
		ChatOut(EqString(12369, "You must be standing to attack!"), ChatType::Red);
}

void FrontEnd::AutoAttackOff(uint32_t said)
{
	if (!m_attack)
		return;
	SetAutoAttack(false);
	ChatOut(EqString(said, said == 1466 ? "Auto attack off." : "Auto attack is off."), ChatType::Red);
}

void FrontEnd::ApplyCombat(const Combat::Report &report)
{
	for (const Combat::Line &line : report.lines) {
		if (line.hit_mode < 0) {
			ChatOut(line.text, line.type);
			continue;
		}
		// HandleMyHitsMode and the rest: the line as the chat manager's hit mode for it has it (not
		// logged), and the whole line logged.
		std::string shown;
		if (m_combat.HitModeText(line, m_chats.HitMode(line.hit_mode), shown))
			ChatOut(shown, line.type, false);
		EqLog(line.text);
	}
	if (report.target != 0 && m_game_values.target == 0)
		SetTarget(report.target);
	if (report.my_damage != 0)
		m_zone.ModifyHp(-report.my_damage); // EQ_Character::ModifyCurHP
	if (report.hit_me) {
		// EQPlayer::IWasHit: no more invisible (or hidden, or sneaking), and pushed.
		m_abilities.Hit();
		for (int spa : {12, 28, 29})
			m_buffs.RemoveAffect(spa);
		if (m_zone_view && report.force != 0)
			m_zone_view->Push(report.force, report.heading, report.pitch);
	}
	if (report.close_book && m_spell_book.Activated())
		m_spell_book.Deactivate();
	if (report.hurt_me) {
		// Hit: the book closes, and sitting or kneeling we stand up; on a horse (ActorInfo's Mount)
		// whatever our stance (ChangeStance does nothing standing).
		if (m_spell_book.Activated())
			m_spell_book.Deactivate();
		uint8_t stance = m_zone.Self().stance;
		if (stance == 110 || stance == 105)
			ChangeStance(100);
		if (m_mounts.Mounted())
			ChangeStance(100);
	}
	if (report.blood && m_zone_view)
		m_zone_view->SpurtBlood(report.victim);
	if (report.animation >= 0 && report.victim != 0) {
		if (report.victim != m_zone.MySpawnId())
			m_zone.PlayAnimation(report.victim, report.animation);
		else if (m_zone_view)
			m_zone_view->PlayAnimation(report.animation);
	}
	if (m_zone_view)
		for (const Combat::Sound &sound : report.sounds)
			m_zone_view->PlayActorSound(sound.spawn, sound.wave);
}

int FrontEnd::GeneralOption(OptionsWindow::Host::General setting) const
{
	using General = OptionsWindow::Host::General;
	switch (setting) {
	case General::FastItemDestroy: return m_fast_item_destroy ? 1 : 0;
	case General::GuildInvites: return m_guild_invites ? 1 : 0;
	case General::Autosplit: return m_zone.Profile().autosplit ? 1 : 0;
	case General::Anonymous:
	case General::Roleplaying: return m_zone.Self().anon;
	case General::PlayerTrade: return m_trade_with;
	case General::ItemDropping: return m_ground.fast_drop;
	case General::SoundRealism: return m_sound_realism;
	case General::MusicVolume: return m_music_volume;
	case General::SoundVolume: return m_sound_volume;
	case General::LoadSkin: break;
	}
	return 0;
}

int FrontEnd::MouseOption(OptionsWindow::Host::Mouse setting) const
{
	using Mouse = OptionsWindow::Host::Mouse;
	switch (setting) {
	case Mouse::InvertY: return m_invert_mouse ? 1 : 0;
	case Mouse::LookSpring: return m_look_spring ? 1 : 0;
	case Mouse::MouseLook: return m_mouse_look ? 1 : 0;
	case Mouse::Sensitivity: return m_mouse_sensitivity;
	}
	return 0;
}

void FrontEnd::SetMouseOption(OptionsWindow::Host::Mouse setting, int value)
{
	// COptionsWnd::MousePageWndNotification (@0042c2d6), then saveOptions.
	using Mouse = OptionsWindow::Host::Mouse;
	switch (setting) {
	case Mouse::InvertY:
		m_invert_mouse = value != 0;
		SaveSetting("Defaults", "InvertMouse", value != 0);
		break;
	case Mouse::LookSpring:
		m_look_spring = value != 0;
		SaveSetting("Defaults", "LookSpring", value != 0);
		break;
	case Mouse::MouseLook:
		m_mouse_look = value != 0;
		SaveSetting("Defaults", "MouseLook", value != 0);
		break;
	case Mouse::Sensitivity:
		m_mouse_sensitivity = std::clamp(value, 1, 8);
		SaveSetting("Defaults", "MouseSensitivity", m_mouse_sensitivity);
		break;
	}
}

void FrontEnd::SetGeneralOption(OptionsWindow::Host::General setting, int value)
{
	// COptionsWnd::GeneralPageWndNotification (@0042b532), then saveOptions.
	using General = OptionsWindow::Host::General;
	switch (setting) {
	case General::FastItemDestroy:
		m_fast_item_destroy = value != 0;
		ChatOut(m_fast_item_destroy ? EqString(12032, "Fast Item Destroy is ON.") : EqString(12031, "Fast Item Destroy is OFF."),
			ChatType::Yellow);
		SaveSetting("Defaults", "FastItemDestroy", value != 0);
		break;
	case General::GuildInvites:
		m_guild_invites = value != 0;
		SaveSetting("Defaults", "GuildInvites", value != 0);
		break;
	case General::Autosplit:
		// IsAutoSplitEnabled, said (12036, 12037), and CEverQuest_ToggleAutoSplit.
		ChatOut(value ? EqString(12036, "You will now automatically split money with your group.")
		              : EqString(12037, "You will no longer split money with your group."),
			ChatType::Default);
		m_zone.SetAutoSplit(value != 0);
		break;
	case General::Anonymous:
	case General::Roleplaying: {
		// The state said (12034, 12035; 13233, 13234), OP_SpawnAppearance 21 with it, our name
		// sprite's tint after it (it follows Self()).
		bool anonymous = setting == General::Anonymous;
		bool on = anonymous ? value == 1 || value == 3 : value == 2 || value == 3;
		std::string text = anonymous ? (on ? EqString(12034, "You are now anonymous.") : EqString(12035, "You are no longer anonymous."))
		                             : (on ? EqString(13233, "You are now roleplaying.")
		                                   : EqString(13234, "You are no longer roleplaying."));
		ChatOut(text, ChatType::Default);
		m_zone.SetAnonymous(static_cast<uint8_t>(std::clamp(value, 0, 3)));
		SavePC(0x12); // COptionsWnd::GeneralPageWndNotification
		break;
	}
	case General::PlayerTrade:
		m_trade_with = std::clamp(value, 0, 2);
		SaveSetting("Defaults", "PlayerTrade", m_trade_with);
		break;
	case General::ItemDropping:
		// _fastdrop with "off", "on" or "never".
		InterpretCommand("/fastdrop " + (value == 0 ? EqString(12946, "off") : value == 1 ? EqString(12947, "on") : EqString(12989, "never")));
		break;
	case General::SoundRealism:
		// EqSoundManager::SetEffectsLevel with the value * 100 / 20 hundredths: the reverb's share
		// of the positional sounds started from now on.
		m_sound_realism = value;
		m_ui.sound.effects_level = (value * 100 / 20) * 0.01f;
		if (m_sound)
			m_sound->SetVolumes(m_ui.sound);
		SaveSetting("Sound", "SoundRealism", value);
		break;
	case General::MusicVolume:
	case General::SoundVolume:
		// SetWaveVolume and SetMusicVolume with the value * 100 / 20 hundredths.
		(setting == General::MusicVolume ? m_music_volume : m_sound_volume) = value;
		(setting == General::MusicVolume ? m_ui.sound.music_volume : m_ui.sound.sound_volume) = (value * 100 / 20) * 0.01f;
		if (m_sound)
			m_sound->SetVolumes(m_ui.sound);
		SaveSetting("Sound", setting == General::MusicVolume ? "MusicVolume" : "SoundVolume", value);
		break;
	case General::LoadSkin:
		m_loadskin.Activate(); // GeneralPageWndNotification: CLoadskinWnd::Activate
		break;
	}
}

float FrontEnd::DisplayOption(OptionsWindow::Host::Display setting) const
{
	using Display = OptionsWindow::Host::Display;
	const WindowManager::Globals &windows = m_windows.Global();
	switch (setting) {
	case Display::PCNames: return m_pc_names ? 1.0f : 0.0f;
	case Display::NPCNames: return m_npc_names ? 1.0f : 0.0f;
	case Display::LevelOfDetail: return m_level_of_detail ? 1.0f : 0.0f;
	case Display::Sky: return static_cast<float>(m_sky);
	case Display::SpellNearClip: return m_spell_near_clip;
	case Display::SpellDensity: return m_spell_density;
	case Display::SpellOpacity: return m_spell_opacity;
	case Display::ParticleDensity: return static_cast<float>(m_particle_density);
	case Display::Gamma: return m_gamma;
	case Display::ClipPlane: return static_cast<float>(m_clip_slider);
	case Display::FadeDelay: return static_cast<float>(windows.delay);
	case Display::FadeDuration: return static_cast<float>(windows.duration);
	case Display::WindowAlpha: return static_cast<float>(windows.alpha);
	case Display::FadeToAlpha: return static_cast<float>(windows.fade_to);
	case Display::VideoModes: break;
	}
	return 0;
}

void FrontEnd::SetDisplayOption(OptionsWindow::Host::Display setting, float value)
{
	// COptionsWnd::DisplayPageWndNotification (@0042bba3), then saveOptions.
	using Display = OptionsWindow::Host::Display;
	auto real = [](float f) {
		char text[32];
		snprintf(text, sizeof(text), "%f", f);
		return std::string(text);
	};
	switch (setting) {
	case Display::PCNames: // TurnCharacterNameSpritesOn / Off
		m_pc_names = value != 0;
		SaveSetting("Defaults", "PCNames", m_pc_names ? 1 : 0);
		break;
	case Display::NPCNames: // TAKP's TurnNPCNameSpritesOff (which turns them on) / On
		m_npc_names = m_npc_name_sprites = value != 0;
		SaveSetting("Defaults", "NPCNames", m_npc_names ? 1 : 0);
		break;
	case Display::LevelOfDetail:
		// setLOD: said (6650, 6651), then s3dSetDynamicLOD(on, 1, 100) (ApplyDisplayOptions).
		m_level_of_detail = value != 0;
		ChatOut(m_level_of_detail ? EqString(6650, "Level of Detail *ON*") : EqString(6651, "Level of Detail *OFF*"),
			ChatType::Default);
		SaveSetting("Defaults", "LevelOfDetail", m_level_of_detail ? 1 : 0);
		ApplyDisplayOptions();
		break;
	case Display::Sky: // the sky type (0 none), t3dSetSkyDualLayer
		m_sky = std::clamp(static_cast<int>(value), 0, 2);
		ApplyDisplayOptions();
		SaveSetting("Defaults", "Sky", m_sky);
		break;
	case Display::ParticleDensity: // CDisplay::SetPCloudDensity
		m_particle_density = std::clamp(static_cast<int>(value), 0, 3);
		ApplyDisplayOptions();
		SaveSetting("Defaults", "ParticleDensity", m_particle_density);
		break;
	case Display::SpellDensity:
		m_spell_density = value;
		ApplyDisplayOptions();
		SaveSetting("Defaults", "SpellParticleDensity", real(value));
		break;
	case Display::SpellNearClip:
		m_spell_near_clip = value;
		ApplyDisplayOptions();
		SaveSetting("Defaults", "SpellParticleNearClipPlane", real(value));
		break;
	case Display::SpellOpacity:
		m_spell_opacity = value;
		ApplyDisplayOptions();
		SaveSetting("Defaults", "SpellParticleOpacity", real(value));
		break;
	case Display::Gamma:
		// CDisplay_SetGammaCorrection: t3dSetGammaLevel changes the ramp only full screen, which
		// the TAKP client never is; kept, and nothing more.
		m_gamma = value;
		SaveSetting("Defaults", "Gamma", real(value));
		break;
	case Display::ClipPlane: // DAT_00798b28, _DAT_00799660 (saveOptions2)
		m_clip_slider = std::clamp(static_cast<int>(value), 0, 20);
		m_clip_plane = std::max(m_clip_slider * 0.2f, 0.1f);
		ApplyDisplayOptions();
		SaveSetting("Defaults", "ClipPlane", m_clip_slider);
		break;
	case Display::FadeDelay: m_windows.SetGlobalFadeDelay(static_cast<int>(value)); break;
	case Display::FadeDuration: m_windows.SetGlobalFadeDuration(static_cast<int>(value)); break;
	case Display::WindowAlpha: m_windows.SetGlobalAlpha(static_cast<int>(value)); break;
	case Display::FadeToAlpha: m_windows.SetGlobalFadeTo(static_cast<int>(value)); break;
	case Display::VideoModes:
		m_video_modes.Activate(); // DisplayPageWndNotification: CVideoModesWnd::Activate
		break;
	}
}

void FrontEnd::ReadViewport()
{
	m_viewport = {0, 0, m_game_width, m_game_height}; // InitCharSelectUI's
	m_viewport_set = true;
	if (m_ui_layout_path.empty())
		return;
	IniFile ini;
	ini.Load(m_ui_layout_path);
	std::string section = "ViewPort" + std::to_string(m_game_width) + "x" + std::to_string(m_game_height);
	auto number = [&](const char *key, int fallback) {
		std::string value = ini.Get(section, key);
		return value.empty() ? fallback : std::atoi(value.c_str());
	};
	Rect &v = m_viewport;
	v.x = number("X", 0);
	v.y = number("Y", 0);
	v.w = std::min(number("W", m_game_width), m_game_width);
	v.h = std::min(number("H", m_game_height), m_game_height);
	if (v.x + v.w > m_game_width)
		v.x = m_game_width - v.w;
	if (v.y + v.h > m_game_height)
		v.y = m_game_height - v.h;
}

void FrontEnd::SetPCloudDensity(int level)
{
	static const float densities[] = {0, 0.33f, 0.66f, 1};
	render::SetPCloudDensity(densities[std::clamp(level, 0, 3)]);
}

void FrontEnd::ApplyDisplayOptions()
{
	SetPCloudDensity(m_particle_density);
	m_zone.SetDynamicLights(m_dynamic_lights);
	if (!m_zone_view)
		return;
	m_zone_view->SetDynamicLights(m_dynamic_lights);
	m_zone_view->SetShowOldSpellEffects(m_show_spell_effects);
	m_zone_view->SetShowGrass(m_show_grass);
	m_zone_view->SetSkyMode(m_sky);
	m_zone_view->SetDynamicLod(m_level_of_detail);
	m_zone_view->SetClipPlane(m_clip_plane);
	m_zone_view->SetSpellParticles(m_spell_density, m_spell_opacity, m_spell_near_clip);
}

void FrontEnd::LoadCameras(const IniFile &ini)
{
	// [Camera] User1 and User2: a user camera's table entry, "distance heading height bearing pitch
	// angle user". CEverQuest_loadOptions takes them only with both angles in (0, 500), else
	// CDisplay_default_camera's.
	ZoneView::CameraSetup::View loaded[2];
	bool good = true;
	for (int i = 0; i < 2; ++i) {
		std::string value = ini.Get("Camera", i == 0 ? "User1" : "User2");
		ZoneView::CameraSetup::View &v = loaded[i];
		int user = 0;
		if (value.empty() || std::sscanf(value.c_str(), "%f %f %f %f %f %f %d", &v.distance, &v.heading, &v.height,
		                                 &v.bearing, &v.pitch, &v.angle, &user) != 7 ||
		    v.angle <= 0 || v.angle >= 500)
			good = false;
		v.user = user != 0;
	}
	if (good) {
		m_camera.views[3] = loaded[0];
		m_camera.views[4] = loaded[1];
	}
}

void FrontEnd::SaveCameras()
{
	if (m_config.settings_ini.empty())
		return;
	IniFile ini;
	ini.Load(m_config.settings_ini); // keep the rest
	for (int i = 0; i < 2; ++i) {
		const ZoneView::CameraSetup::View &v = m_camera.views[3 + i];
		char value[160];
		std::snprintf(value, sizeof(value), "%.9g %.9g %.9g %.9g %.9g %.9g %d", v.distance, v.heading, v.height,
			v.bearing, v.pitch, v.angle, v.user ? 1 : 0);
		ini.Set("Camera", i == 0 ? "User1" : "User2", value);
	}
	if (!ini.Save(m_config.settings_ini))
		Log("camera: couldn't write " + m_config.settings_ini);
}

void FrontEnd::SaveSetting(const char *section, const char *key, int value)
{
	SaveSetting(section, key, std::to_string(value));
}

void FrontEnd::SaveSetting(const char *section, const char *key, const std::string &value)
{
	if (m_config.settings_ini.empty())
		return;
	IniFile ini;
	ini.Load(m_config.settings_ini); // keep the rest
	ini.Set(section, key, value);
	if (!ini.Save(m_config.settings_ini))
		Log(std::string("settings: couldn't write ") + section + " " + key + " to " + m_config.settings_ini);
}

QuestPages::Player FrontEnd::QuestPlayer() const
{
	QuestPages::Player player;
	const ZoneProfile &me = m_zone.Profile();
	player.name = me.name;
	player.zone = m_zone.Info().short_name;
	player.class_id = me.class_id;
	player.race = me.race;
	player.level = me.level;
	for (const auto &[slot, item] : m_zone.Items()) {
		const int16_t bag = Inventory::BagOf(slot), place = bag >= 0 ? bag : slot;
		const int count = std::max(Inventory::Count(item), 1);
		if (place >= Inventory::Cursor && place <= Inventory::LastGeneral)
			player.carried[item.id] += count;
		else if (place >= Inventory::FirstBank && place <= Inventory::LastBank)
			player.banked[item.id] += count;
	}
	return player;
}

void FrontEnd::AttachQuestJournal()
{
	QuestJournal::Host host;
	host.player = [this] { return QuestPlayer(); };
	host.save_hide = [this](bool hide) {
		m_config.hide_quest_spoilers = hide;
		SaveSetting("SinglePlayer", "HideQuestSpoilers", hide ? 1 : 0);
	};
	host.look = [this](int item, const std::string &name) { m_zone.ClickItemLink(static_cast<uint16_t>(item), name); };
	m_quest_journal.Attach(m_windows, m_config.hide_quest_spoilers, std::move(host));
	if (!QuestsAllowed())
		m_windows.Show(QuestJournal::Screen, false);
}

void FrontEnd::FiltersChanged()
{
	m_zone.SetServerFilters(m_filters.Packet());
	if (m_config.settings_ini.empty())
		return;
	IniFile ini;
	ini.Load(m_config.settings_ini); // keep the rest
	m_filters.Store(ini);
	if (!ini.Save(m_config.settings_ini))
		Log("filters: couldn't write " + m_config.settings_ini);
}

std::vector<uint16_t> FrontEnd::GroupSpawns() const
{
	std::vector<uint16_t> ids;
	for (int i = 0; i < Group::Members; ++i)
		if (const ZoneSpawn *member = m_group.MemberSpawn(i))
			ids.push_back(member->id);
	return ids;
}

void FrontEnd::SpellDamaged(const ZoneCast &cast)
{
	const SpellInfo *spell = m_ui.spells ? m_ui.spells->Find(cast.spell) : nullptr;
	if (!spell)
		return;
	uint16_t me = m_zone.MySpawnId();
	Combat::Report report;
	if (cast.target == me && cast.caster != me) {
		auto it = m_zone.Spawns().find(cast.caster);
		if (it != m_zone.Spawns().end() && m_game_values.target == 0 && it->second.body_type < 65 &&
			spell->good_effect == 0)
			report.target = cast.caster;
		if (cast.damage > 0)
			report.close_book = true;
		else if (cast.damage < 0)
			report.my_damage = cast.damage; // ModifyCurHP of the negative: it gives
	}
	if (spell->good_effect == 0)
		m_combat.SpellHurt(cast.target, cast.damage, m_zone, report);
	ApplyCombat(report);
	// ReportSuccessfulHit's tap (the zone's OP_Damage to the tapper, of the negative of what it did):
	// under level 35, /smile at our target and /say (send_social 0 and _say, keeping what we last
	// said); a tap that did nothing or gave instead (1 or more here), the groan: "%1 groans and looks
	// a little weaker." (13301) with "You" (12185) as %1, sent to those near as OP_SpellTextMessage's
	// 0x202 bytes, and "You groan and feel a bit weaker." (12116) for us.
	if (SpellCasting::TapReply(cast, me, *spell)) {
		if (cast.damage < 1) {
			if (m_zone.Self().level < 35) {
				InterpretCommand("/smile", true);
				InterpretCommand("/say " + EqString(12117, "Ahhh, I feel much better now..."), true);
			}
		}
		else {
			m_zone.SendSpellText(
				FormatEqString(m_ui.eqstr, 13301, "%1 groans and looks a little weaker.", {EqString(12185, "You")}), 0x202);
			ChatOut(EqString(12116, "You groan and feel a bit weaker."), SpellCasting::SpellTextColor);
		}
	}
}

pvp::Fighter FrontEnd::FighterOf(const ZoneSpawn &spawn) const
{
	bool us = &spawn == &m_zone.Self() || (spawn.id != 0 && spawn.id == m_zone.MySpawnId());
	const ZoneProfile &me = m_zone.Profile();
	pvp::Fighter f;
	f.id = us ? m_zone.MySpawnId() : spawn.id;
	f.type = spawn.npc;
	f.race = spawn.race;
	f.level = us ? me.level : spawn.level;
	f.pvp = spawn.pvp;
	f.guild = spawn.guild_id;
	f.gm = spawn.gm != 0;
	f.deity = us ? static_cast<int16_t>(me.deity) : spawn.deity;
	f.us = us;
	f.become_npc = us && me.become_npc;
	f.npc_max_level = us ? me.npc_max_level : 0;
	f.in_our_group = spawn.npc == 0 && m_group.IsAGroupMember(us ? me.name : spawn.name);
	if (m_zone_view) {
		f.water = static_cast<uint8_t>(m_zone_view->SpawnBodyEnvironment(f.id));
		f.arena = m_zone_view->SpawnInArena(f.id);
	}
	return f;
}

bool FrontEnd::AllowedToAttack(const ZoneSpawn &attacker, const ZoneSpawn &target, const SpellInfo *spell) const
{
	pvp::Fighter owners[2];
	const pvp::Fighter *owner[2] = {};
	const ZoneSpawn *pets[2] = {&attacker, &target};
	for (int i = 0; i < 2; ++i) {
		uint16_t id = pets[i]->npc == 1 ? pets[i]->pet_owner : 0;
		if (id == 0)
			continue;
		if (id == m_zone.MySpawnId())
			owners[i] = FighterOf(m_zone.Self());
		else if (auto it = m_zone.Spawns().find(id); it != m_zone.Spawns().end())
			owners[i] = FighterOf(it->second);
		else
			continue;
		owner[i] = &owners[i];
	}
	pvp::Rules rules;
	rules.ruleset = m_world.ServerType();
	rules.newbie_zone = NewbieZone(m_zone.Profile().zone_id);
	rules.dueling = m_duel.Dueling();
	rules.opponent = m_duel.Opponent();
	return pvp::AllowedToAttack(FighterOf(attacker), FighterOf(target), owner[0], owner[1], rules, spell);
}

bool FrontEnd::AllowedToAttack(const ZoneSpawn &target) const
{
	return AllowedToAttack(m_zone.Self(), target, nullptr); // CanIHit's, with spell -1
}

bool FrontEnd::SpellAllowedToAttack(uint16_t caster_id, int spell) const
{
	const ZoneSpawn *caster = &m_zone.Self();
	if (caster_id != m_zone.MySpawnId()) {
		auto it = m_zone.Spawns().find(caster_id);
		if (it == m_zone.Spawns().end())
			return false;
		caster = &it->second;
	}
	const SpellInfo *info = m_ui.spells ? m_ui.spells->Find(spell) : nullptr;
	return info && AllowedToAttack(*caster, m_zone.Self(), info);
}

float FrontEnd::MeleeRange(uint16_t id) const
{
	// The two models' bounding radii (t3dGetScaledActorBoundingRadius) times 0.75, at least 14, plus
	// how far apart their centers sit over their feet, plus 2; at most 75. 14 without the models.
	if (!m_zone_view)
		return 14;
	uint16_t me = m_zone.MySpawnId();
	float mine = m_zone_view->BoundingRadius(me), theirs = m_zone_view->BoundingRadius(id);
	if (mine < 0 || theirs < 0)
		return 14;
	float range = std::max(14.0f, (mine + theirs) * 0.75f);
	range += std::fabs(m_zone_view->CenterHeight(me) - m_zone_view->CenterHeight(id)) + 2;
	return std::min(range, 75.0f);
}

float FrontEnd::GroundDistance(uint16_t id) const
{
	auto it = m_zone.Spawns().find(id);
	if (it == m_zone.Spawns().end())
		return 0;
	const ZoneProfile &me = m_zone.Profile();
	return std::hypot(it->second.x - me.x, it->second.y - me.y);
}

bool FrontEnd::CanIHitTarget(uint16_t id, float extra, bool quiet)
{
	auto say = [&](uint32_t id, const char *text, int type) {
		if (!quiet)
			ChatOut(EqString(id, text), type);
	};
	if (m_buffs.Total(40, true) >= 1) { // divine aura
		say(12695, "You can't attack while invulnerable!", ChatType::Default);
		return false;
	}
	if (id != 0 && id == m_zone.MySpawnId()) {
		say(12696, "Try attacking someone other than yourself, it's more productive.", ChatType::Red);
		return false;
	}
	auto it = m_zone.Spawns().find(id);
	if (id == 0 || it == m_zone.Spawns().end()) {
		say(12697, "You must first click on the being you wish to attack!", ChatType::Red);
		return false;
	}
	const ZoneSpawn &target = it->second;
	if (!AllowedToAttack(target) || !m_zone_view)
		return false;
	if (!CanSee(id)) {
		say(123, "You can't hit them from here.", ChatType::Red);
		return false;
	}
	// get_range_squared: from foot to foot.
	const ZoneProfile &me = m_zone.Profile();
	uint16_t my_id = m_zone.MySpawnId();
	float dx = target.x - me.x, dy = target.y - me.y;
	float dz = (target.z - m_zone_view->CenterHeight(id)) - (me.z - m_zone_view->CenterHeight(my_id));
	float range = MeleeRange(id) + extra;
	if (dx * dx + dy * dy + dz * dz > range * range) {
		say(124, "Your target is too far away, get closer!", 0x12f);
		return false;
	}
	// get_bearing to it against our heading: within 80 of 512 (256 between players), its wrap at
	// north as eqgame's.
	float bearing = std::atan2(dx, dy) * 512.0f / (2 * 3.14159265f);
	if (bearing < 0)
		bearing += 512;
	float heading = me.heading;
	if (bearing > 472 && heading < 40)
		bearing = heading;
	if (bearing < 40 && heading >= 472)
		bearing = heading;
	float limit = 80;
	if (target.npc == 0) {
		limit = 256;
		if (bearing > 350 && heading < 150)
			bearing = heading;
		if (bearing < 150 && heading >= 350)
			bearing = heading;
	}
	if (std::fabs(bearing - heading) > limit) {
		say(108, "You cannot see your target.", ChatType::Red);
		return false;
	}
	return true;
}

void FrontEnd::StartCamp()
{
	// CEverQuest_Camp (@00530c7b), from /camp, the Actions window's Camp and a hot button. Every
	// line is print_chat_dsp_chat_2's (0x111).
	if (m_zone.GetState() != ZoneSession::State::InZone)
		return;
	uint8_t stance = m_zone.Self().stance;
	if (stance == 102) // frozen: nothing said
		return;
	if (m_zone.CampRemainingMs() != 0) {
		m_zone.CancelCamp(); // DAT_007f95bc 0 too
		ChatOut(EqString(12290, "You abandon your preparations to camp."), 0x111);
	}
	else if (m_buffs.Total(31, true) != 0) // mesmerized
		ChatOut(EqString(12368, "You do not have control of yourself right now."), 0x111);
	else if (stance != 110)
		ChatOut(EqString(12291, "You must be sitting to prepare to camp."), 0x111);
	else if (m_mounts.Mounted())
		ChatOut(EqString(12292, "You must dismount and be sitting to prepare to camp."), 0x111);
	else if (m_zone.Camp()) // CampingInProgress: now + 30 s
		ChatOut(EqString(12293, "It will take you about 30 seconds to prepare your camp."), 0x111);
}

void FrontEnd::CampPassageOfTime()
{
	// DoPassageOfTime: no longer sitting calls the camp off; else, each time the seconds left come
	// to a multiple of 5, how many. The timer's end (OP_Logout) is ZoneSession's.
	uint64_t left = m_zone.CampRemainingMs();
	if (left == 0 || m_zone.GetState() != ZoneSession::State::InZone)
		return;
	if (m_zone.Self().stance != 110) {
		ChatOut(EqString(12683, "Your attempt to camp has been interrupted."), 0x111);
		m_zone.CancelCamp();
		return;
	}
	// CEverQuest_Camp starts the timer from the frame's cached time (_DAT_0079873c + 30000) and this
	// reads a fresh EqGetTime, always later: the first pass sees under 30 s, 29, and says nothing
	// after "about 30 seconds" (12293). Ours reads one clock to the millisecond, often the same one
	// as /camp's: taken as a millisecond later, or 30000 left says "30 more seconds" straight after.
	int seconds = static_cast<int>((left - 1) / 1000);
	if (seconds != 0 && seconds != m_camp_seconds && seconds % 5 == 0)
		ChatOut(FormatEqString(m_ui.eqstr, 12684, "It will take about %1 more seconds to prepare your camp.",
			{std::to_string(seconds)}), 0x111);
	m_camp_seconds = seconds; // DAT_0063d8c4
}

void FrontEnd::ApplyPoison(uint16_t item_id)
{
	// CEverQues_ApplyPoison: with the Apply Poison skill (6), standing sits us down; sitting, unless
	// one's already going, we're camping or the zone's answer to something is waited on, the wait
	// starts. Any other stance can't.
	if (Skills::HasSkill(m_zone.Profile(), 6) == 0) {
		ChatOut(EqString(12383, "You have no skill in the art of applying poisons."), 0x111);
		return;
	}
	if (m_zone.Self().stance == 100)
		ChangeStance(110);
	if (m_zone.Self().stance != 110) {
		ChatOut(EqString(12381, "You must be sitting to apply the poison."), 0x111);
		return;
	}
	if (m_poison_ms != 0 || m_zone.CampRemainingMs() != 0 || ZoneAnswerWaiting() || m_abilities.Busy())
		return;
	ChatOut(EqString(12382, "You begin applying the poison."), 0x111);
	m_poison_ms = std::max<uint64_t>(m_now_ms, 1);
	m_poison_item = item_id;
}

void FrontEnd::PoisonPassageOfTime(uint64_t now_ms)
{
	// DoPassageOfTime: once the wait's over (and not while camping or waiting on the zone), the
	// poison's slot among 0..29 and the bags in them (slot * 10 + 30 + n, as eqgame works it out:
	// for the cursor's bag too) goes as OP_ApplyPoison and the zone's answer is waited on; gone,
	// eqstr 12497. Either way the wait ends.
	if (m_poison_ms == 0 || m_zone.CampRemainingMs() != 0 || ZoneAnswerWaiting() || m_abilities.Busy())
		return;
	uint64_t wait = 10000;
	switch (m_zone.Profile().aa_ranks[103]) { // Poison Mastery
	case 1: wait = 7500; break;
	case 2: wait = 5000; break;
	case 3: wait = 2500; break;
	default: break;
	}
	if (now_ms < m_poison_ms)
		m_poison_ms = now_ms;
	if (now_ms - m_poison_ms <= wait)
		return;
	const auto &items = m_zone.Items();
	int slot = -1;
	for (int16_t s = 0; s < 30 && slot < 0; ++s) {
		auto it = items.find(s);
		if (it == items.end())
			continue;
		if (it->second.id == m_poison_item) {
			slot = s;
		} else if (it->second.item_class == 1) {
			for (int n = 0; n < it->second.bag_slots; ++n) {
				auto in = items.find(Inventory::BagSlot(s, n)); // ours keeps the cursor's bag at 330
				if (in != items.end() && in->second.id == m_poison_item) {
					slot = s * 10 + 30 + n;
					break;
				}
			}
		}
	}
	if (slot < 0) {
		ChatOut(EqString(12497, "Your attempt to apply poison has been cancelled."), 270);
	} else {
		m_poison_waiting = true;
		m_zone.ApplyPoison(static_cast<int16_t>(slot));
	}
	m_poison_ms = 0;
	m_poison_item = 0;
}

void FrontEnd::StartZoneView()
{
	m_zone_view = std::make_unique<ZoneView>(m_ui.eq_dir, MakeRenderer());
	m_zone_view->SetCameraSetup(&m_camera);
	m_zone_view->SetVeliousTextures(m_config.velious_textures);
	m_zone_view->SetLuclinModels(m_config.luclin_models);
	// InitWorld loads the global models once, as the world's entered; zone lines keep them.
	if (!m_world_models)
		m_world_models = std::make_shared<render::CharacterModels>();
	m_zone_view->SetWorldModels(m_world_models);
	if (!m_world_effects)
		m_world_effects = std::make_shared<SpellEffects>();
	if (!m_world_sky)
		m_world_sky = std::make_shared<render::SkyFiles>();
	m_zone_view->SetWorldEffects(m_world_effects, m_world_sky);
	m_zone_view->SetSpellFile(m_ui.spells);
	m_zone_view->SetFallDamage([this](float fall) { return TakeFallDamage(fall); });
	m_zone_view->SetBlind(m_blind);
	ApplyDisplayOptions();
	m_zone_view->StartLoading(m_zone.Info());
	m_zone_view->SetSound(m_sound.get());
	if (m_sound) // StartWorldDisplay
		m_sound->SetCurrentZone(m_zone.Info().short_name);
	const ZoneSpawn &me = m_zone.Self();
	ShowOurLook();
	m_zone_view->SetPlayerPosition(me.x, me.y, me.z, me.heading);
	if (!m_switching) // the buffs of another character already here stay
		HandleSpecialPCAffects(); // EQPlayer::EQPlayer's, ours made
	if (!m_zone.Doors().empty())
		m_zone_view->SetDoors(m_zone.Doors(), m_now_ms, m_zone.Profile().zone_id);
	for (const auto &[drop_id, item] : m_zone.GroundItems())
		m_zone_view->AddGroundItem(drop_id, item.model, item.x, item.y, item.z, item.heading);
}

void FrontEnd::ShowOurLook()
{
	const ZoneSpawn &me = m_zone.Self();
	m_zone_view->SetPlayer(PlayerAppearance(m_zone), me.walk_speed, me.run_speed);
	m_my_look_serial = me.look_serial;
}

void FrontEnd::HandleZoneEvents(const std::vector<ZoneSession::Event> &events)
{
	using Type = ZoneSession::Event::Type;
	for (const auto &event : events) {
		switch (event.type) {
		case Type::ZoneInfo: {
			// DoMainLoop: the first time in after character select (DAT_007f6ffd), "Welcome to
			// EverQuest!" (12355); then eqstr 12357 with the zone's long name. Both through
			// CEverQuest_dsp_chat (0x111).
			if (m_welcome) {
				m_welcome = false;
				ChatOut(EqString(12355, "Welcome to EverQuest!"), ChatType::Default);
			}
			ChatOut(FormatEqString(m_ui.eqstr, 12357, "You have entered %1.", {m_zone.Info().long_name}),
				ChatType::Default);
			// DoMainLoop: on a deity team server (DAT_00799758 4), under level 6 and outside a
			// newbie zone (EQWorldData::IsNewbieZone), eqstr 12358 in color 13.
			if (m_world.ServerType() == 4 && m_zone.Profile().level < 6 && !NewbieZone(m_zone.Profile().zone_id))
				ChatOut(EqString(12358, "You are no longer in a PvP immunity zone."), ChatType::Red);
			// DoMainLoop: the world's message of the day, the first time in after character select.
			if (std::string motd = m_world.TakeEnteringMotd(); !motd.empty())
				ChatOut(FormatEqString(m_ui.eqstr, 12359, "MESSAGE OF THE DAY: %1", {motd}), ChatType::Yellow);
			SetAutoAttack(false); // CEverQuest_EnterZone
			m_dead = false;
			// A new zone's ActorInfo has no stun timer, and StartWorldDisplay's SetGenericEnvironment
			// takes the stun's room away.
			if (m_stunned && m_sound)
				m_sound->SetGenericEnvironment();
			m_stunned = false;
			m_frozen = m_frozen_silent = false; // CEverQuest_EnterZone: DAT_007cf1e4 0
			m_stun_until_ms = 0;
			m_death_ms = 0;
			m_knocked_out = false; // a new zone's StunnedState is the profile's: not knocked out
			m_hidden_corpses.clear();
			m_safelock.clear(); // StartWorldDisplay
			m_gm_zone = {};
			m_npc_name_sprites = m_npc_names; // and its TurnNPCNameSprites
			m_cycle_index = -1;    // Zeal's CycleTarget::on_zone
			m_toggle_target = 0; // CEverQuest_EnterZone
			m_duel.Reset();      // CEverQuest_EnterZone
			if (!m_windows_built)
				BuildZoneWindows();
			m_buffs.Reset(m_now_ms); // the profile's, which came first
			m_mounts.Reset();
			// CEverQuest_EnterZone -> CDisplay::StartWorldDisplay: load the zone, and put our
			// character (OP_ZoneEntry came first) in it.
			if (m_ui.eq_dir.empty())
				break;
			StartZoneView();
			break;
		}
		case Type::DoorsSpawned:
			if (m_zone_view)
				m_zone_view->SetDoors(m_zone.Doors(), m_now_ms, m_zone.Profile().zone_id);
			break;
		case Type::SoundPlayed:
			if (m_zone_view)
				m_zone_view->PlaySpawnWave(event.id, event.value);
			break;
		case Type::Yelled:
			YelledForHelp(event.id);
			break;
		case Type::SpellWornOff:
			if (m_zone_view) // t3dParticleSystemDestroyTaggedEmitters
				m_zone_view->StopSpellEffects(event.id, event.value);
			break;
		case Type::SneakHideCancelled:
			m_abilities.CancelSneakHide(); // HandleWorldMessage's 0x415a
			break;
		case Type::Stunned:
			StunMe(event.value); // HandleWorldMessage's 0x415b
			break;
		case Type::GmPacket:
			GmPacket(static_cast<uint16_t>(event.id), event.data);
			break;
		case Type::BecameNpc:
			ChatOut(EqString(1382, "You are now able to kill anyone (or be killed) as if you were an NPC."), 0xd);
			break;
		case Type::ClientControl:
			if (event.value == 0) {
				// 0x406a: stance 102 (the session's), StunnedState 2, our speeds 0 (no key moves us in
				// that stance).
				m_frozen = true;
				m_stunned = m_knocked_out = false;
				if (m_zone_view)
					m_zone_view->SetStance(102);
			}
			else if (event.value == 1) {
				// 0x406b: StunnedState 0 with HP over 0, stance 100, DAT_007cf1e4 0.
				m_frozen_silent = false;
				if (m_game_values.CurHp() > 0)
					m_frozen = m_stunned = m_knocked_out = false;
				if (m_zone_view)
					m_zone_view->SetStance(100);
			}
			else if (event.value == 3) {
				// 0x40be: 0x406a's, and DAT_007cf1e4 (DoMainLoop sends none of our position).
				m_frozen = m_frozen_silent = true;
				m_stunned = m_knocked_out = false;
				if (m_zone_view)
					m_zone_view->SetStance(102);
			}
			else {
				// 0x40b0: ChangeStance(100), which tells the zone, the line in color 4, and the waits
				// on the zone (DAT_007d0254, DAT_007d0258) let go.
				ChangeStance(100);
				ChatOut(EqString(1394, "You have control of yourself again."), 4);
				ReleaseZoneWaits();
			}
			break;
		case Type::ChargeNotFound:
			ChatOut(EqString(1390, "MOVE ITEM FAILED IN CLIENT APPLICATION."), ChatType::Yellow);
			break;
		case Type::Rewarded: {
			// HandleWorldMessage's 0x4080: "from <the giver>" (nothing for a spawn we don't have) into
			// each coin's line, then the wave.
			std::string from;
			auto giver = m_zone.Spawns().find(event.id);
			if (giver != m_zone.Spawns().end())
				from = FormatEqString(m_ui.eqstr, 1439, "from %1", {giver->second.DisplayName()});
			else if (event.id != 0 && event.id == m_zone.MySpawnId())
				from = FormatEqString(m_ui.eqstr, 1439, "from %1", {m_zone.Self().DisplayName()});
			static const struct { size_t at; uint32_t id; const char *text; } coins[] = {
				{16, 1438, "You receive %1 copper %2."}, {20, 1440, "You receive %1 silver %2."},
				{24, 1441, "You receive %1 gold %2."}, {28, 1442, "You receive %1 platinum %2."}};
			for (const auto &coin : coins) {
				int32_t count = 0;
				if (event.data.size() >= coin.at + 4)
					std::memcpy(&count, event.data.data() + coin.at, 4);
				if (count > 0)
					ChatOut(FormatEqString(m_ui.eqstr, coin.id, coin.text, {std::to_string(count), from}), ChatType::Default);
			}
			if (m_sound)
				m_sound->PlayWave(0x8d);
			break;
		}
		case Type::SkillReset:
		case Type::DisarmAnswered:
			m_abilities.ZoneEvent(event);
			break;
		case Type::LevelGained:
			// CEverQuest_HandleWorldMessage_LevelUpdate: the level (and the highest reached) in the
			// profile and on our spawn; CSkillsSelectWnd::Refresh; the wave.
			m_abilities.RefreshSelect();
			if (m_sound)
				m_sound->PlayWave(0x8b);
			break;
		case Type::BoatControl: {
			// HandleWorldMessage's 0x4126: the helm is ours, pinstCharSpawn the boat (what we were
			// steering stops); a race 141 boat says so. A no from the zone comes as its own message.
			auto boat = m_zone.Spawns().find(static_cast<uint16_t>(event.id));
			if (event.value != 1 || boat == m_zone.Spawns().end() || !m_zone_view)
				break;
			m_zone_view->Steer(boat->first);
			if (boat->second.race == 141)
				ChatOut(EqString(1407, "You have the helm captain."), ChatType::Default);
			break;
		}
		case Type::Illusion:
			ChangeForm(event.id, {});
			break;
		case Type::IllusionObject: {
			// do_change_form into race 142 or 143: GetNearestActorTag around the spawn first. None:
			// no change at all, and for us the illusion's buff (SPA 0x3a) off, the zone told
			// (RemovePCAffect, NotifyPCAffectChange(slot, 1)), and "You are unable to change form
			// here." (1371, color 0x108). Without the zone drawn yet it's taken as any other.
			std::string object;
			if (m_zone_view && m_zone_view->Loaded() &&
				!m_zone_view->NearestActorTag(event.id, static_cast<uint16_t>(event.value), object)) {
				if (event.id == m_zone.MySpawnId()) {
					m_buffs.RemoveAffect(0x3a, true);
					ChatOut(EqString(1371, "You are unable to change form here."), ChatType::Spells);
				}
				break;
			}
			ChangeForm(event.id, event.data);
			break;
		}
		case Type::Teleport:
			DoTeleportB(event.teleport);
			break;
		case Type::VehicleFound: {
			// HandleWorldMessage's 0x40a2: our boat (both names through CEverQuest_StripShipName, any
			// case), and IHaveTicket's always yes: MoveToZone(its zone, "vehicle_xfr", 0, 2), which ends
			// IFoundMyVehicle's wait.
			auto strip = [](const std::string &name) {
				std::string out;
				for (char c : name)
					if (!std::isdigit(static_cast<unsigned char>(c)) && c != '#')
						out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
				return out;
			};
			if (strip(event.text) != strip(m_zone.Profile().boat))
				break;
			m_locate_vehicle_until_ms = 0;
			m_zone.SetLocatingVehicle(false);
			MoveToZone(static_cast<uint32_t>(event.value), 2);
			break;
		}
		case Type::VehicleReset:
			// msg_vehicle_reset: on a boat (us, or the Eye of Zomm we walk), to the zone's safe point.
			if (m_zone_view) {
				const ZoneInfo &info = m_zone.Info();
				m_zone_view->VehicleReset(info.safe_x, info.safe_y, info.safe_z);
			}
			break;
		case Type::MerchantEnded:
			// HandleWorldMessage's 0x4146 with the new UI: CMerchantWnd::Deactivate (its vtable's
			// 0x88). Ours does nothing once the window's closed; eqgame's runs again when this
			// answers our own OP_ShopEnd (a second SavePC, our target cleared again).
			m_merchant.Deactivate();
			break;
		case Type::RezzRequested:
			AskResurrect(event.data);
			break;
		case Type::RezzCompleted:
			ResurrectComplete(event.data);
			break;
		case Type::SacrificeAsked:
			AskSacrifice(event.id, static_cast<uint32_t>(event.value));
			break;
		case Type::PvpAsked:
			AskPvp();
			break;
		case Type::TranslocateAsked:
			AskTranslocate(event.data);
			break;
		case Type::Translocated:
			Translocated(event.data);
			break;
		case Type::GMKilled:
			StruckDown(event.text);
			break;
		case Type::TraderChanged:
			m_bazaar_search.TraderChanged(); // UpdatePlayerUpdateButton(1)
			break;
		case Type::TraderMessage:
			m_bazaar.TraderMessage(event.data);
			break;
		case Type::BazaarMessage:
			m_bazaar_search.BazaarMessage(event.data);
			break;
		case Type::SpawnIdAssigned:
			// msg_stat_change's 0x10: in the Bazaar, its welcome asked (OP_BazaarSearch 9).
			if (m_zone.Profile().zone_id == 151) {
				std::vector<uint8_t> body(20, 0);
				body[0] = 9;
				m_zone.SendBazaarSearch(body, "9 (welcome)");
			}
			break;
		case Type::DuelRequested:
			m_duel.Requested(event.id); // msg_duel
			break;
		case Type::DuelResponded:
			m_duel.Responded(event.id, event.value); // HandleWorldMessage's 0x40d0
			break;
		case Type::Consented: {
			// msg_consent_verify (@004e3314): to us, given or denied the grantee; else, to them, the
			// owner's corpse, unless we ignore the owner (CEverQuest_BeingIgnored).
			bool ours = Lower(event.text2) == Lower(m_zone.Profile().name);
			if (!ours && m_friends.BeingIgnored(event.text2))
				break;
			uint32_t id = ours ? (event.value ? 1427 : 1428) : (event.value ? 2080 : 2103);
			const char *fallback = ours ? (event.value ? "You have given %1 permission to drag your corpse."
			                                           : "You have denied %1 permission to drag your corpse.")
			                            : (event.value ? "You have been given permission to drag %1's corpse."
			                                           : "You have been denied permission to drag %1's corpse.");
			ChatOut(FormatEqString(m_ui.eqstr, id, fallback, {ours ? event.text : event.text2}), ChatType::Default);
			break;
		}
		case Type::OwnFlyModeChanged:
			// msg_stat_change's 0x13 on us: SetNoGrav on us (Self().fly_mode, already) and our mount.
			if (m_mounts.Mounted())
				m_horse_levitation = static_cast<uint8_t>(event.value);
			break;
		case Type::DoorMoved:
			if (m_zone_view)
				m_zone_view->MoveDoor(static_cast<uint8_t>(event.id), static_cast<uint8_t>(event.value), m_now_ms);
			break;
		case Type::InZone:
			m_zoning = false;
			m_report_allowed = true; // HandleWorldMessage's OP_SendExpZonein
			ActivateMainUI();
			m_guild.InZone();
			FindMyVehicle();
			// HandleWorldMessage's OP_SendExpZonein: still looking for a group, say so here too.
			if (m_approval_off)
				SendApproval(true);
			if (m_lfg)
				Lfg(false, "on");
			if (m_zone_view) {
				int16_t swimming = m_zone.Profile().skills[50];
				m_zone_view->SetSwimSkill(swimming >= 0 && swimming <= 252 ? swimming : 0);
				int16_t safe_fall = m_zone.Profile().skills[39];
				m_zone_view->SetSafeFallSkill(safe_fall >= 0 && safe_fall <= 252 ? safe_fall : 0);
			}
			break;
		case Type::ZoneApproved:
			if (m_ui.bots) { // the way we went, for whoever follows us: none by a teleport or a death
				const ZoneProfile &me = m_zone.Profile();
				m_ui.bots.crossed(me.zone_id, m_dead || m_teleported ? 0 : static_cast<uint32_t>(event.value), me.x, me.y, me.z);
			}
			m_teleported = false;
			// MoveToZone_2: "LOADING, PLEASE WAIT...", then the zone lets us go (Departed).
			m_zoning = true;
			DeactivateFacePick(); // CDisplay_DeactivateMainUI's
			m_zone_view.reset();
			m_loading.Reset();
			m_loading_percent = -1;
			m_weather.Kill(m_sound.get()); // StopWorldDisplay
			// ProcessGameLoop's CDisplay_DeactivateMainUI: the Bazaar's windows down (trader mode
			// ends with the bazaar window's).
			m_bazaar.Deactivate();
			m_bazaar_search.Deactivate();
			ChatOut(EqString(12387, "LOADING, PLEASE WAIT..."), ChatType::Red); // print_chat_dsp_chat(12387, 13)
			break;
		case Type::ZoneDenied:
			m_teleported = false;
			ZoneRefused(event.value);
			break;
		case Type::SaveAsked:
			// msg_stat_change's GM flag or anonymous state on us.
			SavePC(static_cast<uint8_t>(event.value));
			break;
		case Type::Departed: {
			// Back to world, zoning: it sends the next zone's address (a ZoneServer event).
			std::string character = m_zone.Profile().name;
			m_zone.Close();
			const LoginResult &result = m_login;
			if (!m_world.BeginZoning(result.world.address, m_config.world_port, result.session_name, result.world_key, character)) {
				// ProcessGameLoop: WorldAuthenticate failing ("World not ready"), Discon.bmp.
				m_zoning = false;
				ShowLostConnection(false);
				return;
			}
			break;
		}
		case Type::Chat: {
			// msg_new_text: nothing from anyone we ignore (but an ignored GM, who comes off the list).
			if (m_friends.ChatIgnored(event.chat.sender, event.chat.channel))
				break;
			std::string line;
			int type = ChatType::Default;
			// SpeakBabel by the speaker's skill and the bad word filter, then HearBabel by ours, for
			// all but channels 6 and 14, unless we're a GM.
			ZoneChat chat = event.chat;
			if (chat.channel != 6 && chat.channel != 14 && m_zone.Self().gm == 0) {
				auto random = [this] { return Rand(); };
				int ours = chat.language < 32 ? m_zone.Profile().languages[chat.language] : 0;
				chat.text = Babel::Speak(chat.text, chat.skill, m_filters.bad_words != 0, random);
				chat.text = Babel::Hear(chat.text, ours, m_world.Gibberish(), random);
			}
			if (ChannelLine(chat, m_zone.Profile().name, m_zone.Profile().languages, m_ui.eqstr, line, type))
				ChatOut(line, type);
			if (event.chat.channel == 7 && event.chat.sender != m_zone.Profile().name)
				AddNameToTellList(event.chat.sender);
			if (event.chat.channel == 7 || event.chat.channel == 14)
				AnswerTellAfk(event.chat.sender, event.chat.text);
			break;
		}
		case Type::Message:
			// text2: who it's from, when that's whose we'd leave out (a /random roll's roller).
			if (event.text2.empty() || !m_friends.BeingIgnored(event.text2))
				ChatOut(event.text, event.value);
			break;
		case Type::OwnLinkdeadCleared:
			m_spell_cast.Interrupted();
			break;
		case Type::SpellText: {
			// HandleWorldMessage's 0x41d3 and 0x4241: only for a spawn we have (__EQP_IDArray), as
			// the spell filters say; pinstGroup is the group's spawns.
			const bool ours = event.id != 0 && event.id == m_zone.MySpawnId();
			const ZoneSpawn *spawn = ours ? &m_zone.Self() : nullptr;
			if (!spawn && event.id != 0) {
				auto it = m_zone.Spawns().find(static_cast<uint16_t>(event.id));
				if (it != m_zone.Spawns().end())
					spawn = &it->second;
			}
			if (!spawn)
				break;
			const std::vector<uint16_t> group = GroupSpawns();
			const bool group_member = std::find(group.begin(), group.end(), spawn->id) != group.end();
			if (SpellCasting::SpellTextShown(*spawn, ours, group_member, m_filters))
				ChatOut(event.text, SpellCasting::SpellTextColor);
			break;
		}
		case Type::ItemLink:
			ShowItemDisplay(m_windows, m_game_values, m_window_state, m_zone.LinkedItem());
			break;
		case Type::CombineAnswered:
			m_containers.CombineAnswered();
			break;
		case Type::MerchantOpened:
		case Type::TraderShopAnswered:
		case Type::MerchantBought:
		case Type::MerchantSold:
		case Type::MerchantItemGone:
			m_merchant.ZoneEvent(event);
			break;
		case Type::TrainerAnswered:
			m_train.ZoneEvent(event);
			break;
		case Type::LootOpened:
		case Type::LootTaken:
		case Type::LootEnded:
			m_loot.ZoneEvent(event);
			break;
		case Type::GroundItemAdded:
			if (m_zone_view)
				if (auto it = m_zone.GroundItems().find(static_cast<uint32_t>(event.value)); it != m_zone.GroundItems().end())
					m_zone_view->AddGroundItem(it->first, it->second.model, it->second.x, it->second.y, it->second.z,
						it->second.heading);
			break;
		case Type::GroundItemRemoved:
			if (m_zone_view)
				m_zone_view->RemoveGroundItem(static_cast<uint32_t>(event.value));
			m_ground.ZoneEvent(event);
			break;
		case Type::WorldContainerOpened:
			m_ground.ZoneEvent(event);
			break;
		case Type::TradeRequested:
		case Type::TradeBegan:
		case Type::TradeRefused:
		case Type::TradeCancelled:
		case Type::TradeReady:
		case Type::TradeFinished:
		case Type::TradeCoins:
		case Type::TradeItem:
			m_trade.ZoneEvent(event);
			break;
		case Type::Emote: {
			// HandleWorldMessage's 0x4015: not from anyone we ignore (its first word, CopyFirstWord);
			// SpeakBabel in language 0 with skill 100: only the bad word filter, when it's on.
			std::string first = event.text.substr(0, event.text.find(' '));
			if (!m_friends.BeingIgnored(first))
				ChatOut(Babel::Speak(event.text, 100, m_filters.bad_words != 0, [this] { return Rand(); }), ChatType::Emote);
			break;
		}
		case Type::Profile:
			m_group.ProfileArrived(); // CheckForGroupChanges
			// The profile copied into pinstPCData: its AirSupply too, as the zone has it.
			if (m_zone.Profile().air_remaining >= 0)
				m_air = m_zone.Profile().air_remaining;
			break;
		case Type::BookText:
			BookText(event.value, event.text);
			break;
		case Type::WhoAnswered:
			WhoAnswer(event.who);
			break;
		case Type::GuildInvited:
		case Type::GuildMemberRank:
		case Type::GuildDisbanded:
		case Type::GuildWarAsked:
		case Type::GuildPeaceAsked:
		case Type::GuildWarRefused:
		case Type::GuildPeaceRefused:
		case Type::GuildChanged:
		case Type::GuildRankChanged:
			m_guild.ZoneEvent(event);
			break;
		case Type::GroupInvited:
		case Type::GroupInviteCancelled:
		case Type::GroupFollowed:
		case Type::GroupUpdated:
			m_group.ZoneEvent(event);
			break;
		case Type::AltAdvChanged:
			// CAAWnd::Update, after AltAdvManager_UpdateTrainableAbilities, AA_update2 and
			// updateAltAdvancementTimers.
			m_aa_window.Update();
			break;
		case Type::RaidInvited:
		case Type::RaidUpdated:
			// HandleWorldMessage's 0x425f and 0x4260 (the new UI's only).
			m_raid.ZoneEvent(event);
			break;
		case Type::SpellMemorized:
		case Type::SpellForgotten:
			m_spell_cast.ZoneEvent(static_cast<int>(event.type), event.id, event.value, m_now_ms);
			[[fallthrough]];
		case Type::SpellScribed:
			// Ours: one the zone put in the book by itself (the server's autoscribe.lua) isn't an answer,
			// takes nothing off the cursor and isn't said, as there can be hundreds.
			if (!event.asked)
				break;
			[[fallthrough]];
		case Type::SpellBarUnlocked:
		case Type::SpellsSwapped:
		case Type::SpellDeleted:
			m_spell_book.ZoneEvent(static_cast<int>(event.type), event.id, event.value);
			break;
		case Type::SpellRecast:
		case Type::ManaChanged:
			m_spell_cast.ZoneEvent(static_cast<int>(event.type), event.id, event.value, m_now_ms);
			break;
		case Type::CastBegan:
			// CEverQuest_StartCasting's spell 0xffff: someone else fishing (EQMacEmu's TryFishing),
			// the 32 bits at 4 how far ahead its hook lands.
			if (event.cast.spell == 0xffff) {
				if (m_zone_view)
					m_zone_view->OthersFishingSplash(event.cast.caster, static_cast<float>(static_cast<uint32_t>(event.cast.cast_ms)));
				break;
			}
			m_spell_cast.CastBegan(event.cast, m_now_ms);
			[[fallthrough]];
		case Type::SpellAction:
		case Type::Damaged: {
			if (event.type == Type::Damaged && event.cast.type != 231) {
				// Melee and the environment (msg_successful_hit).
				if (event.cast.caster != 0 && event.cast.caster == Target()) {
					m_foe = event.cast.caster;
					m_foe_on = event.cast.target;
					m_foe_ms = m_now_ms;
				}
				ApplyCombat(m_combat.Damaged(event.cast, m_zone, m_game_values.target, m_game_values.CurHp()));
				break;
			}
			if (event.type == Type::Damaged)
				SpellDamaged(event.cast);
			m_buffs.ZoneEvent(event); // IWasHit: one landing on us
			std::vector<SpellCasting::Line> lines;
			std::vector<SpellCasting::Animation> animations;
			std::vector<SpellEffects::Request> effects;
			SpellCasting(m_ui.spells, m_ui.eqstr, &m_filters, GroupSpawns()).Handle(event, m_zone, lines, animations, effects);
			for (const SpellCasting::Line &line : lines)
				ChatOut(line.text, line.type);
			for (const SpellCasting::Animation &animation : animations) {
				if (animation.spawn != m_zone.MySpawnId())
					m_zone.PlayAnimation(animation.spawn, animation.id);
				else if (m_zone_view)
					m_zone_view->PlayAnimation(animation.id);
			}
			if (m_zone_view)
				for (const SpellEffects::Request &effect : effects)
					m_zone_view->StartSpellEffect(effect);
			break;
		}
		case Type::Died:
			ReportDeath(event);
			break;
		case Type::OwnAnimation:
			// The zone's swing of ours (Mob::DoAnim reaches us too).
			if (m_zone_view)
				m_zone_view->PlayAnimation(event.value);
			break;
		case Type::MissileLaunched: {
			// EQMissile::EQMissile: the caster's attack animation as it lets go, then the missile.
			int animation = Missiles::CasterAnimation(event.missile);
			if (animation != 0xfe) {
				if (event.missile.source != m_zone.MySpawnId())
					m_zone.PlayAnimation(event.missile.source, animation);
				else if (m_zone_view)
					m_zone_view->PlayAnimation(animation);
			}
			if (m_zone_view)
				m_zone_view->LaunchMissile(event.missile);
			break;
		}
		case Type::BuffChanged:
			m_buffs.ZoneEvent(event);
			break;
		case Type::BindWoundAnswered:
		case Type::Begged:
		case Type::Stolen:
			m_abilities.ZoneEvent(event);
			break;
		case Type::InspectRequested:
			m_inspect.Requested(event.id, m_now_ms);
			break;
		case Type::Inspected:
			m_inspect.Answered(event);
			break;
		case Type::PoisonApplied: // @004e1778: the wait let go, and how it went
			m_poison_waiting = false;
			ChatOut(event.value != 0 ? EqString(12905, "You successfully applied the poison.")
			                         : EqString(12906, "You failed to apply the poison."), 270);
			break;
		case Type::SurnameAnswered: // surnamePassedOrRejected (@004e46d5); the name is OP_GMLastName's
			ChatOut(event.value == 0 ? EqString(1374, "Your new surname was rejected.  Please try a different name.")
			                         : FormatEqString(m_ui.eqstr, 1375, "Congratulations, %1 %2, your surname was approved.",
										   {m_zone.Profile().name, event.text}),
				ChatType::Yellow);
			break;
		case Type::SkillUp: // msg_skillimprove
			ChatOut(FormatEqString(m_ui.eqstr, 12091, "You have become better at %1! (%2)",
				{SkillName(m_ui.eqstr, event.id), std::to_string(event.value)}), ChatType::Skills);
			break;
		case Type::Considered:
			PrintConsider(event.consider);
			break;
		case Type::Assisted:
			// HandleWorldMessage's 0x4200: their target is ours (DoPassageOfTime tells the zone), a
			// spawn we know or us; with AttackOnAssist, auto attack goes on.
			if (event.id == m_zone.MySpawnId() || m_zone.Spawns().count(event.id)) {
				SetTarget(event.id);
				if (m_config.attack_on_assist)
					SetAutoAttack(true);
			}
			break;
		case Type::TargetChanged:
			// The zone's answer to /target (or its refusal of a click).
			m_game_values.target = event.id;
			m_debug.SelectTarget(event.id);
			break;
		case Type::SpawnAdded:
			m_mounts.SpawnAdded(event.id); // EQPlayer::EQPlayer's MakeRiderMountUp
			if (auto it = m_zone.Spawns().find(event.id); it != m_zone.Spawns().end())
				m_group.SpawnAdded(it->second);
			break;
		case Type::SpawnChanged: {
			// msg_stat_change's ChangeStance of another: lying down gets them off their horse.
			auto it = m_zone.Spawns().find(event.id);
			if (it != m_zone.Spawns().end() && it->second.stance == 115)
				m_mounts.StanceChange(event.id, 115);
			break;
		}
		case Type::SpawnRemoved:
			// ~EQPlayer of pinstCharSpawn not us (our Eye of Zomm): the SPA 67 buff off
			// (RemovePCAffect, whose fade gives us back our own eyes) and pinstCharSpawn us.
			if (m_zone_view && event.id != 0 && m_zone_view->Steered() == event.id && !m_zone_view->SteeringBoat()) {
				m_buffs.RemoveAffect(67);
				m_zone_view->Steer(0);
			}
			m_duel.Despawned(event.id, event.text); // HandleWorldMessage's 0x4029: the duel's end
			m_mounts.SpawnRemoved(event.id); // ~EQPlayer's Dismount2
			m_hidden_corpses.erase(event.id);
			m_inspect.SpawnRemoved(event.id); // ~EQPlayer: CInspectWnd::PlayerBeingDeleted
			m_tracking.SpawnGone(event.id);   // the despawn's 12102, RemovePlayerFromTracking
			if (event.id == m_game_values.target) {
				SetAutoAttack(false);
				m_game_values.target = 0;
			}
			// HandleWorldMessage's despawn: the merchant, banker, guildmaster or corpse we're dealing
			// with goes.
			if (event.id == m_merchant.Merchant())
				m_merchant.Deactivate();
			if (event.id == m_bank.Banker())
				m_bank.Deactivate(false);
			if (event.id != 0 && event.id == m_train.Guildmaster())
				m_train.Deactivate();
			m_loot.ZoneEvent(event);
			m_trade.ZoneEvent(event);
			break;
		case Type::TimeOfDay:
			m_time_of_day = event.text;
			break;
		case Type::Weather:
			m_weather.Receive(event.id, event.value);
			break;
		case Type::LoggedOut:
			// ProcessGameLoop's "Cleaning up groups" (0xca), before the connection closes: the
			// selection and invitation gone, CEverQuest_Disband (OP_GroupDisband with our name, grouped
			// or not), and in a raid SetTargetRaidPlayer(0) and RemoveRaidMember (OP_RaidInvite 5),
			// then CRaid::ResetRaid.
			m_group.Unselect();
			m_group.DropInvitation();
			m_group.Disband();
			if (m_raid.InRaid()) {
				m_raid.Select("");
				m_raid.Disband();
			}
			m_group.Clear();
			m_raid.Clear();
			m_zone.FinishLogout();
			m_logged_out = true;
			if (m_zone.CampTo() != 0 && m_logout_text.empty()) {
				// /camp desktop or server: DoMainLoop's 0xca, the game ends (GameState 0xff).
				m_zone.SetCampTo(0);
				m_quit = true;
				break;
			}
			ShowMessage(m_logout_text.empty() ? "You have camped." : m_logout_text, [this](bool) { EnterStart(); });
			m_logout_text.clear();
			break;
		case Type::Error:
			// DoMainLoop's (and GetZoneInfoFromNetwork's) connection_connected going false, or its
			// wait for the profile and our spawn running out.
			Log("zone: " + event.text);
			ShowLostConnection(event.value == 1);
			return;
		default:
			break;
		}
	}
}

bool FrontEnd::ZoneLoading() const
{
	// Until the zone view's in; a zone that couldn't load leaves the black screen, the windows and
	// the chat's word of it instead (and without an EQ folder there's never a view).
	// IFoundMyVehicle's wait holds it too (DoMainLoop hasn't got to the world yet).
	return m_screen == Screen::Zone && !m_ui.eq_dir.empty() &&
	       (!(m_zone_view && m_zone_view->Loaded()) || m_locate_vehicle_until_ms != 0);
}

void FrontEnd::LoadingFrame(uint64_t now_ms)
{
	// CEverQuest_DoLoadScreenProgressBar as the loader gets on (ours: see README Custom changes).
	if (!ZoneLoading()) {
		m_loading_percent = -1;
		return;
	}
	int percent = 0;
	std::string what;
	if (m_zone_view)
		m_zone_view->LoadProgress(percent, what);
	if (percent == m_loading_percent && what == m_loading_what)
		return;
	m_loading_percent = percent;
	m_loading_what = what;
	m_loading.SetProgress(percent, what, now_ms);
}

void FrontEnd::ShowLostConnection(bool not_responding)
{
	// CEverQuest_DisplayScreen: "Discon.bmp" is eqstr 12353, anything else ("Respond.bmp") 12354;
	// Sleep(3000) after a disconnect, Sleep(2000) after a wait ran out. Then the game is over.
	m_lost.shown = true;
	m_lost.eqstr = not_responding ? 12354 : 12353;
	m_lost.until_ms = m_now_ms + (not_responding ? 2000 : 3000);
	Log(not_responding ? "the server is not responding" : "disconnected");
	m_dialog.open = false;
	m_zone.Close();
	m_world.Close();
}

// RealRender_World's part of the weather: OP_Weather taken up, and the cloud's fade or the thunder
// in an outdoor zone (time type 1, 2 or 5); then what the view draws of it.
void FrontEnd::WeatherFrame(uint64_t now_ms)
{
	uint8_t time_type = m_zone.Info().time_type;
	Weather::Place place;
	place.outdoors = time_type == 1 || time_type == 2 || time_type == 5;
	place.zone_id = m_zone.Profile().zone_id;
	m_zone_view->ZoneFog(place.fog_start, place.fog_end);
	place.clip_plane = m_clip_plane;
	int message = m_weather.Frame(m_sound.get(), now_ms, place);
	m_zone_view->SetWeather(m_weather.GetEffects());
	if (message)
		ChatOut(EqString(static_cast<uint32_t>(message), message == 542 ? "It begins to snow." // ProcessCloud's dsp_chat
		                                                 : message == 540 ? "It begins to rain blood."
		                                                                  : "It begins to rain."),
			ChatType::Default);
}

std::string FrontEnd::EqString(uint32_t id, const std::string &fallback) const
{
	return m_ui.eqstr && m_ui.eqstr->Has(id) ? m_ui.eqstr->Format(id, {}) : fallback;
}

void FrontEnd::HandleZoneLine(const std::string &type)
{
	// CDisplay_DoTeleport (@004b40aa): "DRNTP", the zone (5 digits), y, x and z (6 each) and the
	// heading (3), each only if the type is long enough.
	if (!m_zone_view || m_zone.GetState() != ZoneSession::State::InZone)
		return;
	auto field = [&](size_t at, size_t length) { return type.size() > at + length - 1 ? type.substr(at, length) : std::string("0"); };
	uint32_t zone = static_cast<uint32_t>(atol(field(5, 5).c_str()));
	float y = static_cast<float>(atof(field(10, 6).c_str()));
	float x = static_cast<float>(atof(field(16, 6).c_str()));
	float z = static_cast<float>(atof(field(22, 6).c_str()));
	float heading = static_cast<float>(atof(field(28, 3).c_str()));
	DoTeleport(zone, y, x, z, heading, "zone line " + type);
}

bool FrontEnd::DoTeleport(uint32_t zone, float y, float x, float z, float heading, const std::string &what)
{
	// CDisplay_DoTeleport's own part: zone 255 makes the y an index into the zone's teleport table
	// (GetTPCoordsFromIndex, ZoneDoors::Teleport); one not there, false.
	if (!m_zone_view || m_zone.GetState() != ZoneSession::State::InZone)
		return false;
	if (zone == 255) {
		int index = static_cast<int>(y);
		const ZonePoint *point = m_zone_view->Teleport(index, m_zone.ZonePoints());
		if (!point) {
			Log(what + ": index " + std::to_string(index) + " is not in the teleport table");
			return false;
		}
		zone = point->zone;
		y = point->y;
		x = point->x;
		z = point->z;
		heading = point->heading;
	}
	ZoneMovement here = m_zone_view->Movement();
	uint32_t current = m_zone.Profile().zone_id;
	// DoTeleport's own adjustments: Freeport East and the Ocean of Tears line up 1044 apart, and
	// two of the Qeynos lines nudge the arrival.
	if (current == 34 && zone == 10)
		x = here.x - 1044;
	else if (current == 10 && zone == 34)
		x = here.x + 1044;
	else if (current == 3 && zone == 4)
		z = here.z + 2;
	else if (current == 2 && zone == 4)
		y += 10;
	Log(what + " -> zone " + std::to_string(zone));
	if (zone == current) {
		// DoTeleportB within the zone: move there; 999999 (a heading of 513) keeps what we have.
		m_zone_view->SetPlayerPosition(x < 999999 ? x : here.x, y < 999999 ? y : here.y, z < 999999 ? z : here.z,
			heading < 513 ? heading : here.heading);
		return true;
	}
	MoveToZone(zone, 0);
	return true;
}

void FrontEnd::UnderTheWorld()
{
	// CDisplay::CheckForUnderFloor (@004b479e), our feet (our horse's: it's the one sent) under the
	// zone's underworld. In the Plane of Sky (zone 71) DoTeleport(" ", 11) first: its teleport
	// table's index 11 (DoTeleport turns a horse down). Else OP_SafePoint with where it is,
	// "Player is beneath the world in %1 at %2, %3, %4, moving to safe point." (1279, the zone's full
	// name, %.3f each; CEverQuest_dsp_chat) and CDisplay_MoveLocalPlayerToSafeCoords, which also
	// takes us off the profile's boat.
	if (!m_zone_view || m_zone.GetState() != ZoneSession::State::InZone)
		return;
	uint32_t zone = m_zone.Profile().zone_id;
	if (zone == 71 && !m_zone_view->Riding() && DoTeleport(255, 11, 0, 0, 0, "beneath the world"))
		return;
	ZoneMovement here = m_zone_view->Movement();
	uint16_t horse = m_mounts.MountOf(m_zone.MySpawnId());
	m_zone.SafePoint(horse ? horse : m_zone.MySpawnId(), here.y, here.x, here.z);
	char y[32], x[32], z[32];
	snprintf(y, sizeof(y), "%.3f", here.y);
	snprintf(x, sizeof(x), "%.3f", here.x);
	snprintf(z, sizeof(z), "%.3f", here.z);
	std::string line = FormatEqString(m_ui.eqstr, 1279, "Player is beneath the world in %1 at %2, %3, %4, moving to safe point.",
		{FullZoneName(zone, m_ui.eqstr), y, x, z});
	ChatOut(line, 0x111);
	Log(line);
	m_zone.SetBoat("");
	const ZoneInfo &info = m_zone.Info();
	m_zone_view->MoveToSafePoint(info.safe_x, info.safe_y, info.safe_z);
	m_zone.SetMovement(m_zone_view->Movement()); // ZoneEnter there too
}

void FrontEnd::ChangeForm(uint16_t id, const std::vector<uint8_t> &packet)
{
	// EQPlayer::do_change_form (@005074fa) once the new look is the spawn's: off its Mount
	// (Dismount), the model built again from the look (its view's look check, ours by
	// UpdatePlayerAppearance's), its horse's MakeRiderMountUp (back on, or off for good when
	// MountEQPlayer won't take the new form), PlayAnimationTrack 0x47 on pinstLocalPlayer whoever
	// changed, and its spell emitters carried onto the new actor's root.
	uint16_t horse = m_mounts.ChangeFormOff(id);
	if (!packet.empty())
		m_zone.ApplyIllusion(packet);
	m_mounts.ChangeFormOn(horse);
	if (m_zone_view) {
		m_zone_view->PlayAnimation(0x47);
		m_zone_view->CarryParticles(id);
	}
}

void FrontEnd::DoTeleportB(const ZoneTeleport &to)
{
	// HandleWorldMessage's 0x414d (MSG_TELEPORT_PC): only to a zone whose <short name>.s3d we
	// have (EQWorldData::GetZoneNameFromIndex, DoesFileExist), then CDisplay::DoTeleportB (@004b43e1):
	// nothing while we've no control of ourselves (stance 102) or are linkdead. In this zone: there,
	// a coordinate of 999999 or more (a heading of 513) keeping ours, off any boat, onto the floor; another zone:
	// MoveToZone(zone, "MSG_TELEPORT_PC", 0, type), the type as OP_ZoneChange's reason (the zone
	// then sends us where it saved).
	if (!m_zone_view || m_zone.GetState() != ZoneSession::State::InZone)
		return;
	std::string short_name = ShortZoneName(to.zone);
	std::error_code ec;
	if (short_name.empty() || !std::filesystem::exists(m_ui.eq_dir + "/" + short_name + ".s3d", ec)) {
		Log("MSG_TELEPORT_PC: no " + short_name + ".s3d for zone " + std::to_string(to.zone));
		return;
	}
	if (m_zone.Self().stance == 102 || m_zone.Self().linkdead) // EQPlayer+0x108, IsLinkDead
		return;
	if (to.zone == m_zone.Profile().zone_id) {
		ZoneMovement here = m_zone_view->Movement();
		m_zone_view->SetPlayerPosition(to.x < 999999 ? to.x : here.x, to.y < 999999 ? to.y : here.y,
			to.z < 999999 ? to.z : here.z, to.heading < 513 ? to.heading : here.heading);
		return;
	}
	m_teleported = MoveToZone(to.zone, static_cast<int32_t>(to.type));
}

uint32_t FrontEnd::KeyWithModifiers(const InputEvent &event) const
{
	// ProcessKeyboardInput: the right Shift, Ctrl and Alt count as the left ones.
	int scan = event.scan == 0x36 ? 0x2a : event.scan == 0x9d ? 0x1d : event.scan == 0xb8 ? 0x38 : event.scan;
	return static_cast<uint32_t>(scan) | (event.shift ? KeyMap::Shift : 0) | (event.ctrl ? KeyMap::Ctrl : 0) |
	       (event.alt || m_alt_down ? KeyMap::Alt : 0);
}

void FrontEnd::ZoneKey(const InputEvent &event)
{
	if (event.scan == 0)
		return;
	uint32_t key = KeyWithModifiers(event);
	if (event.type == InputEvent::Type::KeyUp) {
		for (int cmd : m_key_bindings.Up(key))
			ExecuteCmd(cmd, false, 0);
		return;
	}
	// ProcessKeyDown: while the chat has the keys, a key that types a character runs nothing.
	int typed = KeyMap::TypedChar(event.scan);
	if (m_chats.Typing() && typed)
		return;
	for (int cmd : m_key_bindings.Down(key)) {
		// Windows repeats a held key; DirectInput doesn't.
		if (event.repeat)
			continue;
		ExecuteCmd(cmd, true, typed);
	}
}

bool FrontEnd::InControl() const
{
	return m_safelock.empty() && !m_knocked_out && !m_dead && m_zone.Self().stance != 102;
}

void FrontEnd::SaveScreenshot(const uint32_t *pixels, int width, int height, int stride)
{
	// CaptureScreenshot: in eqgame's own folder (ours our exe's), and nothing said of how it went.
	if (m_config.ui_dir.empty())
		return;
	std::string path = Screenshot::NextPath(m_config.ui_dir);
	Log((Screenshot::WriteBmp(path, pixels, width, height, stride) ? "screenshot: " : "can't write ") + path);
}

void FrontEnd::ToggleDebugMenu()
{
	m_debug.open = !m_debug.open;
	SaveDebugSettings();
}

void FrontEnd::ActivateFacePick()
{
	// ExecuteCmd 210: with Luclin or Planes of Power (Expansions 0xc) or as a GM, on a Luclin model
	// (the actor's +0x3b0), else eqstr 12377 in red.
	const ZoneProfile &me = m_zone.Profile();
	ZoneSpawn &self = m_zone.EditSelf();
	if (!m_zone_view || !m_zone_view->Loaded() || (!(me.expansions & 0xc) && !me.gm))
		return;
	uint16_t race = self.race ? self.race : me.race;
	if (!m_zone_view->IsLuclinModel(race, self.gender)) {
		ChatOut(EqString(12377, "This command does not work for the pre-Luclin PC models."), ChatType::Red);
		return;
	}
	// CFacePick::Activate: not while we're another race (an illusion).
	if (race != me.race) {
		ChatOut(EqString(4035, "You cannot change your face while under an illusion."), ChatType::Default);
		return;
	}
	SidlWindow *window = m_windows.Find(FacePick::Screen);
	if (!window)
		return;
	m_face_pick.SetModels(m_zone_view->Models());
	m_face_pick.SetModel(race, self.gender);
	FacePick::Features &model = m_face_pick.Model();
	model.face = self.face;
	model.hair_style = self.hair_style;
	model.hair_color = self.hair_color;
	model.beard = self.beard;
	model.beard_color = self.beard_color;
	model.eye1 = self.eye_color1;
	model.eye2 = self.eye_color2;
	m_face_pick.Start(*window);
	m_zone_view->PlayAnimation(0x47);
	m_zone_view->FacePickCamera(race, self.gender);
	m_windows.MoveTo(FacePick::Screen, 0, (m_game_height - window->Bounds().h) / 2); // CXWnd::Left
	m_windows.Show(FacePick::Screen, true);
	m_windows.Raise(FacePick::Screen);
	m_face_picking = true;
}

void FrontEnd::WearFacePick()
{
	ZoneSpawn &self = m_zone.EditSelf();
	const FacePick::Features &model = m_face_pick.Model();
	self.face = model.face;
	self.hair_style = model.hair_style;
	self.hair_color = model.hair_color;
	self.beard = model.beard;
	self.beard_color = model.beard_color;
	self.eye_color1 = model.eye1;
	self.eye_color2 = model.eye2;
	self.default_features = false;
	++self.look_serial; // CDisplay::UpdateAppearance
}

bool FrontEnd::FacePickClick(const std::string &window, const std::string &control)
{
	if (!m_face_picking || window != FacePick::Screen)
		return false;
	switch (m_face_pick.Click(control)) {
	case FacePick::Action::None:
		break;
	case FacePick::Action::Changed:
		WearFacePick();
		break;
	case FacePick::Action::Accept: {
		// OP_FaceChange, and the profile's features as they were (so a Cancel in this zone goes back
		// past it).
		m_face_pick.Accept();
		WearFacePick();
		const FacePick::Features &model = m_face_pick.Model();
		const uint8_t body[7] = {model.hair_color, model.beard_color, model.eye1, model.eye2, model.hair_style, model.beard,
			model.face};
		m_zone.FaceChange(body);
		ChatOut(EqString(12028, "Facial features accepted."), ChatType::Default);
		DeactivateFacePick();
		break;
	}
	case FacePick::Action::Cancel: {
		const ZoneProfile &me = m_zone.Profile();
		FacePick::Features was;
		was.face = me.face;
		was.hair_style = me.hair_style;
		was.hair_color = me.hair_color;
		was.beard = me.beard;
		was.beard_color = me.beard_color;
		was.eye1 = me.eye_color1;
		was.eye2 = me.eye_color2;
		m_face_pick.Cancel(was);
		WearFacePick();
		DeactivateFacePick();
		break;
	}
	}
	return true;
}

void FrontEnd::DeactivateFacePick()
{
	if (!m_face_picking)
		return;
	m_face_picking = false;
	if (m_zone_view)
		m_zone_view->EndFacePickCamera();
	m_windows.Show(FacePick::Screen, false);
}

void FrontEnd::FacePickFrame()
{
	// OnProcessFrame: our race changed under it, the selections and rows again.
	const ZoneSpawn &self = m_zone.Self();
	uint16_t race = self.race ? self.race : m_zone.Profile().race;
	SidlWindow *window = m_windows.Find(FacePick::Screen);
	if (!m_face_picking || !window || race == m_face_pick.Race())
		return;
	m_face_pick.SetModel(race, self.gender);
	m_face_pick.Start(*window);
}

void FrontEnd::ExecuteCmd(int cmd, bool down, int typed)
{
	(void)typed;
	if (m_screen == Screen::CharacterSelect) {
		ExploreCommand(cmd, down);
		return;
	}
	// While the chat has the keys, nothing runs whose own key types a character
	// (isCharacterAllowed of ConvertScanCodeToChar of the command's key).
	if (m_chats.Typing() && KeyMap::TypedChar(static_cast<int>(m_key_bindings.Get(cmd, false) & 0xff)))
		return;
	// ExecuteCmd's local_14 under /safelock's lock: the commands that want control of ourselves do
	// nothing, pressed or let go (a key held as it was locked stays held). Hail, the tells, the look
	// and zoom keys, Toggle UI Display, the chat's and the windows' still run.
	if (!m_safelock.empty() && cmd >= KeyMap::Autorun && cmd <= KeyMap::RunWalk && cmd != KeyMap::Hail && cmd != KeyMap::Tell &&
	    cmd != KeyMap::PitchUp && cmd != KeyMap::PitchDown && cmd != KeyMap::ZoomIn && cmd != KeyMap::ZoomOut &&
	    cmd != KeyMap::FullScreen && cmd != KeyMap::Reply)
		return;
	if (!m_safelock.empty() && (cmd == KeyMap::ScreenCap || cmd == KeyMap::CycleNearestTarget))
		return; // ours, the last: as the target keys
	bool in_zone = m_screen == Screen::Zone;
	auto toggle = [&](const char *screen) {
		if (down && in_zone)
			m_windows.Toggle(screen);
	};
	// ExecuteCmd 3..6 with the gems game up and not paused (the new UI): HandleGemsGameInput, and
	// they don't move us. Forward 0 either way; Back held its fast drop (1000), let go 0; Right 1
	// and Left -1 pressed.
	if (in_zone && m_gems.Active() && !m_gems.Paused() &&
	    (cmd == KeyMap::Forward || cmd == KeyMap::Back || cmd == KeyMap::Right || cmd == KeyMap::Left)) {
		if (cmd == KeyMap::Forward)
			m_gems.Input(0);
		else if (cmd == KeyMap::Back)
			m_gems.Input(down ? 1000 : 0);
		else if (down)
			m_gems.Input(cmd == KeyMap::Right ? 1 : -1);
		return;
	}
	switch (cmd) {
	case KeyMap::Forward:
		// Forward stands us up from sitting, closing the book (Zeal's movement binds; the other
		// movement keys do nothing sitting).
		if (down && in_zone && m_zone.Self().stance == 110)
			ChangeStance(100);
		m_keys.forward = down;
		if (down)
			m_autorun = false;
		break;
	case KeyMap::Back:
		m_keys.back = down;
		if (down)
			m_autorun = false;
		break;
	case KeyMap::Autorun:
		// On and off with the key down; turned on, it lets go of Move back.
		if (down && in_zone && ZoneCanMove()) {
			m_autorun = !m_autorun;
			if (m_autorun)
				m_keys.back = false;
		}
		break;
	case KeyMap::Right:
		m_keys.right = down;
		break;
	case KeyMap::Left:
		m_keys.left = down;
		break;
	case KeyMap::Jump:
		if (down)
			m_jump_requested = true;
		break;
	case KeyMap::ZoomIn:
		m_keys.zoom_in = down;
		break;
	case KeyMap::ForwardCam:
		m_keys.cam_raise = down;
		break;
	case KeyMap::BackCam:
		m_keys.cam_lower = down;
		break;
	case KeyMap::RightCam:
		m_keys.cam_right = down;
		break;
	case KeyMap::LeftCam:
		m_keys.cam_left = down;
		break;
	case KeyMap::PitchUpCam:
		m_keys.cam_up = down;
		break;
	case KeyMap::PitchDownCam:
		m_keys.cam_down = down;
		break;
	case KeyMap::PitchUp:
		// Down: Look down let go, and its speed back to nothing; up: this one's speed.
		m_keys.pitch_up = down;
		if (down)
			m_keys.pitch_down = false, m_keys.pitch_down_speed = 0;
		else
			m_keys.pitch_up_speed = 0;
		break;
	case KeyMap::PitchDown:
		m_keys.pitch_down = down;
		if (down)
			m_keys.pitch_up = false, m_keys.pitch_up_speed = 0;
		else
			m_keys.pitch_down_speed = 0;
		break;
	case KeyMap::ZoomOut:
		m_keys.zoom_out = down;
		break;
	case KeyMap::FullScreen:
		if (down && in_zone)
			m_ui_hidden = !m_ui_hidden;
		break;
	case KeyMap::ToggleCam:
		// CDisplay_ToggleView: the next of the five views (CEverQuest_saveOptions leaving a user camera).
		if (down && in_zone && m_zone_view && m_zone_view->ToggleView(m_zone.Profile().drunk, m_buffs.Total(87, true)))
			SaveCameras();
		break;
	default:
		break;
	}
	if (!down || !in_zone)
		return;
	switch (cmd) {
	case KeyMap::AutoAttack:
		ToggleAutoAttack();
		break;
	case KeyMap::Consider:
		InterpretCommand("/consider");
		break;
	case KeyMap::Hail:
		InterpretCommand("/hail", true);
		break;
	case KeyMap::Duck: {
		// ExecuteCmd 10: in control of ourselves (not knocked out or dead, not stance 102), not as
		// races 142, 143 or a horse (216, what we ride) nor while a jump winds up (DAT_007985f8);
		// standing ducks (ChangeStance 111), ducking stands up where there's room (ChangeStance's
		// CanIFitHere). The stance goes to the zone with the crouch (ProcessControls' check).
		const ZoneSpawn &self = m_zone.Self();
		if (!m_zone_view || m_knocked_out || m_dead || m_frozen || self.stance == 102)
			break;
		if (self.race == 142 || self.race == 143 || m_mounts.MountOf(m_zone.MySpawnId()) != 0 ||
		    m_zone_view->JumpWindingUp())
			break;
		if (self.stance == 100)
			m_zone_view->Duck();
		else if (self.stance == 111)
			m_zone_view->StandUp();
		break;
	}
	case KeyMap::TargetMe: {
		// ExecuteCmd 22: ourselves, or with ourselves the target already, our pet: the first spawn
		// that's ours and not a temporary pet (EQPlayer+0x15c), if there is one. Not without control
		// of ourselves (stance 102) nor while a transaction waits (DAT_007d0254).
		if (m_window_state.busy || m_zone.Self().stance == 102)
			break;
		uint16_t me = m_zone.MySpawnId();
		if (m_game_values.target != me) {
			SetTarget(me);
			m_group.Unselect();
			break;
		}
		// pinstSpawnList from its head: the newest spawn first (ZoneSpawn::created).
		const ZoneSpawn *pet = nullptr;
		for (const auto &[id, spawn] : m_zone.Spawns())
			if (id != me && spawn.pet_owner == me && !spawn.temporary_pet && (!pet || spawn.created > pet->created))
				pet = &spawn;
		if (pet)
			SetTarget(pet->id);
		break;
	}
	case KeyMap::TargetPc:
	case KeyMap::TargetNpc:
		TargetNearest(cmd == KeyMap::TargetNpc);
		break;
	case KeyMap::Party1:
	case KeyMap::Party2:
	case KeyMap::Party3:
	case KeyMap::Party4:
	case KeyMap::Party5:
		// ExecuteCmd 0x17..0x1b: not without control of ourselves nor while a transaction waits.
		if (!m_window_state.busy && m_zone.Self().stance != 102)
			m_group.TargetMember(cmd - KeyMap::Party1);
		break;
	case KeyMap::Who:
		if (m_zone.Self().stance != 102)
			Who("");
		break;
	case KeyMap::InviteFollow:
		// ExecuteCmd 0x46: invite, or accept the invitation we have.
		if (m_zone.Self().stance != 102) {
			if (m_group.Invited())
				m_group.Accept();
			else
				m_group.Invite();
		}
		break;
	case KeyMap::Disband:
		if (m_zone.Self().stance != 102)
			m_group.Disband();
		break;
	case KeyMap::CycleNearestTarget:
		// Zeal's: not while the chat line is open (UI_ChatInputCheck).
		if (!m_chats.Typing())
			CycleNearestTarget();
		break;
	case KeyMap::ToggleTarget:
		ToggleTarget();
		break;
	case KeyMap::CycleReply:
	case KeyMap::CycleReplyBack:
		CycleReply(cmd == KeyMap::CycleReplyBack);
		break;
	case KeyMap::Tell:
	case KeyMap::Reply:
	case KeyMap::RTarget:
	case KeyMap::CmdModeSay:
	case KeyMap::CmdModeEmote:
	case KeyMap::CmdModeSemicolon:
	case KeyMap::CmdModeSlash: {
		// ExecuteCmd 13, 59, 100, 87, 88, 0x81 and 0x82 (the new UI's branches), only while the chat
		// line isn't open (__InChatMode): "/tell " (eqstr 13974 and a space), "'", ":", ";", "/", or
		// the tell list's name Cycle reply is on: "/tell <name> " (";tell <name> " for another
		// server's, with a dot), "/rtarget <name> " (eqstr 14202); with no tells, eqstr 12364
		// (12365 for /rtarget). (Send tell's "<eqstr 13974> <petitioner> " for a GM with a petition
		// checked out needs CPetitionQWnd, which TAKP's UI files don't have: TODO 6.)
		if (m_chats.Typing())
			break;
		if (cmd == KeyMap::Tell) {
			OpenChatLine(EqString(13974, "/tell") + " ");
			break;
		}
		if (cmd == KeyMap::CmdModeSay || cmd == KeyMap::CmdModeEmote || cmd == KeyMap::CmdModeSemicolon ||
		    cmd == KeyMap::CmdModeSlash) {
			OpenChatLine(cmd == KeyMap::CmdModeSay ? "'" : cmd == KeyMap::CmdModeEmote ? ":"
			             : cmd == KeyMap::CmdModeSemicolon                              ? ";"
			                                                                            : "/");
			break;
		}
		if (m_tell_index < 0 || m_tell_index >= static_cast<int>(m_tell_list.size())) {
			uint32_t id = cmd == KeyMap::RTarget ? 12365 : 12364;
			ChatOut(EqString(id, id == 12364 ? "You have not received any tells, so you cannot reply."
			                                 : "You have not received any tells, so you cannot use reply target."),
				ChatType::Default);
			break;
		}
		const std::string &name = m_tell_list[m_tell_index];
		if (cmd == KeyMap::RTarget)
			OpenChatLine(EqString(14202, "/rtarget") + " " + name + " ");
		else if (name.find('.') != std::string::npos)
			OpenChatLine(";tell " + name + " ");
		else
			OpenChatLine(EqString(13974, "/tell") + " " + name + " ");
		break;
	}
	case KeyMap::Camp:
		StartCamp();
		break;
	case KeyMap::SitStand:
		if (AllowSlashCommand())
			Sit();
		break;
	case KeyMap::NetStat:
		if (InControl())
			m_net_status = !m_net_status; // ExecuteCmd 30
		break;
	case KeyMap::MouseLook:
		// ExecuteCmd 7: the Mouse page's Mouse Look (DAT_00798571, DAT_00798b18).
		if (InControl()) {
			SetMouseOption(OptionsWindow::Host::Mouse::MouseLook, !m_mouse_look);
			ChatOut(m_mouse_look ? EqString(12373, "Mouse control activated.  Use right mouse button.")
			                     : EqString(12372, "Mouse control deactivated."),
				ChatType::Default);
		}
		break;
	case KeyMap::Use:
		if (InControl() && !m_chats.Typing())
			UseCenterScreen();
		break;
	case KeyMap::CenterView:
		// ExecuteCmd 17: the view level, and the look and camera pitch keys let go.
		if (InControl()) {
			if (m_zone_view)
				m_zone_view->CenterView();
			m_keys.pitch_up = m_keys.pitch_down = m_keys.cam_up = m_keys.cam_down = false;
			m_keys.pitch_up_speed = m_keys.pitch_down_speed = 0;
		}
		break;
	case KeyMap::ClipIn:
	case KeyMap::ClipOut:
		// ExecuteCmd 75 and 76: the Display page's clip plane slider one down or up in 0..20 (in control
		// of ourselves or not), and saveOptions.
		if (!m_chats.Typing())
			SetDisplayOption(OptionsWindow::Host::Display::ClipPlane,
				static_cast<float>(std::clamp(m_clip_slider + (cmd == KeyMap::ClipOut ? 1 : -1), 0, 20)));
		break;
	case KeyMap::ScreenCap:
		// ExecuteCmd 78: RealRender_World captures this frame (DAT_00798ac4).
		if (InControl()) {
			ChatOut(EqString(12374, "Taking a screenshot..."), ChatType::Yellow);
			m_screenshot = true;
		}
		break;
	case KeyMap::RunWalk:
		m_run = !m_run;
		AddZoneLog(m_run ? "You are now running." : "You are now walking.", ZoneGrey);
		break;
	case KeyMap::HistoryUp:
	case KeyMap::HistoryDown: {
		// ExecuteCmd 0x4f and 0x50 with no input taking the keys: the active chat window's
		// (GetActiveChatWindow) ScrollChatHistoryUp or HandleKeyboardInput, then its input given the
		// focus (LAB_00541b71). While typing, the window's own input.
		if (!down)
			break;
		ChatWindow *chat = m_chats.Typing();
		if (!chat && ActiveChat().Attached()) {
			OpenChat(ActiveChat().InputText());
			chat = m_chats.Typing();
		}
		if (chat)
			chat->History(cmd == KeyMap::HistoryUp);
		break;
	}
	case KeyMap::SpellBook:
		// The book opened, or closed when it's open (DeactivateSpellBook through the window's 0x88).
		if (!AllowSlashCommand())
			break;
		if (m_spell_book.Activated())
			m_spell_book.Deactivate();
		else
			m_spell_book.Activate(m_now_ms);
		break;
	case KeyMap::Inventory:
		// Not while a mouse button's down on the world or a transaction waits (DAT_007d0254).
		if (!m_mouse_turn && !m_mouse_pan && !m_window_state.busy)
			m_windows.Toggle("InventoryWindow");
		break;
	case KeyMap::Abilities:
	case KeyMap::Combat:
	case KeyMap::Socials:
	case KeyMap::Main:
		// CActionsWnd::Activate at its page.
		if (SidlWindow *actions = m_windows.Find("ActionsWindow")) {
			const char *page = cmd == KeyMap::Main ? "ActionsMainPage" : cmd == KeyMap::Abilities ? "ActionsAbilitiesPage"
			                   : cmd == KeyMap::Combat ? "ActionsCombatPage" : "ActionsSocialsPage";
			if (SidlWindow::Control *tabs = actions->Find("ACTW_ActionsSubwindows"))
				for (int i = 0; i < static_cast<int>(tabs->children.size()); ++i)
					if (actions->Item(tabs->children[i]).def->screen_id == page)
						actions->SelectTab(*tabs, i);
			m_windows.Show("ActionsWindow", true);
			m_windows.Raise("ActionsWindow");
		}
		break;
	case KeyMap::TogglePlayerWin: toggle("PlayerWindow"); break;
	case KeyMap::TogglePartyWin: toggle("GroupWindow"); break;
	case KeyMap::ToggleTargetWin: toggle("TargetWindow"); break;
	case KeyMap::ToggleSpellsWin:
		if (IsSpellcaster(m_zone.Profile().class_id)) // CCastSpellWnd::Activate
			toggle("CastSpellWnd");
		break;
	case KeyMap::ToggleBuffWin: toggle("BuffWindow"); break;
	case KeyMap::ToggleHotboxWin: toggle("HotButtonWnd"); break;
	case KeyMap::ToggleMainMenuWin: toggle("ActionsWindow"); break;
	case KeyMap::ToggleFriendsWin: toggle("FriendsWindow"); break;
	case KeyMap::ToggleBazaarWin:
		// ExecuteCmd: CBazaarWnd::Activate, or down.
		if (down && in_zone)
			m_bazaar.Toggle();
		break;
	case KeyMap::ToggleBazaarSearchWin:
		if (down && in_zone)
			m_bazaar_search.Toggle(); // InitializeBazaarSearchWindow, or down
		break;
	case KeyMap::TogglePetInfoWin: toggle("PetInfoWindow"); break;
	case KeyMap::ToggleOptionsWin: toggle("OptionsWindow"); break;
	case KeyMap::ToggleSelectorWin: toggle("SelectorWindow"); break;
	case KeyMap::ToggleVideoModeWin:
		// ExecuteCmd 0x6a: CVideoModesWnd::Activate, or its Deactivate (vtable 0x88).
		if (down && in_zone) {
			if (!m_windows.Shown(VideoModesWindow::Screen))
				m_video_modes.Activate();
			else
				m_video_modes.Deactivate();
		}
		break;
	case KeyMap::ToggleCompassWin: toggle("CompassWindow"); break;
	case KeyMap::ToggleHelpWin:
		// ExecuteCmd 0x68: closed, CHelpWnd_SetFile("help\\help.html") and Activate; open, Deactivate.
		if (down && in_zone) {
			if (!m_windows.Shown(HelpWindow::Screen)) {
				m_help_window.SetFile(HelpWindow::File);
				m_windows.Show(HelpWindow::Screen, true);
				m_windows.Raise(HelpWindow::Screen);
			}
			else
				m_windows.Show(HelpWindow::Screen, false);
		}
		break;
	case KeyMap::ToggleAltAdvWin:
		// ExecuteCmd 0x62: pressed, with Luclin (the profile's Expansions 4) or as a GM; CAAWnd::Activate
		// or down.
		if (down && in_zone && ((m_zone.Profile().expansions & 4) || m_zone.Profile().gm))
			m_aa_window.Toggle();
		break;
	case KeyMap::ChatLeft:
	case KeyMap::ChatRight:
	case KeyMap::ChatBegin:
	case KeyMap::ChatEnd:
		// ExecuteCmd 0x51..0x54 move the old UI's cursor (EQ_TextIO, which the new UI never makes): nothing
		// here. The chat line's own keys are its edit box's (CEditWnd::HandleKeyboardMsg: EditBox::Key).
		break;
	case KeyMap::PageUp: // ExecuteCmd 0x55, 0x56: the active chat window a page up or down
		if (down && in_zone)
			ActiveChat().PageUp();
		break;
	case KeyMap::PageDown:
		if (down && in_zone)
			ActiveChat().PageDown();
		break;
	case KeyMap::ToggleRaidWin:
		// ExecuteCmd 0x6d: pressed, with the raid's expansion; CRaidWnd::Activate or down.
		if (down && in_zone && RaidAllowed())
			m_raid_window.Toggle();
		break;
	default:
		if (cmd >= KeyMap::Hot1 && cmd <= KeyMap::Hot10) {
			// CHotButtonWnd::DoHotButton: the button of the page showing.
			HotButtonAction(DoHotButton(m_windows, m_window_state, cmd - KeyMap::Hot1));
		}
		else if (cmd >= KeyMap::HotPage1 && cmd <= KeyMap::HotPage10)
			m_window_state.hot_button_page = cmd - KeyMap::HotPage1; // Activate_HotkeyPage
		else if (cmd >= KeyMap::Cast1 && cmd <= KeyMap::Cast8)
			m_spell_book.GemLeftClick(cmd - KeyMap::Cast1, m_now_ms); // CCastSpellWnd::HandleSpellLeftClick
		break;
	}
}

void FrontEnd::SetKeyTooltip(const std::string &window, const std::string &control, int cmd)
{
	// CXWnd::SetKeyTooltip (@005756f0): the XML's TooltipReference (GetXMLTooltip), a space if it has
	// one, then "<" GetKeypressDescription ">" of the command's key, or its alternate when the key's
	// unbound; with neither (or key 0) the tooltip is left as it was.
	SidlWindow *wnd = m_windows.Find(window);
	SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
	if (!c || !c->def)
		return;
	int32_t primary = static_cast<int32_t>(m_key_bindings.Get(cmd, false));
	int32_t alternate = static_cast<int32_t>(m_key_bindings.Get(cmd, true));
	int32_t key = primary >= 0 ? primary : alternate;
	if (key == 0 || (primary < 0 && alternate < 0))
		return;
	std::string tip = c->def->tooltip;
	if (!tip.empty())
		tip += ' ';
	c->tooltip = tip + "<" + KeyMap::Describe(static_cast<uint32_t>(key)) + ">";
}

void FrontEnd::KeyMapUpdated()
{
	// CDisplay_KeyMapUpdated (@004a7ca5), and each window's Activate, which set the same.
	// CSelectorWnd::KeyMapUpdated: its nine buttons and the commands its constructor gives them.
	for (const auto &b : SelectorToggles)
		SetKeyTooltip("SelectorWindow", b.button, b.cmd);
	// CCastSpellWnd's book button.
	SetKeyTooltip("CastSpellWnd", "CSPW_SpellBook", KeyMap::SpellBook);
	// CGroupWnd's.
	SetKeyTooltip("GroupWindow", "FollowButton", KeyMap::InviteFollow);
	SetKeyTooltip("GroupWindow", "InviteButton", KeyMap::InviteFollow);
	SetKeyTooltip("GroupWindow", "DeclineButton", KeyMap::Disband);
	SetKeyTooltip("GroupWindow", "DisbandButton", KeyMap::Disband);
	// CActionsWnd::KeyMapUpdated_UpdateActionWindowKeyTooltips: the pages and the buttons.
	static const struct { const char *control; int cmd; } actions[] = {
		{"ActionsMainPage", KeyMap::Main}, {"ActionsAbilitiesPage", KeyMap::Abilities}, {"ActionsCombatPage", KeyMap::Combat},
		{"ActionsSocialsPage", KeyMap::Socials}, {"AMP_WhoButton", KeyMap::Who}, {"AMP_InviteButton", KeyMap::InviteFollow},
		{"AMP_FollowButton", KeyMap::InviteFollow}, {"AMP_DisbandButton", KeyMap::Disband}, {"AMP_CampButton", KeyMap::Camp},
		{"AMP_SitButton", KeyMap::SitStand}, {"AMP_StandButton", KeyMap::SitStand}, {"AMP_RunButton", KeyMap::RunWalk},
		{"AMP_WalkButton", KeyMap::RunWalk}, {"ACP_MeleeAttackButton", KeyMap::AutoAttack}};
	for (const auto &b : actions)
		SetKeyTooltip("ActionsWindow", b.control, b.cmd);
}

void FrontEnd::SaveKeyBinding(int id, bool alternate, uint32_t key)
{
	KeyMapUpdated();
	if (m_config.settings_ini.empty())
		return;
	IniFile ini;
	ini.Load(m_config.settings_ini); // keep the rest
	KeyBindings::Store(ini, id, alternate, key);
	if (!ini.Save(m_config.settings_ini))
		Log("keymap: couldn't write " + m_config.settings_ini);
}

void FrontEnd::SaveUserColor(int index, uint32_t rgb)
{
	// COptionsWnd::SaveColors: CDisplay_SetUserDefinedColor, and [TextColors] User_<n+1>_Red,
	// _Green and _Blue (Gnomebrew.ini for eqclient.ini).
	m_chat_colors.Set(index, rgb);
	m_chats.SetLinkColor(m_chat_colors.Get(ItemTags::ColorType));
	WriteUserColor(index, rgb);
}

void FrontEnd::WriteUserColor(int index, uint32_t rgb)
{
	if (m_config.settings_ini.empty())
		return;
	IniFile ini;
	ini.Load(m_config.settings_ini); // keep the rest
	std::string key = "User_" + std::to_string(index + 1) + "_";
	ini.Set("TextColors", key + "Red", std::to_string(rgb >> 16 & 0xff));
	ini.Set("TextColors", key + "Green", std::to_string(rgb >> 8 & 0xff));
	ini.Set("TextColors", key + "Blue", std::to_string(rgb & 0xff));
	if (!ini.Save(m_config.settings_ini))
		Log("colors: couldn't write " + m_config.settings_ini);
}

void FrontEnd::ResetKeyBindings()
{
	KeyMapUpdated();
	if (m_config.settings_ini.empty())
		return;
	IniFile ini;
	ini.Load(m_config.settings_ini);
	for (const KeyMap::Command &command : KeyMap::List())
		KeyBindings::Remove(ini, command.id);
	if (!ini.Save(m_config.settings_ini))
		Log("keymap: couldn't write " + m_config.settings_ini);
}

bool FrontEnd::RaidAllowed() const
{
	return (m_zone.Profile().expansions & 8) != 0 || m_world.TestServer();
}

bool FrontEnd::ZoneCanMove() const
{
	return !m_dialog.open && m_zone.GetState() == ZoneSession::State::InZone;
}

void FrontEnd::CameraControls(uint64_t now_ms)
{
	// process_physics' frame units for us: 50 ms ticks since the last frame, at most 12.
	float units = m_controls_ms ? std::min((now_ms - m_controls_ms) * 0.02f, 12.0f) : 0;
	m_controls_ms = now_ms;
	// Under /safelock's lock ProcessControls does nothing.
	if (!m_safelock.empty()) {
		m_zone_view->DrunkView(m_zone.Profile().drunk);
		return;
	}
	// ProcessControls: Zoom in and out held move a zoomable camera in or out 2 units a frame unit.
	if (m_keys.zoom_in)
		m_zone_view->ZoomBy(-2 * units);
	if (m_keys.zoom_out)
		m_zone_view->ZoomBy(2 * units);
	// The camera keys: a unit a frame unit up or down, 12 round us, 8 of pitch.
	float raise = (m_keys.cam_raise ? units : 0) - (m_keys.cam_lower ? units : 0);
	float slide = (m_keys.cam_right ? 12 * units : 0) - (m_keys.cam_left ? 12 * units : 0);
	float tilt = (m_keys.cam_up ? 8 * units : 0) - (m_keys.cam_down ? 8 * units : 0);
	if (raise != 0 || slide != 0 || tilt != 0)
		m_zone_view->CameraKeys(raise, slide, tilt);
	// EQ_Character::DoPassageOfTime: Drunkness over 69 keeps us in first person.
	m_zone_view->DrunkView(m_zone.Profile().drunk);
	// Look up and down held: a speed that goes up by one a frame to 12, times the frame units, in
	// EQ's 512ths of a turn (to 128 either way; our view's own limits are narrower).
	constexpr float Degrees = 360.0f / 512;
	if (m_keys.pitch_up) {
		m_keys.pitch_up_speed = std::min(m_keys.pitch_up_speed + 1, 12);
		m_zone_view->Pitch(m_keys.pitch_up_speed * units * Degrees);
	}
	if (m_keys.pitch_down) {
		m_keys.pitch_down_speed = std::min(m_keys.pitch_down_speed + 1, 12);
		m_zone_view->Pitch(-m_keys.pitch_down_speed * units * Degrees);
	}
	// The Mouse page's Look Spring, out of mouse look with neither held.
	if (m_look_spring && !m_mouse_turn && !m_keys.pitch_up && !m_keys.pitch_down)
		m_zone_view->SpringPitch();
}

void FrontEnd::MouseLook(int moved_x, int moved_y, float &heading, float &degrees) const
{
	// procMouse holds each move to 10 times the sensitivity in heading and 4 times in pitch (512ths
	// of a turn), up and down turned over with Invert Y Axis. How far a pixel goes is ours: 0.6 of a
	// 512th turned and 0.25° pitched at the sensitivity's 4, scaled by it (a quarter at 1, twice at
	// 8). In eqgame the sensitivity is only the cap (README's Custom changes).
	float sensitivity = static_cast<float>(m_mouse_sensitivity);
	float scale = sensitivity / 4;
	heading = std::clamp(-0.6f * scale * static_cast<float>(moved_x), -10 * sensitivity, 10 * sensitivity);
	float most = 4 * sensitivity * 360 / 512;
	degrees = std::clamp(-0.25f * scale * static_cast<float>(m_invert_mouse ? -moved_y : moved_y), -most, most);
}

MoveControls FrontEnd::ZoneControls()
{
	// Under /safelock's lock ProcessControls does nothing: our speed stays what it was.
	if (!m_safelock.empty()) {
		m_jump_requested = false;
		MoveControls held = m_last_controls;
		held.jump = false;
		return held;
	}
	MoveControls controls;
	bool can_move = ZoneCanMove();
	// EQPlayer::ChangeStance: any change of our stance, ours or the server's, ends autorun.
	uint8_t stance = m_zone.Self().stance;
	if (stance != m_autorun_stance)
		m_autorun = false;
	m_autorun_stance = stance;
	// ProcessControls: with control of ourselves (standing or crouching), auto-follow steers; Move
	// back and the turn (or strafe) keys end it.
	if (m_following && (m_keys.back || m_keys.left || m_keys.right))
		TurnOffAutoFollow();
	// eqspa_movement_rate: rooted, it ends too.
	if (m_following && m_buffs.SpeedModifier(m_zone.Self().run_speed) < -1000)
		TurnOffAutoFollow();
	// Nor while we steer something else (a boat, the Eye of Zomm): only us or our horse follows.
	if (can_move && (stance == 100 || stance == 111) && !m_stunned && m_zone_view && m_zone_view->Steered() == 0)
		FollowPlayerAI();
	if (can_move) {
		// ProcessControls: forward with the key, autorun, or both mouse buttons.
		controls.forward = m_keys.forward || m_autorun || (m_mouse_turn && m_mouse_pan);
		controls.back = m_keys.back;
		controls.left = m_keys.left;
		controls.right = m_keys.right;
		controls.strafe = m_mouse_turn;
		controls.jump = m_jump_requested;
	}
	controls.run = m_run;
	m_jump_requested = false;
	m_last_controls = controls;
	return controls;
}

void FrontEnd::TrackKeyRepeat(const InputEvent &event)
{
	KeyRepeat &r = m_key_repeat;
	if (event.type == InputEvent::Type::FocusLost) {
		r.active = false;
		return;
	}
	if (event.type == InputEvent::Type::Key || event.type == InputEvent::Type::KeyUp) {
		r.shift = event.shift;
		r.ctrl = event.ctrl;
		r.alt = event.alt;
	}
	if (event.type == InputEvent::Type::KeyUp) {
		r.active = false; // any key up (HandleKeyboardMsg's 0x14 back to 0)
		return;
	}
	if (event.type == InputEvent::Type::Char) {
		if (!event.repeat && r.active && r.awaiting_char)
			r.ch = event.ch; // the character the press typed (TranslateMessage's, right after it)
		r.awaiting_char = false;
		return;
	}
	r.awaiting_char = false;
	if (event.type != InputEvent::Type::Key || event.repeat)
		return;
	// LastKey: every key down, a modifier too (which doesn't start the repeat, nor end it).
	r.key = event;
	r.ch = 0;
	r.awaiting_char = true;
	r.stamp = true;
	r.count = 1;
	int scan = event.scan;
	bool modifier = scan == 0x1d || scan == 0x9d || scan == 0x2a || scan == 0x36 || scan == 0x38 || scan == 0x3a ||
	                scan == 0xb8;
	if (!modifier)
		r.active = true;
}

void FrontEnd::RepeatKeys(uint64_t now_ms)
{
	KeyRepeat &r = m_key_repeat;
	if (r.stamp) {
		r.down_ms = now_ms;
		r.stamp = false;
	}
	r.awaiting_char = false;
	if (!r.active || now_ms < r.down_ms)
		return;
	// Focused: an edit box or the chat line with the keys, or a window or control a press gave them.
	SidlWindow *editors[] = {m_windows.Find("SocialEditWnd"), m_windows.Find("QuantityWnd"),
		m_windows.Find(ColorPicker::Screen), m_windows.Find(Friends::Screen), m_windows.Find(TextEntry::Screen),
		m_windows.Find(InspectWindow::Screen), m_windows.Find(PlayerNotes::Screen), m_windows.Find(BugReport::Screen),
		m_windows.Find(Feedback::Screen), m_windows.Find(AlarmWindow::Screen), m_windows.Find(BotsWindow::Screen),
		m_windows.Find(QuestJournal::Screen)};
	bool focused = m_chats.Typing() != nullptr || !m_windows.Focused().empty();
	for (SidlWindow *editor : editors)
		focused = focused || (editor && editor->Typing());
	uint64_t elapsed = now_ms - r.down_ms;
	if (!focused || elapsed <= 250)
		return;
	for (int i = 0; r.count < static_cast<int>((elapsed - 250) / 50) && i < 10; ++i, ++r.count) {
		InputEvent key = r.key;
		key.shift = r.shift;
		key.ctrl = r.ctrl;
		key.alt = r.alt;
		key.repeat = false;
		m_repeating = true;
		ZoneEvent(key);
		if (r.ch != 0) {
			InputEvent ch;
			ch.type = InputEvent::Type::Char;
			ch.ch = r.ch;
			ZoneEvent(ch);
		}
		m_repeating = false;
	}
}

void FrontEnd::ZoneEvent(const InputEvent &event)
{
	// The debug menu's stat card takes clicks on it, unless a drag is holding the mouse.
	if (event.IsMouse() && !m_mouse_turn && !m_mouse_pan && m_debug.OnMouse(event)) {
		if (m_debug.TakeChanged())
			SaveDebugSettings();
		return;
	}
	// Then the windows, unless the world has the mouse. The keys go to one edit box: a press in
	// the social editor's or the quantity window's takes them from the others, and one in the chat
	// window from the editors.
	SidlWindow *social_editor = m_windows.Find("SocialEditWnd");
	SidlWindow *quantity = m_windows.Find("QuantityWnd");
	SidlWindow *color_picker = m_windows.Find(ColorPicker::Screen);
	SidlWindow *friends = m_windows.Find(Friends::Screen);
	SidlWindow *text_entry = m_windows.Find(TextEntry::Screen);
	SidlWindow *inspect = m_windows.Find(InspectWindow::Screen);
	SidlWindow *notes = m_windows.Find(PlayerNotes::Screen);
	SidlWindow *bug_report = m_windows.Find(BugReport::Screen);
	SidlWindow *feedback = m_windows.Find(Feedback::Screen);
	SidlWindow *alarm = m_windows.Find(AlarmWindow::Screen);
	SidlWindow *bots = m_windows.Find(BotsWindow::Screen);
	SidlWindow *journal = m_windows.Find(QuestJournal::Screen);
	// The chat's links light under the mouse, and a click on one asks the zone about it.
	ItemTag link;
	if (event.IsMouse() && !m_mouse_turn && !m_mouse_pan) {
		std::string over = m_windows.ScreenAt(event.x, event.y);
		for (int i = 0; i < m_chats.Count(); ++i)
			if (ChatManager::Window *chat = m_chats.At(i); chat && chat->chat->OnMouse(event, over == chat->screen, link))
				m_zone.ClickItemLink(link.id, link.name);
	}
	if (event.IsMouse() && !m_mouse_turn && !m_mouse_pan && m_windows.OnMouse(event, m_now_ms)) {
		if (event.type == InputEvent::Type::MouseDown) {
			std::string pressed = m_windows.ScreenAt(event.x, event.y);
			SidlWindow *pressed_editor = pressed == "SocialEditWnd"     ? social_editor
			                             : pressed == "QuantityWnd"       ? quantity
			                             : pressed == ColorPicker::Screen ? color_picker
			                             : pressed == Friends::Screen     ? friends
			                             : pressed == TextEntry::Screen   ? text_entry
			                             : pressed == InspectWindow::Screen ? inspect
			                             : pressed == PlayerNotes::Screen ? notes
			                             : pressed == BugReport::Screen ? bug_report
			                             : pressed == Feedback::Screen ? feedback
			                             : pressed == AlarmWindow::Screen ? alarm
			                             : pressed == BotsWindow::Screen ? bots
			                             : pressed == QuestJournal::Screen ? journal
			                                                              : nullptr;
			int pressed_chat = m_chats.IndexOf(pressed);
			if (pressed_editor && pressed_editor->Typing()) {
				for (int i = 0; i < m_chats.Count(); ++i)
					if (ChatManager::Window *chat = m_chats.At(i))
						chat->chat->Close();
				for (SidlWindow *other : {social_editor, quantity, color_picker, friends, text_entry, inspect, notes, bug_report, feedback, alarm, bots, journal})
					if (other && other != pressed_editor)
						other->Focus("");
			}
			else if (pressed_chat >= 0) {
				// CChatWindow::OnSetFocus: the active window (SetActiveChatChannel). One input
				// has the keys: a press in this one's takes them from the others.
				m_chats.SetActive(pressed_chat);
				if (m_chats.At(pressed_chat)->chat->Typing()) {
					for (int i = 0; i < m_chats.Count(); ++i)
						if (ChatManager::Window *chat = m_chats.At(i); chat && i != pressed_chat)
							chat->chat->Close();
					for (SidlWindow *other : {social_editor, quantity, color_picker, friends, text_entry, inspect, notes, bug_report, feedback, alarm, bots, journal})
						if (other)
							other->Focus("");
				}
			}
		}
		return;
	}
	SidlWindow *editor = text_entry && text_entry->Typing()       ? text_entry
	                     : quantity && quantity->Typing()           ? quantity
	                     : color_picker && color_picker->Typing() ? color_picker
	                     : friends && friends->Typing()           ? friends
	                     : inspect && inspect->Typing()           ? inspect
	                     : notes && notes->Typing()               ? notes
	                     : bug_report && bug_report->Typing()     ? bug_report
	                     : feedback && feedback->Typing()         ? feedback
	                     : alarm && alarm->Typing()               ? alarm
	                     : bots && bots->Typing()                 ? bots
	                     : journal && journal->Typing()           ? journal
	                                                              : social_editor;
	bool editing = editor && editor->Typing();
	switch (event.type) {
	case InputEvent::Type::Wheel:
		// Out of first person into the chase camera and back, as well as closer and farther.
		if (m_zone_view)
			m_zone_view->Zoom(event.wheel);
		return;
	case InputEvent::Type::RightUp:
		// EQ_3DView_MouseUp's right button, let go within 500 ms of going down on the world: the
		// spawn under the cursor (CEverQuest::RMouseUp, RightClickedOnPlayer).
		if (m_right_world_ms && m_now_ms - m_right_world_ms <= 500 && m_zone_view && !m_ui_hidden)
			if (uint16_t id = m_zone_view->PickSpawn(event.x, event.y, m_zone.MySpawnId()))
				RightClickedOnPlayer(id);
		m_right_world_ms = 0;
		return;
	case InputEvent::Type::RightDown:
		m_right_world_ms = m_now_ms ? m_now_ms : 1;
		// Mouse look: the character turns to where the camera looks, then turns with the mouse.
		if (!m_mouse_pan) {
			m_look_x = event.x;
			m_look_y = event.y;
		}
		// CEverQuest_RMouseDown: only with the Mouse page's Mouse Look on (DAT_00798571).
		m_mouse_turn = m_mouse_look;
		if (m_mouse_turn && m_zone_view && m_zone.Self().stance != 110) // sitting, the mouse doesn't turn us
			m_zone_view->FaceCamera();
		return;
	case InputEvent::Type::MouseDown:
	case InputEvent::Type::DoubleClick:
		// Panning the chase camera (or running, with the right button too).
		if (!m_mouse_turn) {
			m_look_x = event.x;
			m_look_y = event.y;
		}
		m_mouse_pan = true;
		m_world_click = true;
		m_click_travel = 0;
		m_world_click_ms = m_now_ms;
		break;
	case InputEvent::Type::MouseUp:
		// CEverQuest_LMouseUp, for a click let go within 750 ms (and not while a transaction waits:
		// DAT_007d0254): what's on the cursor as a button goes; then the spawn under the cursor
		// (LeftClickedOnPlayer: our target, and an item or coins on the cursor go to them, a
		// trade); else, not trading, an item on the cursor goes on the ground and with nothing on
		// it the ground item under it comes up (GroundItems); else the door or switch under it
		// (CEverQuest_ClickedSwitch). Nobody: the target stays.
		// However far the mouse moved, as in eqgame, except in our chase view, where the left button
		// pans the camera: there it's a click up to 12 pixels.
		if (m_world_click && m_now_ms - m_world_click_ms <= 750 &&
			(m_click_travel <= 12 || !m_zone_view || m_zone_view->View() != ZoneView::CameraView::Chase) && !m_window_state.busy && (!m_ui_hidden || m_mouse_turn)) {
			m_window_state.ClearCursor(); // RemoveAttachment, and the click goes on
			if (m_zone_view)
				WorldClick(event.x, event.y);
		}
		m_world_click = false;
		break;
	case InputEvent::Type::MouseMove:
		if (m_mouse_turn || m_mouse_pan) {
			// Right turns right, up looks up. The right button turns the character; the left
			// circles the camera, and only in the chase view (in first person it does nothing,
			// and the cursor stays free).
			bool turn = m_mouse_turn;
			bool pan = !turn && m_zone_view && m_zone_view->View() == ZoneView::CameraView::Chase;
			m_click_travel += std::abs(event.x - m_look_x) + std::abs(event.y - m_look_y);
			if (!turn && !pan) {
				m_mouse_grabbed = false;
				m_look_x = event.x;
				m_look_y = event.y;
				break;
			}
			int moved_x = event.x - m_look_x, moved_y = event.y - m_look_y;
			if (moved_x == 0 && moved_y == 0)
				return; // the host putting the cursor back
			m_mouse_grabbed = true;
			float dx = -0.6f * static_cast<float>(moved_x);
			float dy = -0.25f * static_cast<float>(moved_y);
			if (turn)
				MouseLook(moved_x, moved_y, dx, dy);
			if (m_zone_view) {
				ZoneView::CameraView view = m_zone_view->View();
				if (turn && view != ZoneView::CameraView::FirstPerson && view != ZoneView::CameraView::Chase) {
					// CEverQuest_procMouse in the overhead and user views: a user camera goes round us
					// and in or out; the overhead one pitches, the mouse still turning us.
					if (!m_zone_view->MouseLookCamera(static_cast<float>(moved_x),
					        static_cast<float>(m_invert_mouse ? -moved_y : moved_y), m_mouse_sensitivity) &&
					    m_zone.Self().stance != 110)
						m_zone_view->Turn(dx);
					return;
				}
				if (!turn) {
					m_zone_view->Orbit(dx);
					m_zone_view->Pitch(dy);
					return;
				}
				if (m_zone.Self().stance != 110) // sitting, the mouse doesn't turn us
					m_zone_view->Turn(dx);
				m_zone_view->MouseLookPitch(dy);
			}
			return;
		}
		break;
	default:
		break;
	}
	// The chat window's input line: Enter opens it (a / or ; through the keymap, ExecuteCmd 0x81
	// and 0x82), Enter sends it, Escape closes it. While it's open, letters go into it and Up and
	// Down go back through what was sent; the other arrows still move.
	if (event.type == InputEvent::Type::Char) {
		if (event.repeat) // the host's: RepeatKeys has ours
			return;
		if (editing)
			editor->OnKey(event);
		else if (ChatWindow *chat = m_chats.Typing())
			chat->OnChar(event.ch);
		return;
	}
	if (event.type != InputEvent::Type::Key || event.repeat)
		return;
	// The options' keyboard page waiting for a key takes it ahead of everything (ProcessKeyboardInput).
	if (!m_repeating && m_options.Assigning() && m_options.Key(event.scan, event.shift, event.ctrl, event.alt))
		return;
	// Typing into the social editor: Enter does nothing, Escape closes it (below). Into the
	// quantity window's box, Enter is its Accept.
	if (editing && event.key == InputEvent::Key::Enter && editor == quantity) {
		InventoryClickResult moved;
		QuantityEnter(m_windows, m_window_state, m_zone, moved);
		if (moved.coin_sound && m_sound)
			m_sound->PlayWave(0x8a);
		return;
	}
	// Into the friends window's name boxes, Enter is their Add (CFriendsWnd's notification 6); into
	// the bazaar search's name box, a search.
	if (editing && event.key == InputEvent::Key::Enter && editor == friends && m_friends.Enter())
		return;
	if (editing && event.key == InputEvent::Key::Enter && editor == bots && m_bots_window.Enter())
		return;
	if (editing && event.key == InputEvent::Key::Enter && editor == journal && m_quest_journal.Enter())
		return;
	// Into the text entry's box (its notification 6): OK, if it's enabled.
	if (editing && event.key == InputEvent::Key::Enter && editor == text_entry && m_text_entry.Enter())
		return;
	// Into the inspect window's box: AcceptInspectText; into the notes, a new line (their 6).
	if (editing && event.key == InputEvent::Key::Enter && editor == inspect && m_inspect.Enter())
		return;
	if (editing && event.key == InputEvent::Key::Enter && editor == notes && m_notes.Enter())
		return;
	if (editing && event.key == InputEvent::Key::Enter && m_bazaar_search.Enter())
		return;
	if (editing && (editor->OnKey(event) || event.key == InputEvent::Key::Enter || m_repeating))
		return;
	// ProcessKeyboardInput: with an edit box other than the chat's taking the keys, only Escape,
	// Delete and the arrows (without Shift) go on to ProcessKeyDown.
	if (editing && !(!event.shift && (event.scan == 0x01 || event.scan == 0xd3 || event.scan == 0xc8 ||
	                                  event.scan == 0xd0 || event.scan == 0xcb || event.scan == 0xcd)))
		return;
	if (ChatWindow *chat = m_chats.Typing()) {
		int sender = m_chats.TypingIndex();
		std::string line;
		if (chat->OnKey(event, line) || m_repeating) {
			if (event.key == InputEvent::Key::Enter && !line.empty())
				SendChatLine(sender, line);
			return;
		}
	}
	// CXWndManager::HandleKeyboardMsg: the key goes to Focused's HandleKeyboardMsg first. Only a
	// window that has the keys itself sees it (a control under the last press takes every key:
	// CXWnd's own returns 0, so its parent's is never asked). Not while an edit box or the chat
	// line has them, as eqgame's focus is theirs then. ProcessKeyboardInput doesn't look at what
	// the window did: the key's command runs after it either way (the chat's page keys are
	// Shift+Page Up and Down too).
	if (!editing && !m_chats.Typing()) {
		if (m_windows.HasKeys("ItemDisplayWindow"))
			ScrollPageKey(m_windows, "ItemDisplayWindow", "ItemDescription", 40, event.scan, event.shift, event.ctrl, event.alt);
		else if (m_windows.HasKeys(HelpWindow::Screen))
			ScrollPageKey(m_windows, HelpWindow::Screen, "Display", 98, event.scan, event.shift, event.ctrl, event.alt);
		else if (m_windows.HasKeys("NoteWindow"))
			ScrollPageKey(m_windows, "NoteWindow", "Note", 98, event.scan, event.shift, event.ctrl, event.alt);
		else if (m_windows.HasKeys("BookWindow"))
			m_book.Key(event.key, event.shift, event.ctrl, event.alt); // CBookWnd::HandleKeyboardMsg
	}
	if (m_repeating)
		return;
	// The open spellbook's page keys (HandleKeys, ahead of the movement keys) and Delete.
	if (m_spell_book.Key(event.key, m_now_ms))
		return;
	switch (event.key) {
	case InputEvent::Key::Enter:
		// ProcessKeyDown's Enter: ExecuteCmd 0xce, the active chat window's input line.
		if (ActiveChat().Attached())
			OpenChat();
		break;
	case InputEvent::Key::Escape: {
		if (!m_safelock.empty()) // ExecuteCmd 200's local_14
			break;
		// A button on the cursor goes, and that's all (CDisplay_NewUIProcessEscape's RemoveAttachment).
		if (m_window_state.Attached()) {
			m_window_state.ClearCursor();
			break;
		}
		// ExecuteCmd's escape: no target, then CDisplay_NewUIProcessEscape closes the first of its
		// windows that's open (of the ones we have: the item display, quantity, the file picker (as
		// its Cancel), the bank, a merchant,
		// loot, a trade, a book, a note, help, the face picker, the AA window, skills, then every bag window at once, options, the
		// spellbook, the social editor, inventory).
		SetTarget(0);
		ChatOut(EqString(12375, "You no longer have a target."), ChatType::Default);
		if (m_gems.Active()) // the gems game up: nothing closes
			break;
		for (const char *screen :
			{"ItemDisplayWindow", "QuantityWnd", "BankWnd", "MerchantWnd", "LootWnd", "TradeWnd", "BookWindow",
			 "NoteWindow", "HelpWindow", FacePick::Screen, "AAWindow", "SkillsWindow", "", "OptionsWindow", "SpellBookWnd", "TrainWindow", "SocialEditWnd",
			 "InventoryWindow", BazaarSearch::Screen, BazaarWindow::Screen}) {
			if (!*screen) {
				if (m_containers.CloseAll())
					break;
				continue;
			}
			if (std::string(screen) == "BankWnd") {
				if (m_bank.Active()) {
					m_bank.Deactivate(true);
					break;
				}
				continue;
			}
			if (std::string(screen) == FacePick::Screen) {
				if (m_face_picking) {
					DeactivateFacePick();
					break;
				}
				continue;
			}
			if (std::string(screen) == "TrainWindow") {
				if (m_train.Active()) {
					m_train.Deactivate();
					break;
				}
				continue;
			}
			if (std::string(screen) == BazaarSearch::Screen) {
				if (m_bazaar_search.Active()) {
					m_bazaar_search.Deactivate();
					break;
				}
				continue;
			}
			if (std::string(screen) == BazaarWindow::Screen) {
				if (m_bazaar.Active()) {
					m_bazaar.Deactivate();
					break;
				}
				continue;
			}
			if (std::string(screen) == "MerchantWnd") {
				if (m_merchant.Active()) {
					m_merchant.Deactivate();
					break;
				}
				continue;
			}
			if (std::string(screen) == "LootWnd") {
				if (m_loot.Active()) {
					m_loot.Deactivate();
					break;
				}
				continue;
			}
			if (std::string(screen) == "TradeWnd") { // or the give window
				if (m_trade.Active()) {
					m_trade.Deactivate();
					break;
				}
				continue;
			}
			if (m_windows.Shown(screen)) {
				if (std::string(screen) == "SpellBookWnd")
					m_spell_book.Deactivate();
				else
					m_windows.Show(screen, false);
				break;
			}
		}
		break;
	}
	default:
		break;
	}
	// Then whatever the key's bound to (ProcessMovementKeys).
	ZoneKey(event);
}

void FrontEnd::RenderZone(Canvas &canvas, uint64_t now_ms)
{
	int width = canvas.Width(), height = canvas.Height();

	// The world, or the loading screen until the zone is in.
	bool world = m_zone_view && m_zone_view->Loaded() && m_zone_view->Error().empty();
	if (m_zone_view && m_zone_view->Loaded() && !m_zone_view->Error().empty() && !m_zone_error_logged) {
		Log("zone view: " + m_zone_view->Error());
		AddZoneLog("Couldn't load the zone: " + m_zone_view->Error(), ZoneGrey);
		m_zone_error_logged = true;
	}
	using Clock = std::chrono::steady_clock;
	auto since = [](Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
	DebugMenu::FrameTimes times;
	times.present = m_present_ms;
	times.upload = m_upload_ms;
	times.update = m_update_ms;
	if (world) {
		Clock::time_point tags_start = Clock::now();
		BuildNameSprites(now_ms);
		times.tags = since(tags_start);
		if (m_viewport_set)
			m_zone_view->SetViewport(m_viewport);
		m_zone_view->Render(canvas, now_ms);
		const ZoneView::RenderTimes &render_times = m_zone_view->Times();
		times.zone = render_times.zone;
		times.models = render_times.models;
		times.submit = render_times.submit;
	}
	else if (ZoneLoading())
		m_loading.Draw(canvas, m_text); // EQ_LoadingS_draw, with nothing over it but the debug card
	else
		canvas.Fill({0, 0, width, height}, 0x000000);
	bool loading = ZoneLoading();

	Clock::time_point ui_start = Clock::now();
	const TextStats text_before = m_text.stats;
	// The 2D drawing over the world, a piece at a time (RetainedUi), in order.
	enum : uint64_t { AltTooltipsPiece = 3, StatCardPiece, CursorPiece, NetStatusPiece, TimeLeftPiece };
	std::vector<RetainedUi::Piece> pieces;
	m_chats.Layout(m_text);
	if (!m_ui_hidden && !loading) // DrawWindows
		m_windows.Pieces(m_text, now_ms, pieces);
	if (!m_ui_hidden && !loading && m_time_left.Active()) // CTimeLeftWnd, on Z layer 999
		pieces.push_back({TimeLeftPiece, [this](Canvas &c) { m_time_left.Draw(c, m_text); }});
	pieces.push_back({AltTooltipsPiece, [this, loading](Canvas &c) {
		if (m_ui_hidden || loading) // the windows' PostDraws, from DrawWindows
			return;
		// CCastSpellWnd::DrawSpellButtonTooltips: Alt held shows each gem's tooltip, by its top right.
		if (m_alt_down && m_windows.Shown("CastSpellWnd"))
			if (const SidlWindow *gems = m_windows.Find("CastSpellWnd"); gems && !gems->Minimized())
				for (int gem = 0; gem < ZoneProfile::Gems; ++gem)
					if (const SidlWindow::Control *g = gems->Find("CSPW_Spell" + std::to_string(gem)); g && gems->Shown(*g))
						m_windows.DrawTooltip(c, m_text, g->tooltip, g->def->font, g->rect.Right() + 2, g->rect.y + 2, false);
		// CContainerWnd::PostDraw and CBankWnd's: Alt held over a bag or the bank shows each slot's tooltip.
		if (m_alt_down) {
			Rect area = ScreenArea();
			m_containers.DrawTooltips(c, m_text, m_mouse_x - area.x, m_mouse_y - area.y);
			m_bank.DrawTooltips(c, m_text, m_mouse_x - area.x, m_mouse_y - area.y);
			m_merchant.DrawTooltips(c, m_text, m_mouse_x - area.x, m_mouse_y - area.y);
			m_loot.DrawTooltips(c, m_text, m_mouse_x - area.x, m_mouse_y - area.y);
			m_trade.DrawTooltips(c, m_text, m_mouse_x - area.x, m_mouse_y - area.y);
			DrawBuffTooltips(c, m_mouse_x - area.x, m_mouse_y - area.y);
		}
	}});
	// Top left and right: the debug menu's stat card and radar, above the windows.
	double card_ms = 0;
	pieces.push_back({StatCardPiece, [this, height, &card_ms, since](Canvas &c) {
		Clock::time_point start = Clock::now();
		m_debug.Draw(c, m_text, m_zone, m_zone_view.get(), height - 10);
		if (!c.Recording())
			card_ms += since(start);
	}});
	// The item or button on the cursor, and the cursor, over it all: here when the world fills the
	// window and no dialog's over it (else Render draws them, after the dialog).
	m_cursor_drawn = m_screen_fills_window && !m_dialog.open && !loading;
	if (m_cursor_drawn)
		pieces.push_back({CursorPiece, [this, now_ms](Canvas &c) {
			if (!m_cursor_visible || m_mouse_grabbed || m_ui_hidden)
				return;
			DrawCursorAttachment(c, m_text, m_windows, m_window_state, m_game_values, m_mouse_x, m_mouse_y, now_ms);
			if (!m_windows.DrawCursor(c, m_mouse_x, m_mouse_y, now_ms) && !DrawDefaultCursor(c, m_mouse_x, m_mouse_y, now_ms))
				c.Blit(m_art.Get("cursor.bmp"), m_mouse_x, m_mouse_y, true);
		}});

	// RealRender_World's netstat, over the windows and the cursor (the deferred 2D's order): taken anew
	// as a packet's come since, or once none has for 1 s. Not with the UI hidden (__ScreenMode 3).
	// eqgame defers its texts only in those frames, so they blink out between packets; ours stay, the
	// last ones taken (asked for).
	if (m_net_status && world && !m_ui_hidden) {
		RdpStats stats;
		if (m_net_stats_for_tests ? m_net_stats_for_tests(stats) : m_zone.NetworkStats(stats)) {
			if (!m_net_drawn || stats.last_arrival_ms != m_net_stats.last_arrival_ms ||
			    stats.arrival_age_ms > NetStatus::RefreshMs)
				m_net_stats = stats;
			m_net_drawn = true;
			int x = (m_viewport_set ? m_viewport.x : 0) + 5, y = (m_viewport_set ? m_viewport.y : 0) + 5;
			pieces.push_back({NetStatusPiece, [this, x, y](Canvas &c) {
				NetStatus::Draw(c, m_text, x, y, m_net_stats);
			}});
		}
	}

	// Kept from frame to frame on a GPU host's canvas when it's all ours over the view: the world
	// fills the window and Finish cleared all of it, no dialog darkens it, and no debug lines are
	// drawn straight into it.
	CanvasDirty *dirty = canvas.Tracker();
	bool retained = world && dirty && m_screen_fills_window && !m_dialog.open && !m_zone_view->DrawsDebugLines() &&
	                dirty->BlockThisFrame() && dirty->Block().x == 0 && dirty->Block().y == 0 &&
	                dirty->Block().w == width && dirty->Block().h == height;
	if (retained)
		m_retained_ui.Frame(canvas, pieces);
	else {
		for (const RetainedUi::Piece &piece : pieces) {
			canvas.SetAlpha(255);
			canvas.ResetClip();
			piece.draw(canvas);
		}
		if (dirty)
			m_retained_ui.Forget(canvas);
	}
	times.ui_debug = card_ms;
	times.ui = since(ui_start);
	times.ui_windows = times.ui - card_ms;
	times.slowest = m_windows.SlowestWindow();
	times.slowest_ms = m_windows.SlowestWindowMs();
	times.ui_text = m_text.stats.ms - text_before.ms;
	times.ui_rasterized = m_text.stats.rasterized - text_before.rasterized;
	times.ui_redrawn = retained ? 100.0 * static_cast<double>(m_retained_ui.RedrawnPixels()) / std::max(width * height, 1) : 100;
	m_debug.Frame(times);
	LogHitch(world, times);
}

void FrontEnd::LogHitch(bool world, const DebugMenu::FrameTimes &times)
{
	// A frame in the world that took HitchMs or more since the last one (ours): to Gnomebrew.log, with
	// what it loaded (load_stats) and where its time went. The first one in a zone is its entering
	// (the textures made ready, the spawns' models built).
	using Clock = std::chrono::steady_clock;
	constexpr double HitchMs = 50;
	Clock::time_point now = Clock::now();
	load_stats::Snapshot loads = load_stats::Snapshot::Now();
	if (world && m_hitch_last != Clock::time_point{}) {
		double ms = std::chrono::duration<double, std::milli>(now - m_hitch_last).count();
		if (ms >= HitchMs) {
			load_stats::Snapshot d = loads - m_hitch_loads;
			char line[400];
			std::snprintf(line, sizeof line,
				"hitch%s: %.0f ms; %llu models built %.0f ms, %llu textures decoded %.0f ms, %llu uploaded %.0f ms; "
				"update %.0f zone %.0f models %.0f submit %.0f tags %.0f ui %.0f present %.0f ms",
				m_hitch_world ? "" : " (entering the zone)", ms, static_cast<unsigned long long>(d.built), d.built_us / 1000.0,
				static_cast<unsigned long long>(d.decoded), d.decoded_us / 1000.0, static_cast<unsigned long long>(d.uploaded),
				d.uploaded_us / 1000.0, times.update, times.zone, times.models, times.submit, times.tags, times.ui, times.present);
			Log(line);
		}
	}
	m_hitch_last = now;
	m_hitch_loads = loads;
	m_hitch_world = world;
}
