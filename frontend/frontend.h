#pragma once

// The front end (what eqmain.dll does before eqgame.exe takes over): the start
// screen, the login screen and server select, laid out from eqmain's
// displayLuclinOptionsScreen (@10021a50), displayLoginScreen (@100226b0) and
// displayServerSelectionScreen (@100275d0). After PLAY it continues as eqgame.exe
// does: world authentication and character select (EQUI_CharacterSelect.xml,
// CEverQuest::DoCharacterSelection @0053b9cf). Portable: the platform layer feeds
// input events in window pixels, calls Update/Render with a canvas the size of the
// window (the game resolution), and presents it.

#include "abilities.h"
#include "art.h"
#include "charcreate.h"
#include "charselect_anim_window.h"
#include "charselect_view.h"
#include "chat_manager.h"
#include "chat_session.h"
#include "chat_text.h"
#include "chat_window.h"
#include "creation_rules.h"
#include "debug_menu.h"
#include "eq_sound.h"
#include "eqtext.h"
#include "face_pick.h"
#include "game_values.h"
#include "game_windows.h"
#include "key_map.h"
#include "load_stats.h"
#include "loading_screen.h"
#include "name_sprites.h"
#include "login_client.h"
#include "sidl.h"
#include "bank_window.h"
#include "book_window.h"
#include "buffs.h"
#include "combat.h"
#include "color_picker.h"
#include "compass.h"
#include "containers.h"
#include "ground_items.h"
#include "loot_window.h"
#include "merchant_window.h"
#include "train_window.h"
#include "options_window.h"
#include "group.h"
#include "mounts.h"
#include "raid.h"
#include "raid_window.h"
#include "bot_groups.h"
#include "bots_window.h"
#include "quest_journal.h"
#include "pet_window.h"
#include "friends.h"
#include "inspect_window.h"
#include "player_notes.h"
#include "bug_report.h"
#include "alarm_window.h"
#include "help_window.h"
#include "stml_window.h"
#include "loadskin_window.h"
#include "gems_game.h"
#include "time_left.h"
#include "video_modes_window.h"
#include "tracking.h"
#include "duel.h"
#include "pvp_rules.h"
#include "bazaar_search.h"
#include "bazaar_window.h"
#include "aa_window.h"
#include "guild.h"
#include "trade_window.h"
#include "spell_book.h"
#include "spell_cast.h"
#include "text_entry.h"
#include "weather.h"
#include "window_manager.h"
#include "world_client.h"
#include "zone_session.h"
#include "zone_view.h"
#include "widgets.h"
#include "setup_panel.h"
#include "options_screen.h"
#include "notice_panel.h"
#include "bot_hooks.h"
#include "character_state.h"
#include "single_player_hooks.h"

#include <array>
#include <chrono>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

struct FrontEndConfig
{
	std::string login_host; // [Login] Server's host; empty: not set, so CONNECT is off
	uint16_t login_port = 6000;
	std::string username; // pre-filled on the login screen
	int last_character = 0; // character select slot to start on (LastCharSel)
	uint16_t world_port = 9000;
	std::string record_dir; // each zone session's packets go to a packet log (.eqr) here; empty: none
	const char *default_ui = nullptr; // the layout a character without one starts with (default_ui.h); none: the skin's own places
	std::string ui_dir;     // where the game's own files go (eqlog_*.txt, screenshots), the characters' inis in its
	                        // character-ini folder (CharacterIniDir); empty: not kept
	// What eqmain hands eqgame at the block's +0x9b4 (DAT_00807dcc): a session's seconds, for the
	// time left window. TAKP's eqmain never sets it, nor do we: 0 (the preview's test sets one).
	int session_seconds = 0;
	std::string settings_ini; // Gnomebrew.ini: its [TextColors] (the chat's colors; empty: the built-in ones) and
	                          // [Debug] (the debug menu's settings; empty: not kept)
	int show_names = 4;       // /shownames: 0 (off) .. 7 (ShowNamesLevel)
	bool extended_nameplates = true; // names as far out as the zone is drawn, not eqgame's 70 units
	bool buff_timers = true;         // the time left on each buff's icon (BuffTimers)
	bool quest_journal = true;       // [SinglePlayer] QuestJournal: QUEST ITEM in the item display, and /journal
	bool hide_quest_spoilers = false; // [SinglePlayer] HideQuestSpoilers
	bool enhanced_item_info = true;  // [SinglePlayer] EnhancedItemInfo: values, ratios and spell breakdowns in the item display
	bool velious_textures = true;    // the Velious armor (materials 17..23), else the older armor they stand in for
	render::LuclinModels luclin_models; // the player races drawn with their Luclin models (UseLuclin*), none by default
	bool char_select_anim_window = true; // our Animations window at character select (CharSelectAnimWindow)
	bool char_select_emotes = false;     // character select's random animations include socials' (CharSelectEmotes)
	bool auto_abilities = true;          // [SinglePlayer] AutoAbilities: our combat abilities by themselves (AutoAbilities)
	bool attack_on_assist = false;       // /assist on|off (AttackOnAssist): the assist's answer turns auto attack on
	bool combat_music = true;            // /combatmusic on|off (CombatMusic): auto attack plays the combat music
	int loot_no_drop = 0;                // /lootnodrop (LootNoDrop): 0 always ask, 1 for what we can't use, 2 never
	int fast_drop = 0;                   // /fastdrop (FastDrop): 1 drop at once, 0 ask, -1 never
	bool log = false;                    // /log on|off ([Defaults] Log): chat to eqlog_<name>_<server>.txt
};

class EqStr;
class SpellFile;

// eqgame's data: the SIDL UI (uifiles/default) that character select is built
// from, and eqstr_en.txt for server messages. Optional: without the UI the
// front end stops at server select with an error.
struct GameData
{
	SidlDefinitions *definitions = nullptr;
	SidlTextures *textures = nullptr;
	std::string error; // why the UI couldn't be loaded
	const EqStr *eqstr = nullptr;
	const SpellFile *spells = nullptr; // spells_en.txt, for the item display
	std::string eq_dir; // for the 3D character select scene; empty skips it
	// The skin `definitions` and `textures` are (InitNewUI's [Defaults] UISkin, "Default" unless
	// Gnomebrew.ini says), and the chat line its loading left (it fell back to the default skin),
	// put in the chat as the game's UI first goes up.
	std::string skin = "Default";
	std::string skin_message;
	// The 3D views' renderer (the host's GPU one); unset, they use the software Rasterizer.
	std::function<std::unique_ptr<render::Renderer>()> make_renderer;
	// The host's vsync, for the debug menu: whether it's on, and how to change it; unset without one.
	bool vsync = false;
	std::function<void(bool)> set_vsync;
	// The GPU host's texture filtering and anti-aliasing, as [Display]'s Anisotropy and AntiAliasing
	// change (0: off); unset without one.
	std::function<void(int anisotropy, int anti_aliasing)> set_quality;
	// The host's video modes (eqgfx's mode list, for the Video Modes window) and the one it's in;
	// unset without a host that can change them.
	std::function<std::vector<VideoMode>()> video_modes;
	std::function<VideoMode()> video_mode;
	// The host's sound: the mix our sound plays into (unset: none), and its volumes.
	audio::Mixer *mixer = nullptr;
	audio::EqSound::Settings sound;
	// Ours: the start screen's setup panel (the TAKP folder and [Login] Server, kept by the host),
	// whether --eqdir fixed the folder, and how the host restarts on a new folder (the art and the
	// UI are loaded once, from the folder it started with).
	SetupPanel::Hooks setup;
	// Ours: the OPTIONS screen's pickers (a folder, a file; empty when cancelled; unset: no Browse).
	// Its TAKP folder's Browse is the setup panel's.
	std::function<std::string(const std::string &current)> pick_folder, pick_file;
	bool eq_dir_fixed = false;
	std::function<void()> restart;
	// A message box (its title, its text) before the game ends on a UI that won't load.
	std::function<void(const std::string &, const std::string &)> fatal;
	// Ours: SINGLE PLAYER (the button's off without them).
	SinglePlayerHooks single_player;
	// Ours: the bots (no /bot without them).
	BotHooks bots;
};

class IniFile;

class FrontEnd
{
public:
	static constexpr int Width = 640;
	static constexpr int Height = 480;

	// Loading: CEverQuest::DoLogin after server select, the loading screen while InitWorld loads
	// the global files (once a session), then character select.
	enum class Screen { Start, Login, ServerSelect, Loading, CharacterSelect, CharacterCreate, Zone };

	FrontEnd(FrontEndArt &art, const EqText &strings, TextRenderer &text, const FrontEndConfig &config, GameData ui = {});
	~FrontEnd();

	void OnEvent(const InputEvent &event);
	void Update(uint64_t now_ms);
	void Render(Canvas &canvas, uint64_t now_ms);

	// The window's size. eqmain's screens are 640x480 art, drawn at their native size in the
	// middle of the window; character select and the zone fill it, like eqgame, with the SIDL
	// windows at their real pixel size.
	void SetGameResolution(int width, int height);
	int ScreenWidth() const { return m_game_width; }
	int ScreenHeight() const { return m_game_height; }
	Rect ScreenArea() const; // where the current screen is laid out, in window pixels

	// Straight into the zone from a packet log (ZoneSession::BeginReplay), with no server.
	bool StartReplay(const std::string &path, std::string &error);

	void SetCursorVisible(bool visible) { m_cursor_visible = visible; }
	// How long the host took to show the last frame, ms (the debug menu's Present), and of that the
	// canvas's upload to the GPU.
	void SetPresentMs(double ms, double upload_ms = 0)
	{
		m_present_ms = ms;
		m_upload_ms = upload_ms;
	}
	// ExecuteCmd 78's screenshot (DAT_00798ac4): the host, its frame drawn and not yet shown, hands
	// the frame over (0xXXRRGGBB, top down) when one's asked for (asking once, whatever comes of it).
	bool TakeScreenshotRequest() { return std::exchange(m_screenshot, false); }
	// The Video Modes window's Accept, or the old mode put back (CVideoModesWnd_RestoreOldMode): the
	// host, its frame shown, makes the window and its buffers that size (the SendMessageA 0x4644 eqw
	// takes), then says what it did with VideoModeChanged. Asked once.
	bool TakeVideoModeRequest(VideoMode &mode)
	{
		if (!m_mode_request.pending)
			return false;
		m_mode_request.pending = false;
		mode = m_mode_request.mode;
		return true;
	}
	// The mode's in (or the host couldn't: the size it's still at): the rest of WndNotification's
	// Accept, or of RestoreOldMode.
	void VideoModeChanged(const VideoMode &mode);
	void SaveScreenshot(const uint32_t *pixels, int width, int height, int stride);
	void SetUpdateMs(double ms) { m_update_ms = ms; } // how long the host's Update took this frame

	// While a mouse drag turns the character or pans the camera, the cursor is hidden and held
	// where the drag started: the host puts it back at (x, y), in window pixels, after every move
	// and once more when the drag ends.
	bool MouseGrab(int &x, int &y) const;
	// GetMouseInputData's DAT_0079858c (/mousespeed), from character select on: how many times as far
	// the host moves the cursor as the mouse went (1: as it did). Mouse look's own movement isn't.
	int CursorSpeed() const;
	// CXWndManager::GetCursorToDisplay's default cursor, A_DefaultCursor (InitNewUI's first cursor
	// animation), at x, y by its hotspot: eqgame's UI screens (character select and creation, the
	// zone) when no window asks for another. False without it (eqmain's cursor.bmp then).
	bool DrawDefaultCursor(Canvas &canvas, int x, int y, uint64_t now_ms) const;
	bool QuitRequested() const { return m_quit; }
	std::string Username() const { return m_user.text; }
	Screen CurrentScreen() const { return m_screen; }
	bool DialogOpen() const { return m_dialog.open; }
	const std::string &DialogText() const { return m_dialog.text; }
	// The confirmation dialog over character select and creation (CConfirmationDialog).
	bool ConfirmationOpen() const { return m_confirm.open; }
	bool ButtonsEnabled() const { return m_buttons_enabled; } // SetButtonsEnabledState's
	const SetupPanel &Setup() const { return m_setup; }          // ours: beside the start screen
	OptionsScreen &OptionsForTests() { return m_options_screen; } // ours: the start screen's OPTIONS
	// [Defaults]' settings FrontEndConfig carries (ShowNamesLevel, the models, /log and the rest), as
	// the host reads them as it starts and the OPTIONS screen's Save again.
	static void ReadConfigSettings(const IniFile &ini, FrontEndConfig &config);
	bool NoticeOpen() const { return m_sp_notice.IsOpen(); }     // ours: SINGLE PLAYER's message
	const std::string &NoticeText() const { return m_sp_notice.Text(); }
	NoticePanel &NoticeForTests() { return m_sp_notice; }
	const SidlWindow &CharacterSelectWindow() const { return m_charselect; } // for the preview tool
	bool StartButtonEnabled(int i) const { return i >= 0 && i < static_cast<int>(m_start_buttons.size()) && m_start_buttons[i].enabled; }
	std::string ConfirmationText() const
	{
		const SidlWindow::Control *output = m_confirm.window.Find("TextOutput");
		return output ? output->text : std::string();
	}
	bool Exploring() const { return m_exploring; }
	const std::vector<CharacterSlot> &Characters() const { return m_world.Characters(); }
	int SelectedCharacter() const { return m_selected_slot; }
	int LastCharacter() const { return m_config.last_character; } // the slot to remember (LastCharSel)
	int ShowNames() const { return m_config.show_names; }         // /shownames, to remember (ShowNamesLevel)
	bool CharSelectEmotes() const { return m_config.char_select_emotes; } // the Animations window's choice
	bool AttackOnAssist() const { return m_config.attack_on_assist; }      // /assist on|off, to remember
	bool CombatMusic() const { return m_config.combat_music; }             // /combatmusic on|off, to remember
	bool AutoAttack() const { return m_attack; }                           // EverQuestinfo's __Attack
	int LootNoDrop() const { return m_config.loot_no_drop; }               // /lootnodrop, to remember
	int FastDrop() const { return m_config.fast_drop; }                    // /fastdrop, to remember
	const ZoneSession &Zone() const { return m_zone; }
	void ChatLineForTests(const std::string &text) { AddZoneLog(text, 0xffffff); }
	void ToggleDebugMenu(); // /debug (ours)
	bool NetStatusForTests() const { return m_net_status; }
	void SetNetStatsForTests(std::function<bool(RdpStats &)> stats) { m_net_stats_for_tests = std::move(stats); }
	const Duel &DuelState() const { return m_duel; }
	BazaarWindow &BazaarForTests() { return m_bazaar; }
	BazaarSearch &BazaarSearchForTests() { return m_bazaar_search; }
	ZoneSession &ZoneForTests() { return m_zone; } // the preview's injected packets
	InspectWindow &InspectForTests() { return m_inspect; }
	Tracking &TrackingForTests() { return m_tracking; }
	AlarmWindow &AlarmForTests() { return m_alarm; }
	GemsGame &GemsForTests() { return m_gems; }
	const TimeLeftWindow &TimeLeftForTests() const { return m_time_left; }
	audio::EqSound *SoundForTests() { return m_sound.get(); }
	HelpWindow &HelpForTests() { return m_help_window; }
	void SinglePlayerForTests() { m_single_player = true; } // what only SINGLE PLAYER's login has, in a replay
	WindowManager &WindowsForTests() { return m_windows; }
	const SidlDefinitions *DefinitionsForTests() const { return m_ui.definitions; }
	LoadskinWindow &LoadskinForTests() { return m_loadskin; }
	VideoModesWindow &VideoModesForTests() { return m_video_modes; }
	Containers &ContainersForTests() { return m_containers; }
	const std::string &SkinName() const { return m_skin_name; } // the skin the UI is built from
	const SidlTextures *UiTextures() const { return m_ui.textures; }
	void SetAirForTests(int air) { m_air = air; }
	// RightClickedOnPlayer, as the right button on a spawn in the world does.
	void RightClickForTests(uint16_t spawn) { RightClickedOnPlayer(spawn); }
	void LeftClickForTests(uint16_t spawn) { LeftClickedOnPlayer(spawn); }
	bool OkToTransactForTests() const { return IsOkToTransact(); }
	const LoadingScreen &Loading() const { return m_loading; }
	bool ZoneLoadingShown() const { return ZoneLoading(); } // the zone's loading screen is up
	bool LostConnectionShown() const { return m_lost.shown; }
	void LoseConnectionForTests(bool not_responding) { ShowLostConnection(not_responding); }
	const Buffs &BuffsForTests() const { return m_buffs; }
	void ItemDisplayForTests(const ZoneItem &item) { ShowItemDisplay(m_windows, m_game_values, m_window_state, item); }
	QuestJournal &QuestJournalForTests() { return m_quest_journal; }
	void CommandForTests(const std::string &line) { InterpretCommand(line); }
	void SpellDisplayForTests(int spell, bool details) { ToggleSpellDisplay(m_windows, m_game_values, m_window_state, spell, details); }
	uint64_t NowForTests() const { return m_now_ms; }
	WorldSession &WorldForTests() { return m_world; }
	Abilities &AbilitiesForTests() { return m_abilities; }
	SpellCast &SpellCastForTests() { return m_spell_cast; }
	bool CanIHitForTests(uint16_t id) { return CanIHitTarget(id, 0); }
	bool QuestionForTests(bool yes) // the in-game question answered; false with none up
	{
		bool open = m_question.open;
		if (open)
			AnswerInGame(yes);
		return open;
	}
	// HitBySpell's no-duration branches no TAKP spell has (38, 51, 62, 72), for the preview.
	void SpellEffectForTests(int spa)
	{
		if (spa == 38) SpellDetectMagic();
		else if (spa == 51) SpellSenseTraps();
		else if (spa == 62) SpellItemStats();
		else if (spa == 72) SpellPreserveCorpse();
	}
	void SetTargetForTests(uint16_t id) { m_game_values.target = id; }
	// The right button on an inventory item (DoDrinkEatPoison: eating, drinking, a click effect).
	void UseItemForTests(int16_t slot)
	{
		if (auto it = m_zone.Items().find(slot); it != m_zone.Items().end())
			DoDrinkEatPoison(ZoneItem(it->second), slot);
	}
	void RangedAttackForTests() { RangedAttack(m_game_values.target); } // the Range button
	int16_t HeldSlotForTests() const { return m_held_slot; }
	bool MoveToZoneForTests(uint32_t zone) { return MoveToZone(zone, 0); } // CEverQuest::MoveToZone_2
	void FindMyVehicleForTests() { FindMyVehicle(); }
	bool ZoneLoadingForTests() const { return ZoneLoading(); }
	bool AttackingForTests() const { return m_attack; }
	const Group &GroupState() const { return m_group; }
	const Mounts &MountState() const { return m_mounts; }
	const Raid &RaidState() const { return m_raid; }
	const ChatWindow &Chat() const { return m_chats.Main(); }
	const ChatManager &Chats() const { return m_chats; }
	Abilities &Skills() { return m_abilities; } // the ability buttons and UseSkill (for the preview tool)
	uint16_t Target() const { return m_game_values.target; } // spawn id, 0 none
	int CurHp() const { return m_game_values.CurHp(); }
	// EQ_Character::TakeFallDamage (@004bfe16) for a fall of `fall` past 2.5: the damage, told to
	// the zone and shown as ApplyDamage does (0 for none). The zone view's landing calls it.
	int TakeFallDamage(float fall);
	// EQ_Character::ApplyDamage (@004c0150) of our own (a fall's 0xfc, drowning's 0xfb, lava's 0xfa,
	// cold's 0xf6, rot's 0xf4): nothing under divine aura; OP_EnvDamage, the non-melee line, mez and
	// spin broken, a rune's share, and our death past -10 HP (1 for deity 20000), else OP_Damage and
	// the hit as an incoming one's.
	void ApplyDamage(uint8_t type, int damage);
	// EQ_Character::ProcessEnvironment (@004c0e32): lava, Velious water and Lxanvom's rot, each second.
	void ProcessEnvironment();
	// EQ_Character::CanIBreathe (@004c0dab): the head out of water outside a no-air zone, deity 20000,
	// races 74, 24 and 35, or water breathing (SPA 14).
	bool CanIBreathe() const;
	int MaxAirSupply() const; // EQ_PC::MaxAirSupply (@004d064f)
	// DoPassageOfTime's tick (ActorInfo's LastTick, over 1 s): EQ_PC::ProcessAirSupply (@004d0568);
	// and CBreathWnd::UpdateBreathIndicator (@00408c7d), every 500 ms.
	void BreathPassageOfTime(uint64_t now_ms);
	const CharacterSelectView *CharacterScene() const { return m_charselect_view.get(); }
	const CharSelectAnimWindow *AnimationsWindow() const { return m_anim_window.get(); }
	const audio::EqSound *Sound() const { return m_sound.get(); }
	const ZoneView *ZoneScene() const { return m_zone_view.get(); }
	ZoneView *ZoneScene() { return m_zone_view.get(); }
	WindowManager &Windows() { return m_windows; }
	const GameWindowState &WindowState() const { return m_window_state; }
	GameWindowState &WindowStateForTests() { return m_window_state; }
	GameValues &Values() { return m_game_values; } // the labels and gauges (the preview prints them)
	const SpellBook &SpellBookState() const { return m_spell_book; }
	BookWindow &Book() { return m_book; }
	const std::string &UiLayoutPath() const { return m_ui_layout_path; }
	void SaveUiLayoutForTests() { SaveUiLayout(); }
	CharacterCreation *Creation() { return m_creation.get(); }
	// For tools: the window-pixel center of a visible SIDL control on character select or creation.
	bool ControlCenter(const std::string &screen_id, int &x, int &y) const;

	std::function<void(const std::string &)> log;

private:
	struct Dialog
	{
		bool open = false;
		bool medium = false;   // dialogmedium.bmp for long text
		bool question = false; // YES/NO instead of OK
		std::string text;
		Button ok, yes, no;
		int label_height = FontSize::Large;
		std::function<void(bool)> on_close;
	};

	void EnterStart();
	void EnterLogin();
	void EnterServerSelect();

	// CConfirmationDialog::Activate over character select and creation (ConfirmationDialogBox):
	// category 0x1d is a message with OK, the rest ask Yes or No. It closes as No after timeout_ms
	// (0: never). A second one closes the first as No.
	void ShowConfirmation(int category, uint32_t timeout_ms, const std::string &text,
		std::function<void(bool)> on_close = nullptr);
	void CloseConfirmation(bool yes);
	bool ConfirmationEvent(const InputEvent &event); // a click on it; true if it took the event
	void ShowMessage(const std::string &text, std::function<void(bool)> on_close = nullptr);
	void ShowQuestion(const std::string &text, std::function<void(bool)> on_close);
	void CloseDialog(bool result);
	void DialogEvent(const InputEvent &event);

	void StartEvent(const InputEvent &event);
	// Ours: the start screen's OPTIONS (OptionsScreen), and its Save: the keys written to
	// Gnomebrew.ini, what can change now changed (LoadSettings, the login server, VSync, the
	// resolution, character select's models), and the question to start again for the rest.
	void OpenOptionsScreen();
	void ApplyOptions(const std::vector<OptionsScreen::Change> &changes);
	void LoadSettings(const IniFile &ini);
	void SetLoginServer(const std::string &value); // host:port, empty: none (CONNECT off)
	void MakeCharacterSelectView();                // character select's 3D room, loading from now
	void LoginEvent(const InputEvent &event);
	void ServerSelectEvent(const InputEvent &event);
	void CharacterSelectEvent(const InputEvent &event);
	void CharacterCreateEvent(const InputEvent &event);
	void ZoneEvent(const InputEvent &event);
	// CXWndManager's key repeat (HandleKeyboardMsg's LastKey, ProcessWindowTransitions @005a07d0):
	// the last key down (a modifier too) and when; a key other than Shift, Ctrl, Alt, right Alt or
	// Caps Lock going down starts it (state 0x14), any key coming up ends it. Each frame past
	// 250 ms the key goes again to whatever has the keys, Focused's HandleKeyboardMsg only (not
	// ProcessKeyDown), while its count (from 1) is under (elapsed - 250) / 50, 10 at most a frame:
	// the first at 350 ms, then every 50 ms. The host's own repeats are dropped in the zone, as
	// DirectInput has none. eqgame's edit box types a character from the scan code
	// (DIMapLookupChar); ours repeats the character the press typed.
	struct KeyRepeat
	{
		bool active = false;
		InputEvent key;
		uint32_t ch = 0;
		uint64_t down_ms = 0;
		bool stamp = false; // down_ms is the next frame's (the host's clock is only the frame's)
		bool awaiting_char = false; // the press's WM_CHAR comes next, if it types one
		int count = 1;
		bool shift = false, ctrl = false, alt = false; // GetKeyboardFlags' now
	};
	KeyRepeat m_key_repeat;
	bool m_repeating = false; // ZoneEvent's key is the repeat's: Focused's HandleKeyboardMsg only
	void TrackKeyRepeat(const InputEvent &event);
	void RepeatKeys(uint64_t now_ms);
	// ProcessKeyDown and ProcessKeyUp in the zone: a key's commands from the keymap, run or let go.
	void ZoneKey(const InputEvent &event);
	// CEverquest_ExecuteCmd: a command of the keymap's, its key down or let go; `typed` is the
	// character the key types (ConvertScanCodeToChar), which runs nothing while the chat has the keys.
	void ExecuteCmd(int cmd, bool down, int typed);
	// ExecuteCmd's local_14: not under /safelock's lock, knocked out or dead (StunnedState over 2), nor
	// without control of ourselves (stance 102).
	bool InControl() const;
	// /facepick (@004fffcb), ExecuteCmd 210: CFacePick::Activate (@0041a316) on our own Luclin model;
	// its clicks (WndNotification @0041a4b0), Deactivate (@0041a3e6: the camera's, the look stays as
	// it is) and OnProcessFrame (@0041a484).
	void ActivateFacePick();
	bool FacePickClick(const std::string &window, const std::string &control);
	void DeactivateFacePick();
	void FacePickFrame();
	void WearFacePick(); // what's picked onto our model
	uint32_t KeyWithModifiers(const InputEvent &event) const; // the scan code and Shift, Ctrl, Alt bits
	void SaveKeyBinding(int id, bool alternate, uint32_t key); // _writeKeyMapToIni
	void ResetKeyBindings(); // DeleteKeyBindingFromConfig for all
	// CDisplay_KeyMapUpdated: the selector, spell gem, group and Actions windows' buttons and pages
	// whose tooltips end in their command's key (CXWnd::SetKeyTooltip).
	void KeyMapUpdated();
	void SetKeyTooltip(const std::string &window, const std::string &control, int cmd);
	void SaveUserColor(int index, uint32_t rgb); // COptionsWnd::SaveColors
	void WriteUserColor(int index, uint32_t rgb); // only [TextColors] User_<index+1>_Red, _Green, _Blue
	// CEverQuest_procMouse's limits on a mouse look move: how far to turn (512ths) and pitch (degrees).
	void MouseLook(int moved_x, int moved_y, float &heading, float &degrees) const;
	MoveControls ZoneControls();
	void CameraControls(uint64_t now_ms); // ProcessControls' zoom and look keys
	bool ZoneCanMove() const; // in the zone, with no dialog up

	void SubmitLogin();
	void PlaySelected();
	void RebuildServerLists();
	void HandleSessionEvents(const std::vector<LoginSession::Event> &events);
	void HandleWorldEvents(const std::vector<WorldSession::Event> &events);
	void EnterCharacterSelect();
	void EnterCharacterCreate();
	void ReturnToCharacterSelect();
	void ShowCreatedCharacter(); // the creation's choices in the 3D scene
	void RefreshCharacterButtons();
	void SelectSlot(int slot);
	void EnterWorldSelected();
	// CCharacterSelect::SetButtonsEnabledState: the character, Explore, Enter World and Delete buttons.
	void SetButtonsEnabledState(bool enabled);
	void DeleteSelected(); // CCharacterSelect::DeleteCharacter (and CEverQuest_RemoveCharacterOptionFile)
	void EnterExplorationMode();
	void LeaveExplorationMode();
	void ExploreEvent(const InputEvent &event); // explore mode's keys and mouse
	// ExecuteCmd at character select: what works without a zone (InitGameUI hasn't run).
	void ExploreCommand(int cmd, bool down);
	std::string CharacterNameTag(int slot) const; // SetNameSpriteState's "%s [%d %s]\n%s"
	void LeaveWorld(); // close the world session and go back to the start screen
	// zoning: arriving through a zone line, which keeps the chat.
	void EnterZoneScreen(bool zoning = false);
	// CDisplay_DoTeleport for a zone line our feet stepped into (a "DRNTP..." region type).
	void HandleZoneLine(const std::string &type);
	// CDisplay_DoTeleport's part after the type's parsed: zone 255 an index (the y) into the teleport
	// table, false when it isn't there; then DoTeleportB here or MoveToZone.
	bool DoTeleport(uint32_t zone, float y, float x, float z, float heading, const std::string &what);
	void UnderTheWorld(); // CheckForUnderFloor's way back from under the zone's underworld
	std::string EqString(uint32_t id, const std::string &fallback) const; // eqstr_en.txt
	void HandleZoneEvents(const std::vector<ZoneSession::Event> &events);
	// The in-game SIDL windows, built once we're first in a zone (zoning keeps them), with the
	// character's layout from UI_<character>_<server>.ini and hot buttons and socials from
	// <character>_<server>.ini; each saved whenever it changes.
	// reload (CDisplay::ReloadUI's InitializeGameUserInterface): the windows built again from the
	// skin now loaded, keeping what the game holds outside them (the hot buttons, socials, friends,
	// abilities, the duel); use_ini false lays them out as the XML has them (DAT_0062a78c 0).
	void BuildZoneWindows(bool reload = false, bool use_ini = true);
	// The UI ini's [Main] UISkin (InitNewUI in the game: "Default" when it isn't there), written back.
	std::string LayoutSkin();
	// InitNewUI's skin: `name`'s files, or the default skin's when they don't load (the line why
	// added to `message`). False, keeping the skin we have, when not even those load.
	bool UseSkin(const std::string &name, std::string &message);
	void LoadSkin(); // the UI ini's, checked (IsAllValid)
	// The SIDL windows outside m_windows built again from the skin as they're next wanted.
	void ForgetSkinWindows();
	void HitsMode(const std::string &args); // /hitsmode (@00500373)
	void LoadSkin(const std::string &args); // /loadskin (@004f8655)
	void ReloadUI(bool use_ini);             // CDisplay::ReloadUI (@004a1465)
	void DeactivateMainUI();                 // CDisplay_DeactivateMainUI's windows down
	void ActivateMainUI();                   // CDisplay_ActivateMainUI's (zone-in, ReloadUI)
	void SaveUiLayout();
	void SaveCustom(); // CEverQuest_saveCustom: the hot buttons and the socials changed
	void SetChatFont(int font); // CChatWindow::SetChatFont, kept in the UI ini
	void SaveDebugSettings(); // the debug menu's, to Gnomebrew.ini's [Debug]
	void HandleWindowClicks();
	void DestroyHeld();            // the inventory's Destroy (CInventoryWnd_DestroyHeld)
	void DestroyHeldItemOrMoney(); // EQ_PC::DestroyHeldItemOrMoney
	uint64_t m_destroy_until_ms = 0; // the confirmation dialog asking about Destroy, until then (0: it isn't)
	// CConfirmationDialog::Activate in the game for a question whose answer goes to `answer`
	// (ProcessYes and ProcessNo): false, and nothing asked, when the dialog's up already.
	// `ok_only`: OK alone (category 0x1d). A timeout of 0 never runs out.
	bool AskInGame(const std::string &text, uint32_t timeout_ms, std::function<void(bool)> answer, bool ok_only = false);
	// CConfirmationDialog::Activate(0x1d, 0, text): OK alone, no timeout; a question up already
	// goes as No first (AskInGame's, Destroy's, the spellbook's, the loot window's and dropping's).
	void TellInGame(const std::string &text);
	void AnswerInGame(bool yes);
	struct InGameQuestion
	{
		bool open = false;
		uint64_t until_ms = 0;
		std::function<void(bool)> answer;
	};
	InGameQuestion m_question;
	// The options' General page settings eqgame keeps in eqOptions1.opt, in Gnomebrew.ini here.
	bool m_fast_item_destroy = false; // DAT_00798b1c, Fast Item Destroy ([Defaults] FastItemDestroy)
	bool m_guild_invites = true;      // DAT_00798adc, Receive Guild Invites ([Defaults] GuildInvites)
	bool m_dynamic_lights = true;     // DAT_007cf25c, /dynamiclights ([Defaults] ShowDynamicLights)
	bool m_show_spell_effects = true; // DAT_007cf290, /showspelleffects ([Defaults] ShowSpellEffects)
	Rect m_viewport; // __ScreenX, __ScreenY and their size, /viewport (w 0 with no file to read: all of it)
	bool m_viewport_set = false;
	bool m_show_grass = true;         // DAT_007cf268, /showgrass ([Defaults] ShowGrass)
	// The options' Mouse page: the sensitivity 1..8 (DAT_00798b0c, 4 by default), Invert Y Axis
	// (DAT_007985e8), Look Spring (DAT_00798b14) and Mouse Look (DAT_00798571).
	int m_mouse_sensitivity = 4;
	bool m_invert_mouse = false, m_look_spring = false, m_mouse_look = true;
	int m_mouse_speed = 0;            // DAT_0079858c, /mousespeed ([Defaults] MousePointerSpeedMod): times the cursor's movement
	bool m_inspect_others = true;     // DAT_007cf28c, /inspect ([Defaults] InspectOthers): the right button inspects a player
	int m_trade_with = 2;             // DAT_00798ad8, Allow trading with: 0 no one, 1 party members only, 2 everyone
	int m_sound_realism = 0;          // DAT_00798b04 ([Sound] SoundRealism, 0..20)
	int m_music_volume = 10, m_sound_volume = 10; // DAT_00798afc and b00 ([Sound] MusicVolume, SoundVolume)
	// The Display page's (eqOptions1.opt and eqclient.ini in eqgame; Gnomebrew.ini's [Defaults]
	// here, the windows' fades in the layout's [Main]).
	bool m_npc_name_sprites = true; // DAT_0063d6cc: m_npc_names, or /shownpcnames's until the next zone
	bool m_pc_names = true, m_npc_names = true; // __PCNames, DAT_00798af8: the name sprites over players', NPCs' heads
	bool m_level_of_detail = false;             // DAT_00798ae8 (s3dSetDynamicLOD: ZoneView::SetDynamicLod)
	int m_sky = 2;                              // DAT_00798ae0: 0 off, 1 one layer, 2 two (eqgame's 1; ours both)
	int m_particle_density = 3;                 // DAT_00798ae4: 0 off .. 3 high
	float m_spell_density = 1, m_spell_opacity = 1, m_spell_near_clip = 2; // _DAT_007f6f6c, 70, 74
	float m_gamma = 3;                          // _DAT_00798acc, 1..8 (t3dSetGammaLevel: only full screen; none)
	int m_clip_slider = 20;                     // DAT_00798b28, 0..20 (eqgame's 5; ours starts at the max)
	float m_clip_plane = 4;                     // _DAT_00799660: the slider * 0.2, at least 0.1
	float DisplayOption(OptionsWindow::Host::Display setting) const;          // SyncDisplayPage's values
	void SetDisplayOption(OptionsWindow::Host::Display setting, float value); // DisplayPageWndNotification
	void ApplyDisplayOptions(); // the zone view's sky, clip plane and spell particles, the clouds' density
	// ReadViewportSettingFromINI (@004ffdf5): the 3D view's rectangle from the UI ini's
	// [ViewPort<w>x<h>] X, Y, W and H, the whole window without them.
	void ReadViewport();
	void SetPCloudDensity(int level); // CDisplay::SetPCloudDensity (@004a9507): 0 off .. 3 high
	void SaveSetting(const char *section, const char *key, const std::string &value);
	int GeneralOption(OptionsWindow::Host::General setting) const;          // SyncGeneralPage's values
	void SetGeneralOption(OptionsWindow::Host::General setting, int value);
	int MouseOption(OptionsWindow::Host::Mouse setting) const;
	void SetMouseOption(OptionsWindow::Host::Mouse setting, int value); // GeneralPageWndNotification
	void SaveSetting(const char *section, const char *key, int value);      // into Gnomebrew.ini
	void DrawBuffTooltips(Canvas &canvas, int mouse_x, int mouse_y); // Alt held over the buff window
	bool BuffSpellInfo(const std::string &control, const std::string &window); // a buff's spell shown; false: not a buff
	void ActionsClick(const std::string &control); // an Actions window button, clicked or on a hot button
	// What a hot button's DoHotButton (or click) returned, done: its refusal said, an item's slot
	// right clicked, a pet window, gem or book button, or Actions window button clicked. False for none.
	bool HotButtonAction(const WindowButton &action);
	// CInvSlot::HandleRButtonUp on an inventory slot's item (a bag, a note, food, a click effect).
	void ItemSlotRightClick(int slot, bool shift, bool ctrl, bool alt);
	// CEverQuest::RightClickedOnPlayer: a corpse's loot, a banker's bank, a merchant's shop, or else
	// /consider (of our target); then the inspect (InspectClicked).
	void RightClickedOnPlayer(uint16_t spawn);
	// RightClickedOnPlayer's CEverQuest_doInspect, when nothing's on the cursor, /inspect is on and
	// our deity isn't 20000.
	void InspectClicked(uint16_t spawn);
	bool IsOkToTransact() const; // CEverQuest_IsOkToTransact: no window that deals with someone up
	void FaceSpawn(uint16_t id); // EQPlayer::FacePlayer
	void FacePoint(float x, float y); // our heading get_bearing's to (x, y), server coordinates
	void WorldClick(int x, int y); // CEverQuest_LMouseUp on the world (window pixels)
	// CEverQuest::LeftClickedOnPlayer (@0053271e): our target, but for an untargetable body type;
	// what's on the cursor goes to them (DropItemOrMoneyOnPlayer).
	void LeftClickedOnPlayer(uint16_t spawn);
	// CEverQuest_ClickedSwitch (@00547034): the door or switch under (x, y). False with none there.
	bool ClickedSwitch(int x, int y);
	void UseCenterScreen(); // ExecuteCmd 14
	void AddZoneLog(const std::string &text, uint32_t color); // a line of chat in this color
	void ChatOut(const std::string &text, int type, bool log = true); // in a chat color type (ChatType); log: eqlog it too
	void EqLog(const std::string &text);                      // eqlog: a chat line to the log, while /log is on
	// TurnCharacterNameSpritesOn / TurnNPCNameSpritesOn: the names over the heads of the spawns
	// drawn last frame (and ours), for the zone view's next Render to draw.
	void BuildNameSprites(uint64_t now_ms);
	// HandleContextMenuAction's picks of the window menu that open a window: Tint Color the color
	// picker with the window's BGTint, Normal and Faded Level the quantity window from 0 to 100 at
	// the alpha now (x 100 / 255), its answer back as x 255 / 100 (HandleContextMenuEvent's 0x1e and
	// 0x1d).
	void WindowMenuPicks();
	// A line of a name sprite: its text's coverage as a texture, made once and kept while in use.
	ZoneView::NameLine NameLineTexture(const std::string &text, uint64_t now_ms);
	struct NameTexture
	{
		std::unique_ptr<render::Texture> texture;
		ZoneView::NameLine line;
		uint64_t used_ms = 0;
	};
	std::map<std::string, NameTexture> m_name_textures;
	// One name sprite (eqgfx's renderNameTag) sitting on the point x, y, `depth` in front of the
	// camera; a '\n' starts its second line.
	// CEverQuest_Camp: sitting and in control of ourselves, start the 30 second camp; while one
	// runs, call it off.
	void StartCamp();
	// CEverquest_InterpretCmd (chat_commands.cpp): a line typed into the chat window.
	// `direct`: what eqgame calls the command's handler for itself (the Hail key's _hail, a tap's
	// _say and send_social), past InterpretCmd's interface lock.
	void InterpretCommand(const std::string &line, bool direct = false);
	// allowslashcommand (@004f3cbb), what the commands and keys that call it ask first; false once
	// it's said why not.
	bool AllowSlashCommand();
	// CEverQuest_Consider and PrintConsiderAssessment (@0052d0e6): the zone's answer to /consider.
	void PrintConsider(const ZoneConsider &consider);
	// Our target, and the zone told (OP_TargetMouse, or OP_TargetCommand for /target).
	void SetTarget(uint16_t id, bool command = false);
	// CDisplay::GetNearestPlayerInView: the nearest NPC (or player) in the view no more than
	// `range` from the camera, with nothing of the zone's between; 0 for none.
	uint16_t NearestInView(float range, bool npc) const;
	// ExecuteCmd 28 and 29: Target nearest PC, Target nearest NPC.
	void TargetNearest(bool npc);
	// Ours, as Zeal's CycleTarget::get_next_ent: the NPCs in view within 250 of us we can see,
	// nearest first, the next of them each press (the nearest again after 3 seconds).
	void CycleNearestTarget();
	// ExecuteCmd 63, Toggle last two targets: from ourselves back to the target we left, or from
	// any other target (or none) to ourselves, while the chat line isn't open.
	void ToggleTarget();
	// AddNameToTellList (@004f847d): a name to the front, once.
	void AddNameToTellList(const std::string &name);
	// The chat server (chat_server.cpp), CEverQuest's ChatService (+0x288, a ChannelServerApi):
	// ChatServerConnect (@00524cae) with OP_SetChatServer's fields: a new connection unless the one
	// we have is to the same host and port and logged in (the player and key aren't compared).
	void ChatServerConnect(const std::string &host, int port, const std::string &player, const std::string &key);
	// @00524e0e (mislabeled CChatManager::Deactivate): the connection closed and forgotten, as
	// DoCharacterSelection starts and CEverQuest goes.
	void ChatServerDisconnect();
	void ChatServerGiveTime(); // DoMainLoop's, each frame in the game (@00524885)
	void ChatServerMessage(const std::string &text); // @00524de9: SendMessageA, then GiveTime
	void CshOnMessage(const ChatService::Event &event); // @00524b2c
	// ChatServerNotificationAdd (@0052498e) and Flush (@00524a34): who joined or left which channels,
	// gathered into one line per person (11 channels at most), printed a second after the last.
	void ChatServerNotificationAdd(bool joined, const std::string &name, const std::string &channel, int index);
	void ChatServerNotificationFlush();
	void DoChat(const std::string &args); // do_chat (@004f6439): ';' in front, DoPercentConvert, sent
	// ExecuteCmd 60 and 61, Cycle reply forward and back (the new UI's branch): while the chat
	// line is open and starts with /tell or /rtarget, the next (or the last) name of the tell list
	// after it (CycleNamesInTellList @004f8531).
	void CycleReply(bool back);
	// ExecuteCmd's keys that open the chat line with something in it (Send tell, Reply, Send tell
	// to target, Command mode say and emote), while it isn't open (__InChatMode).
	void OpenChatLine(const std::string &text);
	// DoPercentConvert (@00538110): %t, %m, %s, %o, %p and %r in a line of chat, at its start or
	// after a space or an apostrophe, become the target's name, our pet's, the target's he, him,
	// his and its race. print_chat_dsp_chat runs it on every line printed, SendNewText,
	// CEverQuest::Emote and send_social on what they send.
	std::string PercentConvert(const std::string &text) const;
	// EQPlayer::NotOnSameDeity (@005097d2) of us and a player, on the deity team servers: we're on a
	// team (EQPlayer_WhatDeityAlliance) and they're not a GM on it.
	bool NotOnSameDeity(const ZoneSpawn &spawn) const;
	// CEverQuest::Who (@0052f614, chat_commands.cpp): /who's filters; the zone's players listed
	// here, or "all" asks the world (OP_WhoAllRequest), whose answer msg_who_response prints.
	void Who(const std::string &args);
	// /lfg (@004f9518): `ours` from the command (and on joining a group), else the zone's re-send.
	void Lfg(bool ours, const std::string &word);
	// /follow (@004fc259): auto-follow our target, a member of our group; FollowPlayerAI
	// (@00507b08), each frame we have control, turns us toward them and runs, walks or stops us by
	// the distance; TurnOffAutoFollow (@00507e0a) ends it.
	void Follow();
	// Archery and throwing (ranged_attack.cpp): EQPlayer::ModifyAttackSpeed (with a bow, a quiver's
	// haste), a slot's weapon delay as DoPassageOfTime takes it, DoPassageOfTime's readying of the
	// Range button, the button (CombatPageWndNotification), DoAttack(11), HandleAmmo and DoMissileHit.
	uint32_t ModifyAttackSpeed(uint32_t delay, bool bow) const;
	uint32_t WeaponDelay(int16_t slot) const;
	void RangedPassageOfTime(uint64_t now_ms);
	void RangeAttackButton();
	void RangedAttack(uint16_t target);
	int HandleAmmo();
	void DoMissileHit(uint16_t target, const ZoneItem &item);
	void AimAtTarget(const ZoneSpawn &them);
	// EQPlayer::AllowedToAttack (pvp_rules.h) between two spawns here, with the server's ruleset and
	// our duel; `spell` null for a swing or shot.
	pvp::Fighter FighterOf(const ZoneSpawn &spawn) const;
	bool AllowedToAttack(const ZoneSpawn &attacker, const ZoneSpawn &target, const SpellInfo *spell) const;
	// AllowedToAttack(caster, us, spell), as HitBySpell asks it.
	bool SpellAllowedToAttack(uint16_t caster, int spell) const;
	// Melee (melee_attack.cpp): ProcessControls' swings of each hand while auto attack's on,
	// DoAttack(13 / 14), what DoAttack does first for any attack (invisibility and hiding end) and
	// the fatigue of a swing or shot, and DoPassageOfTime's readying of the secondary hand (by the
	// primary's delay, `primary_delay`, when it holds no weapon).
	void MeleeControls();
	void AutoAbilities(); // ours: auto_abilities.cpp
	void MeleeAttack(int16_t hand, uint16_t target);
	void AttackBegins();
	void AttackFatigue(const ZoneItem *weapon);
	void MeleePassageOfTime(uint32_t primary_delay);
	int Rand(); // RandNbr
	// CInvSlot_DoDrinkEatPoison (@004223ca): the right button on a common item (frontend.cpp).
	void DoDrinkEatPoison(const ZoneItem &item, int16_t slot);
	// EQ_Character::ProcessHungerandThirst and AutoEat: eating and drinking for us when low.
	void HungerAndThirst(uint64_t now_ms);
	// EQ_Character::StunMe (@004c0001), from OP_Stun; and DoPassageOfTime's end of it.
	void StunMe(int32_t duration_ms);
	void StunPassageOfTime(uint64_t now_ms);
	void DrunkPassageOfTime(uint64_t now_ms);
	// DoPassageOfTime's camp: called off once we aren't sitting, and the seconds left told.
	void CampPassageOfTime();
	// CEverQues_ApplyPoison (@00545c08): sitting down to apply a poison (its item number), and
	// DoPassageOfTime's wait for it (10 s, Poison Mastery's ranks 7.5, 5 and 2.5) before
	// OP_ApplyPoison goes with the slot it's found in.
	void ApplyPoison(uint16_t item_id);
	void PoisonPassageOfTime(uint64_t now_ms);
	// The boats (vehicle.h). DoPassageOfTime, once a second: the boat under us is the profile's boat,
	// and OP_BoardBoat goes as we get on; two seconds off one clears it, and OP_LeaveBoat goes.
	// ProcessControls: off the boat we steer, we let go of its helm.
	void VehiclePassageOfTime(uint64_t now_ms);
	// CEverQuest::DoMainLoop zoning in with the profile's boat: onto it (ZoneView::PutOnVehicle), or
	// if it isn't here, IFoundMyVehicle's MSG_LOCATE_VEHICLE and, unanswered after 60 s, the safe point.
	void FindMyVehicle();
	// CEverQuest_StripShipName and EQPlayer_get_player_partial_name: the spawn the profile's boat
	// `boat` names; 0 none.
	uint16_t VehicleSpawn(const std::string &boat) const;
	// EQPlayer::do_change_form after an OP_Illusion: `packet` (an IllusionObject's) applied first.
	void ChangeForm(uint16_t id, const std::vector<uint8_t> &packet);
	// OP_RequestClientZoneChange: CDisplay::DoTeleportB (in this zone, or MoveToZone to another).
	void DoTeleportB(const ZoneTeleport &to);
	int m_boat_off_ticks = 0;    // DAT_0063db20: seconds off a boat (kept from zone to zone, as eqgame's)
	bool m_boarded = false;      // DAT_0063db2c: OP_BoardBoat sent and not OP_LeaveBoat
	uint64_t m_boat_tick_ms = 0; // ActorInfo's LastTick, for the above
	uint64_t m_locate_vehicle_until_ms = 0; // IFoundMyVehicle waiting; 0 not
	// DoAttack's own check (@0050a0f8): stunned, "You can't attack while stunned!" (125); true when
	// that stops the attack.
	// EQPlayer::DoAttack's refusals before anything else: stunned (StunnedState 1, "You can't attack
	// while stunned!"), and silently frozen (2), knocked out (3), dead (4), the profile's +0xd00 or made
	// harmless by a GM.
	bool AttackRefused();
	// CEverQuest::MoveToZone_2's checks before asking the zone (OP_ZoneChange); false when it isn't
	// asked.
	bool MoveToZone(uint32_t zone, int32_t reason);
	// MoveToZone_2 when the zone (or the Paineel check) turns it down: `why` is IsZoneAvailable's.
	void ZoneRefused(int32_t why);
	void ProcessFatigue();
	bool AttackHeld() const
	{
		return m_frozen || m_knocked_out || m_dead || m_zone.Profile().attack_block != 0 || m_zone.Harmless();
	}
	bool AutoEat(bool food);
	// EQ_Note::SendTextRequestMsg (@004ce45d): the right button on a book or note closes its window,
	// and asks for its text unless it was this one's (CNoteWnd::CheckNote, CBookWnd::CheckBook); the
	// answer (OP_ReadBook) fills it (CNoteWnd::SetNote, CBookWnd::SetBook, Activate).
	void ReadNote(const ZoneItem &item, int16_t slot);
	void BookText(int type, const std::string &text);
	std::string m_note_shown;   // CNoteWnd+0x544: the item whose note is up (ours: its slot and name)
	std::string m_note_title;   // its name (+0x144)
	void FollowPlayerAI();
	void TurnOffAutoFollow(bool say = true);
	void WhoAnswer(const ZoneWho &who);
	// CDisplay_IsInvisible to us (we don't know whether we see invisible: we don't).
	bool InvisibleToMe(const ZoneSpawn &spawn) const;
	// HitBySpell's and RemovePCAffectex's effects of a spell landing on us or a buff fading
	// (Buffs::effects).
	void BuffEffect(const SpellInfo &spell, int slot, int level, bool landed);
	// EQ_Character::HandleSpecialPCAffects(1) from EQPlayer::EQPlayer: the zone-only buffs gone, the
	// lens of what's left.
	void HandleSpecialPCAffects();
	// CDisplay::SetViewActorByName: the camera from a spawn's eyes (Bind Sight), ours with our id.
	void SetViewActorByName(uint16_t id);
	void EyeOfZommTick(); // ProcessAffects' SPA 67: our eye is pinstCharSpawn and the view
	void SetBlind(bool blind); // ActorInfo+0x18d: SPA 20 and 34
	void SwitchTouched(uint64_t now_ms); // MovePlayer's TouchingSwitch
	// HitBySpell's moves and bind for a spell with no duration landing on us (SPA 25, 26, 42; 83,
	// 88 and 145).
	void SpellBind(uint16_t caster);
	static bool InSpecialBindSpot(uint32_t zone, float x, float y, float z);
	void SpellGate();
	void SpellShadowStep(int value);
	void SpellTeleport(const SpellInfo &spell, int spa, uint16_t caster);
	void LocateCorpse(); // EQ_Character::eqspa_locate_corpse
	// HitBySpell's other no-duration branches (@004c8492), on us.
	void SpellSense(int spa);             // 52..54: FindClosest's undead, summoned or animal, faced
	void SpellSenseTraps();               // 51: the first trap switch, faced
	void SpellDetectMagic();              // 38: the cursor item magical or not
	void SpellIdentify();                 // 61: the cursor item's lore (and a book's language)
	void SpellItemStats();                // 62: the cursor item's stats
	void SpellPreserveCorpse();           // 72: MSG_PRESERVE_CORPSE of our corpse target
	void SpellRezzRequest(const SpellInfo &spell, int value); // 81: OP_RezzRequest of our corpse target
	// EQ_Character::FindClosest(this, 1, a, b, c) (@004bfb72): the nearest NPC (by 3D distance, under
	// 10000) of TargetType a, b or c (-1 none) that has no rider, isn't our pet nor a player's.
	uint16_t FindClosest(int a, int b, int c) const;
	// CDisplay::RealRender_World's DeathTimer: lying dead, 2 seconds on "Returning to home point,
	// please wait...", and the frame after it, back to our bind point (MoveToZone).
	void UpdateDeath(uint64_t now_ms);
	// Death, corpses and resurrection (death.cpp):
	// ActorInfo's DeathTimer on us: lying dead and not yet gone home (EQ_3DView_MouseUp refuses then).
	bool DeathTimerRunning() const;
	// CEverQuest::ReportDeath of us: CEverQuest_ReportDeath_ClearOutRentables (StunnedState 4, the
	// overhead view, our temporary items gone), the loot window closed (DoorLoading_), then IDied.
	void IDied();
	// CEverQuest::ReportDeath (@00528e16) of a Died event, the zone's or our own.
	void ReportDeath(const ZoneSession::Event &event);
	// EQ_Character::SendDeathMessage (@004bfcfc): not dead already (StunnedState 4), StunnedState 4,
	// OP_Death to the zone and ReportDeath here.
	void SendDeathMessage(uint16_t killer, int16_t spell, uint8_t skill, int32_t damage);
	// ClearOutRentables (@004ef891): the items we carry (the cursor, worn, general and what's in
	// their bags) that are temporary (NoRent 0) go; a temporary bag with what's in it.
	void ClearOutRentables();
	// DoPassageOfTime for us alive: at 0 HP or under, EQPlayer::KnockedOut (lying down, StunnedState
	// 3, the overhead view, "You have been knocked unconscious!"); over 0 again, GetConscious; under
	// -10 (under 1 for deity 20000) with no DeathTimer, SendDeathMessage.
	void KnockoutPassageOfTime();
	// DoPassageOfTime's 6 s tick of our HP (on Buffs' tick, before ProcessAffects): heals over
	// time (SPA 100, with the worn items'), damage over time (SPA 0, the worn items' capped at 30 or
	// level - 30; a player's DoT on a player at 70%, 75% our own, and that player kept as the
	// killer; a mez broken), then while hurt the regen: 1, 2 sitting, none starving or parched, the
	// expansions' +1 at 51, 56, 60, 61, 63 and 65, a troll's, Iksar's or Froglok's +1 at 51 and 56
	// then doubled, Innate Regeneration (AA 225), Natural Healing (29) and Body and Mind
	// Rejuvenation (119, +1 with 29); knocked out under -5 HP or with none, -1 and "You are bleeding
	// to death!" (12685); sitting a minute past level 19, +1 (+2 past 49), twice for those races;
	// and coming to (GetConscious). Returns the DoT's player when we were up as it started, else 0.
	uint16_t HitPointsTick();
	void AddHp(int32_t delta); // EQ_Character::ModifyCurHP: no higher than our maximum
	// EQ_Character::DoMeditation (@004c3def): the 6 s tick's mana, after the HP's.
	void DoMeditation();
	bool IsCharacterMeditating() const; // EQ_Character::IsCharacterMeditating: still on a horse, not attacking
	void GetConscious();       // EQPlayer::GetConscious
	// CDisplay::SetGenericEnvironment_StunRelated (@004c0102, on the character): the listener's own
	// room again, StunnedState 0 and the stun timer gone, "You are no longer stunned." (12480). A
	// mez (SPA 31) going runs it (RemovePCAffectex), and ApplyDamage and the HP tick that break one
	// run it again after.
	void StunRelated();
	// msg_resurrect (@004e1f5f): the zone's question, ours only, in the confirmation dialog
	// (category 2) for an hour unless it's already up; the answer goes back as OP_RezzAnswer.
	void AskResurrect(const std::vector<uint8_t> &request);
	// msg_resurrect_complete (@004e212b): the buffs gone, under 100% no mana, a third of our HP and
	// the resurrection's sickness in slot 0 (else all of both), then to the corpse (in this zone, or
	// MoveToZone with reason 9); or "Resurrect failed, unable to find corpse."
	void ResurrectComplete(const std::vector<uint8_t> &packet);
	// msg_sacrifice (@004e1afe) and msg_translocate (@004e1c3e): their questions (categories 0x14
	// and 0x19), each a No at once with the dialog up; a translocation's complete 1 moves us.
	void AskSacrifice(uint16_t caster, uint32_t target);
	// HandleWorldMessage's 0x41cf (the Book of Discord's): to be PvP or not (category 1), 20 s.
	void AskPvp();
	void AskTranslocate(const std::vector<uint8_t> &packet);
	void Translocated(const std::vector<uint8_t> &packet);
	// HandleWorldMessage's 0x406c (OP_GMKill) naming us: "%1 HAS BEEN STRUCK DOWN BY THE GODS.",
	// wave 0x8f, our HP -10000 and the DeathTimer back to 0.
	void StruckDown(const std::string &name);
	// /corpse (@004f5eeb): our target if it's a corpse, else the last of our own corpses here, asked
	// to be dragged to us (OP_GMSummon).
	void SummonCorpse();
	// A GM's commands (gm_commands.cpp), by their name in the table ("/goto"), and what the zone
	// answers or does to a GM (HandleWorldMessage's cases, by opcode).
	void GmCommand(const std::string &command, const std::string &args);
	void GmPacket(uint16_t opcode, const std::vector<uint8_t> &data);
	void GmHeight(const std::string &typed);    // /height, and /becomenpc's
	void GmBecomeNpc(const std::string &typed);
	void SendGmNamed(uint16_t opcode, const std::string &name); // /kick, /kill and /delcorpse's packet
	void SendApproval(bool off);
	void GmZoneAnswered(int32_t result);        // /zone's answer, or -5 for none
	void GmPassageOfTime();                     // /zone's minute
	void GmMoved(const std::vector<uint8_t> &data, int32_t reason); // 0x406e's and 0x40c5's place
	const ZoneSpawn *SpawnById(uint16_t id) const;         // us too; null when it isn't here
	uint16_t SpawnNamed(const std::string &name) const;    // EQPlayer_get_player; 0 for none
	// /anonymous of a player (a GM's /hideme goes by its target).
	void GoAnonymous(uint16_t id, const std::string &word);
	// /hidecorpses (@004fb5eb): ALL, ALLBUTGROUP, else all shown again; our own never hidden, and
	// the corpses there at the time only.
	void HideCorpses(const std::string &how);
	// EQPlayer::ChangeStance for us (100 standing, 110 sitting): the zone told, our model, and the
	// spellbook closing as we get up (DeacSpellScreen).
	void ChangeStance(uint8_t stance);
	// CastRay (@004f20db) as CastSpell and CanIHit call it, from us (1 higher for our race 8, 11 or 12)
	// to a spawn's center.
	bool CanSee(uint16_t spawn) const;
	// do_say's and do_hail's CastRay, from us to our target: each end 1 higher for races 8, 11 and 12.
	bool SeesTarget() const;
	void Sit(); // CEverQuest_Sit: /sit and the Actions window's Sit and Stand
	// _EverQuestinfo_SetAutoAttack: on or off, the combat music with it (when /combatmusic is on).
	// DoPassageOfTime tells the zone once it's changed.
	void SetAutoAttack(bool on);
	// ExecuteCmd 8 (the Autoattack key, the Actions window's Attack button, /attack with nothing
	// after it): on or off standing, and said; not with the book open or a merchant or bank up.
	void ToggleAutoAttack();
	void AutoAttackOff(uint32_t said); // off with eqstr `said` (1466, 12371), if it was on
	// The hit, miss or death a Combat report tells: its lines, sounds, the victim's animation, our
	// new target, and what it does to us.
	void ApplyCombat(const Combat::Report &report);
	// The rest of msg_successful_hit and ReportSuccessfulHit for a spell's OP_Damage (SpellCasting
	// tells it): someone's detrimental spell on us makes them our target, its damage the victim's
	// get-hit sound and our standing up, and our hit points.
	void SpellDamaged(const ZoneCast &cast);
	std::vector<uint16_t> GroupSpawns() const; // pinstGroup: our group's spawns in the zone
	// A /filter switch changed: the zone's told (CEverQuest_send_update_filters) and they're kept
	// (saveOptions).
	void FiltersChanged();
	// EQPlayer::CanIHitTarget (@00509e09) from us: not invulnerable, a target that isn't us,
	// AllowedToAttack, in sight (CastRay), within get_melee_range plus `extra` and in front of us;
	// says why not, unless `quiet`.
	bool CanIHitTarget(uint16_t id, float extra = 0, bool quiet = false);
	bool AllowedToAttack(const ZoneSpawn &target) const; // EQPlayer::AllowedToAttack (@0050996a), melee
	float MeleeRange(uint16_t id) const;  // get_melee_range (@004f3898) between us and a spawn
	float GroundDistance(uint16_t id) const; // CDisplay::PlayerDistance(us, spawn, 0): across the ground

	// EqSoundManager::GiveTime's callers (character select and the world display): the listener and
	// the emitters' surroundings from the zone, then the sound's frame.
	void SoundFrame(uint64_t now_ms);
	void WeatherFrame(uint64_t now_ms);

	void RenderStart(Canvas &canvas);
	void RenderLogin(Canvas &canvas, uint64_t now_ms);
	void RenderServerSelect(Canvas &canvas);
	void RenderCharacterSelect(Canvas &canvas, uint64_t now_ms);
	void RenderCharacterCreate(Canvas &canvas, uint64_t now_ms);
	void RenderScene(Canvas &canvas, uint64_t now_ms); // the 3D character select scene, or black
	void RenderZone(Canvas &canvas, uint64_t now_ms);
	void RenderDialog(Canvas &canvas);
	Rect DialogArea() const; // the 640x480 area the dialog is laid out in, centered on the screen

	ButtonArt Art(int style);
	void Log(const std::string &line);
	std::unique_ptr<render::Renderer> MakeRenderer() const { return m_ui.make_renderer ? m_ui.make_renderer() : nullptr; }

	FrontEndArt &m_art;
	const EqText &m_strings;
	TextRenderer &m_text;
	double m_present_ms = 0, m_upload_ms = 0, m_update_ms = 0;
	RetainedUi m_retained_ui;            // the zone's 2D drawing, kept on a GPU host's canvas
	bool m_screen_fills_window = false;  // this frame's ScreenArea is the whole canvas
	bool m_cursor_drawn = false;         // RenderZone drew the cursor (and what's on it) this frame
	FrontEndConfig m_config;

	Screen m_screen = Screen::Start;
	Dialog m_dialog;
	bool m_quit = false;
	bool m_cursor_visible = true;
	int m_mouse_x = 0, m_mouse_y = 0; // window pixels
	int m_game_width = Width, m_game_height = Height;

	// start screen
	std::vector<Button> m_start_buttons; // CONNECT, SINGLE PLAYER (eqmain: ACCOUNT), CREDITS, OPTIONS, EXIT
	SetupPanel m_setup; // ours: beside the start screen
	OptionsScreen m_options_screen; // ours: the start screen's OPTIONS
	void UpdateStartButtons(); // CONNECT on with a login server, SINGLE PLAYER with the launcher

	// Ours: SINGLE PLAYER's way in. Asked (the launcher's plan, OK or CANCEL), then the launcher at
	// work behind a dialog that follows it, then which character to play (each has an account of its
	// own, so any of the others can be a bot beside it), then our own login to its account (twice the
	// first time: the login server makes the account on the first try and turns it down), then its
	// world picked from the server list as soon as it's up, and on to character select as PLAY does,
	// with one slot: that character, or the one to make it in.
	struct SinglePlayerFlow
	{
		enum class Step { None, Working, LoggingIn, ServerList };
		Step step = Step::None;
		SinglePlayerHooks::Login login;
		bool asking = false;        // the question's up: its list and plan follow the launcher's catalog
		uint64_t revision = 0;      // the catalog's, last shown
		std::vector<std::string> tags; // the list's rows' releases
		std::string shown;          // the release the plan was last shown for
		bool picking = false;       // the characters' question is up: its list follows the launcher's
		uint64_t characters_revision = 0;
		SinglePlayerHooks::Characters characters; // as last shown
		std::string picked;         // the row picked: a character's name, "" a new one
		bool picked_any = false;    // the player's picked one (else the account last played's)
		std::string playing;        // the character picked to play, "" a new one: character select's slot
		int retries = 0;
		uint64_t retry_at_ms = 0;
		uint64_t list_since_ms = 0;
	} m_sp;
	NoticePanel m_sp_notice; // its messages, larger than eqmain's dialog holds
	void StartSinglePlayer();
	void UpdateSinglePlayerQuestion(); // the question's list and plan, when the catalog changed
	void AskSinglePlayerCharacter();   // once the server's up
	void UpdateSinglePlayerCharacters(bool force = false); // the list, when the launcher's changed
	void PlaySinglePlayerCharacter();
	int SinglePlayerSlot() const;      // character select's one slot in SINGLE PLAYER: the character in it, or -1
	void ShowSinglePlayerProgress(const std::string &text);
	void ShowSinglePlayerMessage(const std::string &text);
	void SinglePlayerLogin();
	void SinglePlayerFrame();
	bool SinglePlayerPick(); // true once its world's picked (or given up on)

	// login screen
	Button m_connect, m_cancel, m_help;
	InputField m_user, m_password;
	std::string m_login_status;
	bool m_logging_in = false;

	// server select
	Button m_exit, m_news, m_play;
	BannerTicker m_banner;
	ScrollList m_names, m_statuses;
	Scrollbar m_scrollbar;
	CheckBox m_sort_name, m_sort_population;
	int m_sort_mode = 0;
	std::vector<WorldListing> m_worlds; // sorted as displayed
	std::string m_selected_name;
	std::string m_overlay_message;
	bool m_submitting = false;
	uint64_t m_last_list_request_ms = 0;

	// character select
	GameData m_ui;
	// The skin the UI's built from (m_ui.definitions and m_ui.textures, the host's until UseSkin
	// loads another, ours then), and /loadskin's reload waiting for DoPassageOfTime (DAT_008092d9,
	// with DAT_008092da its Use INI). m_ui_message: the line CDisplay_ActivateMainUI puts in the
	// chat (DAT_0063b3c4).
	std::unique_ptr<SidlSkin> m_skin; // before the windows built from it, so it goes after them
	std::unique_ptr<SidlSkin> m_retired_skin; // the one before, until the zone windows are built again
	std::string m_skin_name;
	bool m_reload_ui = false, m_reload_ini = false;
	std::string m_ui_message;
	SidlWindow m_charselect;
	SidlWindow m_explore_window; // ExploreModeWindow (CExploreModeWnd)
	bool m_exploring = false;
	bool m_buttons_enabled = true; // SetButtonsEnabledState's
	struct Confirmation
	{
		SidlWindow window;
		bool built = false, open = false;
		int category = 0;
		uint64_t until_ms = 0; // 0: no timeout
		std::function<void(bool)> on_close;
	};
	Confirmation m_confirm;
	int m_selected_slot = -1;
	bool m_entering_world = false;
	std::unique_ptr<CharacterSelectView> m_charselect_view;
	bool m_scene_error_logged = false;
	std::unique_ptr<CharSelectAnimWindow> m_anim_window; // CharSelectAnimWindow; null when it's off
	uint32_t m_anim_serial = 0;                          // the model its list was filled for, + 1

	// character creation
	CreationRules m_rules;
	std::unique_ptr<CharacterCreation> m_creation;
	bool m_creating = false; // waiting for the world server's answer

	// zone: the 3D view with the SIDL windows and the debug menu over it
	ChatManager m_chats;
	ChatColors m_chat_colors;
	TextEntry m_text_entry; // CTextEntryWnd (Rename Window's)
	// CChatManager::InitContextMenu's menus, in the window manager's (-1 until built): the chat
	// window's own, and the ones UpdateContextMenus fills as it opens.
	struct ChatMenus
	{
		int root = -1, filters = -1, melee = -1, spells = -1, channel = -1, language = -1, reply = -1, friends = -1,
		    raid = -1, chat_filter = -1, chat_channel = -1, hit_modes = -1;
		std::array<int, 6> hit_mode{-1, -1, -1, -1, -1, -1}; // Hit Modes' six (+0x17c, +0x184.. +0x1a4)
	} m_chat_menus;
	void BuildChatMenus();
	// CPlayerWnd::CreateLocalMenu (@0042ef32) and CGroupWnd::CreateLocalMenu (@0041f30d): "Window"
	// (6643, the window menu), a separator and a checked "Pet Display" (3126, id 0x32), the window's
	// own menu. Their constructors start Pet Display on.
	void BuildPetMenus();
	void UpdatePetMenus();
	bool PetMenuPick(const WindowManager::MenuPick &pick); // their WndNotification's 0x13 of 0x32
	void StorePetbars(IniFile &ini) const;                // their StoreIniInfo's Petbars
	int m_pet_menus[2] = {-1, -1};                         // the player window's, the group window's
	void UpdateChatMenus(const std::string &screen); // UpdateContextMenus and UpdateTellMenus
	void ChatMenuPick(const WindowManager::MenuPick &pick); // CChatWindow::WndNotification's 0x13
	void CheckChatWindows(); // each frame: a closed chat window freed, the active one followed
	ChatWindow &ActiveChat() { return *m_chats.Active().chat; }
	void OpenChat(const std::string &text = ""); // the active window shown, its input open
	void SendChatLine(int window, const std::string &line); // CChatWindow::WndNotification's Enter
	void SetChatDefaults(); // SetDefaultGameValues' DefaultChannel, DefaultChannelTell, DefaultLanguage
	void BuildChats(const IniFile *layout); // CChatManager's constructor, from the UI ini (null: none)
	ChatManager::Defaults m_chat_defaults;
	GameValues m_game_values;
	// __LastTell: who sent us tells, the newest first, 50 at most (AddNameToTellList); /reply goes
	// to the first, Cycle reply steps through them (CycleNamesInTellList's DAT_007cf0dc).
	std::vector<std::string> m_tell_list;
	// The chat server (chat_server.cpp): the connection, ChatServerName and its port (+0x84), and
	// bJoinedChannel (ChannelAutoJoin's /join sent once logged in).
	std::unique_ptr<ChatService> m_chat_service;
	std::string m_chat_server_name;
	int m_chat_server_port = 0;
	bool m_chat_joined = false;
	// ChatServerNotificationAdd's lines: joined (+0x298), who (+0x299), each channel's name and number
	// (+0x399, +0x57c; +0x5a4 how many), when the last came (+0x290).
	struct ChatNotice
	{
		bool joined = false;
		std::string name;
		std::vector<std::pair<std::string, int>> channels;
		uint64_t ms = 0;
	};
	ChatNotice m_chat_notice;
	// DAT_0079859c: the name after /channel tell or chat, and the one a chat window's typing goes to
	// (CChatWindow::WndNotification copies its tell target, or the name of its chat channel, here).
	std::string m_channel_target;
	// The chat window whose default channel and language what's typed goes by (DAT_00798598,
	// DAT_0079859a: the main window's but while a window's Enter interprets its line).
	int m_chat_sender = 0;
	int m_tell_index = 0;
	// A key that opened the chat line (OpenChatLine): its own character, which Windows sends after
	// the key, isn't typed into it (eqgame's DirectInput key reaches the edit box before the
	// command opens it).
	bool m_chat_opened_by_key = false;
	uint16_t m_toggle_target = 0; // Toggle last two targets' (DAT_00799788): the target we left for ourselves
	std::string m_time_of_day;
	std::string m_afk_message;                    // /afk's text (DAT_007cf0e0), what tells are answered with
	void AnswerTellAfk(const std::string &sender, const std::string &text); // msg_new_text's AFK reply
	std::time_t m_started_at = std::time(nullptr); // WinMain's, for /played's session time
	std::unique_ptr<ZoneView> m_zone_view;
	// InitWorld's global models, loaded by the first zone after the world's entered and kept for the
	// zones after it (ZoneView::SetWorldModels); gone back at character select.
	std::shared_ptr<render::CharacterModels> m_world_models;
	// The same for InitWorld's spell effects (with the weather's sprites) and sky.s3d, loaded by the
	// first zone (ZoneView::SetWorldEffects).
	std::shared_ptr<SpellEffects> m_world_effects;
	std::shared_ptr<render::SkyFiles> m_world_sky;
	uint32_t m_my_look_serial = 0; // ZoneSpawn::look_serial our model was built for
	bool m_zone_error_logged = false;
	bool m_zoning = false; // through a zone line: from the zone's approval until the next zone is in
	bool m_teleported = false; // the zone change asked for is MSG_TELEPORT_PC's: no way a bot can walk
	// The loading screen (EQ_LoadingS) while a zone loads, and the progress it was last given.
	LoadingScreen m_loading;
	// The camera views and their table (Zeal_camera_view, DAT_0063b8ec, CDisplay_default_camera's),
	// eqgame's globals: kept from zone to zone, the user cameras' places in Gnomebrew.ini's [Camera]
	// (eqgame's eqOptions1.opt).
	ZoneView::CameraSetup m_camera;
	void LoadCameras(const IniFile &ini); // CEverQuest_loadOptions' check: an angle out of 0..500 is the defaults
	void SaveCameras();                   // CEverQuest_saveOptions
	int m_loading_percent = -1;
	std::string m_loading_what;
	bool ZoneLoading() const; // the zone's loading screen is up (no world drawn yet)
	// DoLogin's InitDDraw (DoLoadScreen(0)) and InitWorld: the global files into m_world_models on
	// a thread of their own, the bar following their steps (DoLoadScreenProgressBar); character
	// select once they're in.
	void EnterWorldLoading();
	void WorldLoadingFrame(uint64_t now_ms);
	void JoinWorldLoader();
	std::thread m_world_loader;
	std::mutex m_world_load_mutex;
	int m_world_load_percent = 0; // under m_world_load_mutex, as the loader goes
	std::string m_world_load_what, m_world_load_error;
	bool m_world_load_done = false;
	void LoadingFrame(uint64_t now_ms); // its bar from the zone view's loader
	// CEverQuest_DisplayScreen("Discon.bmp" or "Respond.bmp"): the screen blanked with eqstr 12353
	// "YOU HAVE BEEN DISCONNECTED." or 12354 "THE SERVER IS NOT RESPONDING.", held (Sleep) 3 s or 2 s,
	// then the game ends (ProcessGameLoop's 0xca, MainThread's WM_QUIT).
	struct LostConnection
	{
		bool shown = false;
		uint32_t eqstr = 0;
		uint64_t until_ms = 0;
	};
	LostConnection m_lost;
	void ShowLostConnection(bool not_responding);
	DebugMenu m_debug;
	// LogHitch's last frame: when it ended, what had loaded by then, and whether it was in the world.
	void LogHitch(bool world, const DebugMenu::FrameTimes &times);
	std::chrono::steady_clock::time_point m_hitch_last;
	load_stats::Snapshot m_hitch_loads;
	bool m_hitch_world = false;
	WindowManager m_windows;
	bool m_windows_built = false;
	// DAT_0062a78c: the windows' own UI ini settings read and written (0 while ReloadUI runs
	// without the ini: LoadIniListWnd, StoreIniListWnd).
	bool m_ini_storage = true;
	std::string m_ui_layout_path;
	std::string m_hot_buttons_path;
	std::string m_log_path; // CreateIniFilenames' eqlog_<name>_<server>.txt
	// The movement commands held down (ExecuteCmd 3..6's Zeal_KeyInput, DAT_007ce05c and the
	// turns'), until their key comes up.
	struct HeldKeys
	{
		bool forward = false, back = false, left = false, right = false;
		bool zoom_in = false, zoom_out = false; // ExecuteCmd 0x12, 0x13: DAT_007ce094, DAT_007ce098
		// ExecuteCmd 0x6f..0x74 (DAT_007ce208..DAT_007ce21c): Raise and Lower camera, Tether-slide
		// camera right and left, Pitch camera up and down
		bool cam_raise = false, cam_lower = false, cam_right = false, cam_left = false, cam_up = false, cam_down = false;
		bool pitch_up = false, pitch_down = false; // ExecuteCmd 0xf, 0x10: DAT_007ce088, DAT_007ce08c
		int pitch_up_speed = 0, pitch_down_speed = 0; // DAT_0079974c, DAT_0079974e: 1..12, up a frame
	};
	HeldKeys m_keys;
	uint64_t m_controls_ms = 0; // the last CameraControls, for its frame units
	uint64_t m_hunger_ms = 0;   // the last HungerAndThirst check (ActorInfo's UnknownTimer4)
	uint8_t m_horse_levitation = 0;  // our Mount's LevitationState (SetNoGrav)
	bool m_was_mounted = false;      // last frame's, for MountEQPlayer's SetNoGrav as we get on
	uint64_t m_drunk_ms = 0;    // DoPassageOfTime's last sobering (_DAT_0063d740, kept across zones)
	// Autorun (ExecuteCmd 1's DAT_00798600): on and off with its key, off with Move forward or
	// back, any change of our stance (EQPlayer::ChangeStance) and a new zone (EnterZone).
	bool m_autorun = false;
	uint8_t m_autorun_stance = 0; // our stance when it was last looked at, to see it change
	uint64_t m_attack_timer_ms = 0; // ActorInfo's AttackTimer
	bool m_range_ready = false;     // __RangeAttackReady
	uint64_t m_secondary_timer_ms = 0; // ActorInfo +0xd0: the secondary hand's swing
	bool m_secondary_ready = false;    // DAT_007cd845
	uint32_t m_random = 0x5eed1234u;
	uint64_t m_strike_ready_ms = 0; // AutoAbilities: since when the combat timer's been out
	uint16_t m_foe = 0, m_foe_on = 0; // our target, and whom it swung at last
	uint64_t m_foe_ms = 0;
	int m_last_attack = 0;          // ActorInfo's LastAttack: 11 shooting, 13 the primary's swing
	bool m_ranged_look = false;     // the held items changed for shooting or back: our model again
	int16_t m_held_slot = 0;        // a hand (13, 14) whose own item UpdateItemSlot put back since; 0 none
	bool m_lfg = false;           // DAT_007cf1fc: we're looking for a group
	bool m_approval_off = false;  // DAT_007cf200: /approval off, said again in each zone
	// /zone's request out (DAT_007ce454, DAT_007ce450): the zone asked about (0 none), as typed, and
	// when we stop waiting.
	struct GmZoneRequest
	{
		uint32_t id = 0;
		std::string name;
		uint64_t until_ms = 0;
	};
	GmZoneRequest m_gm_zone;
	uint16_t m_following = 0;     // ActorInfo's Following: whom /follow has us after (0 nobody)
	KeyBindings m_key_bindings; // the keymap, from Gnomebrew.ini's [KeyMaps]
	OptionsWindow m_options;
	bool m_alt_down = false; // the Alt key (GetKeyboardFlags' 4), for the gems' tooltips
	bool m_run = true;
	GameWindowState m_window_state; // the socials, the hot buttons, the button on the cursor
	SpellBook m_spell_book;         // and the spell gems
	SpellCast m_spell_cast;         // our casting from them
	Combat m_combat;                // what hits, misses and deaths say and do
	ChatFilters m_filters;          // /filter's switches, in Gnomebrew.ini's [Filters]
	Abilities m_abilities;          // the ability and combat skill buttons, and using skills
	bool m_attack = false;          // auto attack (__Attack)
	bool m_dead = false;            // we died in this zone (EQPlayer::IDied's stance 120): nothing moves us
	int m_last_fatigue = 0;         // ProcessFatigue's DAT_0063dea4: the fatigue the last tick left
	bool m_knocked_out = false;     // EQ_Character's StunnedState 3 (KnockedOut, until GetConscious)
	bool m_welcome = false;         // DAT_007f6ffd: "Welcome to EverQuest!" still to say (character select)
	int m_camp_seconds = 0;         // DAT_0063d8c4: the camp's seconds left at the last tick
	uint64_t m_poison_ms = 0;       // DAT_00798604: when applying a poison began, 0 none
	int m_air = -1;                 // EQ_PC's AirSupply, from each profile (-1: none yet, full)
	uint64_t m_air_tick_ms = 0;     // ActorInfo's LastTick, for ProcessAirSupply
	uint64_t m_breath_window_ms = 0; // CBreathWnd+0x138
	uint16_t m_poison_item = 0;     // DAT_00798608: the poison's item number
	bool m_poison_waiting = false;  // DAT_007d0254 and DAT_007d0258 for OP_ApplyPoison's answer
	uint64_t m_sat_ms = 0;          // ActorInfo's UnknownTimer5: when we last sat down (ChangeStance 110)
	std::vector<uint8_t> m_rez_request; // msg_resurrect's packet, kept in the dialog (its +0x204)
	bool m_rez_asking = false;          // and its question is the one that's up, for a switch
	std::set<uint16_t> m_hidden_corpses; // /hidecorpses' (ActorInfo IsInvisible)
	std::string m_logout_text;      // why we're going to character select, when it isn't a camp
	bool m_stunned = false;         // EQ_Character's StunnedState 1 (StunMe)
	bool m_blind = false;           // ActorInfo+0x18d (SetBlind)
	// /safelock's password, DAT_007cf29c: the interface locked until it's typed again, or another zone.
	std::string m_safelock;
	bool m_left_down = false, m_right_down = false; // the mouse buttons, as last seen (GetMouseInputData)
	std::vector<InputEvent> m_locked_ups; // buttons let go of while locked, for when we're unlocked
	bool m_frozen = false;          // EQ_Character's StunnedState 2 (OP_FreezeClientControl)
	bool m_frozen_silent = false;   // DAT_007cf1e4: frozen by 0x40be, none of our position sent
	uint64_t m_stun_until_ms = 0;   // ActorInfo's stun timer (+0xc4): 0 not stunned
	uint64_t m_death_ms = 0;        // ActorInfo's DeathTimer: when we lay down; 1 once told we're going home
	int m_cycle_index = -1;         // CycleNearestTarget's place in the list (Zeal's last_index)
	uint64_t m_cycle_ms = 0;        // its last press
	bool m_attack_sent = false;     // what OP_AutoAttack last said (DAT_0063db29)
	Buffs m_buffs;                  // the spells on us
	BookWindow m_book;              // a book's window (CBookWnd)
	CompassWindow m_compass;
	ColorPicker m_color_picker;     // CColorPickerWnd, for the window menu's Tint Color
	Containers m_containers;        // the bag windows
	BankWindow m_bank;
	MerchantWindow m_merchant;
	TrainWindow m_train;            // a guildmaster's training window
	LootWindow m_loot;
	TradeWindow m_trade;            // and the give window
	Group m_group;
	Mounts m_mounts;                // who's on which horse
	Raid m_raid;
	RaidWindow m_raid_window; // CRaidWnd and CRaidOptionsWnd
	PetWindow m_pet_window;   // CPetInfoWnd, /pet
	Friends m_friends;        // CFriendsWnd, /friends, /ignore, __FriendsList and __IgnoreList
	InspectWindow m_inspect;  // CInspectWnd, doInspect, msg_req_inspect, our inspect text
	PlayerNotes m_notes;      // CPlayerNotesWnd, /note, notes.txt
	BugReport m_bug_report;   // CBugReportWnd, /bugreport
	Feedback m_feedback;      // CFeedbackWnd, /feedback
	AlarmWindow m_alarm;      // CAlarmWnd and its alarm
	FacePick m_face_pick;     // CFacePick in the zone (/facepick)
	bool m_face_picking = false; // Activated
	StmlWindows m_stml_windows; // the links in STML boxes, and the pages they open
	HelpWindow m_help_window; // CHelpWnd and its pages
	LoadskinWindow m_loadskin; // CLoadskinWnd
	VideoModesWindow m_video_modes; // CVideoModesWnd
	GemsGame m_gems; // CGemsGameWnd, /gems
	TimeLeftWindow m_time_left; // CTimeLeftWnd
	// A mode change waiting for the host (TakeVideoModeRequest), and whether it asks to keep it
	// (Accept's 6682) or is the old one put back. The old mode: DAT_005fe990, 994, 998, 0063ae8c.
	struct ModeRequest
	{
		bool pending = false, confirm = false, asking = false;
		VideoMode mode;
	};
	ModeRequest m_mode_request;
	VideoMode m_old_mode;
	void ChangeVideoMode(const VideoMode &mode, bool confirm);
	VideoMode CurrentVideoMode() const;
	bool m_report_allowed = false; // DAT_00798550 1: /report not used since OP_SendExpZonein
	Tracking m_tracking;      // CTrackingWnd, /trackplayers, /tracksort, /trackfilter, DoPassageOfTime's tracking
	Duel m_duel;              // /duel, /decline, msg_duel
	BazaarWindow m_bazaar;    // CBazaarWnd: /trader
	BazaarSearch m_bazaar_search; // CBazaarSearchWnd: /bazaar
	AAWindow m_aa_window;     // CAAWnd
	bool RaidAllowed() const;  // the raid's: Planes of Power (Expansions & 8), or a test server
	Guild m_guild;
	GroundItems m_ground;           // dropping and picking up
	uint64_t m_right_world_ms = 0;  // when the right button went down on the world (0: it didn't)
	bool m_jump_requested = false;
	MoveControls m_last_controls; // ZoneControls' last, which go on while the interface is locked
	bool m_crouch_sent = false; // the stance last sent for a standing jump's wind-up
	// Mouse drags in the zone: the right button turns the character and tilts the view, the left
	// button (in the chase view) circles the camera around them, and both run forward. Drags
	// measure from where they started (m_look_x, m_look_y), where the host holds the cursor.
	bool m_mouse_turn = false, m_mouse_pan = false;
	// Toggle UI Display (ExecuteCmd 0x15): __ScreenMode 3 rather than 2. DoMainLoop skips
	// DrawWindows and DrawCursor (the windows still take the mouse: FindWnd goes by where they
	// are), and the world takes no clicks but in mouse look. Shown again entering a zone.
	bool m_net_status = true; // __NetStatusToggle (SetDefaultGameValues: on)
	// DrawNetStatus's last drawing: what it drew (its overlay), and CDisplay+0x2878, the arrival then.
	RdpStats m_net_stats;
	bool m_net_drawn = false;
	std::function<bool(RdpStats &)> m_net_stats_for_tests;
	bool m_screenshot = false; // DAT_00798ac4: ExecuteCmd 78's, until the frame's saved
	bool m_ui_hidden = false;
	bool m_mouse_grabbed = false;
	int m_look_x = 0, m_look_y = 0;
	bool m_world_click = false; // the left button went down on the world
	uint64_t m_world_click_ms = 0; // when: held over 750 ms it's no click (CEverQuest_LMouseUp)
	int m_click_travel = 0;     // pixels the mouse moved since: in the chase view, panning isn't a click

	// sound
	std::unique_ptr<audio::EqSound> m_sound;
	bool m_opening_played = false;   // CDisplay::InitDDraw's opening music, once a run of eqgame
	bool m_main_loop_started = false; // the zone's first frame (DoMainLoop ends the opening music)
	bool m_tgb_sent = false;          // DoMainLoop's TargetGroupBuff, once a zone
	int m_run_walk_state = -1;        // __RunWalkState: what the zone was told (-1: not yet taken)
	int m_save_ticks = 0;             // DAT_007cd847: 6 s ticks toward SavePC's every 181st
	uint64_t m_save_tick_ms = 0;
	// CEverQuest::SavePC (@00535eca): OP_Save with `why` (ZoneSession::SavePC), if we're alive in
	// the world and the zone isn't answering something (then on the next tick). `tell` (its second
	// argument, the 18-minute tick's): "<name> saved." (12322) after, but for deity 20000.
	void SavePC(uint8_t why, bool tell = false);
	bool ZoneAnswerWaiting() const; // DAT_007d0254, DAT_007d0258: an answer from the zone waited on
	// OP_ReturnClientControl: DAT_007d0254 and DAT_007d0258 at 0, each window's count of them
	// (the spell bar's and book's, the abilities', a pickup's, a combine's, a merchant's, a loot's,
	// a guildmaster's, a poison's) let go; an answer that comes after is still taken.
	void ReleaseZoneWaits();
	// msg_yell (@004e17cc): someone near yelled for help, and which way they are from where we face.
	void YelledForHelp(uint16_t id);

	uint64_t m_sound_surroundings_ms = 0;
	Weather m_weather; // CDisplay's (its sound, so far)

	LoginSession m_session;
	WorldSession m_world;
	ZoneSession m_zone; // whose modules keep its address: a switch swaps what's in it

	// The bots and the switch (character_switch.cpp; ours, HeadlessClientBots.md).
	// How we got in: the account, and the login server's word for world, which zoning shows it again.
	std::string m_account_user, m_account_password;
	LoginResult m_login;
	bool m_hired = false;       // the character we play came in as a bot
	bool m_single_player = false; // logged in by SINGLE PLAYER
	bool m_bots_allowed = false; // this login is SINGLE PLAYER's (BotHooks::any_login: any)
	bool m_logged_out = false;  // the zone's let us go: the bots go too
	bool m_switching = false;   // BuildZoneWindows is for another character of the same game
	std::string m_switch_to;    // asked for, done as the next frame begins
	void LoggingIn(const std::string &user, const std::string &password, bool single_player);
	bool BotsAllowed() const { return m_ui.bots && m_bots_allowed; }
	void BotFrame();                         // the bots told how we are, and their news
	void BotCommand(const std::string &args); // /bot
	BotHooks::Login BotLogin() const;         // for a bot's own account, where we're logged in
	std::string InviteBots(const std::string &name); // /bot invite, "" everyone here; "" or why not
	void BotBuffsCommand(const std::string &name, const std::string &rest); // /bot buffs
	void BotGroupCommand(const std::string &what, const std::string &name); // /bot group
	void DeleteBot(const std::string &name); // /bot delete: asks first
	void AttachBotsWindow();
	BotsWindow m_bots_window;
	bool QuestsAllowed() const { return m_config.quest_journal && m_single_player; }
	void AttachQuestJournal();
	QuestPages::Player QuestPlayer() const; // us, and what we carry
	QuestJournal m_quest_journal;
	BotGroups m_bot_groups;
	BotGather m_bot_gather;
	std::vector<BotHooks::Info> m_bot_infos; // every 250 ms
	uint64_t m_bot_infos_ms = 0;
	std::string CantSwitch() const;          // why we can't leave this character now, or ""
	void SwitchCharacter(const std::string &name);
	CharacterState SaveCharacter();
	void RestoreCharacter(const CharacterState &state);
	// Ours: ui_dir's character-ini folder, where each character's UI_*.ini, <character>_<server>.ini and
	// BZR_*.ini are (eqgame has them in its own folder). Made as the front end starts.
	std::string CharacterIniDir() const { return m_config.ui_dir + "/character-ini"; }
	std::string UiLayoutPath(const std::string &character) const;
	bool StartUiLayout(); // default_ui in a file that isn't there yet; whether it was written
	// CEverQuest_EnterZone's StartWorldDisplay: the zone's view made, us in it.
	void StartZoneView();
	void ShowOurLook(); // our model, as we look and what we hold
	void BuffLook(int slot); // what a buff on us does to our sight: blindness, the lens

	uint64_t m_now_ms = 0;
};
