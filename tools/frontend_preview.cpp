// frontend_preview (Linux): drives the front end headlessly and writes PNG
// snapshots, to check layout and flow without a Windows box. Text is drawn as
// outline boxes of an estimated Arial size, since GDI isn't available.
//
//   frontend_preview EQDIR OUTDIR [HOST:PORT USER PASSWORD [charselect|create|shop|train|ground|commands|group|skills]]
//   frontend_preview EQDIR OUTDIR --replay FILE [SECONDS [options|settings|mounts|mountsluclin|mountshorse|packets|gm|chatwindows|multiline]]
//
// Without a login server it snapshots the start screen, a dialog and the login
// screen. With one it also logs in and snapshots server select and the play result.
// "shop" enters the world, stands by the nearest merchant, opens its shop with the right button,
// sells the first thing it can and buys it back. "ground" lists what's on the ground, drops an item
// (yes to the dialog), finds it on the screen and picks it back up. "commands" types chat commands
// (/random, /lootnodrop, /fastdrop, socials at nobody and at the nearest spawn) and prints the chat,
// then shows the compass as we turn (snapshots, and the strips' places) and the XP gauge. "charselect" stops at character select (two snapshots of the 3D scene, as the
// camera turns) instead of entering the world. --replay plays a packet log back (no server)
// and snapshots the zone once it's in, then every few seconds for SECONDS (default 10), then
// tries the windows: drags the selector by its title bar, opens the inventory from it, shows its
// items in the item display with alt+click (printing them) and the first by holding the right button,
// opens the skills window from it (printing its list), picks items up and puts them down (a stack
// through the quantity window, with Ctrl, and put away on the character view), closes both with
// Escape, minimizes and restores
// the actions window, and sizes the target and chat windows from their borders (the layout goes
// to OUTDIR/character-ini/UI_*.ini); puts Actions window buttons on the hot
// buttons by holding them and clicking a hot button, swaps two, uses one, takes one off again by
// holding it and drops it with Escape (the hot buttons go to OUTDIR/character-ini/<character>_*.ini); then types
// into the chat window, targets a spawn and prints the chat; then links an item into the chat line
// with Shift+click, sends it, clicks the link in the chat (OP_ItemLinkResponse) and links the item
// display's item from its icon.

#include "default_ui.h"
#include "animations.h"
#include "ini_file.h"
#include "load_stats.h"
#include <filesystem>
#include "eqstr.h"
#include "spell_file.h"
#include "bot_runner.h"
#include "frontend.h"
#include "window_children.h"
#include "settings_file.h"
#ifdef GNOMEBREW_SINGLE_PLAYER
#include "frontend_hooks.h"
#include "ini_file.h"
#endif
#include "font_text.h"
#include "inventory.h"
#include "opcodes.h"
#include "png_writer.h"
#include "skills.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <thread>
#include <vector>

namespace
{
	class BoxTextRenderer : public TextRenderer
	{
	public:
		TextSize Measure(const std::string &utf8, int height, int) override
		{
			// Arial averages roughly half its cell height per character.
			return {static_cast<int>(utf8.size()) * height / 2, height};
		}

		void Draw(Canvas &canvas, int x, int y, const std::string &utf8, int height, uint32_t rgb, int weight) override
		{
			if (utf8.empty())
				return;
			TextSize size = Measure(utf8, height, weight);
			canvas.Frame({x, y + height / 5, size.w, height * 3 / 5}, rgb);
		}

		void DrawWrapped(Canvas &canvas, const Rect &area, const std::string &utf8, int height, uint32_t rgb, int weight) override
		{
			// Greedy wrap on the estimated widths, one box per line.
			int per_line = std::max(1, area.w / std::max(1, height / 2));
			int y = area.y;
			size_t start = 0;
			while (start < utf8.size() && y + height <= area.Bottom()) {
				size_t newline = utf8.find('\n', start);
				size_t end = std::min(newline == std::string::npos ? utf8.size() : newline, start + per_line);
				Draw(canvas, area.x + 2, y, utf8.substr(start, end - start), height, rgb, weight);
				start = end + (end == newline ? 1 : 0);
				y += height;
			}
		}
	};

	uint64_t NowMs()
	{
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	struct Harness
	{
		FrontEnd &frontend;
		std::string out_dir;
		std::vector<uint32_t> pixels;

		void Snapshot(const std::string &name)
		{
			int w = frontend.ScreenWidth(), h = frontend.ScreenHeight();
			pixels.assign(static_cast<size_t>(w) * h, 0);
			Canvas canvas(pixels.data(), w, h, w);
			frontend.Render(canvas, NowMs());
			if (frontend.TakeScreenshotRequest())
				frontend.SaveScreenshot(pixels.data(), w, h, w);
			std::string path = out_dir + "/" + name + ".png";
			printf("[preview] %s %s\n", WritePng(path, pixels, w, h) ? "wrote" : "FAILED", path.c_str());
		}

		void Render() // a frame drawn and thrown away (what's laid out as it draws)
		{
			int w = frontend.ScreenWidth(), h = frontend.ScreenHeight();
			pixels.assign(static_cast<size_t>(w) * h, 0);
			Canvas canvas(pixels.data(), w, h, w);
			frontend.Render(canvas, NowMs());
		}

		void Click(int x, int y) // in the current screen's layout
		{
			Rect area = frontend.ScreenArea();
			x += area.x;
			y += area.y;
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
		}

		// A SIDL control on character select or creation, by ScreenID.
		bool ClickId(const std::string &id)
		{
			int x, y;
			if (!frontend.ControlCenter(id, x, y)) {
				printf("[preview] no control %s\n", id.c_str());
				return false;
			}
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			return true;
		}

		// A press: down and up, but for the keys the tests hold (the arrows, W A S D, Alt), which they
		// let go of with KeyUp (a key left down would go on repeating to whatever has the keys).
		void Key(InputEvent::Key key, bool shift = false)
		{
			InputEvent event;
			event.type = InputEvent::Type::Key;
			event.key = key;
			event.shift = shift;
			frontend.OnEvent(event);
			using K = InputEvent::Key;
			if (key != K::Up && key != K::Down && key != K::Left && key != K::Right && key != K::W && key != K::A &&
			    key != K::S && key != K::D && key != K::Alt) {
				event.type = InputEvent::Type::KeyUp;
				frontend.OnEvent(event);
			}
		}

		void KeyUp(InputEvent::Key key)
		{
			InputEvent event;
			event.type = InputEvent::Type::KeyUp;
			event.key = key;
			frontend.OnEvent(event);
		}

		void Type(const std::string &text)
		{
			for (char c : text) {
				InputEvent event;
				event.type = InputEvent::Type::Char;
				event.ch = static_cast<unsigned char>(c);
				frontend.OnEvent(event);
			}
		}

		// Pumps the front end until done() or timeout.
		template <typename Done>
		bool RunUntil(Done done, int timeout_ms = 15000)
		{
			uint64_t end = NowMs() + timeout_ms;
			while (NowMs() < end) {
				frontend.Update(NowMs());
				if (done())
					return true;
				std::this_thread::sleep_for(std::chrono::milliseconds(15));
			}
			return false;
		}
	};

	// Where a spawn is drawn on the screen (window pixels, not under a window): the last frame's
	// PickSpawn, rendered first.
	bool FindOnScreen(FrontEnd &frontend, Harness &h, uint16_t id, int &x, int &y)
	{
		ZoneView *view = frontend.ZoneScene();
		if (!view)
			return false;
		h.Snapshot("find-spawn");
		Rect area = frontend.ScreenArea();
		for (int sy = 8; sy < frontend.ScreenHeight(); sy += 8)
			for (int sx = 8; sx < frontend.ScreenWidth(); sx += 8)
				if (view->PickSpawn(sx, sy, frontend.Zone().MySpawnId()) == id && !frontend.Windows().Over(sx, sy)) {
					x = sx + area.x, y = sy + area.y;
					return true;
				}
		return false;
	}

	// Live: chat commands typed in and what they print; the compass as we turn; the XP gauge.
	// Live "passage": what the client tells the zone on its own (TODO 25): /tgb on, off and asked,
	// walking and running (OP_SetRunMode), /anonymous (OP_Save after it), a fall (OP_EnvDamage and
	// OP_Damage; the HP the zone sends back).
	int PassageTest(FrontEnd &frontend, Harness &h)
	{
		frontend.ToggleDebugMenu();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 700);
			chat();
		};
		auto ctrl_r = [&] {
			InputEvent event;
			event.type = InputEvent::Type::Key;
			event.scan = 0x13;
			event.ctrl = true;
			frontend.OnEvent(event);
			event.type = InputEvent::Type::KeyUp;
			frontend.OnEvent(event);
			h.RunUntil([] { return false; }, 500);
		};
		chat();
		for (const char *line : {"/tgb on", "/tgb", "/tgb off", "/anonymous", "/anonymous", "/split 0 0 0 1", "/yell",
			     "/consent Replaycaster", "/consent"})
			type(line);
		printf("[preview] walk\n");
		ctrl_r();
		printf("[preview] run\n");
		ctrl_r();
		int before = frontend.CurHp();
		int damage = frontend.TakeFallDamage(3.0f);
		h.RunUntil([] { return false; }, 1500);
		chat();
		printf("[preview] fall of 3: %d damage, HP %d -> %d\n", damage, before, frontend.CurHp());
		h.Key(InputEvent::Key::Enter);
		h.Type("/sit");
		h.Key(InputEvent::Key::Enter);
		h.Key(InputEvent::Key::Enter);
		h.Type("/camp");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([] { return false; }, 32000);
		return 0;
	}

	// /help, /petition and /report, and the bug report and feedback windows sent, against a server.
	int ReportsTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&](bool print = true) {
			size_t n = 0;
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen, ++n)
				if (print)
					printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
			return n;
		};
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			chat();
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(700);
		};
		auto press = [&](const char *screen, const char *control) {
			const SidlWindow *wnd = windows.Find(screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			if (!c) {
				printf("[preview] no %s\n", control);
				return;
			}
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + std::min(c->rect.h / 2, 30);
			printf("[preview] click %s\n", control);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			run(300);
		};
		auto text_of = [&](const char *screen, const char *control) {
			const SidlWindow *wnd = windows.Find(screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			return c ? c->text : std::string("(none)");
		};
		run(500);
		for (const char *line : {"/help", "/help guild", "/help VOICE", "/help chat"})
			type(line);
		printf("[preview] > /help normal\n");
		h.Key(InputEvent::Key::Enter);
		h.Type("/help normal");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([] { return false; }, 700);
		printf("[preview] /help normal: %zu lines\n", chat(false));
		printf("[preview] > /help emote\n");
		h.Key(InputEvent::Key::Enter);
		h.Type("/help emote");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([] { return false; }, 700);
		printf("[preview] /help emote: %zu lines\n", chat(false));
		for (const char *line : {"/petition", "/petition Preview test petition, please ignore.", "/report",
			"/report Nobody", "/report Nobody"})
			type(line);
		// The bug report: our place, a type, the target box with no target, text and Send.
		type("/bugreport");
		printf("[preview] bug report shown %d, loc %s %s %s, prompt %zu chars\n", windows.Shown(BugReport::Screen) ? 1 : 0,
			text_of(BugReport::Screen, "LocX").c_str(), text_of(BugReport::Screen, "LocY").c_str(),
			text_of(BugReport::Screen, "LocZ").c_str(), text_of(BugReport::Screen, "Prompt").size());
		h.Snapshot("bug-report");
		if (SidlWindow *wnd = windows.Find(BugReport::Screen))
			if (SidlWindow::Control *types = wnd->Find("BugTypes"))
				printf("[preview] bug types: %zu, chosen %d (%s)\n", types->choices.size(), types->choice,
					types->choice >= 0 && types->choice < static_cast<int>(types->choices.size()) ? types->choices[types->choice].c_str() : "");
		press(BugReport::Screen, "TargetButton");
		if (SidlWindow *wnd = windows.Find(BugReport::Screen))
			printf("[preview] target box checked %d with no target\n", wnd->Find("TargetButton")->checked ? 1 : 0);
		press(BugReport::Screen, "CrashButton");
		press(BugReport::Screen, "Edit");
		h.Type("Preview test bug report, please ignore.");
		printf("[preview] bug text: %s\n", text_of(BugReport::Screen, "Edit").c_str());
		press(BugReport::Screen, "SendButton");
		run(1500);
		printf("[preview] bug report shown %d, text '%s'\n", windows.Shown(BugReport::Screen) ? 1 : 0,
			text_of(BugReport::Screen, "Edit").c_str());
		// Feedback: our name, text and Send; then Cancel with text.
		type("/feedback");
		printf("[preview] feedback shown %d, name %s\n", windows.Shown(Feedback::Screen) ? 1 : 0,
			text_of(Feedback::Screen, "FBKW_UserName").c_str());
		h.Snapshot("feedback");
		press(Feedback::Screen, "FBKW_FeedbackInput");
		h.Type("Preview test feedback, please ignore.");
		press(Feedback::Screen, "FBKW_SendButton");
		run(1500);
		printf("[preview] feedback shown %d, text '%s'\n", windows.Shown(Feedback::Screen) ? 1 : 0,
			text_of(Feedback::Screen, "FBKW_FeedbackInput").c_str());
		return 0;
	}

	int CommandsTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ZoneSession &zone = frontend.Zone();
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 700);
			chat();
		};
		chat();
		for (const char *line : {"/random", "/random 50 10", "/random -1 5", "/random 1234567", "/random 40000",
			"/lootnodrop", "/lootnodrop sometimes", "/lootnodrop", "/lootnodrop always", "/fastdrop", "/fastdrop never",
			"/fastdrop off", "/smile", "/wave", "/hug", "/boggle", "/tap", "/fidget", "/smile nobodyhere", "/flipoff",
			"/kiss blows you a kiss", "/usercolor", "/usercolor help", "/usercolor page7", "/usercolor 1 255 0 0",
			"/usercolor 1 reset", "/usercolor 73 1 2 3", "/loot", "/ttell hello", "/charinfo", "/movelog",
			"/movelog no", "/stopsong", "/shield", "/quit now", "/keys", "/dismount", "/log", "/log x", "/log off"})
			type(line);
		// The nearest spawn, by name.
		const ZoneProfile &me = zone.Profile();
		const ZoneSpawn *near = nullptr;
		float best = 0;
		for (const auto &[id, spawn] : zone.Spawns()) {
			float d = std::hypot(spawn.x - me.x, spawn.y - me.y);
			if (spawn.npc < 2 && (!near || d < best)) {
				near = &spawn;
				best = d;
			}
		}
		if (near) {
			printf("[preview] nearest: %s at %.0f\n", near->name.c_str(), best);
			std::string first = near->name.substr(0, near->name.find('_'));
			for (const char *social : {"/bow ", "/tap ", "/yawn ", "/dance "})
				type(social + first);
			// DoPercentConvert: the target's name, pronouns and race, and our pet (none: "Pet").
			type("/target " + first);
			type("%t is %s, %o, %p, a %r; %m. x%t 50% '%t'");
			type("/smile say waves at %t");
			type("/ttell hello"); // an NPC's name with '_' in it: 13090
			type("/loot");         // not a corpse: nothing
		}

		// The keys that open the chat line with something in it (their own character not typed
		// after), and Target myself twice (no pet: still us).
		auto press = [&](int scan, bool shift, char ch, const char *what) {
			InputEvent down;
			down.type = InputEvent::Type::Key;
			down.scan = scan;
			down.shift = shift;
			frontend.OnEvent(down);
			InputEvent typed;
			typed.type = InputEvent::Type::Char;
			typed.ch = static_cast<unsigned char>(ch);
			frontend.OnEvent(typed);
			InputEvent up = down;
			up.type = InputEvent::Type::KeyUp;
			frontend.OnEvent(up);
			h.RunUntil([] { return false; }, 200);
			printf("[preview] %s: typing %d, line \"%s\"\n", what, frontend.Chat().Typing() ? 1 : 0,
				frontend.Chat().InputText().c_str());
			chat();
			if (frontend.Chat().Typing())
				h.Key(InputEvent::Key::Escape);
		};
		press(0x14, false, 't', "Send tell (T)");
		press(0x28, false, '\'', "Command mode say (')");
		press(0x27, true, ':', "Command mode emote (:)");
		press(0x13, false, 'r', "Reply (R)");
		press(0x3b, false, 0, "Target myself (F1)");
		printf("[preview] target %u (us %u)\n", frontend.Target(), zone.MySpawnId());
		press(0x3b, false, 0, "Target myself again (F1)");
		printf("[preview] target %u (us %u)\n", frontend.Target(), zone.MySpawnId());
		type("/ttell hello"); // a tell to ourselves: Talking to yourself again?
		printf("[preview] exp %u (gauge %d)\n", me.exp, static_cast<int>(std::min(me.exp * 3.03031, 1000.0)));

		// The right button on food and drink in the inventory window (CInvSlot_DoDrinkEatPoison).
		windows.Show("InventoryWindow", true);
		h.RunUntil([] { return false; }, 300);
		for (int16_t slot = 1; slot < 31; ++slot) {
			auto it = zone.Items().find(slot);
			if (it == zone.Items().end())
				continue;
			const ZoneItem &item = it->second;
			printf("[preview] slot %d: %s (class %u, type %u, charges %d, stackable %u, click %d spell %d)\n", slot, item.name.c_str(),
				item.item_class, item.item_type, item.charges, item.stackable, item.effect_type2, item.effect2);
		}
		// The right button on a note reads it (OP_ReadBook, CNoteWnd).
		for (const auto &[slot, item] : zone.Items())
			if (slot >= 22 && slot < 31 && item.item_class == 2) {
				const SidlWindow *inv = windows.Find("InventoryWindow");
				const SidlWindow::Control *c = inv ? inv->Find("InvSlot" + std::to_string(slot)) : nullptr;
				if (!c)
					break;
				Rect area = frontend.ScreenArea();
				int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + c->rect.h / 2;
				printf("[preview] right click note '%s' (file '%s', type %u)\n", item.name.c_str(), item.book_file.c_str(), item.book_type);
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::RightDown, x, y});
				frontend.OnEvent({InputEvent::Type::RightUp, x, y});
				h.RunUntil([&] { return windows.Shown("NoteWindow"); }, 3000);
				const SidlWindow *note = windows.Find("NoteWindow");
				const SidlWindow::Control *text = note ? note->Find("Note") : nullptr;
				printf("[preview] note window %s: '%s' %s\n", windows.Shown("NoteWindow") ? "up" : "down",
					note ? note->Root().text.c_str() : "", text ? text->text.c_str() : "");
				h.Snapshot("n1-note");
				windows.Show("NoteWindow", false);
				break;
			}
		for (int type : {14, 15, 14}) {
			int16_t found = -1;
			for (const auto &[slot, item] : zone.Items())
				if (slot >= 22 && slot < 31 && item.item_class == 0 && item.item_type == type)
					found = slot;
			if (found < 0)
				continue;
			const SidlWindow *inv = windows.Find("InventoryWindow");
			const SidlWindow::Control *c = inv ? inv->Find("InvSlot" + std::to_string(found)) : nullptr;
			if (!c)
				continue;
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + c->rect.h / 2;
			printf("[preview] right click slot %d (%s): hunger %d thirst %d\n", found, zone.Items().at(found).name.c_str(),
				zone.Profile().hunger, zone.Profile().thirst);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::RightDown, x, y});
			frontend.OnEvent({InputEvent::Type::RightUp, x, y});
			h.RunUntil([] { return false; }, 800);
			chat();
			auto after = zone.Items().find(found);
			printf("[preview]   after: hunger %d thirst %d, slot %d %s (%d)\n", zone.Profile().hunger, zone.Profile().thirst, found,
				after == zone.Items().end() ? "empty" : after->second.name.c_str(), after == zone.Items().end() ? 0 : after->second.charges);
		}

		windows.Show("CompassWindow", true);
		windows.MoveTo("CompassWindow", 300, 40);
		for (int turn = 0; turn < 4; ++turn) {
			h.RunUntil([] { return false; }, 400);
			if (const SidlWindow *compass = windows.Find("CompassWindow")) {
				const SidlWindow::Control *a = compass->Find("CompassStrip1"), *b = compass->Find("CompassStrip2");
				printf("[preview] compass: heading %.1f, strips at %d and %d (client %d..%d)\n",
					frontend.ZoneScene() ? frontend.ZoneScene()->Movement().heading : -1.0f, a ? a->rect.x : -1, b ? b->rect.x : -1,
					compass->Root().client.x, compass->Root().client.x + compass->Root().client.w);
			}
			h.Snapshot("c" + std::to_string(turn) + "-compass");
			frontend.OnEvent({InputEvent::Type::RightDown, 600, 300});
			frontend.OnEvent({InputEvent::Type::MouseMove, 480, 300});
			frontend.OnEvent({InputEvent::Type::RightUp, 480, 300});
		}
		type("/sit"); // CEverQuest_Camp: sitting
		type("/camp");
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		printf("[preview] camped\n");
		return 0;
	}

	// Live in the Bazaar, as the account's first character (Replaycaster, a Trader's Satchel with a
	// Cloth Cap and Peridots in it), with Claudebot through eqclient --buy-from Replaycaster --trader
	// 10028:50 --zone 200: /trader, the cap priced 1p and Set Price, Start under the trader stalls,
	// Claudebot buying it, the Peridots priced and Add, /bazaar and a search for "Peri", End; then
	// Claudebot's own shop by the right button, a Peridot bought (Ctrl: one) and Done. Prints the bazaar
	// window's text, the chat and what the windows hold at each step.
	int BazaarTest(FrontEnd &frontend, Harness &h)
	{
		const ZoneSession &zone = frontend.Zone();
		WindowManager &windows = frontend.Windows();
		frontend.ToggleDebugMenu();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		size_t text_seen = 0;
		auto bazaar_text = [&] {
			const SidlWindow *wnd = windows.Find(BazaarWindow::Screen);
			const SidlWindow::Control *box = wnd ? wnd->Find("BZW_BazaarText") : nullptr;
			if (!box)
				return;
			if (box->text.size() < text_seen)
				text_seen = 0;
			std::string fresh = box->text.substr(text_seen);
			text_seen = box->text.size();
			for (size_t at = 0; (at = fresh.find("\">", at)) != std::string::npos;) {
				size_t end = fresh.find("</c>", at);
				printf("[preview] bazaar text: %s\n", fresh.substr(at + 2, end - at - 2).c_str());
				at = end;
			}
		};
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			chat();
			bazaar_text();
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(700);
		};
		auto click = [&](const char *window, const std::string &id, bool shift = false, bool ctrl = false) {
			const SidlWindow *wnd = windows.Find(window);
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			if (!c || !windows.Shown(window)) {
				printf("[preview] no %s in %s\n", id.c_str(), window);
				return;
			}
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + c->rect.h / 2;
			printf("[preview] click %s.%s%s (%s, %s on top there)\n", window, id.c_str(), shift ? " with Shift" : "",
				c->enabled ? "enabled" : "disabled", windows.ScreenAt(x, y).c_str());
			InputEvent move{InputEvent::Type::MouseMove, x, y}, down{InputEvent::Type::MouseDown, x, y},
				up{InputEvent::Type::MouseUp, x, y};
			down.shift = up.shift = shift;
			down.ctrl = up.ctrl = ctrl;
			frontend.OnEvent(move);
			frontend.OnEvent(down);
			frontend.OnEvent(up);
			run(500);
		};
		auto buttons = [&] {
			const SidlWindow *wnd = windows.Find(BazaarWindow::Screen);
			if (!wnd)
				return;
			std::string out;
			for (const char *id : {"BZW_Start_Button", "BZW_End_Button", "BZW_SetPrice_Button", "BZW_Clear_Button",
			                       "BZW_Add_Button", "BZW_Remove_Button", "BZW_List_Button"})
				if (const SidlWindow::Control *c = wnd->Find(id))
					out += std::string(" ") + (id + 4) + (c->visible ? c->enabled ? "+" : "-" : "(hidden)");
			std::string money;
			for (const char *id : {"BZW_Money0", "BZW_Money1", "BZW_Money2", "BZW_Money3"})
				if (const SidlWindow::Control *c = wnd->Find(id))
					money += " " + c->text;
			printf("[preview] bazaar buttons:%s; money%s; trader mode %d\n", out.c_str(), money.c_str(),
				frontend.BazaarForTests().TraderMode() ? 1 : 0);
		};
		auto slots = [&] {
			const SidlWindow *wnd = windows.Find(BazaarWindow::Screen);
			for (int i = 0; i < 4 && wnd; ++i)
				if (const SidlWindow::Control *c = wnd->Find("BZR_BazaarSlot" + std::to_string(i)))
					printf("[preview]   slot %d: %s, cell %d, tint %06x\n", i, c->tooltip.c_str(), c->cell, c->slot_tint);
		};
		auto bot = [&]() -> const ZoneSpawn * {
			for (const auto &[id, spawn] : zone.Spawns())
				if (spawn.name == "Claudebot")
					return &spawn;
			return nullptr;
		};
		run(1500);
		printf("[preview] zone %u, coins %dp %dg %ds %dc\n", zone.Profile().zone_id, zone.Profile().platinum,
			zone.Profile().gold, zone.Profile().silver, zone.Profile().copper);
		// Under the first row of trader stalls (IsSpecialBazaarSpot: y -764..-601, x -126..-83).
		frontend.ZoneScene()->SetPlayerPosition(-100, -680, zone.Profile().z + 2, 0);
		run(3000);
		printf("[preview] at %.0f, %.0f, %.0f: special spot %d\n", zone.Profile().x, zone.Profile().y, zone.Profile().z,
			BazaarWindow::IsSpecialBazaarSpot(zone.Profile().zone_id, zone.Profile().y, zone.Profile().x) ? 1 : 0);
		type("/trader");
		h.Snapshot("bz1-window");
		slots();
		buttons();
		click(BazaarWindow::Screen, "BZR_BazaarSlot0");
		buttons();
		click(BazaarWindow::Screen, "BZW_Money0"); // the quantity window
		printf("[preview] quantity window %s\n", windows.Shown("QuantityWnd") ? "up" : "down");
		windows.Show("QuantityWnd", false);
		click(BazaarWindow::Screen, "BZW_Money3", true); // 100 copper at once
		buttons();
		click(BazaarWindow::Screen, "BZW_SetPrice_Button");
		click(BazaarWindow::Screen, "BZW_Start_Button");
		run(2000);
		buttons();
		slots();
		h.Snapshot("bz2-trader");
		printf("[preview] waiting for Claudebot to buy\n");
		h.RunUntil([&] { return bot() != nullptr; }, 60000);
		uint64_t until = NowMs() + 60000;
		while (NowMs() < until) {
			run(1000);
			const SidlWindow *wnd = windows.Find(BazaarWindow::Screen);
			const SidlWindow::Control *box = wnd ? wnd->Find("BZW_BazaarText") : nullptr;
			if (box && box->text.find("purchased") != std::string::npos)
				break;
		}
		printf("[preview] coins %dp %dg %ds %dc\n", zone.Profile().platinum, zone.Profile().gold, zone.Profile().silver,
			zone.Profile().copper);
		slots();
		// The Peridots: priced 1p (Shift on silver: 100 of them) and Add.
		click(BazaarWindow::Screen, "BZR_BazaarSlot0");
		buttons();
		click(BazaarWindow::Screen, "BZW_Money2", true);
		buttons();
		click(BazaarWindow::Screen, "BZW_Add_Button");
		run(1500);
		buttons();
		slots();
		// The search.
		type("/bazaar");
		// Apart: the search window at the left, the bazaar window at the right edge.
		if (const SidlWindow *bazaar = windows.Find(BazaarWindow::Screen)) {
			windows.MoveTo(BazaarSearch::Screen, 0, 40);
			// The default skin's Find (y 345) and Request Item sit under its 347 high client area: taller.
			if (const SidlWindow *search = windows.Find(BazaarSearch::Screen))
				windows.Resize(BazaarSearch::Screen, search->Bounds().w, search->Bounds().h + 60);
			windows.MoveTo(BazaarWindow::Screen, frontend.ScreenWidth() - bazaar->Bounds().w, 300);
			const SidlWindow *search = windows.Find(BazaarSearch::Screen);
			printf("[preview] screen %d wide; search %dx%d, bazaar %dx%d\n", frontend.ScreenWidth(),
				search ? search->Bounds().w : 0, search ? search->Bounds().h : 0, bazaar->Bounds().w, bazaar->Bounds().h);
		}
		if (SidlWindow *search = windows.Find(BazaarSearch::Screen))
			if (SidlWindow::Control *name = search->Find("BZR_ItemNameInput"))
				name->text = "Peri";
		run(500);
		click(BazaarSearch::Screen, "BZR_QueryButton");
		run(2000);
		for (const BazaarSearch::Result &r : frontend.BazaarSearchForTests().Results())
			printf("[preview] result: '%s' %d copper from %s (item int %d, stat %d)\n", r.name.c_str(), r.cost,
				r.seller.c_str(), r.item, r.stat);
		if (const SidlWindow *search = windows.Find(BazaarSearch::Screen))
			if (const SidlWindow::Control *list = search->Find("BZR_ItemList"))
				for (const auto &row : list->rows)
					printf("[preview] row: %s | %s | %s | %s\n", row[0].c_str(), row[1].c_str(), row[2].c_str(),
						row[3].c_str());
		h.Snapshot("bz3-search");
		click(BazaarSearch::Screen, "BZR_WelcomeButton");
		run(1000);
		click(BazaarWindow::Screen, "BZW_End_Button");
		run(1500);
		buttons();
		type("/trader"); // up already: nothing
		h.Key(InputEvent::Key::Escape); // the search window
		h.Key(InputEvent::Key::Escape); // the bazaar window
		run(1000);
		printf("[preview] search %s, bazaar %s\n", windows.Shown(BazaarSearch::Screen) ? "up" : "down",
			windows.Shown(BazaarWindow::Screen) ? "up" : "down");
		// Claudebot's own shop.
		printf("[preview] waiting for Claudebot's trader mode\n");
		h.RunUntil([&] { return bot() && bot()->trader; }, 60000);
		run(500);
		if (const ZoneSpawn *b = bot()) {
			uint16_t id = b->id;
			frontend.ZoneScene()->SetPlayerPosition(b->x, b->y - 10, b->z, 0);
			run(2000);
			int x = 0, y = 0;
			if (FindOnScreen(frontend, h, id, x, y)) {
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::RightDown, x, y});
				frontend.OnEvent({InputEvent::Type::RightUp, x, y});
			}
			else
				printf("[preview] Claudebot isn't on the screen\n");
			h.RunUntil([&] { return windows.Shown("MerchantWnd"); }, 5000);
			run(1500);
			for (const auto &[slot, item] : zone.Items())
				if (slot >= Inventory::FirstMerchant && slot <= Inventory::LastMerchant)
					printf("[preview]   trader slot %d: %s, %d copper, count %d\n", slot - Inventory::FirstMerchant,
						item.name.c_str(), item.price, Inventory::Count(item));
			h.Snapshot("bz4-shop");
			click("MerchantWnd", "MW_MerchantSlot0");
			click("MerchantWnd", "MW_Buy_Button", false, true); // Ctrl: one
			run(2000);
			printf("[preview] coins %dp %dg %ds %dc\n", zone.Profile().platinum, zone.Profile().gold,
				zone.Profile().silver, zone.Profile().copper);
			click("MerchantWnd", "DoneButton");
		}
		type("/sit"); // CEverQuest_Camp: sitting
		type("/camp");
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			60000);
		printf("[preview] camped\n");
		return 0;
	}

	// Live, as the account's first character (Replaycaster), with Claudebot through eqclient --duel
	// Replaycaster --duel-answer accept --zone 75: their challenge (1426) turned down with /decline,
	// /decline and /duel's refusals (no challenge, no target), our /duel of them taken up
	// (1424), /duel and /decline mid-duel, auto attack on them for 6 s, then their camping out
	// (OP_DeleteSpawn: 1408 and OP_DuelWon).
	int DuelTest(FrontEnd &frontend, Harness &h)
	{
		const ZoneSession &zone = frontend.Zone();
		frontend.ToggleDebugMenu();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 700);
			chat();
		};
		auto state = [&](const char *when) {
			printf("[preview] %s: dueling %d, opponent %u, challenger %u\n", when, frontend.DuelState().Dueling() ? 1 : 0,
				frontend.DuelState().Opponent(), frontend.DuelState().Challenger());
		};
		auto bot = [&]() -> const ZoneSpawn * {
			for (const auto &[id, spawn] : zone.Spawns())
				if (spawn.name == "Claudebot")
					return &spawn;
			return nullptr;
		};
		printf("[preview] waiting for Claudebot\n");
		h.RunUntil([&] { return bot() != nullptr; }, 60000);
		if (const ZoneSpawn *b = bot()) {
			frontend.ZoneScene()->SetPlayerPosition(b->x, b->y - 8, b->z, 0);
			h.RunUntil([] { return false; }, 1500);
		}
		printf("[preview] waiting for a challenge\n");
		h.RunUntil([&] { return frontend.DuelState().Challenger() != 0; }, 60000);
		chat();
		state("challenged");
		type("/decline");
		state("declined");
		type("/decline");
		type("/target nobody_here");
		type("/duel");
		type("/target Claudebot");
		type("/duel");
		h.RunUntil([&] { return frontend.DuelState().Dueling(); }, 10000);
		chat();
		state("accepted");
		type("/duel");
		type("/decline");
		if (const ZoneSpawn *b = bot())
			frontend.ZoneScene()->SetPlayerPosition(b->x, b->y - 8, b->z, 0);
		type("/attack on");
		h.RunUntil([] { return false; }, 6000);
		chat();
		type("/attack off");
		printf("[preview] waiting for Claudebot to go\n");
		h.RunUntil([&] { return bot() == nullptr; }, 120000);
		h.RunUntil([] { return false; }, 500);
		chat();
		state("gone");
		type("/sit"); // CEverQuest_Camp: sitting
		type("/camp");
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			60000);
		printf("[preview] camped\n");
		return 0;
	}

	// Live, as the account's first character (Replaycaster), with a second player (Claudebot through
	// eqclient --group-invite Replaycaster --group-accept):
	// their invitation followed through the group window, the member's gauge clicked, /disband to
	// leave; then our /invite of them, Target party member 1 and /disband to remove them.
	// Live: our own melee swings and the skills (UseSkill) of whatever class we are, printing
	// what the chat says and what the zone answers.
	int SkillsTest(FrontEnd &frontend, Harness &h)
	{
		const ZoneSession &zone = frontend.Zone();
		frontend.ToggleDebugMenu();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line, int wait_ms = 700) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, wait_ms);
			chat();
		};
		const ZoneProfile &me = zone.Profile();
		printf("[preview] class %d level %d fatigue %d\n", me.class_id, me.level, me.fatigue);
		chat();
		// The nearest NPC, out of reach: auto attack's own swings say so.
		const ZoneSpawn *near = nullptr;
		float best = 0;
		for (const auto &[id, spawn] : zone.Spawns()) {
			float d = std::hypot(spawn.x - me.x, spawn.y - me.y);
			if (spawn.npc == 1 && (!near || d < best)) {
				near = &spawn;
				best = d;
			}
		}
		if (near) {
			printf("[preview] nearest NPC: %s at %.0f\n", near->name.c_str(), best);
			type("/target " + near->name.substr(0, near->name.find('_')));
			type("/attack", 4500);
			printf("[preview] fatigue after swinging: %d\n", me.fatigue);
			type("/attack");
		}
		// Each skill used from the abilities page, in turn.
		for (int skill : {9, 25, 29, 42, 48, 53, 55, 67, 29, 42}) {
			printf("[preview] use skill %d (have %d)\n", skill, me.skills[skill]);
			frontend.Skills().Use(skill, NowMs());
			h.RunUntil([] { return false; }, 1500);
			chat();
			printf("[preview]   stance %d invis %d sneaking %d hidden %d busy %d\n", zone.Self().stance, zone.Self().invis,
				zone.Self().sneaking, frontend.Skills().Hidden() ? 1 : 0, frontend.Skills().Busy() ? 1 : 0);
		}
		// Hidden, a step forward shows us.
		frontend.Skills().Use(29, NowMs());
		h.RunUntil([] { return false; }, 500);
		chat();
		InputEvent forward;
		forward.type = InputEvent::Type::Key;
		forward.key = InputEvent::Key::W;
		forward.scan = 0x11;
		frontend.OnEvent(forward);
		h.RunUntil([] { return false; }, 600);
		forward.type = InputEvent::Type::KeyUp;
		frontend.OnEvent(forward);
		h.RunUntil([] { return false; }, 1000);
		chat();
		printf("[preview] after moving: invis %d hidden %d\n", zone.Self().invis, frontend.Skills().Hidden() ? 1 : 0);
		type("/stand");
		type("/camp", 100);
		h.RunUntil([&] { return zone.GetState() == ZoneSession::State::LoggedOut; }, 40000);
		chat();
		return 0;
	}

	// Minor Healing (200) on ourselves from a gem, as an ability (gem 9) and as an item's click, as a
	// level 60 cleric with nothing waited on: whether CastSpell lets each go (IsOkToTransact), and
	// what it leaves of our invisibility, hiding and sneaking. `prepare` runs before each.
	void TryCasts(FrontEnd &frontend, const char *when, const std::function<void()> &prepare = {})
	{
		ZoneProfile &me = frontend.ZoneForTests().EditProfile();
		const ZoneProfile was = me;
		SpellCast &cast = frontend.SpellCastForTests();
		size_t seen = frontend.Chat().Lines().size();
		me.class_id = 2;
		me.level = 60;
		me.mana = 1000;
		me.mem_spells[0] = 200;
		ZoneItem item;
		item.name = "Test Clicky";
		item.effect2 = 200;
		item.effect_type = item.effect_type2 = 1;
		item.stackable = 3;
		item.charges = 5;
		uint64_t now = frontend.NowForTests();
		uint16_t target = frontend.Target();
		frontend.SetTargetForTests(frontend.Zone().MySpawnId());
		printf("[preview] %s: merchant window %s, transactions %s\n", when, frontend.Windows().Shown("MerchantWnd") ? "up" : "down",
			frontend.OkToTransactForTests() ? "fine" : "refused");
		auto attempt = [&](const char *what, auto go) {
			if (prepare)
				prepare();
			auto seen_state = [&] {
				const ZoneSpawn &self = frontend.Zone().Self();
				return "invis " + std::to_string(self.invis) + " buff " + std::to_string(frontend.BuffsForTests().AffectSlot(12)) +
				       " hidden " + std::to_string(frontend.Skills().Hidden()) + " sneaking " + std::to_string(self.sneaking);
			};
			std::string before = seen_state();
			cast.Reset();
			go();
			printf("[preview] %s, %s: %s; %s, then %s\n", when, what, cast.AnyWait() ? "cast" : "not cast", before.c_str(),
				seen_state().c_str());
			for (; seen < frontend.Chat().Lines().size(); ++seen)
				printf("[preview]   chat: %s\n", frontend.Chat().Lines()[seen].text.c_str());
		};
		attempt("a gem", [&] { cast.GemClicked(0, now); });
		attempt("an ability", [&] { cast.CastAbility(200, now); });
		attempt("an item", [&] { cast.CastItem(item, 1, now); });
		cast.Reset();
		frontend.SetTargetForTests(target);
		me = was;
	}

	// Live, as $GB_CHAR, the steps in $GB_STEPS ('|' between them), each printing the chat it brings:
	//   say TEXT       typed into the chat line (a slash command, or a GM's #command)
	//   wait MS        the front end run that long, printing changes: our stance, fatigue (ours and
	//                  the last OP_Stamina's), HP, hidden, our mount, the held hand, the old spell
	//                  effects drawn (blood, splashes)
	//   skill N        UseSkill(N)
	//   item SLOT      the right button on the inventory item there
	//   range          the Range button (on our target)
	//   target WHO     "npc", "merchant" or "banker" the nearest such NPC, "self", or the nearest spawn whose name starts with WHO
	//   goto           to just south of our target, facing north
	//   fwd MS         W held that long
	//   attack         auto attack toggled
	//   lclick         the left button on our target (LeftClickedOnPlayer): what's in hand is offered
	//   rclick         the right button on our target (RightClickedOnPlayer)
	//   close          Escape
	//   casts          a spell from a gem, an ability and an item: whether CastSpell lets each go
	//   state          the state printed
	//   answer yes|no  the confirmation dialog's button
	//   snap NAME      a snapshot
	//   where          our position, speed, the boat under us, our horse and where its saddle is, and
	//                  the boats with who stands on them
	//   ship [NAME]    onto the nearest ship (whose name starts so), as zoning in with its name does
	//   aboard MS      that long on the boat under us, printing us against it each half second
	//   door TYPE PARAM [NAME]  a copy of the zone's door of model NAME (else its first), of that type
	//                  and parameter, under our feet (in our scene only) for 2.5 s: what touching it
	//                  asks the zone; `doors` lists the models
	int VerifyTest(FrontEnd &frontend, Harness &h, const std::string &steps)
	{
		ZoneSession &zone = frontend.ZoneForTests();
		frontend.ToggleDebugMenu();
		size_t chat_seen = 0;
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		struct Seen
		{
			int stance = -1, fatigue = -1, stamina = -2, hp = -100000, hidden = -1, mounted = -1, held = -1, attack = -1;
			size_t effects = 0;
		} seen;
		auto state = [&](bool always) {
			const ZoneProfile &me = zone.Profile();
			const ZoneView *view = frontend.ZoneScene();
			Seen now;
			now.stance = zone.Self().stance;
			now.fatigue = me.fatigue;
			now.stamina = zone.StaminaFatigue();
			now.hp = frontend.CurHp();
			now.hidden = frontend.Skills().Hidden() ? 1 : 0;
			now.mounted = frontend.MountState().Mounted() ? 1 : 0;
			now.held = frontend.HeldSlotForTests();
			now.attack = frontend.AttackingForTests() ? 1 : 0;
			now.effects = view ? view->OldSpellEffectCount() : 0;
			if (always)
				printf("[preview] skills: hide %d sneak %d pick pockets %d feign %d tracking %d archery %d slam %d; level %d class %d race %d\n",
					me.skills[29], me.skills[42], me.skills[48], me.skills[25], me.skills[53], me.skills[7], frontend.Skills().ClassAbility(111) ? 1 : 0,
					me.level, me.class_id, me.race);
			if (always || now.stance != seen.stance || now.fatigue != seen.fatigue || now.stamina != seen.stamina ||
			    now.hp != seen.hp || now.hidden != seen.hidden || now.mounted != seen.mounted || now.held != seen.held ||
			    now.attack != seen.attack || (now.effects != 0) != (seen.effects != 0))
				printf("[preview] state: stance %d fatigue %d (OP_Stamina %d) hp %d hidden %d invis %d mounted %d held %d "
				       "attack %d effects %zu target %u\n",
					now.stance, now.fatigue, now.stamina, now.hp, now.hidden, zone.Self().invis, now.mounted, now.held,
					now.attack, now.effects, frontend.Target());
			seen = now;
		};
		auto run = [&](int ms) {
			h.RunUntil([&] {
				chat();
				state(false);
				return false;
			}, ms);
		};
		auto find = [&](const std::string &who) -> const ZoneSpawn * {
			const ZoneProfile &me = zone.Profile();
			const ZoneSpawn *best = nullptr;
			float best_d = 0;
			for (const auto &[id, spawn] : zone.Spawns()) {
				if (id == zone.MySpawnId())
					continue;
				bool match = who == "npc"        ? spawn.npc == 1
				             : who == "merchant" ? spawn.npc == 1 && spawn.class_id == 32
				             : who == "banker"   ? spawn.npc == 1 && spawn.class_id == 16
				                                 : spawn.name.rfind(who, 0) == 0 && spawn.npc < 2; // no corpses
				if (!match)
					continue;
				float d = std::hypot(spawn.x - me.x, spawn.y - me.y);
				if (!best || d < best_d) {
					best = &spawn;
					best_d = d;
				}
			}
			return best;
		};
		run(1500);
		state(true);
		size_t start = 0;
		while (start <= steps.size()) {
			size_t bar = steps.find('|', start);
			std::string step = steps.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
			start = bar == std::string::npos ? steps.size() + 1 : bar + 1;
			if (step.empty())
				continue;
			std::string verb = step.substr(0, step.find(' '));
			std::string arg = step.find(' ') == std::string::npos ? "" : step.substr(step.find(' ') + 1);
			printf("[preview] > %s\n", step.c_str());
			if (verb == "say") {
				h.Key(InputEvent::Key::Enter);
				h.Type(arg);
				h.Key(InputEvent::Key::Enter);
				run(700);
			}
			else if (verb == "quick") { // "say", and on at once: for a picture of what it starts
				h.Key(InputEvent::Key::Enter);
				h.Type(arg);
				h.Key(InputEvent::Key::Enter);
				run(50);
			}
			else if (verb == "wait")
				run(std::atoi(arg.c_str()));
			else if (verb == "mouse") { // "mouse X Y": a click there
				int x = 0, y = 0;
				std::istringstream(arg) >> x >> y;
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
				frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
				run(300);
			}
			else if (verb == "press" || verb == "tab" || verb == "pick" || verb == "fill" || verb == "rows" || verb == "size" || verb == "heading") {
				// "press WINDOW CONTROL"; "tab WINDOW TABBOX N"; "pick WINDOW LIST TEXT" clicks the row starting so;
				// "fill WINDOW BOX TEXT"; "rows WINDOW LIST" prints it; "size WINDOW W H"; "heading WINDOW LIST N" clicks a column's.
				std::istringstream in(arg);
				std::string window, id, rest;
				in >> window >> id;
				std::getline(in >> std::ws, rest);
				SidlWindow *wnd = frontend.WindowsForTests().Find(window);
				if (verb == "size") {
					frontend.WindowsForTests().Resize(window, std::atoi(id.c_str()), std::atoi(rest.c_str()));
					run(300);
					continue;
				}
				SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
				if (!c || !frontend.Windows().Shown(window)) {
					printf("[preview] no %s in %s\n", id.c_str(), window.c_str());
					continue;
				}
				if (verb == "rows") {
					for (const auto &row : c->rows) {
						printf("[preview]   ");
						for (const std::string &cell : row)
							printf("%s | ", cell.c_str());
						printf("\n");
					}
					if (!c->text.empty())
						printf("[preview]   text: %s\n", c->text.c_str());
					continue;
				}
				Rect at = c->rect;
				if (verb == "tab")
					at = wnd->TabRect(*c, std::atoi(rest.c_str()));
				if (verb == "pick") {
					int row = -1;
					for (size_t i = 0; i < c->rows.size() && row < 0; ++i)
						if (!c->rows[i].empty() && c->rows[i][0].rfind(rest, 0) == 0)
							row = static_cast<int>(i);
					if (row < 0) {
						printf("[preview] no row %s\n", rest.c_str());
						continue;
					}
					at = wnd->ListRowRect(*c, row);
				}
				if (verb == "heading") {
					Rect edge = wnd->SeparatorRect(*c, std::atoi(rest.c_str())); // its right one
					at = {edge.x - 6, edge.y, 2, edge.h};
				}
				Rect area = frontend.ScreenArea();
				int x = area.x + at.x + std::min(at.w / 2, 40), y = area.y + at.y + at.h / 2;
				if (verb == "press" && !c->enabled)
					printf("[preview] %s is disabled\n", id.c_str());
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
				frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
				if (verb == "fill")
					h.Type(rest);
				run(300);
			}
			else if (verb == "skill") {
				frontend.Skills().Use(std::atoi(arg.c_str()), NowMs());
				run(300);
			}
			else if (verb == "item") {
				frontend.UseItemForTests(static_cast<int16_t>(std::atoi(arg.c_str())));
				run(300);
			}
			else if (verb == "move") {
				// Inventory::Move, as the inventory window does: "FROM TO" (0 the cursor).
				int from = std::atoi(arg.c_str()), to = std::atoi(arg.substr(arg.find(' ') + 1).c_str());
				uint32_t message = 0;
				bool moved = Inventory::Move(zone, static_cast<int16_t>(from), static_cast<int16_t>(to), message);
				printf("[preview] move %d -> %d: %s (message %u)\n", from, to, moved ? "moved" : "refused", message);
				run(500);
			}
			else if (verb == "items") {
				for (const auto &[slot, item] : zone.Items())
					if (slot < 30)
						printf("[preview] slot %d: %s (type %d, charges %d)\n", slot, item.name.c_str(), item.item_type, item.charges);
			}
			else if (verb == "shore") {
				// To the nearest spot within ARG a cast from lands in water, facing it.
				render::Vec3 stand;
				float heading = 0;
				if (frontend.ZoneScene() && frontend.ZoneScene()->FindShoreForTests(static_cast<float>(std::atof(arg.c_str())), stand, heading)) {
					printf("[preview] shore at %.1f, %.1f, %.1f heading %.0f\n", stand.y, stand.x, stand.z, heading);
					frontend.ZoneScene()->SetPlayerPosition(stand.x, stand.y, stand.z, heading);
				}
				else
					printf("[preview] no shore within %s\n", arg.c_str());
				run(2000);
			}
			else if (verb == "hook") {
				// FishingHook from where we stand, 16..32 ahead.
				for (int d = 16; d <= 32; d += 4) {
					render::Vec3 surface;
					bool in = frontend.ZoneScene() && frontend.ZoneScene()->FishingHook(static_cast<float>(d), surface);
					printf("[preview] hook %d ahead: %s %.1f, %.1f, %.1f\n", d, in ? "water" : "no", surface.x, surface.y, surface.z);
				}
			}
			else if (verb == "me") {
				// Who we are, and what a switch has to carry: the cast, the gems, the buffs, the fight.
				const ZoneProfile &me = zone.Profile();
				SpellCast::State cast = frontend.SpellCastForTests().Save();
				uint64_t now = NowMs();
				auto left = [&](uint64_t at) { return at > now ? static_cast<int>(at - now) : 0; };
				printf("[preview] me: %s (spawn %u) at %.1f, %.1f, %.1f; hp %d/%d mana %d; target %u, attack %d, group leader '%s'\n",
					me.name.c_str(), zone.MySpawnId(), me.x, me.y, me.z, frontend.CurHp(), zone.MaxHp(), me.mana, frontend.Target(),
					frontend.AttackingForTests() ? 1 : 0, frontend.GroupState().Leader().c_str());
				printf("[preview]   cast: spell %d gem %d, %d ms left of %d, gauge %d, waits %d and %d, recovery %d ms\n", cast.spell,
					cast.gem, left(cast.timeout), cast.cast_ms, frontend.SpellCastForTests().Gauge(), cast.waiting, cast.casts,
					left(cast.fizzle_ms));
				for (int gem = 0; gem < 8; ++gem)
					if (me.mem_spells[gem] > 0)
						printf("[preview]   gem %d: spell %d, ready in %d ms\n", gem, me.mem_spells[gem], left(cast.recast_ms[gem]));
				printf("[preview]   level %d, %d spells in the book\n", me.level, static_cast<int>(std::count_if(
					std::begin(me.spell_book), std::end(me.spell_book), [](int16_t spell) { return spell > 0; })));
				for (int slot = 0; slot < Buffs::Slots; ++slot)
					if (const ZoneBuff &buff = frontend.BuffsForTests().Slot(slot); buff.type != 0)
						printf("[preview]   buff %d: spell %d, %d ticks left\n", slot, buff.spell, buff.duration);
			}
			else if (verb == "gem") // "gem N": the gem clicked (0..7)
				frontend.SpellCastForTests().GemClicked(std::atoi(arg.c_str()), NowMs());
			else if (verb == "until") { // "until TEXT": up to 20 s, for a chat line with that in it from now on
				size_t from = frontend.Chat().Lines().size();
				bool came = h.RunUntil([&] {
					chat();
					const auto &lines = frontend.Chat().Lines();
					for (; from < lines.size(); ++from)
						if (lines[from].text.find(arg) != std::string::npos)
							return true;
					return false;
				}, 20000);
				printf("[preview] '%s' %s\n", arg.c_str(), came ? "came" : "NEVER came");
			}
			else if (verb == "inzone") { // "inzone NAME": until that player's here
				bool here = h.RunUntil([&] { chat(); return find(arg) != nullptr; }, 60000);
				printf("[preview] %s is %shere\n", arg.c_str(), here ? "" : "NOT ");
			}
			else if (verb == "group") {
				// The group window's members: their names, spawns, HP and gauges (EQTypes 11..15).
				const Group &group = frontend.GroupState();
				printf("[preview] group: in %d, leader '%s'\n", group.InGroup() ? 1 : 0, group.Leader().c_str());
				for (int i = 0; i < Group::Members; ++i) {
					if (group.Member(i).empty())
						continue;
					const ZoneSpawn *spawn = group.MemberSpawn(i);
					std::string text;
					int gauge = frontend.Values().Gauge(11 + i, text);
					printf("[preview]   member %d '%s': spawn %u '%s' hp %d, gauge %d '%s'\n", i, group.Member(i).c_str(),
						spawn ? spawn->id : 0, spawn ? spawn->name.c_str() : "", spawn ? spawn->hp : 0, gauge, text.c_str());
				}
			}
			else if (verb == "raid") {
				// What the raid module has, and the raid window's rows.
				const Raid &raid = frontend.RaidState();
				printf("[preview] raid: in %d, leading %d, leader '%s', %d members (level average %d), loot type %u\n", raid.InRaid() ? 1 : 0,
					raid.Leading() ? 1 : 0, raid.Leader().c_str(), raid.Count(), raid.LevelAverage(), raid.LootType());
				for (int i = 0; i < Raid::MaxMembers; ++i)
					if (raid.Used(i))
						printf("[preview]   %s: group %d%s\n", raid.MemberAt(i).name.c_str(), static_cast<int>(raid.MemberAt(i).group),
							raid.MemberAt(i).group_leader ? ", its leader" : "");
				const SidlWindow *wnd = frontend.Windows().Find(RaidWindow::Screen);
				for (const char *id : {"RAID_PlayerList", "RAID_NotInGroupPlayerList"})
					if (const SidlWindow::Control *list = wnd ? wnd->Find(id) : nullptr)
						for (const auto &row : list->rows)
							if (row.size() > 2 && !row[1].empty() && row[1] != "empty")
								printf("[preview]   window: %s | %s | %s\n", row[0].c_str(), row[1].c_str(), row[2].c_str());
			}
			else if (verb == "zoneto") {
				printf("[preview] MoveToZone %d: %s\n", std::atoi(arg.c_str()),
					frontend.MoveToZoneForTests(static_cast<uint32_t>(std::atoi(arg.c_str()))) ? "asked" : "not asked");
				run(3000);
				const ZoneProfile &me = zone.Profile();
				printf("[preview] after: zone state %d, at %.1f, %.1f, %.1f (safe %.1f, %.1f, %.1f)\n", static_cast<int>(zone.GetState()),
					me.y, me.x, me.z, zone.Info().safe_y, zone.Info().safe_x, zone.Info().safe_z);
			}
			else if (verb == "range") {
				frontend.RangedAttackForTests();
				run(300);
			}
			else if (verb == "target") {
				if (arg == "self") {
					frontend.SetTargetForTests(zone.MySpawnId());
					zone.SetTarget(zone.MySpawnId());
				}
				else if (const ZoneSpawn *s = find(arg)) {
					frontend.SetTargetForTests(s->id);
					zone.SetTarget(s->id); // the zone's too (OP_TargetMouse), for a GM's #summon
					printf("[preview] target %u %s at %.0f, %.0f, %.0f\n", s->id, s->name.c_str(), s->y, s->x, s->z);
				}
				else {
					printf("[preview] nobody like %s among %zu:", arg.c_str(), zone.Spawns().size());
					int n = 0;
					for (const auto &[id, spawn] : zone.Spawns())
						if (n++ < 12)
							printf(" '%s'(npc %d)", spawn.name.c_str(), spawn.npc);
					printf("\n");
				}
				run(200);
			}
			else if (verb == "goto") {
				// "D" that far south of our target facing north; "D DIR" with DIR n, s, e or w of it,
				// facing it.
				double d = std::max(std::atof(arg.c_str()), 6.0);
				char dir = arg.find(' ') != std::string::npos ? arg[arg.find(' ') + 1] : 's';
				float ox = dir == 'e' ? -d : dir == 'w' ? d : 0, oy = dir == 's' ? -d : dir == 'n' ? d : 0;
				float heading = dir == 's' ? 0 : dir == 'n' ? 256 : dir == 'e' ? 128 : 384;
				if (auto it = zone.Spawns().find(frontend.Target()); it != zone.Spawns().end() && frontend.ZoneScene())
					frontend.ZoneScene()->SetPlayerPosition(it->second.x + ox, it->second.y + oy, it->second.z, heading);
				run(1500);
			}
			else if (verb == "chase") {
				// Kept just south of our target, facing it, every 400 ms.
				uint64_t end = NowMs() + std::atoi(arg.c_str());
				while (NowMs() < end) {
					if (auto it = zone.Spawns().find(frontend.Target()); it != zone.Spawns().end() && frontend.ZoneScene())
						frontend.ZoneScene()->SetPlayerPosition(it->second.x, it->second.y - 5, it->second.z, 0);
					run(400);
				}
			}
			else if (verb == "fwd") {
				InputEvent key;
				key.type = InputEvent::Type::Key;
				key.key = InputEvent::Key::W;
				key.scan = 0x11;
				frontend.OnEvent(key);
				run(std::atoi(arg.c_str()));
				key.type = InputEvent::Type::KeyUp;
				frontend.OnEvent(key);
				run(300);
			}
			else if (verb == "lclick") {
				frontend.LeftClickForTests(frontend.Target());
				run(2000);
			}
			else if (verb == "rclick") {
				frontend.RightClickForTests(frontend.Target());
				run(2000);
			}
			else if (verb == "casts")
				TryCasts(frontend, "here");
			else if (verb == "drop" || verb == "pickup") {
				// The cursor's item onto the ground under us, or the nearest thing there picked up.
				ZoneSession &session = frontend.ZoneForTests();
				if (verb == "drop" && !arg.empty()) {
					// "drop MODEL": one of that model under us, in our view alone.
					const ZoneProfile &me = zone.Profile();
					if (ZoneView *scene = frontend.ZoneScene())
						scene->AddGroundItem(0x7fff0000, arg, me.x, me.y, me.z, 0);
					h.Snapshot("dropped"); // drawn, so put on the floor
				}
				else if (verb == "drop")
					session.DropCursorItem();
				else {
					uint32_t nearest = 0;
					float best = 20;
					const ZoneProfile &me = zone.Profile();
					for (const auto &[id, item] : zone.GroundItems())
						if (float d = std::hypot(item.x - me.x, item.y - me.y); d < best) {
							best = d;
							nearest = id;
						}
					if (nearest)
						session.PickUp(nearest);
				}
				run(1500);
				const ZoneView *view = frontend.ZoneScene();
				printf("[preview] %s: %zu on the ground, %zu drawn, %zu solid\n", verb.c_str(), zone.GroundItems().size(),
					view ? view->GroundItemsShown() : 0, view ? view->SolidGroundItems() : 0);
			}
			else if (verb == "close") {
				h.Key(InputEvent::Key::Escape);
				run(500);
			}
			else if (verb == "attack") {
				h.Key(InputEvent::Key::Enter);
				h.Type("/attack");
				h.Key(InputEvent::Key::Enter);
				run(300);
			}
			else if (verb == "answer") {
				const SidlWindow *dialog = frontend.Windows().Find("ConfirmationDialogBox");
				const SidlWindow::Control *button = dialog ? dialog->Find(arg == "yes" ? "Yes_Button" : "No_Button") : nullptr;
				if (!button || !frontend.Windows().Shown("ConfirmationDialogBox")) {
					printf("[preview] no question up\n");
					continue;
				}
				const SidlWindow::Control *text = dialog->Find("TextOutput");
				printf("[preview] question: %s\n", text ? text->text.c_str() : "");
				Rect area = frontend.ScreenArea();
				int x = area.x + button->rect.x + button->rect.w / 2, y = area.y + button->rect.y + button->rect.h / 2;
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
				frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
				run(1500);
			}
			else if (verb == "state")
				state(true);
			else if (verb == "where") {
				const ZoneView *view = frontend.ZoneScene();
				if (!view)
					continue;
				auto name = [&](uint16_t id) {
					auto it = zone.Spawns().find(id);
					return it != zone.Spawns().end() ? it->second.name : std::string("-");
				};
				ZoneMovement m = view->Movement();
				uint16_t horse = frontend.MountState().MountOf(zone.MySpawnId());
				printf("[preview] at %.1f, %.1f, %.1f heading %.0f speed %.3f, on '%s', profile boat '%s', our horse '%s'\n", m.y, m.x,
					m.z, m.heading, m.speed, name(view->Vehicle()).c_str(), zone.Profile().boat.c_str(), name(horse).c_str());
				render::Vec3 at;
				if (horse && view->SpawnPosition(horse, at))
					printf("[preview]   horse at %.1f, %.1f, %.1f, our saddle %.1f, %.1f, %.1f\n", at.x, at.y, at.z, view->SaddleForTests().x,
						view->SaddleForTests().y, view->SaddleForTests().z);
				for (const auto &[id, spawn] : zone.Spawns()) {
					if ((spawn.race != 72 && spawn.race != 73 && spawn.race != 114 && spawn.race != 141) || !view->SpawnPosition(id, at))
						continue;
					float away = std::hypot(at.x - m.y, at.y - m.x);
					if (away > 20000)
						continue;
					printf("[preview]   boat '%s' at %.1f, %.1f, %.1f, %.0f away, carrying", spawn.name.c_str(), at.x, at.y, at.z, away);
					for (const auto &[other, who] : zone.Spawns())
						if (view->VehicleOf(other) == id) {
							render::Vec3 on;
							view->SpawnPosition(other, on);
							printf(" '%s' (%.1f, %.1f, %.1f from its center)", who.name.c_str(), on.x - at.x, on.y - at.y, on.z - at.z);
						}
					printf("\n");
				}
			}
			else if (verb == "ship") {
				uint16_t nearest = 0;
				float best_d = 1e30f;
				const ZoneProfile &me = zone.Profile();
				for (const auto &[id, spawn] : zone.Spawns())
					if ((spawn.race == 72 || spawn.race == 73 || spawn.race == 114) && spawn.name.rfind(arg == verb ? "" : arg, 0) == 0) {
						float d = std::hypot(spawn.x - me.x, spawn.y - me.y);
						if (d < best_d) {
							best_d = d;
							nearest = id;
						}
					}
				printf("[preview] onto %u\n", nearest);
				if (nearest && frontend.ZoneScene())
					frontend.ZoneScene()->PutOnVehicle(nearest, me.x, me.y, me.z, me.heading);
				run(1000);
			}
			else if (verb == "aboard") {
				ZoneView *view = frontend.ZoneScene();
				uint16_t boat = view ? view->Vehicle() : 0;
				render::Vec3 at;
				if (!boat || !view->SpawnPosition(boat, at)) {
					printf("[preview] not on a boat\n");
					continue;
				}
				int ms = std::atoi(arg.c_str());
				for (int t = 0; t < ms; t += 500) {
					run(500);
					ZoneMovement m = view->Movement();
					view->SpawnPosition(boat, at);
					render::Vec3 saddle = view->SaddleForTests();
					ZoneView::SpawnDebug debug;
					view->SpawnStats(boat, debug);
					printf("[preview]   boat at %.1f, %.1f, %.1f heading %.0f; we're %.2f across and %.1f up from it, heading %.0f, "
					       "our Position %.2f across from our feet, on '%s'\n",
						at.x, at.y, at.z, debug.heading, std::hypot(m.y - at.x, m.x - at.y), m.z - at.z, m.heading,
						std::hypot(saddle.x - m.y, saddle.y - m.x), view->Vehicle() ? zone.Spawns().at(view->Vehicle()).name.c_str() : "-");
				}
			}
			else if (verb == "doors") {
				std::set<std::string> kinds;
				for (const ZoneDoor &d : zone.Doors())
					kinds.insert(d.name + "/" + std::to_string(d.type) + "/" + std::to_string(d.param));
				for (const std::string &k : kinds)
					printf("[preview] zone door %s\n", k.c_str());
				for (const ZonePoint &p : zone.ZonePoints())
					printf("[preview] zone point %u to zone %u\n", p.index, p.zone);
			}
			else if (verb == "door") {
				ZoneView *view = frontend.ZoneScene();
				if (!view || zone.Doors().empty()) {
					printf("[preview] no doors here\n");
					continue;
				}
				ZoneMovement m = view->Movement();
				std::vector<ZoneDoor> doors = zone.Doors();
				int type = 0, param = 0;
				char model[32] = "";
				std::sscanf(arg.c_str(), "%d %d %31s", &type, &param, model);
				ZoneDoor door = doors.front();
				for (const ZoneDoor &d : doors)
					if (d.name == model)
						door = d;
				door.id = 250;
				door.type = static_cast<uint8_t>(type);
				door.param = static_cast<int16_t>(param);
				door.x = m.x;
				door.y = m.y;
				door.z = m.z - view->CenterHeight(zone.MySpawnId());
				door.incline = 0;
				door.open = 0;
				doors.push_back(door);
				printf("[preview] door %s type %u parameter %d under us\n", door.name.c_str(), door.type, door.param);
				view->SetDoors(doors, NowMs());
				run(2500);
				view->SetDoors(zone.Doors(), NowMs());
				run(200);
			}
			else if (verb == "snap")
				h.Snapshot(arg);
			else
				printf("[preview] unknown step %s\n", verb.c_str());
		}
		state(true);
		if (zone.Self().stance != 110) { // a bot may have left us sitting, and /sit would stand us up
			h.Key(InputEvent::Key::Enter);
			h.Type("/sit");
			h.Key(InputEvent::Key::Enter);
			run(500);
		}
		h.Key(InputEvent::Key::Enter);
		h.Type("/camp");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([&] {
			chat();
			return zone.GetState() == ZoneSession::State::LoggedOut;
		}, 45000);
		chat();
		printf("[preview] camped\n");
		return 0;
	}

	// Against a live server, as a guild's leader: the guild commands and their messages, the MOTD,
	// and last /guilddelete's question answered yes (the guild goes, and our spawn leaves it).
	int GuildTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ZoneSession &zone = frontend.Zone();
		frontend.ToggleDebugMenu();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 900);
			chat();
		};
		auto state = [&](const char *when) {
			const ZoneProfile &me = zone.Profile();
			printf("[preview] %s: profile guild %d rank %d, spawn guild %d rank %d, '%s'\n", when, me.guild_id, me.guild_rank,
				zone.Self().guild_id, zone.Self().guild_rank, zone.GuildName(zone.Self().guild_id).c_str());
		};
		h.RunUntil([] { return false; }, 1500); // the MOTD asked for on entering
		chat();
		state("entered");
		for (const char *line : {"/guildstatus", "/guildinvite", "/guildinvite Nobodyhere", "/guildinvite Replaytest",
			"/guildremove", "/guildremove Replaytest", "/guildleader", "/guildwar Nobodyhere 30", "/guildpeace Nobodyhere",
			"/guildmotd Gnomebrew guild test", "/guildmotd"})
			type(line);
		h.Key(InputEvent::Key::F1); // ourselves
		type("/guildstatus");
		type("/guildinvite");
		type("/guilddelete");
		const SidlWindow *dialog = windows.Find("ConfirmationDialogBox");
		const SidlWindow::Control *output = dialog ? dialog->Find("TextOutput") : nullptr;
		printf("[preview] dialog %s: '%s'\n", windows.Shown("ConfirmationDialogBox") ? "up" : "down",
			output ? output->text.c_str() : "");
		if (const SidlWindow::Control *yes = dialog ? dialog->Find("Yes_Button") : nullptr) {
			Rect area = frontend.ScreenArea();
			int x = area.x + yes->rect.x + yes->rect.w / 2, y = area.y + yes->rect.y + yes->rect.h / 2;
			printf("[preview] click Yes\n");
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
		}
		h.RunUntil([] { return false; }, 2500);
		chat();
		printf("[preview] dialog %s\n", windows.Shown("ConfirmationDialogBox") ? "up" : "down");
		state("after delete");
		type("/guildstatus");
		type("/guildmotd");
		type("/sit"); // CEverQuest_Camp: sitting
		type("/camp");
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		chat();
		printf("[preview] camped\n");
		return 0;
	}

	// Replay "boats": standing on a boat (vehicle.h). Every half second, the boat under us
	// (AttachedEntity), where we are and where the boats near us are; snapshots; then, on a race 141
	// boat, its helm taken (as the zone's yes would) and the forward key held: the boat and we on it go.
	int BoatsTest(FrontEnd &frontend, Harness &h, int seconds)
	{
		const ZoneSession &zone = frontend.Zone();
		ZoneView *view = frontend.ZoneScene();
		size_t chat_seen = 0;
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto report = [&](const char *when) {
			ZoneMovement me = view->Movement();
			uint16_t on = view->Vehicle();
			auto stats = view->Stats();
			printf("[preview] %s: at %.1f, %.1f, %.1f heading %.0f, floor %s%.1f, on %u '%s' (transactions %s), profile boat '%s', model '%s'\n",
				when, me.y, me.x, me.z, me.heading, stats.have_floor ? "" : "none ", stats.floor_z, on,
				zone.Spawns().count(on) ? zone.Spawns().at(on).name.c_str() : "", frontend.OkToTransactForTests() ? "fine" : "refused",
				zone.Profile().boat.c_str(),
				view->Model() ? (view->Model()->Code() + " " + std::to_string(view->Model()->MaxZ() - view->Model()->MinZ()) + " tall").c_str() : "");
			for (const auto &[id, spawn] : zone.Spawns()) {
				if (spawn.race != 72 && spawn.race != 73 && spawn.race != 114 && spawn.race != 141)
					continue;
				ZoneView::SpawnDebug debug;
				if (!view->SpawnStats(id, debug))
					continue;
				float dx = debug.feet.y - me.x, dy = debug.feet.x - me.y;
				if (dx * dx + dy * dy > 300 * 300)
					continue;
				printf("[preview]   boat %u %s race %u model '%s' at %.1f, %.1f, %.1f\n", id, spawn.name.c_str(), spawn.race,
					debug.model.c_str(), debug.feet.x, debug.feet.y, debug.feet.z);
			}
		};
		report("in");
		TryCasts(frontend, view->Vehicle() ? "on a boat" : "ashore");
		h.Snapshot("b0-in");
		// Not on one: onto the nearest ship as DoMainLoop does zoning in with its name in the profile
		// (our position, the world's, taken in the boat's frame misses it: then its center 25 up).
		if (!view->Vehicle()) {
			uint16_t nearest = 0;
			float best = 1e30f;
			ZoneMovement me = view->Movement();
			for (const auto &[id, spawn] : zone.Spawns()) {
				if (spawn.race != 72 && spawn.race != 73 && spawn.race != 114)
					continue;
				float d = (spawn.x - me.x) * (spawn.x - me.x) + (spawn.y - me.y) * (spawn.y - me.y);
				if (d < best) {
					best = d;
					nearest = id;
				}
			}
			if (nearest) {
				printf("[preview] onto %u %s\n", nearest, zone.Spawns().at(nearest).name.c_str());
				const ZoneProfile &p = zone.Profile();
				view->PutOnVehicle(nearest, p.x, p.y, p.z, p.heading);
				h.RunUntil([] { return false; }, 300);
				report("put on");
				TryCasts(frontend, "on the ship");
				h.Snapshot("b0-put-on");
			}
		}
		for (int ms = 500; ms <= seconds * 1000; ms += 500) {
			h.RunUntil([] { return false; }, 500);
			chat();
			if (ms % 2000 == 0)
				report((std::to_string(ms / 1000) + " s").c_str());
		}
		h.Snapshot("b1-later");
		uint16_t on = view->Vehicle();
		// A ship given the update of one sailing (then turning as it goes, then stopped): we, and our
		// horse when the recording has us on one, stay where we were on it.
		if (on && zone.Spawns().count(on) && zone.Spawns().at(on).race != 141) {
			ZoneSession &inject_to = frontend.ZoneForTests();
			auto sail = [&](float speed, int turn, int halves) {
				ZoneView::SpawnDebug debug;
				render::Vec3 at;
				if (!view->SpawnStats(on, debug) || !view->SpawnPosition(on, at))
					return;
				uint8_t body[19] = {1}; // a count, then SpawnPositionUpdate_Struct
				int16_t y = static_cast<int16_t>(at.x), x = static_cast<int16_t>(at.y), z = static_cast<int16_t>(at.z * 10);
				memcpy(body + 4, &on, 2);
				body[6] = static_cast<uint8_t>(static_cast<int8_t>(speed * 10));
				body[7] = static_cast<uint8_t>(static_cast<int>(debug.heading / 2) & 0xff);
				body[8] = static_cast<uint8_t>(static_cast<int8_t>(turn));
				memcpy(body + 9, &y, 2);
				memcpy(body + 11, &x, 2);
				memcpy(body + 13, &z, 2);
				inject_to.InjectReplayPacket(ZoneOp::MobUpdate, body, sizeof(body));
				uint16_t horse = frontend.MountState().MountOf(zone.MySpawnId());
				for (int i = 0; i < halves; ++i) {
					h.RunUntil([] { return false; }, 500);
					ZoneMovement m = view->Movement();
					view->SpawnStats(on, debug);
					view->SpawnPosition(on, at);
					render::Vec3 saddle = view->SaddleForTests(), steed = saddle;
					if (horse)
						view->SpawnPosition(horse, steed);
					printf("[preview]   ship at %.1f, %.1f heading %.0f; our feet %.2f across from it, %.2f up, heading %.0f off its; "
					       "%s our Position %.2f across from our horse; on %u\n",
						at.x, at.y, debug.heading, std::hypot(m.y - at.x, m.x - at.y), m.z - at.z,
						std::fmod(m.heading - debug.heading + 1024, 512.0), horse ? "riding," : "on foot,",
						std::hypot(saddle.x - steed.x, saddle.y - steed.y), view->Vehicle());
				}
			};
			printf("[preview] sailing %u\n", on);
			sail(1, 0, 6);
			sail(1, 3, 6);
			h.Snapshot("b2-sailing");
			sail(0, 0, 2);
		}
		if (on && zone.Spawns().count(on) && zone.Spawns().at(on).race == 141) {
			view->Steer(on); // HandleWorldMessage's 0x4126 yes
			printf("[preview] steering %u\n", view->Steered());
			InputEvent forward;
			forward.type = InputEvent::Type::Key;
			forward.key = InputEvent::Key::W;
			forward.scan = 0x11;
			frontend.OnEvent(forward);
			for (int i = 0; i < 6; ++i) {
				h.RunUntil([] { return false; }, 500);
				ZoneMovement boat = view->SteeredMovement();
				printf("[preview]   boat at %.1f, %.1f, %.1f speed %.2f; ", boat.y, boat.x, boat.z, boat.speed);
				report("steering");
			}
			// And turning left as it goes: we turn with it.
			InputEvent left;
			left.type = InputEvent::Type::Key;
			left.key = InputEvent::Key::A;
			left.scan = 0x1e;
			frontend.OnEvent(left);
			for (int i = Friends::Slots - 4; i < Friends::Slots; ++i) {
				h.RunUntil([] { return false; }, 500);
				ZoneMovement boat = view->SteeredMovement();
				printf("[preview]   boat at %.1f, %.1f heading %.0f; ", boat.y, boat.x, boat.heading);
				report("turning");
			}
			left.type = InputEvent::Type::KeyUp;
			frontend.OnEvent(left);
			forward.type = InputEvent::Type::KeyUp;
			frontend.OnEvent(forward);
			h.RunUntil([] { return false; }, 1000);
			report("stopped");
			h.Snapshot("b2-steered");
		}
		chat();
		return 0;
	}

	// Replay "friends": /friends and /ignore typed, the lists kept in the character's ini; a tell, an
	// emote and a /random from someone ignored left out (and heard again once they're not); /who all
	// friend; the friends window: its lists, a name typed into the ignore page's box and Enter, a row
	// selected and Delete, the Who and Contact buttons.
	// A multi-line edit box (CEditWnd with style 0x10000): the book window's Page0 made editable
	// for the test, its text wrapped into lines, Shift+Home and Shift+End on a line, clicks on a
	// row (and past a line's end), a drag across lines, typing past the bottom (the box follows
	// the caret), and the page as the book has it (not editable: no focus).
	int MultilineTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		windows.Show("BookWindow", true);
		windows.Raise("BookWindow");
		h.RunUntil([] { return false; }, 200);
		SidlWindow *book = windows.Find("BookWindow");
		SidlWindow::Control *page = book ? book->Find("Page0") : nullptr;
		if (!page) {
			printf("[preview] no Page0\n");
			return 1;
		}
		printf("[preview] Page0 editable %d, typing %d\n", page->editable, book->Typing());
		page->editable = true;
		page->max_chars = 2000;
		page->text = "The quick brown fox jumps over the lazy dog and keeps on running.\nA second paragraph.";
		book->Focus("Page0");
		h.Render();
		auto state = [&](const char *when) {
			h.Render();
			std::string lines;
			for (size_t i = 0; i < page->edit_lines.size(); ++i)
				lines += (i ? "," : "") + std::to_string(page->edit_lines[i]);
			printf("[preview] %s: lines [%s], selection %d..%d (caret at %s, line end %d), scroll %d of %d\n", when,
				lines.c_str(), page->edit_start, page->edit_end, page->edit_caret_end ? "end" : "start",
				page->edit_line_end, page->scroll_pos, page->scroll_max);
		};
		auto key = [&](int scan, bool shift) {
			InputEvent e;
			e.type = InputEvent::Type::Key;
			e.scan = scan;
			e.shift = shift;
			book->OnKey(e);
			h.Render();
		};
		auto mouse = [&](InputEvent::Type type, int x, int y, bool shift = false) {
			InputEvent e{type, x, y};
			e.shift = shift;
			windows.OnMouse(e, NowMs());
			h.Render();
		};
		state("set");
		key(0xc7, true); // Shift+Home: the start of the last line
		state("Shift+Home");
		key(0xcb, true); // Shift+Left, into the line before
		key(0xc7, true);
		state("Shift+Left, Shift+Home");
		key(0xcf, true); // Shift+End: that line's end (the next line's start, shown at this one's end)
		state("Shift+End");
		const Rect &c = page->client;
		int h1 = page->edit_line_h;
		mouse(InputEvent::Type::MouseDown, c.x + 20, c.y + h1 + h1 / 2);
		mouse(InputEvent::Type::MouseUp, c.x + 20, c.y + h1 + h1 / 2);
		state("click on row 1, 20 in");
		mouse(InputEvent::Type::MouseDown, c.Right() - 1, c.y + h1 / 2);
		mouse(InputEvent::Type::MouseUp, c.Right() - 1, c.y + h1 / 2);
		state("click right of row 0's text");
		mouse(InputEvent::Type::MouseDown, c.x + 5, c.y + h1 / 2);
		mouse(InputEvent::Type::MouseMove, c.x + 40, c.y + 2 * h1 + h1 / 2);
		mouse(InputEvent::Type::MouseUp, c.x + 40, c.y + 2 * h1 + h1 / 2);
		state("drag from row 0 to row 2");
		h.Snapshot("e1-multiline-selection");
		book->Focus("Page0");
		// To the end and type lines past the bottom.
		page->edit_start = page->edit_end = static_cast<int>(page->text.size());
		for (int i = 0; i < 40; ++i) {
			InputEvent ch;
			ch.type = InputEvent::Type::Char;
			for (char c2 : std::string(" more words")) {
				ch.ch = static_cast<uint32_t>(c2);
				book->OnKey(ch);
			}
			h.Render();
		}
		h.RunUntil([] { return false; }, 100);
		state("typed past the bottom");
		h.Snapshot("e2-multiline-scrolled");
		page->editable = false;
		book->Focus("");
		mouse(InputEvent::Type::MouseDown, c.x + 20, c.y + h1 / 2);
		mouse(InputEvent::Type::MouseUp, c.x + 20, c.y + h1 / 2);
		printf("[preview] not editable: typing %d\n", book->Typing());
		return 0;
	}

	// The chat windows (CChatManager): the main one's menu, a new window, a filter sending tells
	// there, a rename through the text entry, Always Chat Here, a default channel, what the UI ini
	// keeps, and closing it.
	int ChatWindowsTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ChatManager &chats = frontend.Chats();
		ZoneSession &inject_to = frontend.ZoneForTests();
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		h.RunUntil([] { return false; }, 300);
		auto state = [&](const char *when) {
			printf("[preview] %s: %d slots, active %d, locked %d, map say %d tell %d\n", when, chats.Count(),
				chats.ActiveIndex(), chats.Locked(), chats.ChannelMap(0), chats.ChannelMap(1));
			for (int i = 0; i < chats.Count(); ++i)
				if (const ChatManager::Window *w = chats.At(i))
					printf("[preview]   %d '%s' title '%s' %s, channel %d tell '%s' language %d, %zu lines\n", i,
						w->screen.c_str(), chats.Title(i).c_str(), windows.Shown(w->screen) ? "shown" : "hidden",
						w->channel, w->tell_target.c_str(), w->language, w->chat->Lines().size());
				else
					printf("[preview]   %d freed\n", i);
		};
		auto last_line = [&](int index) {
			const ChatManager::Window *w = chats.At(index);
			return w && !w->chat->Lines().empty() ? w->chat->Lines().back().text : std::string("(none)");
		};
		auto at = [](const Rect &r) { return std::make_pair(r.x + r.w / 2, r.y + r.h / 2); };
		auto move = [&](const Rect &r) {
			auto [x, y] = at(r);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.Update(NowMs());
			h.RunUntil([] { return false; }, 50);
		};
		auto pick = [&](const Rect &r) {
			auto [x, y] = at(r);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			frontend.Update(NowMs());
			h.RunUntil([] { return false; }, 100);
		};
		// A right press on the window's output (not one of its controls that takes it).
		auto menu = [&](const std::string &screen) {
			const SidlWindow *w = windows.Find(screen);
			if (!w)
				return false;
			const Rect &c = w->Root().client;
			int px = -1, py = -1;
			for (int y = c.y + 4; y < c.Bottom() && px < 0; y += 3)
				for (int x = c.x + 4; x < c.Right() && px < 0; x += 3)
					if (!w->InteractiveAt(x, y) && windows.ScreenAt(x, y) == screen)
						px = x, py = y;
			frontend.OnEvent({InputEvent::Type::MouseMove, px, py});
			frontend.OnEvent({InputEvent::Type::RightDown, px, py});
			frontend.OnEvent({InputEvent::Type::RightUp, px, py});
			frontend.Update(NowMs());
			h.RunUntil([] { return false; }, 100);
			return windows.MenuOpen();
		};
		auto row = [&](int level, const std::string &text) {
			for (int r = 0; r < windows.MenuRows(level); ++r)
				if (windows.MenuRowText(level, r) == text)
					return r;
			printf("[preview] no '%s' at level %d\n", text.c_str(), level);
			return -1;
		};
		auto rows = [&](int level) {
			std::string out;
			for (int r = 0; r < windows.MenuRows(level); ++r)
				out += (r ? " | " : "") + windows.MenuRowText(level, r);
			return out;
		};
		// The path's items in turn: the submenus opened by moving over them, the last picked.
		auto choose = [&](const std::string &screen, std::vector<std::string> path) {
			if (!menu(screen)) {
				printf("[preview] no menu on %s\n", screen.c_str());
				return;
			}
			for (size_t level = 0; level < path.size(); ++level) {
				int r = row(static_cast<int>(level), path[level]);
				if (r < 0) {
					windows.CloseMenus();
					return;
				}
				if (level + 1 < path.size()) {
					move(windows.MenuRowRect(static_cast<int>(level), r));
					printf("[preview] %s > %s: %s\n", screen.c_str(), path[level].c_str(), rows(static_cast<int>(level) + 1).c_str());
				}
				else
					pick(windows.MenuRowRect(static_cast<int>(level), r));
			}
		};
		auto tell = [&](const std::string &text) {
			std::string me = frontend.Zone().Profile().name, who = "Somebody";
			std::vector<uint8_t> body(136 + text.size() + 1, 0);
			memcpy(&body[0], me.c_str(), me.size());
			memcpy(&body[64], who.c_str(), who.size());
			uint16_t channel = 7, skill = 100;
			memcpy(&body[130], &channel, 2);
			memcpy(&body[134], &skill, 2);
			memcpy(&body[136], text.c_str(), text.size());
			inject_to.InjectReplayPacket(ZoneOp::ChannelMessage, body.data(), body.size());
			h.RunUntil([] { return false; }, 300);
		};

		state("start");
		if (menu(ChatManager::MainScreen)) {
			printf("[preview] main menu: %s\n", rows(0).c_str());
			h.Snapshot("c1-chat-menu");
			windows.CloseMenus();
		}
		choose(ChatManager::MainScreen, {"New Chat Window"});
		state("new window");
		windows.MoveTo("Chat 1", 20, 60);
		h.RunUntil([] { return false; }, 100);
		choose("Chat 1", {"Filters", "Tell"});
		printf("[preview] Chat 1 says: %s\n", last_line(1).c_str());
		tell("are you there?");
		printf("[preview] main's last: %s; Chat 1's last: %s\n", last_line(0).c_str(), last_line(1).c_str());
		h.Snapshot("c2-tell-in-chat1");
		choose("Chat 1", {"Filters", "Spells", "Worn Off"});
		printf("[preview] Chat 1 says: %s (worn off to %d)\n", last_line(1).c_str(), chats.ChannelMap(39));
		choose("Chat 1", {"Channel", "Group"});
		printf("[preview] Chat 1 says: %s\n", last_line(1).c_str());
		choose("Chat 1", {"Always Chat Here"});
		printf("[preview] Chat 1 says: %s\n", last_line(1).c_str());
		choose("Chat 1", {"Rename Window"});
		printf("[preview] text entry %s\n", windows.Shown(TextEntry::Screen) ? "shown" : "hidden");
		h.Snapshot("c3-rename");
		h.Type("Tells");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([] { return false; }, 100);
		state("renamed, group, locked");
		// Enter opens the locked window's input.
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([] { return false; }, 100);
		printf("[preview] Enter: typing in %d\n", chats.TypingIndex());
		h.Key(InputEvent::Key::Escape);
		choose("Chat 1", {"Filters", "Tell"});
		printf("[preview] Chat 1 says: %s\n", last_line(1).c_str());
		// Hit Modes: melee lines (OP_Damage) between us and the nearest NPC, in each mode.
		{
			const ZoneSession &zone = frontend.Zone();
			uint16_t me = zone.MySpawnId(), npc = 0;
			float best = 0;
			for (const auto &[id, spawn] : zone.Spawns()) {
				float d = std::hypot(spawn.x - zone.Self().x, spawn.y - zone.Self().y);
				if (spawn.npc == 1 && id != me && (!npc || d < best))
					npc = id, best = d;
			}
			auto hit = [&](uint16_t from, uint16_t to, int32_t damage) {
				uint8_t body[24] = {};
				memcpy(&body[0], &to, 2);
				memcpy(&body[2], &from, 2);
				body[4] = 1; // 1H slashing
				memcpy(&body[8], &damage, 4);
				inject_to.InjectReplayPacket(ZoneOp::Damage, body, sizeof(body));
				h.RunUntil([] { return false; }, 100);
				printf("[preview]   %d -> %d for %d: %s\n", from, to, damage, last_line(0).c_str());
			};
			if (menu(ChatManager::MainScreen)) {
				int r = row(0, "Hit Modes");
				if (r >= 0) {
					move(windows.MenuRowRect(0, r));
					printf("[preview] Hit Modes: %s\n", rows(1).c_str());
				}
				windows.CloseMenus();
			}
			printf("[preview] npc %d at %.0f\n", npc, best);
			auto hits = [&] {
				hit(me, npc, 12);
				hit(me, npc, 0);
				hit(npc, me, 7);
				hit(npc, me, -2);
			};
			hits();
			for (auto [which, value] : {std::pair{"Your Hits", "Abbreviated"}, {"Your Misses", "Abbreviated"},
			         {"You Being Hit", "Number Only"}, {"You Being Missed", "Miss Only"}}) {
				choose(ChatManager::MainScreen, {"Hit Modes", which, value});
				printf("[preview] main says: %s\n", last_line(0).c_str());
			}
			hits();
		}
		frontend.SaveUiLayoutForTests();
		IniFile ini;
		if (ini.Load(frontend.UiLayoutPath()))
			for (const char *key : {"NumWindows", "LockedActiveWindow", "ChatWindow1_Language", "ChatWindow1_DefaultChannel",
			         "ChatWindow1_Name", "ChatWindow0_Name", "ChannelMap1", "ChannelMap39", "HitMode0", "HitMode1", "HitMode2", "HitMode3"})
				printf("[preview] [ChatManager] %s=%s\n", key, ini.Get("ChatManager", key, "(none)").c_str());
		choose("Chat 1", {"Window", "Close"});
		state("closed");
		choose(ChatManager::MainScreen, {"New Chat Window"});
		state("another");
		return 0;
	}

	int LadderTest(FrontEnd &frontend, Harness &h)
	{
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		ZoneView *view = frontend.ZoneScene();
		if (!view)
			return 1;
		const render::ZoneObject *ladder = nullptr;
		for (const render::ZoneObject &o : view->SceneForTests().Objects())
			if (o.type == 6) {
				ladder = &o;
				break;
			}
		if (!ladder) {
			printf("[preview] no ladder in this zone\n");
			return 0;
		}
		float r = ladder->radius * ladder->scale;
		printf("[preview] ladder %s at %.1f %.1f %.1f heading %.1f radius %.1f\n", ladder->actor.c_str(), ladder->position.x,
			ladder->position.y, ladder->position.z, ladder->heading, r);
		auto where = [&](const char *what) {
			ZoneMovement m = view->Movement();
			printf("[preview] %s: at %.1f %.1f %.1f (server x y z) heading %.1f, climbing %d\n", what, m.x, m.y, m.z,
				m.heading, view->Climbing() ? 1 : 0);
		};
		frontend.ToggleDebugMenu();
		h.RunUntil([] { return false; }, 500);
		// Far away, then beside its top.
		printf("[preview] get on from here: %d\n", view->GetOnLadder(*ladder));
		chat();
		view->MoveToSafePoint(ladder->position.y, ladder->position.x + 30, ladder->position.z + r + 5);
		h.RunUntil([] { return false; }, 300);
		where("30 off");
		printf("[preview] get on: %d\n", view->GetOnLadder(*ladder));
		view->MoveToSafePoint(ladder->position.y + 3, ladder->position.x, ladder->position.z + r);
		h.RunUntil([] { return false; }, 300);
		where("by its top");
		printf("[preview] get on: %d\n", view->GetOnLadder(*ladder));
		where("got on");
		h.Snapshot("l1-ladder");
		for (int i = 0; i < 6; ++i) {
			h.RunUntil([] { return false; }, 250);
			where(("after " + std::to_string((i + 1) * 250) + " ms").c_str());
		}
		chat();
		return 0;
	}

	int VehicleTest(FrontEnd &frontend, Harness &h)
	{
		// IFoundMyVehicle: our boat not in the zone, MSG_LOCATE_VEHICLE and the game held; 0x40a2 for
		// it asks to zone ("vehicle_xfr"); for another boat, nothing.
		ZoneSession &zone = frontend.ZoneForTests();
		std::vector<std::string> sent;
		zone.SetLogger([&](const std::string &line) {
			if (line.find("[zone] -> ") == 0)
				sent.push_back(line.substr(10));
		});
		h.RunUntil([] { return false; }, 1000);
		auto report = [&](const char *what) {
			printf("[preview] %s: loading %d, boat '%s', sent:", what, frontend.ZoneLoadingForTests() ? 1 : 0,
				zone.Profile().boat.c_str());
			for (const std::string &s : sent)
				if (s.rfind("OP_ClientUpdate", 0) != 0)
					printf(" [%s]", s.c_str());
			printf("\n");
			sent.clear();
		};
		report("before");
		zone.SetBoat("Stormbreaker00");
		frontend.FindMyVehicleForTests();
		h.RunUntil([] { return false; }, 1000);
		size_t updates = 0;
		for (const std::string &s : sent)
			updates += s.rfind("OP_ClientUpdate", 0) == 0;
		printf("[preview] waiting: %zu position updates in a second\n", updates);
		report("locating");
		auto found = [&](const char *name, uint32_t to) {
			uint8_t body[0x44] = {};
			std::memcpy(body, name, std::min<size_t>(std::strlen(name), 63));
			std::memcpy(body + 0x40, &to, 4);
			zone.InjectReplayPacket(0x40a2, body, sizeof(body));
			h.RunUntil([] { return false; }, 500);
		};
		found("Sirensbane00", 69);
		report("another boat found");
		found("#Stormbreaker01", 69);
		report("ours found");
		return 0;
	}

	int FallTest(FrontEnd &frontend, Harness &h)
	{
		// CheckForUnderFloor: put under the zone's underworld, back to the safe point with 1279.
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		ZoneView *view = frontend.ZoneScene();
		if (!view)
			return 1;
		const ZoneInfo &info = frontend.ZoneForTests().Info();
		auto where = [&](const char *what) {
			ZoneMovement m = view->Movement();
			printf("[preview] %s: at %.1f %.1f %.1f (server x y z)\n", what, m.x, m.y, m.z);
		};
		h.RunUntil([] { return false; }, 1000);
		printf("[preview] zone %s: underworld %.1f, safe point %.1f %.1f %.1f\n", info.short_name.c_str(), info.underworld,
			info.safe_x, info.safe_y, info.safe_z);
		where("start");
		ZoneMovement m = view->Movement();
		view->SetPlayerPosition(m.x, m.y, info.underworld - 50, m.heading);
		h.RunUntil([] { return false; }, 50);
		where("put under the world");
		h.RunUntil([] { return false; }, 1000);
		where("a second later");
		chat();
		// A Sentinel (spell 299, target type 8: set down on its target) on us, then walking: every 2 s
		// HitActor names us while we move.
		ZoneMissile sentinel;
		ZoneMovement at = view->Movement();
		sentinel.x = at.x;
		sentinel.y = at.y;
		sentinel.z = at.z;
		sentinel.source = sentinel.target = frontend.ZoneForTests().MySpawnId();
		sentinel.object = 299;
		sentinel.kind = 9;
		sentinel.model = "IT63";
		view->LaunchMissile(sentinel);
		// The missiles go on as the world's drawn (RealRender_World).
		auto run = [&](int ms) {
			for (int t = 0; t < ms; t += 250) {
				h.RunUntil([] { return false; }, 250);
				h.Snapshot("f-sentinel");
			}
		};
		run(2500);
		printf("[preview] standing by the sentinel: %zu missiles\n", view->Flying().All().size());
		chat();
		h.Key(InputEvent::Key::Up);
		for (int i = 1; i <= 5; ++i) {
			run(1000);
			where(("walking " + std::to_string(i) + " s").c_str());
			chat();
		}
		h.KeyUp(InputEvent::Key::Up);
		return 0;
	}

	int BreathTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		ZoneSession &zone = frontend.ZoneForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto state = [&](const char *what) {
			const SidlWindow *wnd = windows.Find("BreathWindow");
			std::string text;
			int gauge = frontend.Values().Gauge(8, text);
			printf("[preview] %s: breath window %d, gauge %d (air %d of %d), HP %d\n", what,
				wnd && windows.Shown("BreathWindow") ? 1 : 0, gauge, frontend.Values().air_supply,
				frontend.Values().max_air_supply, frontend.Values().CurHp());
		};
		frontend.ToggleDebugMenu();
		h.RunUntil([] { return false; }, 1500);
		chat();
		state("breathing");
		printf("[preview] the profile's air_remaining %d\n", zone.Profile().air_remaining);
		uint32_t zone_id = zone.Profile().zone_id;
		zone.EditProfile().zone_id = 171; // The Grey's no air, as far as CanIBreathe goes
		for (int s = 1; s <= 12; ++s) {
			h.RunUntil([] { return false; }, 1000);
			chat();
			if (s <= 2 || s % 3 == 0)
				state(("no air, " + std::to_string(s) + " s").c_str());
		}
		h.Snapshot("b1-breath");
		frontend.SetAirForTests(1); // nearly out
		for (int s = 1; s <= 4; ++s) {
			h.RunUntil([] { return false; }, 1000);
			chat();
			state(("drowning, " + std::to_string(s) + " s").c_str());
		}
		zone.EditProfile().zone_id = zone_id;
		h.RunUntil([] { return false; }, 1600);
		chat();
		state("air again");
		return 0;
	}

	// Replay "gems": the gems game (CGemsGameWnd): /gems, Start, the wave banner, the keys moving the
	// falling gem and not us, lines made by hand, pausing with a click on the field, a full top's game
	// over into the high scores (chs.dat in OUTDIR), Done, /gems twice and Escape.
	int GemsTest(FrontEnd &frontend, Harness &h, const std::string &out_dir)
	{
		WindowManager &windows = frontend.Windows();
		GemsGame &gems = frontend.GemsForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			chat();
		};
		auto command = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(300);
		};
		auto press = [&](const char *id) {
			const SidlWindow *wnd = windows.Find(GemsGame::Screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			if (!c) {
				printf("[preview] no %s\n", id);
				return;
			}
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + c->rect.h / 2;
			printf("[preview] click %s\n", id);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			run(100);
		};
		auto key = [&](int scan, bool down) {
			InputEvent event;
			event.type = down ? InputEvent::Type::Key : InputEvent::Type::KeyUp;
			event.scan = scan;
			frontend.OnEvent(event);
		};
		auto shown = [&](const char *id) {
			const SidlWindow *wnd = windows.Find(GemsGame::Screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			return c && c->visible ? 1 : 0;
		};
		auto state = [&](const char *what) {
			const SidlWindow *wnd = windows.Find(GemsGame::Screen);
			const SidlWindow::Control *score = wnd ? wnd->Find("GGW_ScoreNbr") : nullptr;
			printf("[preview] %s: shown %d active %d paused %d, state %d, score %d (label '%s'), wave %d, special %d, falling %d "
			       "at column %d; labels instructions %d paused %d banner %d gameover %d next %d special %d scores %d\n",
				what, windows.Shown(GemsGame::Screen) ? 1 : 0, gems.Active() ? 1 : 0, gems.Paused() ? 1 : 0, gems.State(),
				gems.Score(), score ? score->text.c_str() : "", gems.Wave(), gems.Special(), gems.Falling(), gems.FallingColumn(),
				shown("GGW_Instructions"), shown("GGW_Paused"), shown("GGW_LargeWave"), shown("GGW_GameOver"), shown("GGW_Next"),
				shown("GGW_Special"), shown("GGW_HighScores"));
		};
		auto field = [&] {
			for (int r = 0; r < GemsGame::Rows; ++r) {
				std::string row;
				for (int c = 0; c < GemsGame::Columns; ++c) {
					char cell[8];
					std::snprintf(cell, sizeof cell, "%4d", gems.Gem(c, r));
					row += cell;
				}
				printf("[preview]   row %2d:%s\n", r, row.c_str());
			}
		};
		auto where = [&] {
			const ZoneView *view = frontend.ZoneScene();
			ZoneMovement m = view ? view->Movement() : ZoneMovement{};
			return std::array<float, 3>{m.x, m.y, m.heading}; // where we are and which way we face
		};

		run(500);
		state("start");
		command("/gems");
		state("/gems");
		h.Snapshot("gems-instructions");
		press("GGW_StartButton");
		state("Start");
		run(1000);
		state("1 s on (the banner)");
		run(2500);
		state("3.5 s on");
		h.Snapshot("gems-playing");
		// Right twice, Left once: the falling gem moves, and we don't.
		auto before = where();
		int column = gems.FallingColumn();
		for (int scan : {0x20, 0x20, 0x1e}) {
			key(scan, true);
			run(120);
			key(scan, false);
			run(60);
		}
		printf("[preview] the falling gem's column %d -> %d (Right, Right, Left); we %s\n", column, gems.FallingColumn(),
			where() == before ? "didn't move or turn" : "moved or turned");
		// Back held: the fast drop.
		key(0x1f, true);
		run(600);
		key(0x1f, false);
		state("Back held 0.6 s");
		// Lines made by hand: three of a good gem (0x96) across the bottom, then four down the left
		// (its special, doubled points), then three of a bad one (0x99) on a diagonal.
		int score = gems.Score();
		for (int c = 0; c < GemsGame::Columns; ++c)
			for (int r = 0; r < GemsGame::Rows; ++r)
				gems.SetGem(c, r, -1);
		gems.SetGem(0, 11, 0x96);
		gems.SetGem(1, 11, 0x96);
		gems.LandForTests(2, 11, 0x96);
		printf("[preview] three 0x96 across: score %d -> %d, special %d, left %d %d %d\n", score, gems.Score(), gems.Special(),
			gems.Gem(0, 11), gems.Gem(1, 11), gems.Gem(2, 11));
		score = gems.Score();
		gems.SetGem(0, 11, 0x96);
		gems.SetGem(0, 10, 0x96);
		gems.SetGem(0, 9, 0x96);
		gems.LandForTests(0, 8, 0x96);
		printf("[preview] four 0x96 down: score %d -> %d, special %d\n", score, gems.Score(), gems.Special());
		score = gems.Score();
		gems.SetGem(5, 11, 0x99);
		gems.SetGem(6, 10, 0x99);
		gems.LandForTests(7, 9, 0x99);
		printf("[preview] three 0x99 diagonal: score %d -> %d, special %d\n", score, gems.Score(), gems.Special());
		state("after the lines");
		h.Snapshot("gems-special");
		// A click on the field pauses; the movement keys move us then.
		press("GGW_GameView");
		state("clicked the field");
		before = where();
		key(0x11, true);
		run(500);
		key(0x11, false);
		run(100);
		printf("[preview] Forward while paused: we %s\n", where() == before ? "didn't move or turn" : "moved or turned");
		press("GGW_GameView");
		state("clicked again");
		// Game over: the top full as the next gem comes. Start again (back to the instructions), Start.
		press("GGW_StartButton");
		state("Start while playing");
		press("GGW_StartButton");
		run(500);
		for (int c = 0; c < GemsGame::Columns; ++c)
			gems.SetGem(c, 0, 0x15);
		gems.SetGem(3, 11, 5);
		gems.SetGem(4, 11, 5);
		gems.LandForTests(5, 11, 5);
		state("the top full, a line scored");
		run(3500);
		state("3.5 s on");
		run(500);
		state("after game over");
		h.Snapshot("gems-highscores");
		field();
		{
			std::FILE *file = std::fopen((out_dir + "/chs.dat").c_str(), "rb");
			GemsGame::HighScore high[10];
			size_t read = file ? std::fread(high, sizeof high[0], 10, file) : 0;
			if (file)
				std::fclose(file);
			printf("[preview] chs.dat: %zu records; first %d wave %d '%s'\n", read, read ? high[0].score : 0, read ? high[0].wave : 0,
				read ? high[0].name : "");
		}
		h.Key(InputEvent::Key::Escape);
		run(200);
		state("Escape");
		press("GGW_DoneButton");
		state("Done");
		command("/gems");
		state("/gems");
		command("/gems");
		state("/gems again");
		return 0;
	}

	// Replay "timeleft": the time left window (CTimeLeftWnd) with a made-up session of 90 s handed
	// over as eqmain's +0x9b4 (TAKP's never sets one): its text and color as it counts down, a
	// snapshot; and one of 3700 s and one run past its end, on their own.
	int TimeLeftTest(FrontEnd &frontend, Harness &h)
	{
		const TimeLeftWindow &left = frontend.TimeLeftForTests();
		auto print = [&](const char *what, const TimeLeftWindow &w) {
			printf("[preview] %s: made %d active %d, '%s' color %06x\n", what, w.Made() ? 1 : 0, w.Active() ? 1 : 0, w.Text().c_str(),
				w.Color());
		};
		h.RunUntil([] { return false; }, 700);
		print("entered, 0.7 s", left);
		h.Snapshot("timeleft");
		h.RunUntil([] { return false; }, 2000);
		print("2.7 s", left);
		TimeLeftWindow hour;
		hour.Make(3700, 0);
		hour.Frame(600);
		print("3700 s, 0.6 s in", hour);
		TimeLeftWindow over;
		over.Make(1, 0);
		over.Frame(5000);
		print("1 s, 5 s in", over);
		return 0;
	}

	// The alarm window up as we enter, OK with 1 hour and 75 minutes, /played; then a 0 minute alarm
	// (OK pressed again from here) going off, its dialog, and Never show again saved.
	int AlarmTest(FrontEnd &frontend, Harness &h, const std::string &out_dir)
	{
		WindowManager &windows = frontend.Windows();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			chat();
		};
		auto press = [&](const char *screen, const char *control) {
			const SidlWindow *wnd = windows.Find(screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			if (!c) {
				printf("[preview] no %s\n", control);
				return;
			}
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + std::min(c->rect.h / 2, 30);
			printf("[preview] click %s\n", control);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			run(300);
		};
		auto box = [&](const char *id) -> SidlWindow::Control * {
			SidlWindow *wnd = windows.Find(AlarmWindow::Screen);
			return wnd ? wnd->Find(id) : nullptr;
		};
		auto dialog = [&] {
			const SidlWindow *wnd = windows.Find("ConfirmationDialogBox");
			const SidlWindow::Control *text = wnd ? wnd->Find("TextOutput") : nullptr;
			const SidlWindow::Control *ok = wnd ? wnd->Find("OK_Button") : nullptr;
			const SidlWindow::Control *yes = wnd ? wnd->Find("Yes_Button") : nullptr;
			printf("[preview] dialog shown %d, OK %d, Yes %d: %s\n", windows.Shown("ConfirmationDialogBox") ? 1 : 0,
				ok && ok->visible ? 1 : 0, yes && yes->visible ? 1 : 0, text ? text->text.c_str() : "");
		};
		frontend.ToggleDebugMenu();
		run(500);
		printf("[preview] alarm window shown %d\n", windows.Shown(AlarmWindow::Screen) ? 1 : 0);
		h.Snapshot("alarm");
		press(AlarmWindow::Screen, "ALRW_HoursEditbox");
		h.Type("1x23");
		press(AlarmWindow::Screen, "ALRW_MinutesEditbox");
		h.Type("75");
		printf("[preview] hours '%s', minutes '%s'\n", box("ALRW_HoursEditbox")->text.c_str(), box("ALRW_MinutesEditbox")->text.c_str());
		press(AlarmWindow::Screen, "ALRW_OkButton");
		printf("[preview] alarm window shown %d, armed %d, %d s left\n", windows.Shown(AlarmWindow::Screen) ? 1 : 0,
			frontend.AlarmForTests().Armed() ? 1 : 0, frontend.AlarmForTests().SecondsLeft());
		printf("[preview] > /played\n");
		h.Key(InputEvent::Key::Enter);
		h.Type("/played");
		h.Key(InputEvent::Key::Enter);
		run(500);
		box("ALRW_HoursEditbox")->text.clear();
		box("ALRW_MinutesEditbox")->text = "0";
		box("ALRW_NeverShowAgainCheckbox")->checked = true;
		frontend.AlarmForTests().Click(AlarmWindow::Screen, "ALRW_OkButton");
		printf("[preview] a 0 minute alarm: armed %d\n", frontend.AlarmForTests().Armed() ? 1 : 0);
		run(1500);
		printf("[preview] after 1.5 s: armed %d\n", frontend.AlarmForTests().Armed() ? 1 : 0);
		dialog();
		h.Snapshot("alarm-ended");
		press("ConfirmationDialogBox", "OK_Button");
		dialog();
		IniFile ini;
		ini.Load(out_dir + "/Gnomebrew.ini");
		printf("[preview] ShowAlarmWindow=%s\n", ini.Get("Defaults", "ShowAlarmWindow").c_str());
		return 0;
	}

	// The Load UI Skin window (the options' General page button), then /loadskin of each skin in
	// uifiles: the skin the UI's built from, the windows' missing children (IsAllValid), the chat, the
	// UI ini's UISkin; a window moved and /loadskin with and without Use INI keeping it or not.
	int SkinTest(FrontEnd &frontend, Harness &h, const std::string &eq_dir)
	{
		WindowManager &windows = frontend.Windows();
		frontend.ToggleDebugMenu();
		auto chat_all = [&] {
			for (const auto &line : frontend.Chat().Lines())
				printf("[preview] chat: %s\n", line.text.c_str());
		};
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			if (chat_seen > frontend.Chat().Lines().size())
				chat_seen = 0; // the chat windows were built again
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 300);
			chat_seen = 0;
			chat();
		};
		auto ui_skin = [&] {
			IniFile ini;
			ini.Load(frontend.UiLayoutPath());
			return ini.Get("Main", "UISkin");
		};
		auto report = [&](const std::string &what) {
			std::vector<std::string> missing = MissingWindowChildren(*frontend.DefinitionsForTests());
			bool valid = missing.empty();
			Rect player = windows.WindowRect("PlayerWindow");
			printf("[preview] %s: skin %s, UISkin=%s, %zu windows, valid %d (%zu missing), PlayerWindow at %d,%d %dx%d\n",
				what.c_str(), frontend.SkinName().c_str(), ui_skin().c_str(), windows.Count(), valid ? 1 : 0,
				missing.size(), player.x, player.y, player.w, player.h);
			for (size_t i = 0; i < missing.size() && i < 8; ++i)
				printf("[preview]   missing %s\n", missing[i].c_str());
		};
		chat();
		report("as we entered");
		// The options window's General page Load UI Skin button: the window up with the skins.
		frontend.LoadskinForTests().Activate();
		h.RunUntil([] { return false; }, 300);
		if (const SidlWindow *wnd = windows.Find(LoadskinWindow::Screen); wnd) {
			const SidlWindow::Control *list = wnd->Find("SkinList");
			const SidlWindow::Control *load = wnd->Find("LoadButton");
			const SidlWindow::Control *ini = wnd->Find("INIButton");
			printf("[preview] Load UI Skin shown %d, load enabled %d, Use INI %d, skins:", windows.Shown(LoadskinWindow::Screen) ? 1 : 0,
				load && load->enabled ? 1 : 0, ini && ini->checked ? 1 : 0);
			if (list)
				for (const auto &row : list->rows)
					printf(" %s", row.empty() ? "" : row[0].c_str());
			printf("\n");
			h.Render();
			h.Snapshot("skin-window");
			// The middle of the list clicked (a row: Load enabled), then Load: /loadskin "<row> 1".
			auto click_center = [&](const SidlWindow::Control *c) {
				Rect area = frontend.ScreenArea();
				int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + c->rect.h / 2;
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
				frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
				h.RunUntil([] { return false; }, 300);
			};
			if (list && load) {
				click_center(list);
				wnd = windows.Find(LoadskinWindow::Screen);
				list = wnd ? wnd->Find("SkinList") : nullptr;
				load = wnd ? wnd->Find("LoadButton") : nullptr;
				printf("[preview] list clicked: row %d (%s), load enabled %d\n", list ? list->selected_row : -1,
					list && list->selected_row >= 0 ? list->rows[list->selected_row][0].c_str() : "",
					load && load->enabled ? 1 : 0);
				h.Snapshot("skin-window-selected");
				if (load)
					click_center(load);
				h.RunUntil([] { return false; }, 300);
				chat();
				report("after Load");
				h.Render();
				h.Snapshot("skin-window-loaded");
			}
		}
		type("/loadskin");
		printf("[preview] /loadskin alone: window shown %d\n", windows.Shown(LoadskinWindow::Screen) ? 1 : 0);
		type("/loadskin    ");
		for (const std::string &skin : SidlSkinNames(eq_dir)) {
			type("/loadskin " + skin + " 1");
			h.RunUntil([] { return false; }, 300);
			report("/loadskin " + skin + " 1");
			chat_all();
			h.Render();
			h.Snapshot("skin-" + skin);
		}
		type("/loadskin NoSuchSkin");
		h.RunUntil([] { return false; }, 300);
		report("/loadskin NoSuchSkin");
		// Use INI: the player window moved, then kept by "Default 1" and not by "Default 0".
		type("/loadskin Default 1");
		h.RunUntil([] { return false; }, 300);
		windows.MoveTo("PlayerWindow", 300, 200);
		report("moved");
		type("/loadskin Default 1");
		h.RunUntil([] { return false; }, 300);
		report("Default 1");
		windows.MoveTo("PlayerWindow", 320, 220);
		type("/loadskin Default 0");
		h.RunUntil([] { return false; }, 300);
		report("Default 0");
		type("/loadskin Default 1");
		h.RunUntil([] { return false; }, 300);
		report("Default 1 after 0");
		return 0;
	}

	// The help window as we enter: its page, a link clicked, Back, Contents.
	int HelpTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		HelpWindow &help = frontend.HelpForTests();
		auto display = [&]() -> SidlWindow::Control * {
			SidlWindow *wnd = windows.Find(HelpWindow::Screen);
			return wnd ? wnd->Find("Display") : nullptr;
		};
		auto click_at = [&](int x, int y) {
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			h.RunUntil([] { return false; }, 400);
		};
		auto press = [&](const char *control) {
			const SidlWindow *wnd = windows.Find(HelpWindow::Screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			if (!c) {
				printf("[preview] no %s\n", control);
				return;
			}
			Rect area = frontend.ScreenArea();
			printf("[preview] click %s\n", control);
			click_at(area.x + c->rect.x + c->rect.w / 2, area.y + c->rect.y + c->rect.h / 2);
		};
		auto state = [&](const char *what) {
			SidlWindow::Control *d = display();
			const SidlWindow *wnd = windows.Find(HelpWindow::Screen);
			const SidlWindow::Control *back = wnd ? wnd->Find("BackButton") : nullptr;
			std::string start = d ? d->text.substr(0, 60) : "";
			for (char &c : start)
				if (c == '\n' || c == '\r')
					c = ' ';
			printf("[preview] %s: place %d of %zu, back %d, %zu links (link %06x, mlink %06x), %zu rows: %s\n", what,
				help.Place(), help.Pages(), back && back->enabled ? 1 : 0, d ? d->stml.links.size() : 0,
				d ? d->stml.link_color : 0, d ? d->stml.mlink_color : 0, d ? d->stml.body.lines.size() : 0, start.c_str());
		};
		frontend.ToggleDebugMenu();
		windows.Show(HelpWindow::Screen, true);
		windows.Raise(HelpWindow::Screen);
		h.RunUntil([] { return false; }, 400);
		h.Render();
		state("as we entered");
		h.Snapshot("help");
		// The fourth link (2.1 Arriving In Norrath), under the mouse, then clicked.
		SidlWindow::Control *d = display();
		if (d) // scrolled to the row with the fourth link
			for (size_t r = 0; r < d->stml.body.lines.size(); ++r)
				for (const auto &run : d->stml.body.lines[r].runs)
					if (run.link == 3 && d->scroll_pos == 0) {
						d->scroll_pos = d->stml.body.lines[r].top; // in pixels
						printf("[preview] scrolled to row %zu of %zu (%d px, a page %d px)\n", r, d->stml.body.lines.size(), d->scroll_pos,
							d->scroll_page);
					}
		h.Render();
		if (d && !d->stml_hits.empty())
			for (const auto &hit : d->stml_hits)
				if (hit.link == 3)
					d->stml_hits = {hit};
		if (!d || d->stml_hits.empty()) {
			printf("[preview] too few links drawn (%zu)\n", d ? d->stml_hits.size() : 0);
			return 1;
		}
		SidlWindow::StmlHit hit = d->stml_hits[0];
		Rect area = frontend.ScreenArea();
		int x = area.x + hit.rect.x + hit.rect.w / 2, y = area.y + hit.rect.y + hit.rect.h / 2;
		frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
		printf("[preview] over link %d (%s): hover %d\n", hit.link, d->stml.links[hit.link].value.c_str(), d->link_hover);
		h.Snapshot("help-hover");
		click_at(x, y);
		h.Render();
		state("after the link");
		h.Snapshot("help-link");
		press("BackButton");
		h.Render();
		state("after Back");
		press("Contents");
		h.Render();
		state("after Contents");
		// The help window's HandleKeyboardMsg (@0041f731): Shift+Page Down and Up scroll Display 98
		// pixels while the window itself has the keys (pressed on its title bar), not after the
		// press on Contents gave them to the button.
		auto page = [&](bool down, const char *what) {
			InputEvent event;
			event.type = InputEvent::Type::Key;
			event.key = down ? InputEvent::Key::PageDown : InputEvent::Key::PageUp;
			event.shift = true;
			frontend.OnEvent(event);
			printf("[preview] %s: focus '%s' control '%s', Display at %d of %d px\n", what, windows.Focused().c_str(),
				windows.FocusedControl().c_str(), d->scroll_pos, d->scroll_max);
		};
		// The scrollbar's down arrow (its bottom right): 2 pixels on the press, and 2 more every frame
		// while it's held there (ProcessWindowTransitions), none after it's let go.
		{
			int ax = area.x + d->rect.Right() - 6, ay = area.y + d->rect.Bottom() - 6;
			d->scroll_pos = 0;
			frontend.OnEvent({InputEvent::Type::MouseMove, ax, ay});
			frontend.OnEvent({InputEvent::Type::MouseDown, ax, ay});
			printf("[preview] down arrow pressed: Display at %d px\n", d->scroll_pos);
			int frames = 0;
			h.RunUntil([&] { ++frames; return false; }, 300);
			printf("[preview] held about 300 ms (%d frames): Display at %d px\n", frames, d->scroll_pos);
			frontend.OnEvent({InputEvent::Type::MouseUp, ax, ay});
			int was = d->scroll_pos;
			h.RunUntil([] { return false; }, 200);
			printf("[preview] let go: Display at %d px (was %d)\n", d->scroll_pos, was);
		}
		page(true, "Shift+Page Down, the box's scrollbar pressed");
		Rect wr = windows.WindowRect(HelpWindow::Screen);
		click_at(area.x + wr.Right() - 60, area.y + wr.y + 6);
		page(true, "Shift+Page Down, title bar pressed");
		page(true, "Shift+Page Down");
		page(false, "Shift+Page Up");
		// A page of everything the shipped ones don't use: a table, named colors, fonts, entities, a
		// tag nothing knows, and links to a window of their own, one a SOVREPORT.
		d->SetStml("<head><title>Ignored</title></head><body link=\"yellow\">Fonts <f \"6\">six</f> <f \"1\">one</f>, <c \"lime\">lime</c>, "
		           "&quot;&lt;quoted&gt;&quot; 5&pct; &nbsp; <blink>.<br><table><tr><th>Skill</th><th>Level</th><th>Cap</th></tr>"
		           "<tr><td><c \"aqua\">1H Slashing</c></td><td>12</td><td rowspan=\"2\">200<br>(both)</td></tr>"
		           "<tr><td>Defense</td><td>5</td></tr></table>After the table. "
		           "<a href=\"file:///help/moving.html\" target=\"_blank\">Moving, in a new window</a><br>"
		           "<a sovreport=\"x\" target=\"_blank\">A report</a>");
		h.Render();
		h.Snapshot("help-everything");
		std::vector<SidlWindow::StmlHit> links = d->stml_hits;
		printf("[preview] %zu tables, %zu link hits\n", d->stml.tables.size(), links.size());
		for (const auto &link : links) {
			click_at(area.x + link.rect.x + 3, area.y + link.rect.y + 3);
			for (const char *name : {"StmlWnd", "StmlWnd2"})
				if (const SidlWindow *wnd = windows.Find(name))
					printf("[preview]   %s: shown %d, %zu characters\n", name, windows.Shown(name) ? 1 : 0,
						wnd->Find("Page") ? wnd->Find("Page")->text.size() : 0);
		}
		h.Render();
		h.Snapshot("help-popup");
		// A modded help page: a table wider than the box, cut there until the skin gives the box
		// Style_HScroll, and a background of the skin's, which every box with its template then draws.
		for (const char *name : {"StmlWnd", "StmlWnd2"})
			if (windows.Find(name))
				windows.Show(name, false);
		windows.Raise(HelpWindow::Screen);
		std::string wide = "<body background=\"%s\"><table><tr>";
		for (int i = 1; i <= 12; ++i)
			wide += "<td>Column number " + std::to_string(i) + "</td>";
		wide += "</tr><tr><td colspan=\"11\">Left</td><td><a href=\"file:///help/moving.html\">Moving</a></td></tr></table>";
		for (int i = 0; i < 30; ++i)
			wide += "Line " + std::to_string(i) + "<br>";
		auto set_page = [&](const std::string &background) {
			std::string text = wide;
			text.replace(text.find("%s"), 2, background);
			d->SetStml(text);
			h.Render();
		};
		set_page("nosuchtexture.tga");
		printf("[preview] wide table, a texture no skin lists: background %s\n", d->frame->background.c_str());
		auto scroll = [&](const char *what) {
			h.Render();
			printf("[preview] %s: across %d of %d, down %d of %d, %zu link hits\n", what, d->hscroll_pos, d->hscroll_max, d->scroll_pos,
				d->scroll_max, d->stml_hits.size());
		};
		scroll("wide table, no Style_HScroll");
		h.Snapshot("help-wide-cut");
		SidlPiece with_bar = *d->def;
		with_bar.hscroll = true;
		const SidlPiece *without_bar = d->def;
		d->def = &with_bar;
		scroll("wide table, Style_HScroll");
		h.Snapshot("help-wide");
		set_page("wnd_bg_light_rock.tga");
		printf("[preview] one it lists: background %s\n", d->frame->background.c_str());
		// The bottom bar, 12 high, its arrows 22 wide; the vertical one 12 wide.
		const Rect box = d->client;
		const int bar_y = area.y + box.Bottom() - 6, left_x = area.x + box.x + 5, right_x = area.x + box.Right() - 12 - 5;
		auto hold = [&](int px, int ms) {
			frontend.OnEvent({InputEvent::Type::MouseMove, px, bar_y});
			frontend.OnEvent({InputEvent::Type::MouseDown, px, bar_y});
			if (ms)
				h.RunUntil([] { return false; }, ms);
			frontend.OnEvent({InputEvent::Type::MouseUp, px, bar_y});
		};
		hold(right_x, 0);
		scroll("right arrow pressed");
		hold(right_x, 300);
		scroll("right arrow held 300 ms");
		hold(right_x - 30, 0);
		scroll("gutter right of the thumb");
		hold(left_x, 0);
		scroll("left arrow pressed");
		// The thumb dragged to the end.
		d->hscroll_pos = 0;
		h.Render();
		frontend.OnEvent({InputEvent::Type::MouseMove, left_x + 30, bar_y});
		frontend.OnEvent({InputEvent::Type::MouseDown, left_x + 30, bar_y});
		frontend.OnEvent({InputEvent::Type::MouseMove, left_x + 900, bar_y});
		frontend.OnEvent({InputEvent::Type::MouseUp, left_x + 900, bar_y});
		scroll("thumb dragged to the right");
		h.Snapshot("help-wide-right");
		if (!d->stml_hits.empty()) {
			Rect link = d->stml_hits[0].rect;
			click_at(area.x + link.x + link.w / 2, area.y + link.y + link.h / 2);
			scroll("the table's link clicked");
			state("the table's link");
		}
		h.Snapshot("help-background");
		d->def = without_bar;
		// DrawColumnSeparators: the AA window's lists, whose columns can be sized.
		windows.Show(HelpWindow::Screen, false);
		windows.Show("AAWindow", true);
		windows.Raise("AAWindow");
		h.Render();
		h.Snapshot("help-aa-separators");
		return 0;
	}

	int TrackingTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		ZoneSession &zone = frontend.ZoneForTests();
		Tracking &tracking = frontend.TrackingForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			chat();
		};
		auto type = [&](const std::string &line) {
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(300);
		};
		auto list = [&](const char *what) {
			const SidlWindow *wnd = windows.Find(Tracking::Screen);
			const SidlWindow::Control *c = wnd ? wnd->Find("TRW_TrackingList") : nullptr;
			if (!c) {
				printf("[preview] no list\n");
				return;
			}
			const SidlWindow::Control *sort = wnd->Find("TRW_TrackSortCombobox");
			const SidlWindow::Control *players = wnd->Find("TRW_TrackPlayersCombobox");
			printf("[preview] %s: shown %d, %zu rows, sort %d (%s), players %d, filter %d:", what,
				windows.Shown(Tracking::Screen) ? 1 : 0, c->rows.size(), sort ? sort->choice : -1,
				sort && sort->enabled ? "on" : "off", players ? players->choice : -1, tracking.FilterBits());
			for (size_t i = 0; i < c->rows.size() && i < 12; ++i)
				printf(" %s#%06x", c->rows[i][0].c_str(), i < c->row_colors.size() ? c->row_colors[i] : 0);
			printf("\n");
		};
		auto press = [&](const char *control) {
			const SidlWindow *wnd = windows.Find(Tracking::Screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			if (!c) {
				printf("[preview] no %s\n", control);
				return;
			}
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + std::min(c->rect.h / 2, 30);
			printf("[preview] click %s\n", control);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			run(300);
		};
		frontend.ToggleDebugMenu();
		run(500);
		const ZoneProfile &me = zone.Profile();
		printf("[preview] class %d, level %d, tracking %d, time type %d\n", me.class_id, me.level, me.skills[53],
			zone.Info().time_type);
		tracking.Activate();
		run(600);
		list("opened");
		h.Snapshot("t1-tracking");
		type("/tracksort distance"); // not a ranger
		zone.EditProfile().class_id = 4; // a ranger, for the rest
		zone.EditProfile().skills[53] = 200;
		tracking.Activate();
		run(600);
		list("as a ranger");
		for (const char *line : {"/tracksort distance", "/tracksort rdistance", "/tracksort consider",
		                         "/tracksort rc", "/tracksort bogus", "/trackfilter white", "/trackfilter g",
		                         "/trackfilter purple", "/trackplayers off", "/trackplayers group", "/trackplayers on",
		                         "/tracksort normal"}) {
			type(line);
			list(line);
		}
		press("TRW_FilterWhiteButton");
		list("white button");
		// Track the first row.
		SidlWindow *wnd = windows.Find(Tracking::Screen);
		if (SidlWindow::Control *c = wnd ? wnd->Find("TRW_TrackingList") : nullptr; c && !c->rows.empty())
			c->selected_row = 0;
		press("TRW_TrackButton");
		printf("[preview] target %u, window %d\n", tracking.Target(), windows.Shown(Tracking::Screen) ? 1 : 0);
		run(6500);
		printf("[preview] target %u\n", tracking.Target());
		tracking.Activate();
		run(300);
		press("DoneButton");
		run(2500);
		printf("[preview] after Done: target %u\n", tracking.Target());
		return 0;
	}

	int InspectTest(FrontEnd &frontend, Harness &h)
	{
		const ZoneSession &zone = frontend.Zone();
		WindowManager &windows = frontend.Windows();
		ZoneSession &inject_to = frontend.ZoneForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			chat();
		};
		auto type = [&](const std::string &line) {
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(300);
		};
		auto press = [&](const char *screen, const char *control) {
			const SidlWindow *wnd = windows.Find(screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			if (!c) {
				printf("[preview] no %s\n", control);
				return;
			}
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + std::min(c->rect.h / 2, 30);
			printf("[preview] click %s\n", control);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			run(300);
		};
		auto state = [&] {
			const SidlWindow *wnd = windows.Find(InspectWindow::Screen);
			if (!wnd) {
				printf("[preview] no InspectWnd\n");
				return;
			}
			const SidlWindow::Control *edit = wnd->Find(InspectWindow::EditId);
			std::string slots;
			for (int n = 1; n < InspectWindow::Slots; ++n)
				if (const SidlWindow::Control *c = wnd->Find("InvSlot" + std::to_string(n)); c && c->cell >= 0)
					slots += " " + std::to_string(n) + "=" + c->tooltip + "(" + std::to_string(c->cell) + ")";
			printf("[preview] inspect: shown %d, title \"%s\", edit \"%s\" editable %d, slots:%s; ours \"%s\"\n",
				windows.Shown(InspectWindow::Screen) ? 1 : 0, wnd->Root().text.c_str(), edit ? edit->text.c_str() : "-",
				edit && edit->editable ? 1 : 0, slots.c_str(), frontend.InspectForTests().Text().c_str());
		};
		auto answer = [&](uint16_t of, const std::string &text, std::vector<std::pair<int, std::string>> items) {
			std::vector<uint8_t> body(0x6d0, 0);
			uint16_t me = zone.MySpawnId();
			memcpy(&body[0], &me, 2);
			memcpy(&body[2], &of, 2);
			for (int n = 0; n < 22; ++n) {
				uint16_t icon = 0xffff;
				memcpy(&body[0x584 + n * 2], &icon, 2);
			}
			for (auto &[slot, name] : items) {
				memcpy(&body[4 + slot * 64], name.c_str(), name.size());
				uint16_t icon = static_cast<uint16_t>(500 + slot * 3);
				memcpy(&body[0x584 + slot * 2], &icon, 2);
			}
			memcpy(&body[0x5b0], text.c_str(), text.size());
			printf("[preview] OP_InspectAnswer of %u\n", of);
			inject_to.InjectReplayPacket(ZoneOp::InspectAnswer, body.data(), body.size());
			run(400);
		};
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		run(500);
		// Someone else, the nearest other spawn, and one far off.
		uint16_t near_id = 0, far_id = 0;
		float near_d = 1e9f, far_d = 0;
		for (const auto &[id, s] : zone.Spawns()) {
			if (id == zone.MySpawnId())
				continue;
			float d = zone.SpawnDistance(id);
			if (d < near_d)
				near_d = d, near_id = id;
			if (d > far_d)
				far_d = d, far_id = id;
		}
		printf("[preview] near %u (%.1f), far %u (%.1f)\n", near_id, near_d, far_id, far_d);
		auto move_near = [&] { // the near one by us
			ZoneSpawn &them = inject_to.EditSpawnsForTests().at(near_id);
			const ZoneProfile &me = zone.Profile();
			them.x = me.x + 5;
			them.y = me.y;
			them.z = me.z;
		};
		// msg_req_inspect: them asking, twice inside a second (one answer), and us.
		for (uint16_t from : {near_id, near_id, zone.MySpawnId()}) {
			uint16_t req[2] = {zone.MySpawnId(), from};
			printf("[preview] OP_InspectRequest from %u\n", from);
			inject_to.InjectReplayPacket(ZoneOp::InspectRequest, req, sizeof(req));
			run(from == zone.MySpawnId() ? 1100 : 200);
		}
		answer(far_id, "far away", {});
		state();
		move_near();
		printf("[preview] near now %.1f\n", zone.SpawnDistance(near_id));
		answer(near_id, "Hello from them", {{1, "Silver Earring"}, {13, "Rusty Short Sword"}, {0, "On the cursor"}});
		move_near();
		state();
		h.Snapshot("i1-inspect-them");
		press(InspectWindow::Screen, "InvSlot13");
		move_near();
		state();
		press(InspectWindow::Screen, "DoneButton");
		state();
		// Ourselves: right click, then the zone's answer; type into the box and Done.
		frontend.RightClickForTests(zone.MySpawnId());
		run(200);
		answer(zone.MySpawnId(), "", {{2, "Cloth Cap"}});
		state();
		press(InspectWindow::Screen, InspectWindow::EditId);
		h.Type("My bio");
		run(200);
		h.Key(InputEvent::Key::Enter); // AcceptInspectText
		run(200);
		state();
		h.Type(" more");
		run(200);
		press(InspectWindow::Screen, "DoneButton");
		state();
		// The notes.
		type("/note");
		printf("[preview] notes shown %d\n", windows.Shown(PlayerNotes::Screen) ? 1 : 0);
		auto box = [&] {
			if (const SidlWindow *wnd = windows.Find(PlayerNotes::Screen))
				if (const SidlWindow::Control *c = wnd->Find(PlayerNotes::InputId))
					printf("[preview] notes box: %zu bytes\n", c->text.size());
		};
		box();
		type("/note first line");
		box();
		type("/note second line");
		if (const SidlWindow *wnd = windows.Find(PlayerNotes::Screen))
			if (const SidlWindow::Control *c = wnd->Find(PlayerNotes::InputId))
				printf("[preview] notes box: \"%s\"\n", c->text.c_str());
		h.Snapshot("i2-notes");
		return 0;
	}

	int FriendsTest(FrontEnd &frontend, Harness &h, const std::string &out_dir)
	{
		const ZoneSession &zone = frontend.Zone();
		WindowManager &windows = frontend.Windows();
		ZoneSession &inject_to = frontend.ZoneForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			chat();
		};
		auto type = [&](const std::string &line) {
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(300);
		};
		auto from_somebody = [&](const char *what) {
			std::string me = zone.Profile().name, who = "Somebody";
			if (std::string(what) == "tell") {
				std::string text = "are you there?";
				std::vector<uint8_t> body(136 + text.size() + 1, 0);
				memcpy(&body[0], me.c_str(), me.size());
				memcpy(&body[64], who.c_str(), who.size());
				uint16_t channel = 7, skill = 100;
				memcpy(&body[130], &channel, 2);
				memcpy(&body[134], &skill, 2);
				memcpy(&body[136], text.c_str(), text.size());
				inject_to.InjectReplayPacket(ZoneOp::ChannelMessage, body.data(), body.size());
			}
			else if (std::string(what) == "emote") {
				std::string text = who + " waves.";
				std::vector<uint8_t> body(2 + text.size() + 1, 0);
				memcpy(&body[2], text.c_str(), text.size());
				inject_to.InjectReplayPacket(ZoneOp::Emote, body.data(), body.size());
			}
			else {
				uint8_t body[76] = {};
				uint32_t roll[3] = {1, 100, 42};
				memcpy(body, roll, sizeof(roll));
				memcpy(body + 12, who.c_str(), who.size());
				inject_to.InjectReplayPacket(ZoneOp::RandomReply, body, sizeof(body));
			}
			run(300);
		};
		auto rows = [&](const char *list) {
			const SidlWindow *wnd = windows.Find(Friends::Screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(list) : nullptr;
			std::string out;
			if (c)
				for (const auto &row : c->rows)
					out += (out.empty() ? "" : ", ") + (row.empty() ? std::string() : row[0]);
			return out;
		};
		auto enabled = [&](const char *control) {
			const SidlWindow *wnd = windows.Find(Friends::Screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			return c ? (c->enabled ? "on" : "off") : "none";
		};
		auto press = [&](const char *control) {
			const SidlWindow *wnd = windows.Find(Friends::Screen);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			if (!c) {
				printf("[preview] no %s\n", control);
				return;
			}
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + std::min(c->rect.h / 2, 30);
			printf("[preview] click %s\n", control);
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			run(300);
		};
		auto state = [&] {
			printf("[preview] window: friends [%s], ignored [%s]; Add %s, Delete %s, IgnoreAdd %s, IgnoreDelete %s\n",
				rows("FriendsList").c_str(), rows("IgnoreList").c_str(), enabled("AddButton"), enabled("DeleteButton"),
				enabled("IgnoreAddButton"), enabled("IgnoreDeleteButton"));
		};
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		run(500);
		for (const char *line : {"/ignore", "/ignore Somebody", "/ignore Someone_Else", "/ignore"})
			type(line);
		for (const char *what : {"tell", "emote", "random"})
			from_somebody(what);
		for (const char *line : {"/friends", "/friends Bob", "/friends Alice", "/friends ThisNameIsTooLong", "/friends BOB",
		                         "/friends", "/who all friend"})
			type(line);
		// The window.
		windows.Show(Friends::Screen, true);
		windows.Raise(Friends::Screen);
		run(300);
		state();
		h.Snapshot("friends-window");
		if (SidlWindow *wnd = windows.Find(Friends::Screen))
			if (SidlWindow::Control *tabs = wnd->Find("Subwindows"))
				wnd->SelectTab(*tabs, 1);
		press("IgnoreNameInput");
		h.Type("Troll");
		run(200);
		state();
		h.Key(InputEvent::Key::Enter);
		run(300);
		state();
		h.Snapshot("friends-ignore-page");
		// Somebody's row, then Delete: off the list, heard again.
		if (SidlWindow *wnd = windows.Find(Friends::Screen))
			if (SidlWindow::Control *list = wnd->Find("IgnoreList")) {
				Rect row = wnd->ListRowRect(*list, static_cast<int>(list->rows.size()) - 1); // Somebody's, the last slot
				Rect area = frontend.ScreenArea();
				int x = area.x + row.x + row.w / 2, y = area.y + row.y + row.h / 2;
				printf("[preview] click IgnoreList's last row at %d,%d (list %d,%d %dx%d, area %d,%d)\n", x, y, list->rect.x,
					list->rect.y, list->rect.w, list->rect.h, area.x, area.y);
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
				frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
				run(300);
				printf("[preview] selected row %d\n", list->selected_row);
				state();
			}
		press("IgnoreDeleteButton");
		state();
		from_somebody("tell");
		if (SidlWindow *wnd = windows.Find(Friends::Screen))
			if (SidlWindow::Control *tabs = wnd->Find("Subwindows"))
				wnd->SelectTab(*tabs, 0);
		if (SidlWindow *wnd = windows.Find(Friends::Screen))
			if (SidlWindow::Control *list = wnd->Find("FriendsList"))
				list->selected_row = 0;
		press("WhoButton");
		press("ContactButton");
		printf("[preview] chat line typing: %d\n", frontend.Chat().Typing());
		// The character's ini.
		IniFile ini;
		std::string path;
		for (const auto &entry : std::filesystem::directory_iterator(out_dir + "/character-ini"))
			if (entry.path().extension() == ".ini" && entry.path().filename().string().rfind("UI_", 0) != 0)
				path = entry.path().string();
		if (ini.Load(path))
			for (int i = Friends::Slots - 4; i < Friends::Slots; ++i)
				printf("[preview] %s: Friend%d=%s Ignored%d=%s\n", std::filesystem::path(path).filename().string().c_str(), i,
					ini.Get("Friends", "Friend" + std::to_string(i)).c_str(), i,
					ini.Get("Ignored", "Ignored" + std::to_string(i)).c_str());
		return 0;
	}

	// Replay "death" (a recording where we die) and "rez" (one where the zone asks to resurrect us,
	// then to translocate us): what the chat says, the camera view, our stance, HP, buff slot 0 and
	// place as they change, each question in the confirmation dialog answered Yes. "rez" goes on to
	// packets of its own: a sacrifice asked (No), a translocation asked with the dialog already up
	// (No at once), our HP at 0 and back (knocked out, conscious again), /hidecorpses and /corpse,
	// and last OP_GMKill naming us (our own death: SendDeathMessage).
	int DeathTest(FrontEnd &frontend, Harness &h, int seconds, bool inject)
	{
		const ZoneSession &zone = frontend.Zone();
		WindowManager &windows = frontend.Windows();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto state = [&] {
			const ZoneView *view = frontend.ZoneScene();
			const char *camera = !view ? "none" : view->View() == ZoneView::CameraView::FirstPerson ? "first person"
			                                    : view->View() == ZoneView::CameraView::Overhead   ? "overhead"
			                                                                                       : "chase";
			const ZoneBuff &buff = frontend.BuffsForTests().Slot(0);
			char out[256];
			ZoneMovement at = view ? view->Movement() : ZoneMovement{};
			snprintf(out, sizeof(out), "camera %s, stance %u, hp %d/%d, mana %d, buff 0 spell %d (%d ticks, level %u), at %.0f,%.0f, zone state %d",
				camera, zone.Self().stance, frontend.Values().CurHp(), frontend.Values().MaxHp(), zone.Profile().mana, buff.spell,
				buff.duration, buff.level, at.x, at.y, static_cast<int>(zone.GetState()));
			return std::string(out);
		};
		std::string last;
		auto answer = [&](bool yes) {
			const SidlWindow *dialog = windows.Find("ConfirmationDialogBox");
			const SidlWindow::Control *button = dialog ? dialog->Find(yes ? "Yes_Button" : "No_Button") : nullptr;
			if (!button)
				return;
			Rect area = frontend.ScreenArea();
			int x = area.x + button->rect.x + button->rect.w / 2, y = area.y + button->rect.y + button->rect.h / 2;
			printf("[preview] click %s\n", yes ? "Yes" : "No");
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
		};
		bool asked = false;
		auto dialog_text = [&] {
			const SidlWindow *dialog = windows.Find("ConfirmationDialogBox");
			const SidlWindow::Control *output = dialog ? dialog->Find("TextOutput") : nullptr;
			return output ? output->text : std::string();
		};
		int shot = 0;
		auto watch = [&](int ms, bool say_yes) {
			for (int t = 0; t < ms; t += 100) {
				h.RunUntil([] { return false; }, 100);
				chat();
				std::string now = state();
				if (now != last) {
					printf("[preview] %s\n", (last = now).c_str());
					if (shot < 6 && frontend.ZoneScene())
						h.Snapshot("death-" + std::to_string(shot++));
				}
				bool up = windows.Shown("ConfirmationDialogBox");
				if (up && !asked) {
					printf("[preview] dialog: '%s'\n", dialog_text().c_str());
					if (say_yes) {
						h.RunUntil([] { return false; }, 500);
						answer(true);
					}
				}
				asked = up;
			}
		};
		auto type = [&](const std::string &line) {
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 300);
			chat();
		};
		ZoneSession &inject_to = frontend.ZoneForTests();
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		printf("[preview] %s\n", (last = state()).c_str());
		watch(seconds * 1000, true);
		if (!inject)
			return 0;

		// A sacrifice asked by the nearest NPC: the dialog, then No.
		uint16_t npc = 0;
		for (const auto &[id, spawn] : zone.Spawns())
			if (spawn.npc == 1 && (npc == 0 || zone.SpawnDistance(id) < zone.SpawnDistance(npc)))
				npc = id;
		uint32_t sacrifice[3] = {npc, zone.MySpawnId(), 0};
		inject_to.InjectReplayPacket(ZoneOp::Sacrifice, sacrifice, sizeof(sacrifice));
		watch(600, false);
		answer(false);
		watch(300, false);
		// A translocation by Someone_Else to the Plane of Hate (76), then another while that's up.
		uint8_t transloc[92] = {};
		uint32_t hate = 76;
		int32_t spell = 1325;
		memcpy(transloc, &hate, 4);
		memcpy(transloc + 4, &spell, 4);
		memcpy(transloc + 12, "Someone_Else", 12);
		inject_to.InjectReplayPacket(ZoneOp::Translocate, transloc, sizeof(transloc));
		watch(600, false);
		inject_to.InjectReplayPacket(ZoneOp::Translocate, transloc, sizeof(transloc));
		watch(600, false);
		answer(false);
		watch(300, false);
		// Our HP to -5, then back to 500: knocked out, then conscious again.
		auto hp = [&](int32_t cur) {
			uint8_t body[12] = {};
			uint16_t me = zone.MySpawnId();
			int32_t max = zone.MaxHp();
			memcpy(body, &me, 2);
			memcpy(body + 4, &cur, 4);
			memcpy(body + 8, &max, 4);
			inject_to.InjectReplayPacket(ZoneOp::HPUpdate, body, sizeof(body));
		};
		hp(-5);
		watch(1500, false);
		hp(500);
		watch(2500, false);
		// The corpses: hidden, all but the group's, shown; and /corpse.
		// An NPC in view dies, so there's a corpse not ours.
		if (const ZoneView *view = frontend.ZoneScene())
			for (uint16_t id : view->DrawnSpawns()) {
				auto it = zone.Spawns().find(id);
				if (it == zone.Spawns().end() || it->second.npc != 1)
					continue;
				uint8_t death[20] = {};
				memcpy(death, &id, 2);
				memcpy(death + 4, &id, 2);
				printf("[preview] %s dies\n", it->second.name.c_str());
				inject_to.InjectReplayPacket(ZoneOp::Death, death, sizeof(death));
				watch(500, false);
				break;
			}
		size_t corpses = 0;
		for (const auto &[id, spawn] : zone.Spawns())
			if (spawn.npc >= 2) {
				++corpses;
				printf("[preview] corpse %u '%s' type %u, %.0f away\n", id, spawn.name.c_str(), spawn.npc, zone.SpawnDistance(id));
			}
		printf("[preview] %zu corpses here\n", corpses);
		int corpse_shot = 0;
		auto drawn = [&] {
			h.RunUntil([] { return false; }, 300);
			h.Snapshot("corpses-" + std::to_string(corpse_shot++)); // DrawSpawns marks what's drawn
			size_t n = 0;
			if (const ZoneView *view = frontend.ZoneScene())
				for (uint16_t id : view->DrawnSpawns()) {
					auto it = zone.Spawns().find(id);
					n += it != zone.Spawns().end() && it->second.npc >= 2;
				}
			printf("[preview] corpses drawn: %zu\n", n);
		};
		drawn();
		for (const char *line : {"/hidecorpses", "/hidecorpses all", "/hidecorpses allbutgroup", "/hidecorpses none", "/corpse"}) {
			type(line);
			drawn();
		}
		// OP_GMKill naming us: HP -10000 with no OP_Death from the zone (as for a DoT's or a PC's
		// kill): knocked out, then our own death (SendDeathMessage) and the way home.
		uint8_t kill[129] = {};
		memcpy(kill, zone.Profile().name.c_str(), zone.Profile().name.size());
		inject_to.InjectReplayPacket(ZoneOp::GMKill, kill, sizeof(kill));
		watch(4000, false);
		return 0;
	}

	// Replay "spells": spells with no duration landing on us (HitBySpell's own branches: Bind
	// Affinity, Gate, Shadow Step, Succor, a teleport to another zone), and buffs whose effects are
	// ours: blindness, fear and charm, and the Eye of Zomm (its eye found on the 6 s tick and steered,
	// its despawn handing us back).
	int SpellsTest(FrontEnd &frontend, Harness &h)
	{
		const ZoneSession &zone = frontend.Zone();
		ZoneSession &inject_to = frontend.ZoneForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat %06x: %s\n", frontend.Chat().Lines()[chat_seen].rgb, frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		run(800);
		const ZoneView *view = frontend.ZoneScene();
		if (!view) {
			printf("[preview] no zone view\n");
			return 1;
		}
		uint16_t me = zone.MySpawnId();
		auto where = [&](const char *what) {
			ZoneMovement m = view->Movement();
			const ZoneProfile &p = zone.Profile();
			printf("[preview] %s: at %.1f %.1f %.1f heading %.0f, state %d, bind zone %u at %.1f %.1f %.1f, blind %d, "
			       "steered %u, view actor %u\n",
				what, m.x, m.y, m.z, m.heading, static_cast<int>(zone.GetState()), p.bind_zone, p.bind_x, p.bind_y, p.bind_z,
				view->Blind() ? 1 : 0, view->Steered(), view->ViewActor());
		};
		auto land = [&](int spell, uint16_t caster) {
			uint8_t body[36] = {};
			memcpy(body, &me, 2);
			memcpy(body + 2, &caster, 2);
			uint16_t level = 50;
			memcpy(body + 4, &level, 2);
			int32_t instrument = 10;
			memcpy(body + 8, &instrument, 4);
			body[24] = 231;
			int16_t id = static_cast<int16_t>(spell);
			memcpy(body + 30, &id, 2);
			body[33] = 4;
			inject_to.InjectReplayPacket(ZoneOp::Action, body, sizeof(body));
			run(400);
		};
		uint16_t npc = 0;
		for (const auto &[id, spawn] : zone.Spawns())
			if (npc == 0 && spawn.npc == 1)
				npc = id;
		where("start");
		// Invisibility (42) and sneaking, ended by each way of casting; then kept, with a spell refused
		// for sitting.
		auto unseen = [&] {
			land(42, me);
			inject_to.SendAppearance(3, 1); // UpdateMyVisibleStatus's, whatever the recording had
			inject_to.EditSelf().sneaking = 1;
		};
		TryCasts(frontend, "invisible", unseen);
		uint8_t stance = zone.Self().stance;
		inject_to.EditSelf().stance = 110;
		TryCasts(frontend, "invisible, sitting", unseen);
		inject_to.EditSelf().stance = stance;
		land(35, me); // Bind Affinity, ours (South Qeynos: time type 2, a city)
		where("bind affinity (ours)");
		land(35, npc);
		where("bind affinity (an NPC's)");
		land(3015, me); // Juxtapose of Fire: Shadow Step
		where("shadow step");
		land(1086, npc); // Blinding Smog: SPA 20
		where("blinding smog");
		land(126, npc); // Inspire Fear: SPA 23
		land(141, npc); // Beguile Animals: SPA 22, another's
		where("fear, charm");
		// The Eye of Zomm: its eye spawned before us, then the 6 s tick finds it.
		ZoneSpawn eye;
		eye.name = "Eye_of_" + zone.Profile().name + "00";
		eye.race = 108;
		eye.gender = 2;
		eye.npc = 1;
		eye.level = 1;
		eye.size = 3;
		ZoneMovement m = view->Movement();
		eye.x = m.x + 5;
		eye.y = m.y;
		eye.z = m.z;
		uint16_t eye_id = 4990;
		inject_to.EditSpawnsForTests()[eye_id] = eye;
		run(500);
		land(323, me);
		where("eye of zomm landed");
		run(6500);
		where("eye of zomm after a tick");
		inject_to.InjectReplayPacket(ZoneOp::DeleteSpawn, &eye_id, sizeof(eye_id));
		run(400);
		where("eye despawned");
		printf("[preview] eye buff still on: %d\n", frontend.BuffsForTests().HasAffect(67) ? 1 : 0);
		land(1567, me); // Succor: "same", the safe point and this zone again
		where("succor");
		// HitBySpell's other no-duration branches. The sense spells: the nearest NPC of their body
		// types becomes the target, faced.
		auto target = [&](const char *what) {
			uint16_t t = frontend.Target();
			auto it = zone.Spawns().find(t);
			printf("[preview] %s: target %u %s (body %d), heading %.0f\n", what, t, it != zone.Spawns().end() ? it->second.name.c_str() : "",
				it != zone.Spawns().end() ? it->second.body_type : -1, view->Movement().heading);
		};
		frontend.SetTargetForTests(0);
		land(221, me); // Sense the Dead: none of TargetType 3, 8 or 12 here
		target("sense the dead, no undead");
		uint16_t animal = 0, undead = 0;
		for (auto &[id, spawn] : inject_to.EditSpawnsForTests())
			if (spawn.npc == 1 && spawn.pet_owner == 0) {
				if (animal == 0)
					animal = id, spawn.body_type = 21;
				else if (undead == 0)
					undead = id, spawn.body_type = 3;
			}
		land(238, me); // Sense Animals
		target("sense animals");
		land(221, me);
		target("sense the dead");
		land(232, me); // Sense Summoned: none
		target("sense summoned, none");
		// The cursor item: Identify's lore, then (no spell has 38, 51, 62 or 72) the rest by hand.
		ZoneItem sword;
		sword.slot = 0;
		sword.name = "Rusty Short Sword";
		sword.lore = "*Rusty Short Sword";
		sword.item_class = 0;
		sword.item_type = 0;
		sword.damage = 5;
		sword.delay = 28;
		sword.ac = 2;
		sword.str = 3;
		sword.sta = 1;
		sword.dex = 2;
		sword.cha = 4;
		sword.hp = 10;
		sword.mr = 5;
		sword.pr = 6;
		sword.magic = 1;
		inject_to.EditItems()[0] = sword;
		land(305, me); // Identify
		for (int spa : {38, 62})
			frontend.SpellEffectForTests(spa);
		run(100);
		ZoneItem book;
		book.slot = 0;
		book.name = "Old Book";
		book.lore = "Old Book";
		book.item_class = 2;
		book.book_language = 1; // Barbarian
		inject_to.EditItems()[0] = book;
		land(305, me);
		inject_to.EditItems().erase(0);
		frontend.SpellEffectForTests(62);
		frontend.SpellEffectForTests(38);
		frontend.SpellEffectForTests(51);
		run(100);
		target("sense traps");
		// A corpse target: preserve (72) and Resuscitate's OP_RezzRequest (81).
		ZoneSpawn corpse;
		corpse.name = "Somebody's corpse0";
		corpse.npc = 2;
		corpse.x = view->Movement().x + 3;
		corpse.y = view->Movement().y;
		corpse.z = view->Movement().z;
		inject_to.EditSpawnsForTests()[4991] = corpse;
		frontend.SetTargetForTests(4991);
		frontend.SpellEffectForTests(72);
		land(388, me);
		frontend.SetTargetForTests(0);
		frontend.SpellEffectForTests(72);
		run(100);
		// Feign Death (74): we lie down.
		land(366, me);
		printf("[preview] feign death: stance %d\n", zone.Self().stance);
		// Treeform (143) with no palm tree near: the buff's slot emptied.
		land(258, me);
		printf("[preview] treeform: illusion buff on %d\n", frontend.BuffsForTests().HasAffect(58) ? 1 : 0);
		// A GM's /becomenpc on us (OP_GMBecomeNPC, PCData+0xd14): Treeform again keeps its slot.
		uint8_t become[8] = {};
		memcpy(become, &me, 2);
		inject_to.InjectReplayPacket(ZoneOp::GMBecomeNPC, become, sizeof(become));
		run(200);
		land(258, me);
		printf("[preview] treeform as an NPC: illusion buff on %d, become_npc %d\n", frontend.BuffsForTests().HasAffect(58) ? 1 : 0,
			zone.Profile().become_npc ? 1 : 0);
		return 0;
	}

	// Replay "switches": the zone's door models and types, then a pressure plate (50) put under our
	// feet (a copy of the zone's first door model, hidden as plates are) and what TouchingSwitch
	// does with it (OP_ClickDoor each frame while it stays shut: a replay never opens it); then the
	// doors as they were.
	int SwitchesTest(FrontEnd &frontend, Harness &h)
	{
		const ZoneSession &zone = frontend.Zone();
		h.RunUntil([] { return false; }, 800);
		ZoneView *view = frontend.ZoneScene();
		if (!view || zone.Doors().empty()) {
			printf("[preview] no zone view or no doors\n");
			return 1;
		}
		ZoneMovement m = view->Movement();
		float feet = m.z - view->CenterHeight(zone.MySpawnId());
		std::set<std::string> kinds;
		for (const ZoneDoor &d : zone.Doors())
			kinds.insert(d.name + "/" + std::to_string(d.type));
		for (const std::string &k : kinds)
			printf("[preview] zone door %s\n", k.c_str());
		auto under = [&](uint8_t type) {
			std::vector<ZoneDoor> doors = zone.Doors();
			ZoneDoor door = doors.front();
			door.id = 250;
			door.type = type;
			door.x = m.x;
			door.y = m.y;
			door.z = feet;
			door.incline = 0;
			door.open = 0;
			door.param = 0;
			doors.push_back(door);
			printf("[preview] a %s (%u, %s) under our feet at %.1f\n", type == 50 ? "pressure plate" : "trap", type,
				door.name.c_str(), feet);
			view->SetDoors(doors, NowMs());
			h.RunUntil([] { return false; }, 2500);
		};
		under(50);
		view->SetDoors(zone.Doors(), NowMs());
		h.RunUntil([] { return false; }, 300);
		return 0;
	}

	// Replay "questjournal [ADDRESS ...]": the quest journal (ours, SINGLE PLAYER only): not there without that; then
	// QUEST ITEM clicked in the item display, a link on its page, Back, a search typed, Hide spoilers and Show them, a
	// new item in the bags while its page is up, and each ADDRESS ("npc 12", "steps 5532") snapshotted.
	int QuestJournalTest(FrontEnd &frontend, Harness &h, const std::vector<std::string> &addresses)
	{
		WindowManager &windows = frontend.Windows();
		h.RunUntil([] { return false; }, 800);
		frontend.ToggleDebugMenu();
		ZoneItem bracer;
		bracer.id = 13112;
		bracer.name = "Tearon's Bracer";
		bracer.icon = 600;
		bracer.weight = 1;
		bracer.magic = bracer.no_drop = bracer.no_rent = 1;
		SidlWindow *journal = windows.Find(QuestJournal::Screen);
		SidlWindow::Control *page = journal ? journal->Find("QJW_Page") : nullptr;
		auto say = [&](const char *what) {
			std::string text = page ? page->text : "";
			for (size_t at = 0; (at = text.find('<', at)) != std::string::npos;) { // the tags off
				const size_t end = text.find('>', at);
				const bool line = text.compare(at, 4, "<BR>") == 0;
				text.replace(at, end - at + 1, line ? "\n" : "");
			}
			for (size_t at = 0; (at = text.find("&nbsp;")) != std::string::npos;)
				text.replace(at, 6, " ");
			printf("[preview] %s: journal %s, scroll %d of %d\n%s\n", what, windows.Shown(QuestJournal::Screen) ? "shown" : "hidden",
				page ? page->scroll_pos : 0, page ? page->scroll_max : 0, text.substr(0, 1500).c_str());
		};
		// The first link in a box that goes to an address starting so, pressed where it was drawn.
		auto click_link = [&](const char *screen, const char *control, const std::string &to) {
			h.Render();
			SidlWindow *wnd = windows.Find(screen);
			const SidlWindow::Control *box = wnd ? wnd->Find(control) : nullptr;
			if (box)
				for (const auto &hit : box->stml_hits)
					if (QuestPages::Address(box->stml.links[hit.link].value).rfind(to, 0) == 0) {
						h.Click(hit.rect.x + hit.rect.w / 2, hit.rect.y + hit.rect.h / 2);
						h.RunUntil([] { return false; }, 50);
						return true;
					}
			printf("[preview] no link to '%s' in %s\n", to.c_str(), screen);
			return false;
		};
		auto click = [&](const char *control) {
			const SidlWindow::Control *c = journal->Find(control);
			h.Click(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
			h.RunUntil([] { return false; }, 50);
		};
		frontend.ItemDisplayForTests(bracer);
		SidlWindow *display = windows.Find("ItemDisplayWindow");
		printf("[preview] item display: '%s'\n", display->Find("ItemDescription")->text.c_str());
		h.Render();
		h.Snapshot("questjournal-item");
		if (!journal) {
			printf("[preview] no journal\n");
			return 1;
		}
		click_link("ItemDisplayWindow", "ItemDescription", "item 13112");
		windows.Show("ItemDisplayWindow", false);
		say("QUEST ITEM clicked");
		h.Render();
		h.Snapshot("questjournal-page");
		click_link(QuestJournal::Screen, "QJW_Page", "npc ");
		say("its NPC clicked");
		h.Render();
		h.Snapshot("questjournal-npc");
		const int end = page->scroll_pos = page->scroll_max;
		click_link(QuestJournal::Screen, "QJW_Page", "item ");
		click("QJW_Back");
		printf("[preview] a link and Back: scroll %d (%d)\n", page->scroll_pos, end);
		click("QJW_Hide");
		say("Hide spoilers");
		h.Render();
		h.Snapshot("questjournal-hidden");
		click_link(QuestJournal::Screen, "QJW_Page", "reveal");
		printf("[preview] Show them here: %s\n", page->text.find("are hidden") == std::string::npos ? "shown" : "STILL HIDDEN");
		click("QJW_Hide");
		click("QJW_Text");
		h.Type("tearon's");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([] { return false; }, 50);
		say("searched");
		click_link(QuestJournal::Screen, "QJW_Page", "item 13112");
		const std::string before = page->text;
		bracer.slot = 29;
		frontend.ZoneForTests().EditItems()[29] = bracer;
		h.RunUntil([] { return false; }, 700);
		printf("[preview] the item in our bags: %s\n", page->text != before && page->text.find("you have 1") != std::string::npos ? "the page says so" : "NOT SAID");
		frontend.QuestJournalForTests().Open("item 13109");
		windows.Show("ItemDisplayWindow", false);
		click_link(QuestJournal::Screen, "QJW_Page", "look 13109"); // OP_ItemLinkResponse in the log
		click("QJW_Home");
		say("Contents");
		h.Render();
		h.Snapshot("questjournal-home");
		for (size_t i = 0; i < addresses.size(); ++i) {
			frontend.QuestJournalForTests().Open(addresses[i]);
			h.RunUntil([] { return false; }, 50);
			h.Render();
			say(addresses[i].c_str());
			h.Snapshot("questjournal-" + std::to_string(i + 1));
		}
		windows.Show(QuestJournal::Screen, false);
		for (const char *line : {"/journal", "/journal"}) {
			frontend.CommandForTests(line);
			printf("[preview] /journal: %s\n", windows.Shown(QuestJournal::Screen) ? "shown" : "hidden");
		}
		return 0;
	}

	// Replay "itemdisplay": an item put in a loot, a trade (theirs), a merchant's and a world
	// container's slot, and a bag with an item in it in a general slot; each window shown (the bag
	// opened), Alt+click on the slot, and what the item display then shows (its title and text).
	int ItemDisplayTest(FrontEnd &frontend, Harness &h)
	{
		ZoneSession &zone = frontend.ZoneForTests();
		WindowManager &windows = frontend.Windows();
		h.RunUntil([] { return false; }, 800);
		auto item = [](int16_t slot, const std::string &name, uint16_t id) {
			ZoneItem it;
			it.slot = slot;
			it.id = id;
			it.name = name;
			it.icon = 600;
			it.weight = 10;
			it.slots = 1 << 13;
			return it;
		};
		auto &items = zone.EditItems();
		items[Inventory::FirstLoot] = item(Inventory::FirstLoot, "Looted Sword", 5001);
		items[Inventory::FirstHisTrade] = item(Inventory::FirstHisTrade, "Their Shield", 5002);
		items[Inventory::FirstMerchant] = item(Inventory::FirstMerchant, "Merchant Dagger", 5003);
		items[Inventory::WorldContainer] = item(Inventory::WorldContainer, "Forge Ingot", 5004);
		int16_t general = -1;
		for (int16_t slot = 22; slot <= 29 && general < 0; ++slot)
			if (!items.count(slot))
				general = slot;
		if (general >= 0) {
			ZoneItem bag = item(general, "Test Bag", 5005);
			bag.item_class = 1;
			bag.bag_slots = 8;
			bag.bag_size = 2;
			items[general] = bag;
			int16_t inside = Inventory::BagSlot(general, 0);
			items[inside] = item(inside, "Bagged Gem", 5006);
		}
		auto alt_click = [&](const std::string &window, const std::string &control) {
			SidlWindow *wnd = windows.Find(window);
			const SidlWindow::Control *c = wnd ? wnd->Find(control) : nullptr;
			if (!c) {
				printf("[preview] %s: no %s\n", window.c_str(), control.c_str());
				return;
			}
			windows.Show("ItemDisplayWindow", false);
			frontend.Update(NowMs());
			const Rect &r = c->rect;
			Rect area = frontend.ScreenArea();
			int x = area.x + r.x + r.w / 2, y = area.y + r.y + r.h / 2;
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			InputEvent event{InputEvent::Type::MouseDown, x, y};
			event.alt = true;
			frontend.OnEvent(event);
			event.type = InputEvent::Type::MouseUp;
			frontend.OnEvent(event);
			frontend.Update(NowMs());
			const SidlWindow *display = windows.Find("ItemDisplayWindow");
			const SidlWindow::Control *text = display ? display->Find("ItemDescription") : nullptr;
			printf("[preview] alt+click %s %s: item display %s '%s', text '%s'\n", window.c_str(), control.c_str(),
				windows.Shown("ItemDisplayWindow") ? "shown" : "hidden", display ? display->Root().text.c_str() : "",
				text ? text->text.c_str() : "");
		};
		auto alone = [&](const std::string &window, const std::string &control) {
			windows.Show(window, true);
			windows.Raise(window);
			alt_click(window, control);
			windows.Show(window, false);
		};
		alone("LootWnd", "LW_LootSlot0");
		alone("TradeWnd", "TRDW_TradeSlot8");
		alone("MerchantWnd", "MW_MerchantSlot0");
		if (general >= 0) {
			windows.Show("InventoryWindow", true);
			windows.Raise("InventoryWindow");
			alt_click("InventoryWindow", "InvSlot" + std::to_string(general));
			frontend.ContainersForTests().Open(general);
			h.RunUntil([] { return false; }, 200);
			alt_click("InventoryWindow", "InvSlot" + std::to_string(general));
			for (int n = 1; n <= 8; ++n)
				if (std::string name = "BagInv" + std::to_string(n); windows.Find(name) && windows.Shown(name))
					alt_click(name, "ContainerSlot1");
		}
		// The enhanced text (ours, EnhancedItemInfo): a sword with a proc, a scroll, a worn haste
		// with a focus effect and an instrument, each shown and snapshotted; then a spell as the book
		// shows it and as the buff window does.
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		auto enhanced = [&](const char *name, ZoneItem it) {
			it.no_drop = it.no_rent = 1;
			it.price = 12345;
			it.races = 0x3fff;
			it.effect2 = it.effect1;
			it.stackable = 2;
			frontend.ItemDisplayForTests(it);
			const SidlWindow *shown = windows.Find("ItemDisplayWindow");
			const SidlWindow::Control *text = shown ? shown->Find("ItemDescription") : nullptr;
			printf("[preview] enhanced %s: '%s'\n", name, text ? text->text.c_str() : "");
			h.Render();
			h.Snapshot(std::string("itemdisplay-") + name);
		};
		{
			ZoneItem sword = item(Inventory::FirstLoot, "Proc Sword", 5010);
			sword.damage = 10, sword.delay = 29, sword.classes = 1, sword.bane_body = 3, sword.bane_amount = 5;
			sword.effect_type = 0, sword.effect_level = 30, sword.effect1 = 14;
			enhanced("off", sword); // SINGLE PLAYER only: eqgame's own text
			frontend.SinglePlayerForTests();
			h.RunUntil([] { return false; }, 100);
			enhanced("proc", sword);
			sword.rec_level = 100, sword.name = "Sword Past Our Level";
			enhanced("reduced", sword);
			ZoneItem scroll = item(Inventory::FirstLoot, "Spell: Strengthen", 5011);
			scroll.item_type = 20, scroll.classes = 1 << 9 | 1 << 13 | 1 << 14, scroll.effect1 = 40, scroll.slots = 0;
			enhanced("scroll", scroll);
			ZoneItem belt = item(Inventory::FirstLoot, "Haste Belt", 5012);
			belt.item_type = 10, belt.classes = 0x7fff, belt.effect_type = 2, belt.effect1 = 998, belt.properties[1] = 40;
			belt.focus_effect = 2330;
			enhanced("worn", belt);
			ZoneItem lute = item(Inventory::FirstLoot, "Lute", 5013);
			lute.item_type = 24, lute.classes = 1 << 7, lute.bard_type = 24, lute.bard_value = 18, lute.effect_type = -1;
			enhanced("lute", lute);
		}
		for (int spell : {1447, 40, 2605, 58})
			for (bool details : {true, false}) {
				windows.Show("ItemDisplayWindow", false);
				frontend.SpellDisplayForTests(spell, details);
				const SidlWindow *shown = windows.Find("ItemDisplayWindow");
				const SidlWindow::Control *text = shown ? shown->Find("ItemDescription") : nullptr;
				printf("[preview] spell %d%s: '%s'\n", spell, details ? "" : " as a buff", text ? text->text.c_str() : "");
				if (details) {
					h.Render();
					h.Snapshot("itemdisplay-spell-" + std::to_string(spell));
				}
			}
		frontend.ToggleDebugMenu();
		// CItemDisplayWnd::HandleKeyboardMsg: Shift+Page Down and Up scroll the description 40 pixels
		// once the window has the keys (a left press on it), and not before or after it has them.
		windows.Show("ItemDisplayWindow", true);
		windows.Raise("ItemDisplayWindow");
		SidlWindow *display = windows.Find("ItemDisplayWindow");
		SidlWindow::Control *text = display ? display->Find("ItemDescription") : nullptr;
		if (!text) {
			printf("[preview] page keys: no ItemDescription\n");
			return 0;
		}
		std::string lines;
		for (int i = 1; i <= 40; ++i)
			lines += "Line " + std::to_string(i) + "<BR>";
		text->text = lines;
		text->scroll_pos = 0;
		h.Render(); // drawn once, for its VScrollMax
		auto page = [&](bool down, bool shift, const char *what) {
			InputEvent event;
			event.type = InputEvent::Type::Key;
			event.key = down ? InputEvent::Key::PageDown : InputEvent::Key::PageUp;
			event.shift = shift;
			frontend.OnEvent(event);
			printf("[preview] %s: focus '%s', description at %d of %d px\n", what, windows.Focused().c_str(), text->scroll_pos,
				text->scroll_max);
		};
		page(true, true, "Shift+Page Down, not pressed on");
		Rect area = frontend.ScreenArea();
		auto press = [&](int x, int y, const char *where) {
			frontend.Update(NowMs());
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			frontend.Update(NowMs());
			printf("[preview] pressed on %s: focus '%s' control '%s'\n", where, windows.Focused().c_str(),
				windows.FocusedControl().c_str());
		};
		// On the description: the STML box has the keys, and takes them (CXWnd's HandleKeyboardMsg).
		// Its right side: the debug menu's card, open here, is over the left of the screen.
		press(area.x + text->rect.Right() - 40, area.y + text->rect.y + text->rect.h / 2, "the description");
		page(true, true, "Shift+Page Down");
		// On the title bar: the window itself.
		Rect wr = windows.WindowRect("ItemDisplayWindow");
		press(area.x + wr.Right() - 60, area.y + wr.y + 6, "the title bar");
		page(true, true, "Shift+Page Down");
		page(true, true, "Shift+Page Down");
		page(false, true, "Shift+Page Up");
		page(true, false, "Page Down");
		h.Render();
		h.Snapshot("itemdisplay-scrolled");
		// CXWndManager's key repeat: Shift+Page Down held goes to the window with the keys again from
		// 350 ms, every 50 ms (ProcessWindowTransitions), and stops as it comes up.
		{
			InputEvent down;
			down.type = InputEvent::Type::Key;
			down.key = InputEvent::Key::PageDown;
			down.shift = true;
			text->scroll_pos = 0;
			frontend.OnEvent(down);
			int was = text->scroll_pos;
			h.RunUntil([] { return false; }, 300);
			int at300 = text->scroll_pos;
			h.RunUntil([] { return false; }, 300);
			int at600 = text->scroll_pos;
			InputEvent up = down;
			up.type = InputEvent::Type::KeyUp;
			frontend.OnEvent(up);
			h.RunUntil([] { return false; }, 200);
			printf("[preview] Shift+Page Down held: %d px pressed, %d at 300 ms, %d at 600 ms, %d after letting go\n", was, at300,
				at600, text->scroll_pos);
		}
		windows.Show("ItemDisplayWindow", false);
		printf("[preview] hidden: focus '%s'\n", windows.Focused().c_str());
		// The chat line has the keys: Backspace held deletes again from 350 ms, every 50 ms; a letter
		// held types its character again; the host's own repeats are dropped.
		{
			ChatManager &chats = const_cast<ChatManager &>(frontend.Chats());
			auto typed = [&] { return chats.Typing() ? chats.Typing()->InputText() : std::string("(closed)"); };
			h.Key(InputEvent::Key::Enter);
			h.Type("abcdefghijklmnop");
			auto hold = [&](InputEvent::Key key, int scan, uint32_t ch, int ms) {
				InputEvent down;
				down.type = InputEvent::Type::Key;
				down.key = key;
				down.scan = scan;
				frontend.OnEvent(down);
				if (ch) {
					InputEvent c;
					c.type = InputEvent::Type::Char;
					c.ch = ch;
					frontend.OnEvent(c);
				}
				InputEvent host = down; // a host repeat, dropped
				host.repeat = true;
				frontend.OnEvent(host);
				h.RunUntil([] { return false; }, ms);
				InputEvent up = down;
				up.type = InputEvent::Type::KeyUp;
				frontend.OnEvent(up);
				h.RunUntil([] { return false; }, 200);
			};
			hold(InputEvent::Key::Backspace, 0x0e, 0, 600);
			printf("[preview] Backspace held 600 ms: '%s'\n", typed().c_str());
			hold(InputEvent::Key::None, 0x2d, 'x', 500);
			printf("[preview] x held 500 ms: '%s'\n", typed().c_str());
			h.Key(InputEvent::Key::Escape);
		}
		// The social editor's swatches send the focus to the window (CXWnd+0x18), its other buttons
		// keep it. Its name box with the keys keeps them through a swatch's press (OnSetFocus hands
		// them back) and loses them to Clear's (OnKillFocus).
		windows.Show("SocialEditWnd", true);
		windows.Raise("SocialEditWnd");
		if (SidlWindow *social = windows.Find("SocialEditWnd")) {
			social->Focus("SEW_NameInput");
			for (const char *id : {"SEW_TC3Button", "SEW_Clear_Button"})
				if (const SidlWindow::Control *c = social->Find(id)) {
					h.Render();
					Rect area = frontend.ScreenArea();
					press(area.x + c->rect.x + c->rect.w / 2, area.y + c->rect.y + c->rect.h / 2, id);
					printf("[preview]   name box typing %d\n", social->Typing());
				}
		}
		windows.Show("SocialEditWnd", false);
		// The chat line with the keys loses them to a press on its window's output (OnKillFocus),
		// and takes them back from a press on itself.
		{
			ChatManager &chats = const_cast<ChatManager &>(frontend.Chats());
			h.Key(InputEvent::Key::Enter);
			h.Render();
			ChatManager::Window *active = chats.Typing() ? chats.At(chats.TypingIndex()) : nullptr;
			SidlWindow *chat = active ? windows.Find(active->screen) : nullptr;
			const SidlWindow::Control *output = chat ? chat->Find("CWChatOutput") : nullptr;
			const SidlWindow::Control *input = chat ? chat->Find("CWChatInput") : nullptr;
			printf("[preview] chat line opened: typing %d\n", chats.Typing() != nullptr);
			if (output && input) {
				Rect area = frontend.ScreenArea();
				press(area.x + output->rect.x + output->rect.w / 2, area.y + output->rect.y + output->rect.h / 2, "the chat output");
				printf("[preview]   chat line typing %d\n", chats.Typing() != nullptr);
				press(area.x + input->rect.x + input->rect.w / 2, area.y + input->rect.y + input->rect.h / 2, "the chat line");
				printf("[preview]   chat line typing %d\n", chats.Typing() != nullptr);
			}
			h.Key(InputEvent::Key::Escape);
		}
		return 0;
	}

	// On a replay: another player put beside us, and the PvP rules (pvp_rules.h) asked through the
	// swings, the spells they land on us, bandaging, stealing, casting, the Book of Discord's question
	// and (walking PlayerMovement over arena.s3d's regions) the arena's, by the server's ruleset.
	int PvpTest(FrontEnd &frontend, Harness &h, const std::string &eq_dir)
	{
		ZoneSession &zone = frontend.ZoneForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview]   chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		run(1500);
		if (!frontend.ZoneScene()) {
			printf("[preview] no zone view\n");
			return 1;
		}
		constexpr uint16_t Rival = 4321;
		uint16_t me = zone.MySpawnId();
		ZoneMovement here = frontend.ZoneScene()->Movement();
		ZoneSpawn rival;
		rival.id = Rival;
		rival.name = "Rival";
		rival.level = zone.Profile().level;
		rival.class_id = 1;
		rival.race = 1;
		rival.size = 6;
		rival.x = here.x;
		rival.y = here.y + 5;
		rival.z = here.z;
		zone.EditSpawnsForTests()[Rival] = rival;
		run(500);
		auto them = [&]() -> ZoneSpawn & { return zone.EditSpawnsForTests()[Rival]; };
		auto swing = [&](const char *what) {
			bool can = frontend.CanIHitForTests(Rival);
			run(50);
			printf("[preview] swing, %s: %s\n", what, can ? "yes" : "no");
		};
		auto land = [&](int spell, const char *what) {
			uint8_t body[36] = {};
			uint16_t caster = Rival, level = 50;
			int32_t instrument = 10;
			int16_t id = static_cast<int16_t>(spell);
			memcpy(body, &me, 2);
			memcpy(body + 2, &caster, 2);
			memcpy(body + 4, &level, 2);
			memcpy(body + 8, &instrument, 4);
			body[24] = 231;
			memcpy(body + 30, &id, 2);
			body[33] = 4;
			zone.InjectReplayPacket(ZoneOp::Action, body, sizeof(body));
			run(300);
			bool on = frontend.BuffsForTests().HasSpell(spell);
			printf("[preview] %s: %s\n", what, on ? "lands" : "doesn't");
			for (int slot = 0; on && slot < Buffs::Slots; ++slot)
				if (frontend.BuffsForTests().Slot(slot).spell == spell)
					const_cast<Buffs &>(frontend.BuffsForTests()).Erase(slot);
		};
		auto pvp = [&](uint16_t id, uint32_t on) {
			uint8_t body[8] = {};
			uint16_t type = 4;
			memcpy(body, &id, 2);
			memcpy(body + 2, &type, 2);
			memcpy(body + 4, &on, 4);
			zone.InjectReplayPacket(ZoneOp::SpawnAppearance, body, sizeof(body));
			run(100);
		};
		printf("[preview] level %u, deity %d, class %u, guild %d\n", zone.Profile().level, static_cast<int>(zone.Profile().deity),
			zone.Profile().class_id, zone.Self().guild_id);
		constexpr int Root = 230, Invisibility = 42, Malaisement = 111, Skin = 26;
		printf("[preview] -- no ruleset\n");
		swing("neither PvP");
		land(Root, "Root");
		land(Skin, "Skin like Wood");
		land(Invisibility, "Invisibility, not grouped");
		pvp(Rival, 1);
		land(Skin, "Skin like Wood, them PvP");
		pvp(me, 1);
		swing("both PvP");
		land(Root, "Root, both PvP");
		auto steal = [&](const char *what) {
			frontend.SetTargetForTests(Rival);
			printf("[preview] steal, %s\n", what);
			frontend.AbilitiesForTests().Use(48, frontend.NowForTests());
			run(9000);
		};
		ZoneProfile &profile = const_cast<ZoneProfile &>(zone.Profile());
		profile.class_id = 9; // a rogue, to steal
		profile.skills[48] = 100;
		run(1000);
		printf("[preview] -- the deity teams\n");
		frontend.WorldForTests().SetServerTypeForTests(4);
		pvp(me, 0);
		pvp(Rival, 0);
		int mine = static_cast<int16_t>(zone.Profile().deity);
		int other = pvp::DeityAlliance(mine) == 3 ? 215 : 206;
		for (int deity : {mine, other}) {
			them().deity = static_cast<int16_t>(deity);
			const char *side = deity == mine ? "our own deity" : "another team's";
			swing(side);
			land(Root, "Root");
			land(Skin, "Skin like Wood");
			frontend.SetTargetForTests(Rival);
			printf("[preview] casting Skin like Wood at them: %s\n",
				frontend.SpellCastForTests().CastAbility(Skin, frontend.NowForTests()) ? "yes" : "no");
			frontend.SpellCastForTests().Reset();
			run(50);
			printf("[preview] bandaging them\n");
			frontend.AbilitiesForTests().Use(9, frontend.NowForTests());
			run(500);
			if (deity != mine) { // first: the zone never answers the one that's sent
				them().level = static_cast<uint8_t>(zone.Profile().level - 6);
				steal("6 levels down");
				them().level = zone.Profile().level;
			}
			steal(side);
		}
		printf("[preview] -- resists under a debuff\n");
		for (uint32_t ruleset : {0u, 4u}) {
			frontend.WorldForTests().SetServerTypeForTests(4);
			uint8_t body[36] = {};
			uint16_t caster = Rival, level = 50;
			int32_t instrument = 10;
			int16_t id = Malaisement;
			memcpy(body, &me, 2);
			memcpy(body + 2, &caster, 2);
			memcpy(body + 4, &level, 2);
			memcpy(body + 8, &instrument, 4);
			body[24] = 231;
			memcpy(body + 30, &id, 2);
			body[33] = 4;
			zone.InjectReplayPacket(ZoneOp::Action, body, sizeof(body));
			run(200);
			frontend.WorldForTests().SetServerTypeForTests(ruleset);
			printf("[preview] Malaisement %s, ruleset %u: fire %d, cold %d, poison %d, disease %d, magic %d\n",
				frontend.BuffsForTests().HasSpell(Malaisement) ? "on us" : "not on us", ruleset, frontend.BuffsForTests().Total(46, true),
				frontend.BuffsForTests().Total(47, true), frontend.BuffsForTests().Total(48, true),
				frontend.BuffsForTests().Total(49, true), frontend.BuffsForTests().Total(50, true));
		}
		frontend.WorldForTests().SetServerTypeForTests(0);
		printf("[preview] -- the Book of Discord\n");
		for (bool yes : {false, true}) {
			zone.InjectReplayPacket(ZoneOp::QuestPkill, nullptr, 0);
			run(300);
			if (!yes)
				h.Snapshot("pvp_question");
			printf("[preview] asked %d, answered %s\n", frontend.QuestionForTests(yes) ? 1 : 0, yes ? "Yes" : "No");
			run(200);
		}
		printf("[preview] -- the Arena\n");
		render::ZoneScene arena;
		std::string error;
		if (!arena.Load(eq_dir, "arena", error)) {
			printf("[preview] %s\n", error.c_str());
			return 1;
		}
		int in = 0, entered = 0, again = 0, regions = 0;
		for (int r = 0; r < 20000; ++r) {
			render::Vec3 at;
			float radius = 0;
			if (!arena.Regions().RegionSphere(r, at, radius) || arena.Regions().RegionAt(at) != r)
				continue;
			bool is = arena.Regions().FeetAt(at).arena;
			++regions;
			PlayerMovement walker;
			walker.Place(at - render::Vec3{0, 0, 0.25f}, 0, 6, 0.46f, 0.7f, 0);
			walker.Step(MoveControls(), 1, arena);
			if (arena.Regions().RegionAt(walker.Feet() + render::Vec3{0, 0, 0.25f}) != r)
				continue;
			in += walker.InArena() && is;
			entered += walker.TakeArenaEntered() && is;
			walker.Place(walker.Feet(), 0, 6, 0.46f, 0.7f, 0); // put back where we were: not said twice
			walker.Step(MoveControls(), 1, arena);
			again += walker.TakeArenaEntered();
		}
		printf("[preview] %d regions stood in: the arena flag in %d, said %d, said again %d\n", regions, in, entered, again);
		return 0;
	}

	// Replay "packets": what the zone sends that changes our state, injected into any recording:
	// OP_LevelUpdate (up, the same and down), OP_DeleteCharge (one off a stack, its last, an empty
	// slot), OP_Reward's coins, OP_ResetSkill on a waiting skill, OP_Disarm's two answers, and the
	// charm's OP_FreezeClientControl, OP_UnfreezeClientControl and OP_ReturnClientControl.
	int PacketsTest(FrontEnd &frontend, Harness &h)
	{
		const ZoneSession &zone = frontend.Zone();
		ZoneSession &inject_to = frontend.ZoneForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat %06x: %s\n", frontend.Chat().Lines()[chat_seen].rgb, frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		run(500);
		const ZoneProfile &me = zone.Profile();

		auto level = [&](int32_t to, int32_t from) {
			int32_t body[3] = {to, from, 123};
			inject_to.InjectReplayPacket(ZoneOp::LevelUpdate, body, sizeof(body));
			run(300);
			printf("[preview] OP_LevelUpdate %d (from %d): level %u, our spawn's %u, practices %d, exp %u\n", to, from, me.level,
				zone.Self().level, me.practice_points, me.exp);
		};
		printf("[preview] level %u, our spawn's %u, practices %d, exp %u\n", me.level, zone.Self().level, me.practice_points, me.exp);
		int32_t was = me.level;
		level(was + 1, was);
		level(was + 1, was);
		level(was, was + 1);

		auto charges = [&](int16_t slot) {
			auto it = zone.Items().find(slot);
			return it == zone.Items().end() ? std::string("nothing") : it->second.name + " x" + std::to_string(it->second.charges);
		};
		auto take = [&](int16_t slot, int32_t count) {
			int32_t body[3] = {slot, -1, -count};
			inject_to.InjectReplayPacket(ZoneOp::DeleteCharge, body, sizeof(body));
			run(300);
			printf("[preview] OP_DeleteCharge slot %d, %d: %s\n", slot, count, charges(slot).c_str());
		};
		// A stack of 5 put in a free general slot (the recordings' characters carry little): one
		// off, then three, then its last; then the slot empty.
		int16_t stack = -1;
		for (int16_t slot = 22; slot < 30 && stack < 0; ++slot)
			if (!zone.Items().count(slot))
				stack = slot;
		if (stack >= 0) {
			ZoneItem bandages;
			bandages.slot = stack;
			bandages.id = 13009;
			bandages.name = "Bandages";
			bandages.charges = 5;
			inject_to.EditItems()[stack] = bandages;
			printf("[preview] slot %d: %s\n", stack, charges(stack).c_str());
			take(stack, 1);
			take(stack, 3);
			take(stack, 1);
			take(stack, 1);
		}
		else
			printf("[preview] no free slot to put a stack in\n");

		uint16_t npc = 0;
		for (const auto &[id, spawn] : zone.Spawns())
			if (npc == 0 && spawn.npc == 1)
				npc = id;
		auto purse = [&] { printf("[preview] purse %dp %dg %ds %dc\n", me.platinum, me.gold, me.silver, me.copper); };
		purse();
		for (uint16_t giver : {npc, static_cast<uint16_t>(4999)}) {
			uint8_t reward[52] = {};
			uint16_t us = zone.MySpawnId();
			int32_t coins[4] = {giver == npc ? 7 : 0, giver == npc ? 0 : 3, 5, giver == npc ? 2 : 0};
			memcpy(reward, &giver, 2);
			memcpy(reward + 2, &us, 2);
			memcpy(reward + 16, coins, sizeof(coins));
			inject_to.InjectReplayPacket(ZoneOp::Reward, reward, sizeof(reward));
			run(300);
			purse();
		}

		// A skill we have, used (its wait starts), then its timer set back a day: ready again. Used
		// once more and reset with 0 seconds: its wait starts over, so it stays unready.
		// (Sense heading, forage, begging, sneak, taunt: the first that takes.)
		int skill = -1;
		for (int candidate : {40, 27, 67, 42, 73}) {
			if (skill >= 0 || !frontend.Skills().Ready(candidate))
				continue;
			frontend.Skills().Use(candidate, NowMs());
			if (!frontend.Skills().Ready(candidate))
				skill = candidate;
		}
		auto reset = [&](int32_t seconds) {
			uint8_t body[8] = {};
			int16_t id = static_cast<int16_t>(skill);
			memcpy(body, &id, 2);
			memcpy(body + 4, &seconds, 4);
			inject_to.InjectReplayPacket(ZoneOp::ResetSkill, body, sizeof(body));
			run(300);
			printf("[preview] OP_ResetSkill %d, %d s: ready %d\n", skill, seconds, frontend.Skills().Ready(skill) ? 1 : 0);
		};
		if (skill >= 0) {
			run(300);
			printf("[preview] skill %d used: ready %d\n", skill, frontend.Skills().Ready(skill) ? 1 : 0);
			reset(0);
			reset(-static_cast<int32_t>(::Skills::Get(skill).reuse_ms / 1000 + 1));
		}
		else
			printf("[preview] no skill to use for OP_ResetSkill\n");

		for (uint8_t status : {1, 0}) {
			uint8_t body[8] = {};
			uint16_t us = zone.MySpawnId();
			memcpy(body, &npc, 2);
			memcpy(body + 2, &us, 2);
			body[6] = status;
			inject_to.InjectReplayPacket(ZoneOp::Disarm, body, sizeof(body));
			run(300);
		}

		auto control = [&](uint16_t opcode, const char *what, const std::string &name) {
			uint8_t body[65] = {};
			memcpy(body, name.c_str(), std::min<size_t>(name.size(), 64));
			inject_to.InjectReplayPacket(opcode, body, opcode == ZoneOp::ReturnClientControl ? 0 : sizeof(body));
			run(300);
			printf("[preview] %s %s: stance %u\n", what, name.c_str(), zone.Self().stance);
		};
		control(ZoneOp::FreezeClientControl, "OP_FreezeClientControl", "Somebodyelse");
		control(ZoneOp::FreezeClientControl, "OP_FreezeClientControl", zone.Self().name);
		// Frozen, the forward key moves nothing.
		ZoneMovement before = frontend.ZoneScene() ? frontend.ZoneScene()->Movement() : ZoneMovement{};
		InputEvent key;
		key.type = InputEvent::Type::Key;
		key.scan = 0x11; // W
		frontend.OnEvent(key);
		run(600);
		key.type = InputEvent::Type::KeyUp;
		frontend.OnEvent(key);
		ZoneMovement after = frontend.ZoneScene() ? frontend.ZoneScene()->Movement() : ZoneMovement{};
		printf("[preview] forward while frozen: moved %.2f\n", std::hypot(after.x - before.x, after.y - before.y));
		control(ZoneOp::UnfreezeClientControl, "OP_UnfreezeClientControl", zone.Self().name);
		control(ZoneOp::ReturnClientControl, "OP_ReturnClientControl", "");
		h.Snapshot("p0-packets");
		return 0;
	}

	// Replay "gm": what the zone answers or does to a GM, injected into any recording (EQMacEmu never
	// sends most of it), and /zone and /becomenpc as they send; last OP_GMKick, someone else's and ours.
	int GmTest(FrontEnd &frontend, Harness &h)
	{
		ZoneSession &zone = frontend.ZoneForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat %06x: %s\n", frontend.Chat().Lines()[chat_seen].rgb, frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(300);
		};
		auto inject = [&](uint16_t opcode, const void *body, size_t size) {
			zone.InjectReplayPacket(opcode, body, size);
			run(300);
		};
		auto put32 = [](uint8_t *at, int32_t value) { std::memcpy(at, &value, 4); };
		auto putf = [](uint8_t *at, float value) { std::memcpy(at, &value, 4); };
		run(500);
		const ZoneProfile &me = zone.Profile();
		const std::string name = me.name;
		printf("[preview] %s, surname '%s', gm %u\n", name.c_str(), me.last_name.c_str(), zone.Self().gm);

		// Not a GM: the commands aren't there. Then SpawnAppearance 20 makes us one.
		uint16_t id = zone.MySpawnId();
		auto appearance = [&](uint16_t who, uint16_t what, uint32_t value) {
			uint8_t body[8];
			std::memcpy(body, &who, 2);
			std::memcpy(body + 2, &what, 2);
			std::memcpy(body + 4, &value, 4);
			inject(ZoneOp::SpawnAppearance, body, sizeof(body));
		};
		appearance(id, 20, 0);
		type("/goto Nobody");
		appearance(id, 20, 1);

		uint8_t find[152] = {};
		inject(ZoneOp::GMFind, find, sizeof(find));
		put32(find + 128, 1);
		put32(find + 132, 4);
		put32(find + 136, 10);
		put32(find + 140, -20);
		put32(find + 144, 30);
		inject(ZoneOp::GMFind, find, sizeof(find));
		uint8_t corpse[132] = {};
		std::memcpy(corpse + 64, "Someone", 7);
		put32(corpse + 128, 12);
		inject(ZoneOp::GMSearchCorpse, corpse, sizeof(corpse));
		const char petition[] = "Someone\0I am stuck in a wall.";
		inject(ZoneOp::PetitionText, petition, sizeof(petition));

		// MSG_ABILITY_CHANGE: our strength, then someone else's, worked and not.
		uint8_t ability[12] = {};
		std::memcpy(ability, &id, 2);
		put32(ability + 4, 6);
		put32(ability + 8, me.str + 5);
		printf("[preview] strength %d\n", me.str);
		inject(ZoneOp::AbilityChange, ability, sizeof(ability));
		printf("[preview] strength %d\n", me.str);
		ability[0] ^= 1;
		inject(ZoneOp::AbilityChange, ability, sizeof(ability));
		put32(ability + 8, -1);
		inject(ZoneOp::AbilityChange, ability, sizeof(ability));
		uint8_t level[4] = {};
		std::memcpy(level, &id, 2);
		level[2] = static_cast<uint8_t>(me.level > 10 ? me.level - 5 : me.level + 5);
		printf("[preview] level %u, highest %u, hp %d\n", me.level, me.highest_level, frontend.CurHp());
		inject(ZoneOp::LevelSet, level, sizeof(level));
		printf("[preview] level %u (our spawn's %u), highest %u, hp %d\n", me.level, zone.Self().level, me.highest_level, frontend.CurHp());

		// ChangeHeight: ours, and the nearest NPC's.
		appearance(id, 29, 12);
		printf("[preview] our height %.1f\n", zone.Self().size);
		h.Snapshot("gm-tall");
		appearance(id, 29, 6);

		// 0x406e and 0x40c5 in this zone: 20 north of here.
		auto at = [&](const char *when) {
			const ZoneMovement &here = frontend.ZoneScene()->Movement();
			printf("[preview] %s: at %.1f, %.1f, %.1f\n", when, here.y, here.x, here.z);
		};
		at("before");
		uint8_t to[152] = {};
		const ZoneMovement here = frontend.ZoneScene()->Movement();
		put32(to + 132, static_cast<int32_t>(me.zone_id));
		put32(to + 136, static_cast<int32_t>(here.y) + 20);
		put32(to + 140, static_cast<int32_t>(here.x));
		put32(to + 144, static_cast<int32_t>(here.z));
		inject(ZoneOp::GMGoto, to, sizeof(to));
		at("0x406e");
		put32(to + 136, static_cast<int32_t>(here.y));
		inject(ZoneOp::GMSummon, to, sizeof(to));
		at("0x40c5");

		// /zone: refused each way, then an answer nobody asked for.
		uint8_t answer[88] = {};
		std::memcpy(answer, name.data(), std::min<size_t>(name.size(), 63));
		put32(answer + 64, 4);
		putf(answer + 68, here.y);
		putf(answer + 72, here.x);
		putf(answer + 76, here.z);
		for (int32_t result : {-2, -3, -6, -7, 0}) {
			type("/zone qeytoqrg");
			put32(answer + 84, result);
			inject(ZoneOp::GMZoneRequest, answer, sizeof(answer));
		}
		put32(answer + 84, 1);
		inject(ZoneOp::GMZoneRequest, answer, sizeof(answer));
		type("/zone QEYTOQRG");
		type("/zone qeynos"); // one already out
		inject(ZoneOp::GMZoneRequest, answer, sizeof(answer));

		frontend.SetTargetForTests(id);
		type("/becomenpc 14 f 1 2 3 8 40");
		printf("[preview] level max %d\n", me.npc_max_level);
		frontend.SetTargetForTests(0);
		type("/becomenpc 14");

		uint8_t kick[129] = {};
		std::memcpy(kick, "Someone", 7);
		inject(ZoneOp::GMKick, kick, sizeof(kick));
		printf("[preview] someone else kicked: quit %d\n", frontend.QuitRequested() ? 1 : 0);
		std::memset(kick, 0, sizeof(kick));
		std::memcpy(kick, name.data(), std::min<size_t>(name.size(), 63));
		inject(ZoneOp::GMKick, kick, sizeof(kick));
		printf("[preview] kicked: quit %d\n", frontend.QuitRequested() ? 1 : 0);
		return 0;
	}

	// Replay "slash": slash commands typed into any recording, printing what they say and (as the
	// zone's log) what they send.
	int SlashTest(FrontEnd &frontend, Harness &h)
	{
		ZoneSession &zone = frontend.ZoneForTests();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto run = [&](int ms) {
			h.RunUntil([] { return false; }, ms);
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat %06x: %s\n", frontend.Chat().Lines()[chat_seen].rgb, frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(300);
		};
		run(500);

		// MSG_SILENCE_SET naming someone else, then us (nothing goes out or is echoed but what's said to
		// an NPC in sight, /shout to /smile), then cleared.
		auto silence = [&](uint16_t opcode, const std::string &name) {
			printf("[preview] %04x '%s'\n", opcode, name.c_str());
			zone.InjectReplayPacket(opcode, name.c_str(), name.size() + 1);
			run(300);
			printf("[preview] silenced %d\n", zone.Silenced() ? 1 : 0);
		};
		silence(ZoneOp::SilenceSet, "Somebody");
		type("/ooc heard");
		silence(ZoneOp::SilenceSet, zone.Self().name);
		for (const char *line : {"/say one", "/shout two", "/ooc three", "/auction four", "/gu five", "/tell Somebody six", "/emote seven", "/smile"})
			type(line);
		silence(ZoneOp::SilenceClear, zone.Self().name);
		type("/smile");

		// MSG_HARMLESS_SET and _CLEAR the same way, and MSG_SPELLWORNOFF: the Luclin emitters of one
		// spell on us gone, another's left.
		for (uint16_t opcode : {ZoneOp::HarmlessSet, ZoneOp::HarmlessClear}) {
			const std::string &name = zone.Self().name;
			zone.InjectReplayPacket(opcode, name.c_str(), name.size() + 1);
			run(100);
			printf("[preview] %04x: harmless %d\n", opcode, zone.Harmless() ? 1 : 0);
		}
		if (ZoneView *view = frontend.ZoneScene()) {
			SpellEffects::Request effect;
			effect.stage = 2;
			effect.caster = effect.target = zone.MySpawnId();
			effect.duration_ms = 5000;
			const size_t others = view->SpellEmitters(); // what's going already
			auto emitters = [&] { return view->SpellEmitters() - others; };
			for (effect.effect = 1; effect.effect < 122 && emitters() == 0; ++effect.effect) {
				effect.spell = 200;
				view->StartSpellEffect(effect);
			}
			--effect.effect;
			size_t one = emitters();
			effect.spell = 201;
			view->StartSpellEffect(effect);
			size_t two = emitters();
			uint16_t worn[2] = {zone.MySpawnId(), 200};
			zone.InjectReplayPacket(ZoneOp::SpellWornOff, reinterpret_cast<const char *>(worn), sizeof(worn));
			run(50);
			printf("[preview] worn off: %zu emitters, %zu with another spell's, %zu after\n", one, two, emitters());
		}

		// /discipline: each class with nothing, a word it has and one it hasn't, then under the level,
		// and without the expansions.
		ZoneProfile &me = zone.EditProfile();
		const ZoneProfile was = me;
		me.level = 60;
		me.expansions = 0x1f;
		static const struct { uint8_t class_id; const char *word; } classes[] = {{1, "mightystrike"}, {7, "hundredfist"},
			{9, "DUELIST"}, {3, "holy"}, {4, "trueshot"}, {5, "leechcurse"}, {8, "puretone"}, {15, "beastialrage"}, {2, "resistant"}};
		for (const auto &c : classes) {
			me.class_id = c.class_id;
			printf("[preview] class %u\n", c.class_id);
			type("/discipline");
			type(std::string("/disc ") + c.word);
			type("/disc nothing");
		}
		me.class_id = 1;
		me.level = 30;
		type("/disc resistant");
		type("/disc fearless");
		me.expansions = 0;
		type("/disc resistant");
		me.class_id = 15;
		me.expansions = 2;
		type("/disc resistant");
		me = was;

		// /surname: each refusal, No, a long word cut to 19 and Yes, then the zone's two answers.
		WindowManager &windows = frontend.Windows();
		auto answer = [&](const char *button) {
			const SidlWindow *dialog = windows.Find("ConfirmationDialogBox");
			const SidlWindow::Control *text = dialog ? dialog->Find("TextOutput") : nullptr;
			const SidlWindow::Control *control = dialog ? dialog->Find(button) : nullptr;
			printf("[preview] dialog %s: %s\n", windows.Shown("ConfirmationDialogBox") ? "up" : "down", text ? text->text.c_str() : "");
			if (control) {
				h.Click(control->rect.x + control->rect.w / 2, control->rect.y + control->rect.h / 2);
				run(300);
			}
		};
		me.level = 19;
		me.last_name.clear();
		type("/surname Tester");
		me.level = 20;
		type("/surname");
		type("/surname abcdefghijklmnopqrstuvwxyzabcdef");
		type("/surname Tester Again");
		answer("No_Button");
		type("/surname abcdefghijklmnopqrstuvwxyz");
		answer("Yes_Button");
		for (uint32_t success : {0u, 1u}) {
			uint8_t body[100] = {};
			memcpy(body, me.name.data(), std::min<size_t>(me.name.size(), 63));
			memcpy(body + 64, &success, 4);
			memcpy(body + 68, "Tester", 6);
			zone.InjectReplayPacket(ZoneOp::Surname, body, sizeof(body));
			run(300);
		}
		me.last_name = "Tester";
		type("/surname Other");
		me = was;

		// /safelock: locked, the commands, keys, mouse and Escape do nothing, then the wrong password
		// and the right one; a lock with a button held, which says so each frame.
		type("/safelock");
		type("/safelock abcdefghijklmnopqrstuvwxyzabcdef");
		auto press = [&](uint8_t scan, int ms) {
			InputEvent key;
			key.type = InputEvent::Type::Key;
			key.scan = scan;
			frontend.OnEvent(key);
			run(ms);
			key.type = InputEvent::Type::KeyUp;
			frontend.OnEvent(key);
			run(100);
		};
		auto place = [&] { return frontend.ZoneScene() ? frontend.ZoneScene()->Movement() : ZoneMovement{}; };
		auto tries = [&](const char *when) {
			ZoneMovement from = place();
			press(0x11, 500); // W
			ZoneMovement to = place();
			bool inventory = windows.Shown("InventoryWindow");
			press(0x17, 100); // I
			printf("[preview] %s: forward moved %.1f, the inventory key %s\n", when, std::hypot(to.x - from.x, to.y - from.y),
				windows.Shown("InventoryWindow") == inventory ? "did nothing" : "toggled it");
			frontend.OnEvent({InputEvent::Type::MouseMove, 321, 123});
		};
		tries("unlocked");
		type("/safelock Se cret");
		tries("locked");
		h.Key(InputEvent::Key::Escape);
		run(200);
		type("hello");
		type("/who");
		type("/quit");
		type("/safelock");
		type("/safe wrong");
		type("/SAFELOCK se CRET");
		tries("unlocked");
		h.Key(InputEvent::Key::Enter);
		h.Key(InputEvent::Key::Up);
		printf("[preview] history's last: %s\n", frontend.Chat().InputText().c_str());
		h.Key(InputEvent::Key::Escape);
		frontend.OnEvent({InputEvent::Type::RightDown, 640, 360});
		type("/safelock x");
		frontend.OnEvent({InputEvent::Type::RightUp, 640, 360});
		type("/safelock x");
		run(300);

		// /hotbutton: how, a social of its own with and without a color, one of the same name, a long
		// name, then every place taken.
		const GameWindowState &state = frontend.WindowState();
		auto social = [&](const char *line) {
			type(line);
			int at = state.cursor.type == HotButton::Social ? state.cursor.value : -1;
			if (at >= 0)
				printf("[preview] social %d on the cursor: '%s' color %d '%s'\n", at, state.socials[at].name.c_str(),
					state.socials[at].color, state.socials[at].lines[0].c_str());
		};
		type("/hotbutton");
		social("/hotbutton Greet 5 /say hello there");
		social("/hotbutton \"Two words\" /sit down");
		social("/hotbutton GREET /say 5 again");
		social("/hotbutton Averyveryverylongname 12");
		for (Social &s : frontend.WindowStateForTests().socials)
			if (s.name.empty())
				s.name = "taken";
		social("/hotbutton Another /sit");

		// /mousespeed: how, a number and not one; the cursor's speed for the host.
		for (const char *line : {"/mousespeed", "/mousespeed 3", "/mousespeed fast", "/mousespeed -1", "/mousespeed 0"}) {
			type(line);
			printf("[preview] cursor speed %d\n", frontend.CursorSpeed());
		}

		// /dynamiclights: each way; off, a torch taken in hand isn't told the zone.
		auto torch = [&](uint8_t light) {
			ZoneItem &item = zone.EditItems()[13];
			item.slot = 13;
			item.item_class = 0;
			item.light = light;
			zone.UpdateAppearance();
			run(200);
			h.Render();
			printf("[preview] our light %u, carried lights %zu\n", zone.Self().light,
				frontend.ZoneScene() ? frontend.ZoneScene()->CarriedLightCount() : 0);
		};
		torch(2);
		type("/dynamiclights off");
		torch(0);
		torch(2);
		type("/dynamiclights on");
		torch(0);
		type("/dynamiclights");
		type("/dynamiclights");

		// /showspelleffects: an old effect landing on us, and a dragon breath, on and off.
		auto old_effect = [&](int effect) {
			ZoneView *view = frontend.ZoneScene();
			if (!view)
				return;
			ZoneView::DebugDraw draw;
			draw.new_spell_effects = false;
			view->SetDebugDraw(draw);
			size_t before = view->OldSpellEffectCount();
			SpellEffects::Request request;
			request.caster = request.target = zone.MySpawnId();
			request.stage = 2;
			request.old_effect = effect;
			view->StartSpellEffect(request);
			printf("[preview] old effect %d: %zu sprites and clouds made\n", effect, view->OldSpellEffectCount() - before);
		};
		type("/showspelleffects");
		old_effect(8);
		type("/showspelleffects off");
		old_effect(8);
		old_effect(61);
		type("/showspelleffects anything");
		old_effect(8);

		// /viewport: what it is, a rectangle (snapshot; what's picked in its middle), one too big, reset.
		type("/viewport");
		type("/viewport 200 -5 10 10");
		type("/viewport 300 100 640 360");
		h.Snapshot("v0-viewport");
		type("/viewport");
		type("/viewport 1000 600 640 5000");
		type("/viewport");
		type("/viewport 1000 100 100 0");
		h.Render();
		type("/viewport please reset it");
		type("/viewport");
		h.Snapshot("v1-viewport-reset");

		// /showgrass: each way (the zone has none unless the recording's one of Luclin's).
		for (const char *line : {"/showgrass", "/showgrass on", "/showgrass OFF", "/showgrass off", "/showgrass on"})
			type(line);
		printf("[preview] grass: %zu blades\n", frontend.ZoneScene() ? frontend.ZoneScene()->Grass().Count() : 0);
		return 0;
	}

	// A replay of a horse summoned (the zone's "<name>`s_Mount00", race 216): who's on what, which
	// horses aren't drawn, what the chat says, then /dismount.
	// Replay "pet": the pet window (CPetInfoWnd) through a session where a pet is made and given
	// commands: its gauge, buttons and Sit/Stand as they change; /pet's words, its buttons clicked,
	// and one held onto a hot button and pressed there (what's sent prints as the zone's log).
	int PetTest(FrontEnd &frontend, Harness &h, int seconds)
	{
		const ZoneSession &zone = frontend.Zone();
		WindowManager &windows = frontend.Windows();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto state = [&] {
			std::string out = "pet " + std::to_string(zone.MyPetId());
			std::string label;
			int gauge = frontend.Values().Gauge(16, label);
			out += " gauge " + std::to_string(gauge) + " '" + label + "';";
			if (SidlWindow *wnd = windows.Find("PetInfoWindow"))
				for (int i = 1; i <= PetWindow::Buttons; ++i)
					if (const SidlWindow::Control *c = wnd->Find(PetWindow::ButtonId(i)))
						out += std::string(" ") + PetWindow::ButtonId(i) + (c->enabled ? "" : "(off)") + "='" + c->text + "'";
			return out;
		};
		std::string last;
		auto watch = [&](int ms) {
			for (int t = 0; t < ms; t += 250) {
				h.RunUntil([] { return false; }, 250);
				chat();
				std::string now = state();
				if (now != last)
					printf("[preview] %s\n", (last = now).c_str());
			}
		};
		auto type = [&](const std::string &line) {
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 300);
			chat();
		};
		auto center = [&](const char *window, const std::string &id, int &x, int &y) {
			const SidlWindow *wnd = windows.Find(window);
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			if (!c || !windows.Shown(window))
				return false;
			Rect area = frontend.ScreenArea();
			x = area.x + c->rect.x + c->rect.w / 2;
			y = area.y + c->rect.y + c->rect.h / 2;
			return true;
		};
		auto click = [&](const char *window, const std::string &id) {
			int x, y;
			if (!center(window, id, x, y)) {
				printf("[preview] no %s in %s\n", id.c_str(), window);
				return;
			}
			printf("[preview] click %s.%s\n", window, id.c_str());
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			h.RunUntil([] { return false; }, 300);
			chat();
		};
		windows.Show("PetInfoWindow", true);
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		printf("[preview] window up: %s\n", (last = state()).c_str());
		uint64_t start = NowMs();
		h.RunUntil([&] { return zone.MyPetId() != 0xffff; }, seconds * 1000);
		watch(500);
		h.Snapshot("pet-window");
		for (const char *line : {"/pet health", "/pet SIT DOWN", "/pet attack", "/pet kill lonab", "/pet target",
		                         "/pet taunt off", "/pet bogus"})
			type(line);
		click("PetInfoWindow", "GuardButton");
		click("PetInfoWindow", "SitButton");
		// Held: onto the cursor, then onto hot button 1, then pressed there.
		int x, y;
		if (center("PetInfoWindow", "FollowButton", x, y)) {
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			h.RunUntil([] { return false; }, 900);
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			h.RunUntil([] { return false; }, 100);
			const GameWindowState &ws = frontend.WindowState();
			printf("[preview] held FollowButton: cursor type %d value %d '%s'\n", ws.cursor.type, ws.cursor.value, ws.cursor_text.c_str());
			click("HotButtonWnd", "HB_Button1");
			if (const SidlWindow *hb = windows.Find("HotButtonWnd"))
				if (const SidlWindow::Control *b = hb->Find("HB_Button1"))
					printf("[preview] hot button 1: '%s'\n", b->text.c_str());
			click("HotButtonWnd", "HB_Button1");
		}
		h.Snapshot("pet-hotbutton");
		int left = seconds * 1000 - static_cast<int>(NowMs() - start);
		watch(std::max(left, 1000));
		h.Snapshot("pet-gone");
		return 0;
	}

	int MountsTest(FrontEnd &frontend, Harness &h, int seconds)
	{
		const ZoneSession &zone = frontend.Zone();
		const Mounts &mounts = frontend.MountState();
		size_t chat_seen = 0; // from the start: the horse may be in as the zone loads
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		std::string last;
		for (int ms = 0; ms <= seconds * 1000; ms += 250) {
			h.RunUntil([] { return false; }, 250);
			chat();
			std::string state;
			std::set<uint16_t> hidden = mounts.Hidden();
			for (const auto &[id, spawn] : zone.Spawns())
				if (spawn.race == 216) {
					char line[200];
					snprintf(line, sizeof(line), "horse %u '%s' gender %u walk %.2f run %.2f rider %u%s; ", id, spawn.name.c_str(),
						spawn.gender, spawn.walk_speed, spawn.run_speed, mounts.RiderOf(id), hidden.count(id) ? " hidden" : " shown");
					state += line;
				}
			state += "our mount " + std::to_string(mounts.MountOf(zone.MySpawnId()));
			if (state != last) {
				printf("[preview] %.2f s: %s\n", ms / 1000.0, state.c_str());
				last = state;
			}
			// Others riding: the horse where the rider's updates put it, the rider on it.
			if (ms % 1000 == 0)
				for (const auto &[rider, horse] : mounts.Riders()) {
					if (rider == zone.MySpawnId())
						continue;
					ZoneView::SpawnDebug h_stats, r_stats;
					ZoneView *v = frontend.ZoneScene();
					auto spawn = zone.Spawns().find(rider);
					if (!v || !v->SpawnStats(horse, h_stats) || !v->SpawnStats(rider, r_stats) || spawn == zone.Spawns().end())
						continue;
					printf("[preview] %.0f s: rider %u (server %.1f, %.1f, speed %.2f) %s %s at %.1f, %.1f, %.1f%s; horse %s %s at "
					       "%.1f, %.1f, %.1f%s\n",
						ms / 1000.0, rider, spawn->second.y, spawn->second.x, spawn->second.speed, r_stats.model.c_str(),
						r_stats.animation.c_str(), r_stats.feet.x, r_stats.feet.y, r_stats.feet.z, r_stats.drawn ? " drawn" : "",
						h_stats.model.c_str(), h_stats.animation.c_str(), h_stats.feet.x, h_stats.feet.y, h_stats.feet.z,
						h_stats.drawn ? " drawn" : "");
				}
		}
		if (!mounts.Mounted()) {
			h.Snapshot("mounts");
			return 0;
		}
		// Riding: forward for 5 s (SetAccel's 0.02 a tick up to the horse's run speed), then let go
		// (0.03 down), each half second.
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		ZoneView *view = frontend.ZoneScene();
		auto speeds = [&](const char *when, int halves) {
			for (int i = 0; i < halves; ++i) {
				h.RunUntil([] { return false; }, 500);
				ZoneMovement m = view->Movement();
				printf("[preview] %s %.1f s: riding %d, speed %.3f, at %.1f, %.1f, %.1f\n", when, (i + 1) * 0.5,
					view->Riding(), m.speed, m.x, m.y, m.z);
			}
		};
		h.Snapshot("mounted");
		h.Key(InputEvent::Key::Up);
		speeds("forward", 10);
		h.Snapshot("riding");
		h.KeyUp(InputEvent::Key::Up);
		speeds("let go", 8);
		h.Key(InputEvent::Key::F9);
		h.Snapshot("riding-first-person");
		h.Key(InputEvent::Key::F9);
		h.Key(InputEvent::Key::Enter);
		h.Type("/dismount");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([] { return false; }, 300);
		chat();
		printf("[preview] after /dismount: our mount %u, riding %d\n", mounts.MountOf(zone.MySpawnId()), view->Riding());
		h.RunUntil([] { return false; }, 1000);
		h.Snapshot("mounts");
		return 0;
	}

	int GroupTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ZoneSession &zone = frontend.Zone();
		const Group &group = frontend.GroupState();
		frontend.ToggleDebugMenu();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 700);
			chat();
		};
		auto click = [&](const char *window, const std::string &id) {
			const SidlWindow *wnd = windows.Find(window);
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			if (!c) {
				printf("[preview] no %s in %s\n", id.c_str(), window);
				return;
			}
			printf("[preview] click %s.%s\n", window, id.c_str());
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + c->rect.h / 2;
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			frontend.Update(NowMs());
		};
		auto state = [&](const char *when) {
			printf("[preview] %s: leader '%s', invited %d, profile list:", when, group.Leader().c_str(), group.Invited() ? 1 : 0);
			for (const auto &name : zone.Profile().group_members)
				printf(" '%s'", name.c_str());
			printf("\n");
			for (int i = 0; i < Group::Members; ++i)
				if (!group.Member(i).empty()) {
					const ZoneSpawn *spawn = group.MemberSpawn(i);
					printf("[preview]   member %d: %s (%s)\n", i + 1, group.Member(i).c_str(),
						spawn ? ("in the zone, hp " + std::to_string(spawn->hp)).c_str() : "not here");
				}
			if (const SidlWindow *wnd = windows.Find("GroupWindow"))
				for (const char *id : {"InviteButton", "DisbandButton", "FollowButton", "DeclineButton"})
					if (const SidlWindow::Control *c = wnd->Find(id))
						printf("[preview]   %s %s%s\n", id, wnd->Shown(*c) ? "shown" : "hidden", c->enabled ? "" : " (disabled)");
		};
		windows.Show("GroupWindow", true);
		windows.MoveTo("GroupWindow", 300, 300);
		h.RunUntil([] { return false; }, 300);
		state("start");
		printf("[preview] waiting for Claudebot\n");
		auto bot = [&]() -> const ZoneSpawn * {
			for (const auto &[id, spawn] : zone.Spawns())
				if (spawn.name == "Claudebot")
					return &spawn;
			return nullptr;
		};
		h.RunUntil([&] { return bot() != nullptr; }, 60000);
		if (const ZoneSpawn *b = bot()) {
			// Next to them, facing them (north).
			frontend.ZoneScene()->SetPlayerPosition(b->x, b->y - 15, b->z, 0);
			h.RunUntil([] { return false; }, 1500);
		}
		printf("[preview] waiting for an invitation\n");
		h.RunUntil([&] { return group.Invited(); }, 60000);
		h.RunUntil([] { return false; }, 300);
		chat();
		state("invited");
		click("GroupWindow", "FollowButton");
		h.RunUntil([] { return false; }, 3000);
		chat();
		state("followed");
		h.Snapshot("g1-grouped");
		click("GroupWindow", "Gauge1");
		printf("[preview] target after the gauge: %u\n", frontend.Target());
		// /who here and in all of EverQuest, and filtered.
		for (const char *line : {"/who", "/who all", "/who all claude", "/who 1 10 human", "/who corpse", "/whotarget"})
			type(line);
		h.RunUntil([] { return false; }, 1500);
		chat();
		// /follow them: from 70 away we go after them and stop by them; Move back ends it.
		type("/follow");
		if (const ZoneSpawn *b = bot()) {
			frontend.ZoneScene()->SetPlayerPosition(b->x, b->y - 70, b->z, 256);
			auto gap = [&] {
				ZoneMovement m = frontend.ZoneScene()->Movement();
				return std::hypot(b->x - m.x, b->y - m.y);
			};
			printf("[preview] following from %.0f away\n", gap());
			for (int i = 0; i < 6; ++i) {
				h.RunUntil([] { return false; }, 1000);
				ZoneMovement m = frontend.ZoneScene()->Movement();
				printf("[preview]   %.0f away, heading %.0f, speed %.2f\n", gap(), m.heading, m.speed);
			}
		}
		InputEvent back;
		back.type = InputEvent::Type::Key;
		back.key = InputEvent::Key::Down;
		frontend.OnEvent(back);
		h.RunUntil([] { return false; }, 200);
		back.type = InputEvent::Type::KeyUp;
		frontend.OnEvent(back);
		h.RunUntil([] { return false; }, 300);
		chat();
		type("/disband");
		h.RunUntil([] { return false; }, 2500);
		chat();
		state("left");

		// A click on them in the world targets them (and would select them, were they a member).
		int bx = 0, by = 0;
		if (const ZoneSpawn *b = bot(); b && FindOnScreen(frontend, h, b->id, bx, by)) {
			frontend.OnEvent({InputEvent::Type::MouseMove, bx, by});
			frontend.OnEvent({InputEvent::Type::MouseDown, bx, by});
			frontend.OnEvent({InputEvent::Type::MouseUp, bx, by});
		}
		h.RunUntil([] { return false; }, 300);
		printf("[preview] target %u\n", frontend.Target());
		h.RunUntil([] { return false; }, 300);
		state("targeted");
		// /lfg on shows in /who lfg; forming the group turns it off.
		type("/lfg on");
		type("/who lfg");
		type("/invite");
		h.RunUntil([&] { return !group.Member(0).empty(); }, 10000);
		h.RunUntil([] { return false; }, 1500);
		chat();
		state("formed");
		h.Snapshot("g2-formed");
		// Target party member 1 (F2) selects them; /disband as the leader removes them.
		InputEvent f2;
		f2.type = InputEvent::Type::Key;
		f2.scan = 0x3c;
		frontend.OnEvent(f2);
		f2.type = InputEvent::Type::KeyUp;
		frontend.OnEvent(f2);
		printf("[preview] target after F2: %u\n", frontend.Target());
		// /makeleader of someone not in it, then of them; then /disband leaves (two: it's gone).
		type("/makeleader nobody");
		type("/makeleader");
		h.RunUntil([] { return false; }, 1500);
		chat();
		state("led by them");
		type("/disband");
		h.RunUntil([] { return false; }, 2500);
		chat();
		state("removed");
		type("/sit"); // CEverQuest_Camp: sitting
		type("/camp");
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		chat();
		printf("[preview] camped\n");
		return 0;
	}

	// aa: the warrior (Replaytest, 51 or more) opens the AA window from the inventory's Alt. Adv.
	// button, and its pages, rows, labels and buttons print: "-" and "+", each page's tab, a row
	// selected (the description and timer), Train on an ability it can train, /alternateadv list and
	// buy, then Done.
	int AATest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ZoneSession &zone = frontend.Zone();
		frontend.ToggleDebugMenu();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 1500);
			chat();
		};
		auto press = [&](int x, int y) {
			Rect area = frontend.ScreenArea();
			frontend.OnEvent({InputEvent::Type::MouseMove, area.x + x, area.y + y});
			frontend.OnEvent({InputEvent::Type::MouseDown, area.x + x, area.y + y});
			frontend.OnEvent({InputEvent::Type::MouseUp, area.x + x, area.y + y});
			frontend.Update(NowMs());
		};
		auto click = [&](const char *window, const std::string &id) {
			const SidlWindow *wnd = windows.Find(window);
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			if (!c || !windows.Shown(window)) {
				printf("[preview] no %s in %s\n", id.c_str(), window);
				return;
			}
			printf("[preview] click %s.%s%s\n", window, id.c_str(), c->enabled ? "" : " (disabled)");
			press(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
			h.RunUntil([] { return false; }, 1500);
			chat();
		};
		auto show = [&](const char *when, bool all_rows) {
			const ZoneProfile &me = zone.Profile();
			printf("[preview] %s: level %u, %d unspent, %d%%\n", when, me.level, me.aa_unspent, me.aa_percentage);
			SidlWindow *wnd = windows.Find(AAWindow::Screen);
			if (!wnd || !windows.Shown(AAWindow::Screen)) {
				printf("[preview]   AA window down\n");
				return;
			}
			std::string line;
			for (const char *id : {"ExpCount", "CurrentCount", "TotalCount", "Timer"})
				if (const SidlWindow::Control *c = wnd->Find(id))
					line += std::string(" ") + id + " '" + c->text + "'";
			for (const char *id : {"LessExpButton", "MoreExpButton", "TrainButton", "HotButton", "DoneButton"})
				if (const SidlWindow::Control *c = wnd->Find(id))
					line += std::string(" ") + id + (c->enabled ? " on" : " off");
			printf("[preview]  %s\n", line.c_str());
			const SidlWindow::Control *tabs = wnd->Find("Subwindows");
			printf("[preview]   page %d; description: %s\n", tabs ? tabs->tab + 1 : 0, wnd->Find("Description")->text.c_str());
			for (int page = 1; page <= AAWindow::Pages; ++page) {
				const SidlWindow::Control *list = wnd->Find("List" + std::to_string(page));
				if (!list || (!all_rows && tabs && tabs->tab != page - 1))
					continue;
				printf("[preview]   List%d: %zu rows, selected %d\n", page, list->rows.size(), list->selected_row);
				for (size_t r = 0; r < list->rows.size(); ++r) {
					std::string cells;
					for (size_t c = 0; c < list->rows[r].size(); ++c) {
						uint32_t color = r < list->cell_colors.size() && c < list->cell_colors[r].size() ? list->cell_colors[r][c] : 0;
						char hex[16];
						snprintf(hex, sizeof(hex), " (%06x)", color);
						cells += " | " + list->rows[r][c] + (c == 0 ? hex : "");
					}
					printf("[preview]     %2zu%s\n", r, cells.c_str());
				}
			}
		};
		chat();
		// The passive AAs: our stats, resists and max HP as the labels have them, and the zone's max
		// HP (OP_HPUpdate, its own sum with the AAs).
		auto stats = [&](const char *when) {
			GameValues &values = frontend.Values();
			std::string line;
			for (int eq_type : {5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18}) {
				std::string text;
				uint32_t color = 0;
				values.Label(eq_type, text, color);
				line += " " + std::to_string(eq_type) + ":" + text;
			}
			printf("[preview] %s:%s; zone max HP %d\n", when, line.c_str(), zone.MaxHp());
		};
		stats("labels 5..16, 18");
		windows.Show("InventoryWindow", true);
		frontend.Update(NowMs());
		click("InventoryWindow", "IW_AltAdvBtn");
		show("opened from the inventory", true);
		// A column separator dragged 20 to the right (CListWnd's HandleLButtonDown on it,
		// HandleMouseMove's ShiftColumnSeparator, HandleLButtonUp).
		if (SidlWindow *wnd = windows.Find(AAWindow::Screen))
			if (SidlWindow::Control *list = wnd->Find("List1"); list && list->columns.size() > 1) {
				int before = list->columns[0].width;
				int sep_x = list->client.x, sep_y = list->client.y + 3;
				Rect area = frontend.ScreenArea();
				sep_x += before;
				frontend.OnEvent({InputEvent::Type::MouseMove, area.x + sep_x, area.y + sep_y});
				frontend.OnEvent({InputEvent::Type::MouseDown, area.x + sep_x, area.y + sep_y});
				for (int step = 1; step <= 4; ++step)
					frontend.OnEvent({InputEvent::Type::MouseMove, area.x + sep_x + step * 5, area.y + sep_y + 10});
				frontend.OnEvent({InputEvent::Type::MouseUp, area.x + sep_x + 20, area.y + sep_y + 10});
				frontend.Update(NowMs());
				printf("[preview] List1 column 0: %d wide, dragged to %d\n", before, list->columns[0].width);
			}
		h.Snapshot("aa-1-open");
		click(AAWindow::Screen, "LessExpButton");
		show("after -", false);
		click(AAWindow::Screen, "MoreExpButton");
		show("after +", false);
		// Each page's tab, then back to the general page.
		SidlWindow *wnd = windows.Find(AAWindow::Screen);
		SidlWindow::Control *tabs = wnd ? wnd->Find("Subwindows") : nullptr;
		for (int page : {2, 1, 0}) {
			if (!tabs)
				break;
			Rect tab = wnd->TabRect(*tabs, page);
			printf("[preview] tab %d\n", page + 1);
			press(tab.x + tab.w / 2, tab.y + tab.h / 2);
			h.RunUntil([] { return false; }, 300);
			show("tab", false);
			if (page == 2)
				h.Snapshot("aa-2-class");
		}
		// A row of the general page: Innate Stamina (its second), then Train.
		if (SidlWindow::Control *list = wnd ? wnd->Find("List1") : nullptr; list && list->rows.size() > 1) {
			// ListRowHeight and ListHeaderHeight.
			int row_h = list->row_height > 0 ? list->row_height : SidlFontHeight(list->def->font) + 2;
			const Rect content = wnd->ContentRect(*list);
			int header = SidlFontHeight(list->def->font) + 4;
			press(content.x + 20, content.y + header + row_h + row_h / 2);
			h.RunUntil([] { return false; }, 300);
			show("a row clicked", false);
			h.Snapshot("aa-3-selected");
			click(AAWindow::Screen, "TrainButton");
			h.RunUntil([] { return false; }, 1500);
			show("after Train", false);
		}
		type("/alternateadv buy 3");
		type("/alternateadv buy 200");
		show("after /alternateadv buy", false);
		// Rampage (109; with no target the zone does nothing with it) bought, selected on the class
		// page, Hotkey onto the cursor, onto the tenth hot button; the button pressed with no target
		// ("/alt activate 109"), its timer and the button after; then the button right-clicked.
		type("#set aa_points 10"); // a GM's
		type("/alternateadv buy 109");
		printf("[preview] target %u\n", frontend.Target());
		if (tabs) {
			Rect tab = wnd->TabRect(*tabs, 2);
			press(tab.x + tab.w / 2, tab.y + tab.h / 2);
			h.RunUntil([] { return false; }, 300);
		}
		auto hot = [&](const char *when) {
			const GameWindowState &state = frontend.WindowState();
			const SidlWindow *hb = windows.Find("HotButtonWnd");
			const SidlWindow::Control *b = hb ? hb->Find("HB_Button10") : nullptr;
			printf("[preview] %s: cursor %d/%d '%s'; HB_Button10 '%s' checked %d\n", when, state.cursor.type,
				state.cursor.value, state.cursor_text.c_str(), b ? b->text.c_str() : "?", b && b->checked ? 1 : 0);
		};
		if (SidlWindow::Control *list = wnd ? wnd->Find("List3") : nullptr) {
			int row = -1;
			for (size_t r = 0; r < list->rows.size(); ++r)
				if (!list->rows[r].empty() && list->rows[r][0] == "Rampage")
					row = static_cast<int>(r);
			int row_h = list->row_height > 0 ? list->row_height : SidlFontHeight(list->def->font) + 2;
			const Rect content = wnd->ContentRect(*list);
			press(content.x + 20, content.y + SidlFontHeight(list->def->font) + 4 + row * row_h + row_h / 2);
			h.RunUntil([] { return false; }, 300);
			show("Rampage clicked", false);
			click(AAWindow::Screen, "HotButton");
			hot("after Hotkey");
			windows.Show("HotButtonWnd", true);
			frontend.Update(NowMs());
			click("HotButtonWnd", "HB_Button10");
			h.RunUntil([] { return false; }, 300);
			hot("on the hot button");
			h.Snapshot("aa-4-hotbutton");
			click("HotButtonWnd", "HB_Button10");
			h.RunUntil([] { return false; }, 2500);
			chat();
			hot("pressed");
			show("after the hot button", false);
			h.Snapshot("aa-5-used");
			click(AAWindow::Screen, "DoneButton");
			if (const SidlWindow *hb = windows.Find("HotButtonWnd"))
				if (const SidlWindow::Control *b = hb->Find("HB_Button10")) {
					Rect area = frontend.ScreenArea();
					int x = area.x + b->rect.x + b->rect.w / 2, y = area.y + b->rect.y + b->rect.h / 2;
					frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
					frontend.OnEvent({InputEvent::Type::RightDown, x, y});
					frontend.OnEvent({InputEvent::Type::RightUp, x, y});
					frontend.Update(NowMs());
				}
			h.RunUntil([] { return false; }, 300);
			show("hot button right-clicked", false);
		}
		click(AAWindow::Screen, "DoneButton");
		show("after Done", false);
		return 0;
	}

	// Live: with Claudebot in the zone through `eqclient -u clauderobot -p testpass1 --char Claudebot
	// --zone 200 --raid-invite <us> --raid-accept`: the raid commands out of a raid; /raidwindow, their
	// invitation accepted with its Accept, the commands as a member, its Disband; then /target and its
	// Invite to them, the commands as the leader, a click on their row, the options window (the loot
	// type combo, a class color picked), Add and Remove Looter, Make Leader, and Disband. The raid,
	// both lists, the labels and the buttons print at each step.
	int RaidTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ZoneSession &zone = frontend.Zone();
		const Raid &raid = frontend.RaidState();
		frontend.ToggleDebugMenu();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto type = [&](const std::string &line) {
			printf("[preview] > %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 700);
			chat();
		};
		auto press = [&](int x, int y) {
			Rect area = frontend.ScreenArea();
			frontend.OnEvent({InputEvent::Type::MouseMove, area.x + x, area.y + y});
			frontend.OnEvent({InputEvent::Type::MouseDown, area.x + x, area.y + y});
			frontend.OnEvent({InputEvent::Type::MouseUp, area.x + x, area.y + y});
			frontend.Update(NowMs());
		};
		auto click = [&](const char *window, const std::string &id) {
			const SidlWindow *wnd = windows.Find(window);
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			if (!c || !windows.Shown(window)) {
				printf("[preview] no %s in %s\n", id.c_str(), window);
				return;
			}
			printf("[preview] click %s.%s%s\n", window, id.c_str(), c->enabled ? "" : " (disabled)");
			press(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
			h.RunUntil([] { return false; }, 700);
			chat();
		};
		auto rows = [&](const char *window, const char *id, bool all) {
			SidlWindow *wnd = windows.Find(window);
			SidlWindow::Control *list = wnd ? wnd->Find(id) : nullptr;
			if (!list)
				return;
			printf("[preview]   %s: %zu rows, selected %d\n", id, list->rows.size(), list->selected_row);
			for (size_t r = 0; r < list->rows.size(); ++r) {
				const auto &row = list->rows[r];
				bool separator = r < list->separators.size() && list->separators[r];
				if (!all && (separator || row.size() < 2 || row[1] == "empty"))
					continue;
				std::string line;
				for (size_t c = 0; c < row.size(); ++c) {
					uint32_t color = r < list->cell_colors.size() && c < list->cell_colors[r].size() ? list->cell_colors[r][c] : 0;
					line += " | " + row[c];
					if (color)
						line += " (" + [&] { char b[16]; snprintf(b, sizeof(b), "%06x", color); return std::string(b); }() + ")";
				}
				printf("[preview]     %2zu%s%s\n", r, separator ? " ----" : "", line.c_str());
			}
		};
		auto ui = [&](const char *when) {
			printf("[preview] %s: in raid %d, invited %d, leading %d, leader '%s', %d members (level average %d), loot type %u\n",
				when, raid.InRaid() ? 1 : 0, raid.Invited() ? 1 : 0, raid.Leading() ? 1 : 0, raid.Leader().c_str(),
				raid.Count(), raid.LevelAverage(), raid.LootType());
			SidlWindow *wnd = windows.Find(RaidWindow::Screen);
			if (!wnd || !windows.Shown(RaidWindow::Screen)) {
				printf("[preview]   raid window down\n");
				return;
			}
			std::string buttons;
			for (const char *id : {"Raid_InviteButton", "Raid_DisbandButton", "Raid_AcceptButton", "Raid_DeclineButton",
			                       "Raid_MakeLeaderButton", "Raid_OptionsButton", "Raid_AddLooterButton", "Raid_RemoveLooterButton"})
				if (const SidlWindow::Control *c = wnd->Find(id))
					buttons += std::string(" ") + (id + 5) + (wnd->Shown(*c) ? (c->enabled ? "" : "(off)") : "(hidden)");
			printf("[preview]  %s\n", buttons.c_str());
			const SidlWindow::Control *count = wnd->Find("RAID_PlayerCountLabel"), *level = wnd->Find("RAID_LevelAverageLabel");
			printf("[preview]   count '%s', level average '%s'\n", count ? count->text.c_str() : "?", level ? level->text.c_str() : "?");
			rows(RaidWindow::Screen, "RAID_PlayerList", false);
			rows(RaidWindow::Screen, "RAID_NotInGroupPlayerList", true);
			if (windows.Shown(RaidWindow::OptionsScreen)) {
				SidlWindow *opt = windows.Find(RaidWindow::OptionsScreen);
				const SidlWindow::Control *type_label = opt->Find("RAIDOPTIONS_CurrentLootType");
				const SidlWindow::Control *combo = opt->Find("RAIDOPTIONS_SetLootTypeCombo");
				printf("[preview]   options: loot type '%s', combo %d%s\n", type_label ? type_label->text.c_str() : "?",
					combo ? combo->choice : -9, combo && !combo->enabled ? " (off)" : "");
				rows(RaidWindow::OptionsScreen, "RAIDOPTIONS_LooterList", true);
			}
		};
		auto bot = [&]() -> const ZoneSpawn * {
			for (const auto &[id, spawn] : zone.Spawns())
				if (spawn.name == "Claudebot")
					return &spawn;
			return nullptr;
		};
		ui("start");
		printf("[preview] we are %s, expansions 0x%x\n", zone.Profile().name.c_str(), zone.Profile().expansions);
		for (const char *line : {"/rsay hello?", "/raidaccept", "/setloottype 2", "/raidinvite", "/raidwindow"})
			type(line);
		windows.MoveTo(RaidWindow::Screen, 20, 20);
		h.RunUntil([] { return false; }, 300);
		ui("window up");
		h.Snapshot("r0-window");
		printf("[preview] waiting for Claudebot\n");
		h.RunUntil([&] { return bot() != nullptr; }, 60000);
		if (const ZoneSpawn *b = bot()) {
			frontend.ZoneScene()->SetPlayerPosition(b->x, b->y - 15, b->z, 0);
			h.RunUntil([] { return false; }, 1500);
		}
		printf("[preview] waiting for a raid invitation\n");
		h.RunUntil([&] { return raid.Invited(); }, 60000);
		h.RunUntil([] { return false; }, 400);
		chat();
		ui("invited");
		click(RaidWindow::Screen, "Raid_AcceptButton");
		h.RunUntil([&] { return raid.InRaid(); }, 10000);
		h.RunUntil([] { return false; }, 1500);
		chat();
		ui("joined");
		h.Snapshot("r1-joined");
		for (const char *line : {"/rsay hello raid", "/setloottype 2", "/makeraidleader Claudebot", "/raidinvite", "/addraidlooter"})
			type(line);
		click(RaidWindow::Screen, "Raid_DisbandButton");
		h.RunUntil([&] { return !raid.InRaid(); }, 10000);
		h.RunUntil([] { return false; }, 2000);
		chat();
		ui("left");

		// Ours to them: they're targeted, and accept it.
		type("/target Claudebot");
		h.RunUntil([] { return false; }, 300);
		ui("targeted");
		click(RaidWindow::Screen, "Raid_InviteButton");
		h.RunUntil([&] { return raid.Count() >= 2; }, 10000);
		h.RunUntil([] { return false; }, 1500);
		chat();
		ui("formed");
		h.Snapshot("r2-formed");
		// Their row selects them (red, and our target).
		type("/target");
		if (SidlWindow *wnd = windows.Find(RaidWindow::Screen))
			for (const char *id : {"RAID_PlayerList", "RAID_NotInGroupPlayerList"})
				if (SidlWindow::Control *list = wnd->Find(id))
					for (size_t r = 0; r < list->rows.size(); ++r)
						if (list->rows[r].size() > 1 && list->rows[r][1] == "Claudebot") {
							list->scroll_pos = 0; // scrolled to it, as a player would (in pixels)
							list->scroll_pos = wnd->ListRowRect(*list, static_cast<int>(r)).y - wnd->ListRowRect(*list, 0).y;
							Rect row = wnd->ListRowRect(*list, static_cast<int>(r));
							printf("[preview] click %s row %zu\n", id, r);
							press(row.x + 40, row.y + row.h / 2);
							h.RunUntil([] { return false; }, 700);
							chat();
						}
		printf("[preview] target %u (Claudebot %u)\n", frontend.Target(), bot() ? bot()->id : 0);
		ui("selected");
		click(RaidWindow::Screen, "Raid_OptionsButton");
		windows.MoveTo(RaidWindow::OptionsScreen, 450, 20);
		h.RunUntil([] { return false; }, 300);
		ui("options");
		// The combo's third choice, Leader Selected.
		if (SidlWindow *opt = windows.Find(RaidWindow::OptionsScreen))
			if (SidlWindow::Control *combo = opt->Find("RAIDOPTIONS_SetLootTypeCombo")) {
				press(combo->rect.x + combo->rect.w / 2, combo->rect.y + combo->rect.h / 2);
				printf("[preview] combo open %d\n", combo->list_open);
				int line = 15; // as the options test's combo: the list from 4 under it, a row a line
				const Rect &r = combo->rect;
				press(r.x + 20, r.Bottom() + 4 + line * 2 + line / 2 - 2);
				h.RunUntil([] { return false; }, 1000);
				chat();
				printf("[preview] combo choice %d, open %d\n", combo->choice, combo->list_open);
			}
		h.Snapshot("r3-options");
		click(RaidWindow::Screen, "Raid_AddLooterButton");
		h.RunUntil([] { return false; }, 1000);
		chat();
		click(RaidWindow::OptionsScreen, "Raid_OptionsButton"); // (not there: the options again from the raid window)
		click(RaidWindow::Screen, "Raid_OptionsButton");
		ui("looter added");
		click(RaidWindow::Screen, "Raid_RemoveLooterButton");
		h.RunUntil([] { return false; }, 1000);
		chat();
		ui("looter removed");
		// Warrior's color (the fourteenth button) from the picker's second swatch.
		click(RaidWindow::OptionsScreen, "RAIDOPTIONS_ClassColor13");
		click(ColorPicker::Screen, "CPW_TC1Button");
		click(ColorPicker::Screen, "CPW_Accept_Button");
		ui("warriors colored");
		h.Snapshot("r4-color");
		click(RaidWindow::Screen, "Raid_MakeLeaderButton");
		h.RunUntil([] { return false; }, 1500);
		chat();
		ui("led by them");
		click(RaidWindow::Screen, "Raid_DisbandButton");
		h.RunUntil([&] { return !raid.InRaid(); }, 10000);
		h.RunUntil([] { return false; }, 1500);
		chat();
		ui("removed");
		// The chat window's default channel: the raid again, then plain text to it, a tell and say;
		// and camping out in the raid (OP_GroupDisband and OP_RaidInvite 5 after OP_LogoutReply).
		type("/target Claudebot");
		click(RaidWindow::Screen, "Raid_InviteButton");
		h.RunUntil([&] { return raid.Count() >= 2; }, 10000);
		h.RunUntil([] { return false; }, 1500);
		chat();
		for (const char *line : {"/channel", "/channel nowhere", "/channel rs", "to the raid by default", "/channel tell Claudebot",
		                         "a tell by default", "/channel gsay", "/channel say", "said by default"})
			type(line);
		h.RunUntil([] { return false; }, 1000);
		chat();
		type("/sit"); // CEverQuest_Camp: sitting
		type("/camp");
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		chat();
		printf("[preview] camped\n");
		return 0;
	}

	// Live: what's on the ground; an item from the inventory dropped in front of us (the dialog's
	// Yes), found on the screen and picked back up, then put away; and a camp.
	int GroundTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ZoneSession &zone = frontend.Zone();
		ZoneView *view = frontend.ZoneScene();
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		Rect area = frontend.ScreenArea();
		auto press = [&](int x, int y) {
			frontend.OnEvent({InputEvent::Type::MouseMove, area.x + x, area.y + y});
			frontend.OnEvent({InputEvent::Type::MouseDown, area.x + x, area.y + y});
			frontend.OnEvent({InputEvent::Type::MouseUp, area.x + x, area.y + y});
			frontend.Update(NowMs());
		};
		auto control = [&](const char *window, const std::string &id) {
			const SidlWindow *wnd = windows.Find(window);
			if (const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr)
				press(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
			else
				printf("[preview] no %s in %s\n", id.c_str(), window);
		};
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		h.RunUntil([] { return false; }, 1500);
		h.Snapshot("o0-zone");
		printf("[preview] %zu on the ground, %zu drawn\n", zone.GroundItems().size(), view ? view->GroundItemsShown() : 0);
		int listed = 0;
		for (const auto &[id, item] : zone.GroundItems())
			if (listed++ < 6)
				printf("[preview]   %u: %s, item %d, type %u at %.0f,%.0f,%.0f\n", id, item.model.c_str(), item.item_id,
					item.object_type, item.x, item.y, item.z);
		// An item onto the cursor.
		int lone = -1;
		for (const auto &[slot, item] : zone.Items())
			if (slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral && item.item_class == 0 &&
			    !Inventory::Stacks(item) && item.no_drop != 0 && lone < 0)
				lone = slot;
		if (lone < 0) {
			printf("[preview] nothing droppable\n");
			for (const auto &[slot, item] : zone.Items())
				printf("[preview]   slot %d: '%s' class %d no drop %d\n", slot, item.name.c_str(), item.item_class, item.no_drop);
		}
		else {
			windows.Show("InventoryWindow", true);
			windows.Raise("InventoryWindow");
			control("InventoryWindow", "InvSlot" + std::to_string(lone));
			windows.Show("InventoryWindow", false);
			std::string name = zone.Items().count(Inventory::Cursor) ? zone.Items().at(Inventory::Cursor).name : "";
			printf("[preview] on the cursor: '%s'\n", name.c_str());
			// The ground in front of us, clear of the windows.
			int gx = -1, gy = -1;
			uint32_t none = 0;
			for (int y = frontend.ScreenHeight() * 3 / 4; y < frontend.ScreenHeight() - 40 && gx < 0; y += 8)
				for (int x = frontend.ScreenWidth() / 3; x < frontend.ScreenWidth() * 2 / 3 && gx < 0; x += 8)
					if (!view->PickSpawn(x, y, zone.MySpawnId()) && !view->PickGroundItem(x, y, zone.MySpawnId(), none) && !windows.Over(x, y))
						gx = x, gy = y;
			printf("[preview] the ground at %d,%d\n", gx, gy);
			size_t before = zone.GroundItems().size();
			press(gx, gy);
			printf("[preview] dialog %s\n", windows.Shown("ConfirmationDialogBox") ? "up" : "down");
			h.Snapshot("o1-confirm");
			control("ConfirmationDialogBox", "Yes_Button");
			h.RunUntil([&] { return zone.GroundItems().size() > before; }, 5000);
			h.RunUntil([] { return false; }, 800);
			chat();
			printf("[preview] dropped: cursor %s, %zu on the ground (%zu drawn)\n",
				zone.Items().count(Inventory::Cursor) ? "busy" : "free", zone.GroundItems().size(), view->GroundItemsShown());
		}
		h.Snapshot("o2-dropped");
		// Everything dropped within 10 of us (this one, and any an earlier run left) back up, one
		// at a time: found on the screen, clicked, put away.
		for (int round = 0; round < 4; ++round) {
			const ZoneProfile &me = zone.Profile();
			uint32_t mine = 0;
			for (const auto &[id, item] : zone.GroundItems())
				if (std::hypot(item.x - me.x, item.y - me.y) < 10 && mine == 0)
					mine = id;
			if (mine == 0)
				break;
			// Where it is at our feet, past our model: the pixels that pick it, and ours that pick us.
			const ZoneGroundItem &there = zone.GroundItems().at(mine);
			windows.Show("MainChat", false);
			windows.Show("InventoryWindow", false);
			auto where = [&](const char *when) {
				int on_item = 0, on_us = 0, x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
				uint32_t under = 0;
				for (int y = 0; y < frontend.ScreenHeight(); y += 2)
					for (int x = 0; x < frontend.ScreenWidth(); x += 2) {
						if (view->PickGroundItem(x, y, zone.MySpawnId(), under) && under == mine) {
							++on_item;
							x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
						} else if (view->PickSpawn(x, y, zone.MySpawnId()) == zone.MySpawnId()) {
							++on_us;
						}
					}
				printf("[preview] %s: %d pixels pick it (%d,%d to %d,%d), %d pick us\n", when, on_item * 4, x0, y0, x1, y1, on_us * 4);
			};
			if (round == 0)
				where("at our feet");
			// Then step back and aside so it's in front of us and not behind our model, out from
			// under the chat window.
			view->SetPlayerPosition(there.x + 6, there.y - 12, there.z, 0);
			h.RunUntil([] { return false; }, 1200);
			h.Snapshot("o3-before-pickup"); // drawn: picked from the last frame
			where("stepped back");
			int px = -1, py = -1;
			uint32_t picked = 0;
			for (int y = 4; y < frontend.ScreenHeight() && px < 0; y += 4)
				for (int x = 4; x < frontend.ScreenWidth() && px < 0; x += 4)
					if (view->PickGroundItem(x, y, zone.MySpawnId(), picked) && picked == mine && !windows.Over(x, y) &&
					    !view->PickSpawn(x, y, zone.MySpawnId()))
						px = x, py = y;
			printf("[preview] drop %u (%s) on the screen at %d,%d\n", mine, zone.GroundItems().at(mine).model.c_str(), px, py);
			if (px < 0)
				break;
			press(px, py);
			h.RunUntil([&] { return zone.Items().count(Inventory::Cursor) != 0; }, 5000);
			h.RunUntil([] { return false; }, 500);
			chat();
			printf("[preview] picked up: cursor '%s', %zu on the ground, inventory %s\n",
				zone.Items().count(Inventory::Cursor) ? zone.Items().at(Inventory::Cursor).name.c_str() : "",
				zone.GroundItems().size(), windows.Shown("InventoryWindow") ? "up" : "down");
			if (zone.Items().count(Inventory::Cursor))
				control("InventoryWindow", "IW_CharacterView");
			h.RunUntil([] { return false; }, 500);
			printf("[preview] put away: cursor %s\n", zone.Items().count(Inventory::Cursor) ? "busy" : "free");
			windows.Show("InventoryWindow", false);
		}
		// A forge (a tradeskill container, type 17): clicked, it opens as BagWorld1; Done closes it.
		for (const auto &[id, item] : zone.GroundItems()) {
			if (item.object_type != 17)
				continue;
			uint32_t forge = id;
			windows.Show("MainChat", false);
			view->SetPlayerPosition(item.x, item.y - 12, item.z + 20, 0); // over the floor, to fall onto it
			h.RunUntil([] { return false; }, 2500);
			h.Snapshot("o4-forge");
			int fx = -1, fy = -1;
			uint32_t picked = 0;
			for (int y = 4; y < frontend.ScreenHeight() && fx < 0; y += 4)
				for (int x = 4; x < frontend.ScreenWidth() && fx < 0; x += 4)
					if (view->PickGroundItem(x, y, zone.MySpawnId(), picked) && picked == forge && !windows.Over(x, y) &&
					    !view->PickSpawn(x, y, zone.MySpawnId()))
						fx = x, fy = y;
			printf("[preview] forge %u (%s) on the screen at %d,%d, %.1f away\n", forge, item.model.c_str(), fx, fy,
				std::hypot(item.x - zone.Profile().x, item.y - zone.Profile().y));
			if (fx < 0)
				break;
			press(fx, fy);
			h.RunUntil([&] { return windows.Shown("BagWorld1"); }, 5000);
			chat();
			if (const SidlWindow *bag = windows.Find("BagWorld1"); bag && windows.Shown("BagWorld1")) {
				const SidlWindow::Control *label = bag->Find("Container_Label");
				int slots = 0;
				for (int n = 1; n <= 10; ++n)
					if (const SidlWindow::Control *c = bag->Find("ContainerSlot" + std::to_string(n)); c && c->visible)
						++slots;
				const SidlWindow::Control *combine = bag->Find("Container_Combine");
				printf("[preview] BagWorld1 up: '%s', %d slots, Combine %s\n", label ? label->text.c_str() : "", slots,
					combine && combine->visible ? "shown" : "hidden");
				h.RunUntil([] { return false; }, 300);
				h.Snapshot("o5-forge-open");
				control("BagWorld1", "DoneButton");
				h.RunUntil([] { return false; }, 300);
				printf("[preview] after Done: BagWorld1 %s\n", windows.Shown("BagWorld1") ? "up" : "down");
			}
			else
				printf("[preview] the forge didn't open\n");
			break;
		}
		h.Key(InputEvent::Key::Enter);
		h.Type("/sit");
		h.Key(InputEvent::Key::Enter);
		h.Key(InputEvent::Key::Enter);
		h.Type("/camp");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		printf("[preview] camped\n");
		return 0;
	}

	// Live: the nearest merchant's shop opened with the right button, the first thing in a general
	// slot sold to it and bought back (the zone answering both), then Done and a camp.
	// Our class's guildmaster: walk up, right-click it, and work the training window.
	int TrainTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ZoneSession &zone = frontend.Zone();
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto press = [&](int x, int y) {
			Rect area = frontend.ScreenArea();
			InputEvent e{InputEvent::Type::MouseMove, area.x + x, area.y + y};
			frontend.OnEvent(e);
			e.type = InputEvent::Type::MouseDown;
			frontend.OnEvent(e);
			e.type = InputEvent::Type::MouseUp;
			frontend.OnEvent(e);
			frontend.Update(NowMs());
		};
		auto click = [&](const std::string &id) {
			const SidlWindow *wnd = windows.Find("TrainWindow");
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			if (c)
				press(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
			else
				printf("[preview] no %s\n", id.c_str());
		};
		auto show = [&](const char *when) {
			const SidlWindow *wnd = windows.Find("TrainWindow");
			const SidlWindow::Control *list = wnd ? wnd->Find("SkillList") : nullptr;
			if (!list)
				return;
			const ZoneProfile &me = zone.Profile();
			printf("[preview] %s: %zu rows, selected %d, practices %d, purse %dp %dg %ds %dc, Train %s\n", when,
				list->rows.size(), list->selected_row, me.practice_points, me.platinum, me.gold, me.silver, me.copper,
				wnd->Find("TrainButton") && wnd->Find("TrainButton")->enabled ? "enabled" : "disabled");
			for (const auto &row : list->rows) {
				std::string line;
				for (const auto &cell : row)
					line += "[" + cell + "]";
				printf("[preview]   %s\n", line.c_str());
			}
			for (const char *id : {"PracticeCount", "CoinCount0", "CoinCount1", "CoinCount2", "CoinCount3"})
				if (const SidlWindow::Control *c = wnd->Find(id))
					printf("[preview]   %s = %s\n", id, c->text.c_str());
		};
		const ZoneProfile &me = zone.Profile();
		std::vector<std::pair<float, uint16_t>> gms; // ours, nearest first
		for (const auto &[id, spawn] : zone.Spawns())
			if (spawn.npc == 1 && spawn.class_id == me.class_id + 16)
				gms.push_back({std::hypot(spawn.x - me.x, spawn.y - me.y), id});
		std::sort(gms.begin(), gms.end());
		if (gms.empty()) {
			printf("[preview] no guildmaster of class %d in the zone\n", me.class_id + 16);
			return 1;
		}
		frontend.ToggleDebugMenu();
		for (const char *screen : {"InventoryWindow", "MainChat"})
			windows.Show(screen, false);
		int x = 0, y = 0;
		bool found = false;
		for (const auto &[d, gm_id] : gms) {
			const ZoneSpawn &gm = zone.Spawns().at(gm_id);
			printf("[preview] guildmaster %s (%d, class %d), %.0f away; practices %d\n", gm.name.c_str(), gm_id, gm.class_id,
				d, me.practice_points);
			frontend.ZoneScene()->SetPlayerPosition(gm.x, gm.y - 10, gm.z, 0);
			h.RunUntil([] { return false; }, 2000);
			if (FindOnScreen(frontend, h, gm_id, x, y)) {
				found = true;
				break;
			}
			printf("[preview] not on the screen\n");
		}
		if (!found) {
		// Camp out, so the character isn't left in the zone.
		h.Key(InputEvent::Key::Enter);
		h.Type("/sit");
		h.Key(InputEvent::Key::Enter);
		h.Key(InputEvent::Key::Enter);
		h.Type("/camp");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		printf("[preview] camped\n");
			return 1;
		}
		frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
		frontend.OnEvent({InputEvent::Type::RightDown, x, y});
		frontend.OnEvent({InputEvent::Type::RightUp, x, y});
		if (!h.RunUntil([&] { return windows.Shown("TrainWindow"); }, 5000)) {
			chat();
			printf("[preview] no training window\n");
		// Camp out, so the character isn't left in the zone.
		h.Key(InputEvent::Key::Enter);
		h.Type("/sit");
		h.Key(InputEvent::Key::Enter);
		h.Key(InputEvent::Key::Enter);
		h.Type("/camp");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		printf("[preview] camped\n");
			return 1;
		}
		h.RunUntil([] { return false; }, 1000);
		chat();
		show("opened");
		h.Snapshot("t1-train");
		const SidlWindow *wnd = windows.Find("TrainWindow");
		const SidlWindow::Control *list = wnd->Find("SkillList");
		Rect content = wnd->ContentRect(*list);
		int heading_y = (content.y + wnd->ListRowRect(*list, 0).y) / 2; // between the top and the first row
		// The Value heading twice (down, then up), then the name's (A to Z).
		int value_x = content.x + list->columns[0].width + list->columns[1].width + 10;
		press(value_x, heading_y);
		show("by value, down");
		press(value_x, heading_y);
		show("by value, up");
		press(content.x + 10, heading_y);
		show("by name");
		// The first row with a value shown (a skill we have): picked, then trained.
		int pick = 0;
		for (size_t r = 0; r < list->rows.size(); ++r)
			if (!list->rows[r][2].empty()) {
				pick = static_cast<int>(r);
				break;
			}
		Rect row = wnd->ListRowRect(*list, pick);
		press(row.x + 10, row.y + row.h / 2);
		chat();
		show("picked");
		click("TrainButton");
		h.RunUntil([] { return false; }, 1500);
		chat();
		show("trained");
		h.Snapshot("t2-trained");
		click("DoneButton");
		h.RunUntil([] { return false; }, 1500);
		chat();
		printf("[preview] window %s\n", windows.Shown("TrainWindow") ? "up" : "down");
		// Camp out, so the character isn't left in the zone.
		h.Key(InputEvent::Key::Enter);
		h.Type("/sit");
		h.Key(InputEvent::Key::Enter);
		h.Key(InputEvent::Key::Enter);
		h.Type("/camp");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		printf("[preview] camped\n");
		return 0;
	}

	int ShopTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		const ZoneSession &zone = frontend.Zone();
		auto click = [&](const char *window, const std::string &id, bool ctrl = false) {
			const SidlWindow *wnd = windows.Find(window);
			const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr;
			if (!c) {
				printf("[preview] no %s in %s\n", id.c_str(), window);
				return;
			}
			Rect area = frontend.ScreenArea();
			int x = area.x + c->rect.x + c->rect.w / 2, y = area.y + c->rect.y + c->rect.h / 2;
			InputEvent e{InputEvent::Type::MouseMove, x, y};
			frontend.OnEvent(e);
			e.ctrl = ctrl;
			e.type = InputEvent::Type::MouseDown;
			frontend.OnEvent(e);
			e.type = InputEvent::Type::MouseUp;
			frontend.OnEvent(e);
			frontend.Update(NowMs());
		};
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto coins = [&](const char *when) {
			const ZoneProfile &me = zone.Profile();
			printf("[preview] purse %s: %dp %dg %ds %dc\n", when, me.platinum, me.gold, me.silver, me.copper);
		};
		const ZoneProfile &me = zone.Profile();
		const ZoneSpawn *merchant = nullptr;
		float best = 0;
		for (const auto &[id, spawn] : zone.Spawns()) {
			float d = std::hypot(spawn.x - me.x, spawn.y - me.y);
			if (spawn.npc == 1 && spawn.class_id == 32 && (!merchant || d < best))
				merchant = &spawn, best = d;
		}
		if (!merchant) {
			printf("[preview] no merchant in the zone\n");
			return 1;
		}
		uint16_t merchant_id = merchant->id;
		printf("[preview] merchant %s (%d), %.0f away\n", merchant->name.c_str(), merchant_id, best);
		frontend.ToggleDebugMenu(); // the debug menu (open by default) out of the way
		for (const char *screen : {"InventoryWindow", "MainChat"})
			windows.Show(screen, false);
		windows.MoveTo("MainChat", frontend.ScreenWidth() - 400, 10); // clear of the shop's Done
		frontend.ZoneScene()->SetPlayerPosition(merchant->x, merchant->y - 10, merchant->z, 0);
		h.RunUntil([] { return false; }, 2000); // our position to the zone
		int x = 0, y = 0;
		if (!FindOnScreen(frontend, h, merchant_id, x, y)) {
			printf("[preview] the merchant isn't on the screen\n");
			return 1;
		}
		frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
		frontend.OnEvent({InputEvent::Type::RightDown, x, y});
		frontend.OnEvent({InputEvent::Type::RightUp, x, y});
		if (!h.RunUntil([&] { return windows.Shown("MerchantWnd"); }, 5000)) {
			chat();
			printf("[preview] no shop\n");
			return 1;
		}
		h.RunUntil([] { return false; }, 1000); // its items
		windows.Show("MainChat", true);
		size_t count = 0;
		for (const auto &[slot, item] : zone.Items())
			if (slot >= Inventory::FirstMerchant && slot <= Inventory::LastMerchant) {
				if (count++ < 8)
					printf("[preview]   merchant slot %d: %s, %d copper\n", slot - Inventory::FirstMerchant, item.name.c_str(),
						item.price);
			}
		printf("[preview] the shop is up with %zu items; inventory %s\n", count,
			windows.Shown("InventoryWindow") ? "up" : "down");
		chat();
		h.Snapshot("m1-shop");
		// Sell the first common item in a general slot that doesn't stack.
		for (const auto &[slot, item] : zone.Items())
			if (slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral)
				printf("[preview]   our slot %d: %s, class %d, price %d, no_drop %d, no_rent %d\n", slot, item.name.c_str(),
					item.item_class, item.price, item.no_drop, item.no_rent);
		int16_t sell = -1;
		ZoneItem sold;
		for (const auto &[slot, item] : zone.Items())
			if (slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral && item.item_class == 0 &&
			    !Inventory::Stacks(item) && item.no_drop != 0 && item.price > 0 && sell < 0)
				sell = slot, sold = item;
		if (sell >= 0) {
			coins("before");
			click("InventoryWindow", "InvSlot" + std::to_string(sell));
			chat();
			h.Snapshot("m2-selected");
			click("MerchantWnd", "MW_Sell_Button");
			h.RunUntil([&] { return !zone.Items().count(sell); }, 5000);
			h.RunUntil([] { return false; }, 1000);
			chat();
			coins("after selling");
			int16_t back = -1;
			for (const auto &[slot, item] : zone.Items())
				if (slot >= Inventory::FirstMerchant && slot <= Inventory::LastMerchant && item.id == sold.id)
					back = slot;
			if (back >= 0) {
				printf("[preview] it's in the merchant's slot %d for %d copper\n", back - Inventory::FirstMerchant,
					zone.Items().at(back).price);
				click("MerchantWnd", "MW_MerchantSlot" + std::to_string(back - Inventory::FirstMerchant));
				chat();
				click("MerchantWnd", "MW_Buy_Button", true);
				h.RunUntil([&] {
					for (const auto &[slot, item] : zone.Items())
						if (slot < Inventory::FirstMerchant && item.id == sold.id)
							return true;
					return false;
				}, 5000);
				h.RunUntil([] { return false; }, 500);
				chat();
				coins("after buying it back");
				for (const auto &[slot, item] : zone.Items())
					if (slot < Inventory::FirstMerchant && item.id == sold.id)
						printf("[preview] %s is back in slot %d\n", item.name.c_str(), slot);
			}
		}
		if (sell < 0) {
			// Nothing to sell: Buy on the merchant's first item, more than we have.
			click("MerchantWnd", "MW_MerchantSlot0");
			const SidlWindow *shop = windows.Find("MerchantWnd");
			const SidlWindow::Control *buy = shop ? shop->Find("MW_Buy_Button") : nullptr;
			printf("[preview] Buy %s, %s\n", buy && buy->visible ? "shown" : "hidden", buy && buy->enabled ? "enabled" : "disabled");
			click("MerchantWnd", "MW_Buy_Button", true);
			h.RunUntil([] { return false; }, 300);
			chat();
		}
		h.Snapshot("m3-after");
		click("MerchantWnd", "DoneButton");
		h.RunUntil([] { return false; }, 300);
		printf("[preview] after Done: shop %s, inventory %s, merchant items %zu\n", windows.Shown("MerchantWnd") ? "up" : "down",
			windows.Shown("InventoryWindow") ? "up" : "down",
			static_cast<size_t>(std::count_if(zone.Items().begin(), zone.Items().end(),
				[](const auto &p) { return p.first >= Inventory::FirstMerchant; })));
		chat();
		h.Key(InputEvent::Key::Enter);
		h.Type("/sit");
		h.Key(InputEvent::Key::Enter);
		h.Key(InputEvent::Key::Enter);
		h.Type("/camp");
		h.Key(InputEvent::Key::Enter);
		h.RunUntil([&] { return zone.GetState() != ZoneSession::State::InZone && zone.GetState() != ZoneSession::State::Camping; },
			40000);
		printf("[preview] camped\n");
		return 0;
	}
}

namespace
{
	// Replay "mouse": the Options window's Mouse page, what it keeps, and the right button's mouse look
	// with each setting.
	int MouseTest(FrontEnd &frontend, Harness &h, const std::string &settings_ini)
	{
		WindowManager &windows = frontend.Windows();
		auto run = [&](int ms) { h.RunUntil([] { return false; }, ms); };
		run(500);
		windows.Show("OptionsWindow", true);
		windows.Raise("OptionsWindow");
		SidlWindow *options = windows.Find("OptionsWindow");
		SidlWindow::Control *tabs = options ? options->Find("OPTW_OptionsSubwindows") : nullptr;
		if (!tabs)
			return 1;
		for (int i = 0; i < static_cast<int>(tabs->children.size()); ++i)
			if (options->Item(tabs->children[i]).def->screen_id == "OptionsMousePage")
				options->SelectTab(*tabs, i);
		run(100);
		h.Snapshot("m0-mouse-page");
		auto state = [&](const char *what) {
			std::string line;
			for (const char *id : {"OMP_InvertYAxisCheckbox", "OMP_LookSpringCheckbox", "OMP_MouseLookCheckbox"})
				if (const SidlWindow::Control *c = options->Find(id))
					line += std::string(id + 4) + (c->visible ? "" : "(hidden)") + "=" + (c->checked ? "1 " : "0 ");
			const SidlWindow::Control *slider = options->Find("OMP_MouseSensitivitySlider");
			const SidlWindow::Control *label = options->Find("OMP_MouseSensitivityValueLabel");
			IniFile ini;
			ini.Load(settings_ini);
			printf("[preview] %s: %sslider %d '%s'; kept MouseLook=%s MouseSensitivity=%s InvertMouse=%s LookSpring=%s\n", what,
				line.c_str(), slider ? slider->slider_value : -1, label ? label->text.c_str() : "",
				ini.Get("Defaults", "MouseLook").c_str(), ini.Get("Defaults", "MouseSensitivity").c_str(),
				ini.Get("Defaults", "InvertMouse").c_str(), ini.Get("Defaults", "LookSpring").c_str());
		};
		auto click = [&](const char *id) {
			if (const SidlWindow::Control *c = options->Find(id))
				h.Click(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
			run(100);
			state(id);
		};
		// The right button held on the world and the mouse moved, how far we turn and pitch.
		auto look = [&](const char *what, int dx, int dy) {
			ZoneView *view = frontend.ZoneScene();
			windows.Show("OptionsWindow", false);
			float heading = view->Movement().heading, pitch = view->Stats().camera_pitch;
			frontend.OnEvent({InputEvent::Type::RightDown, 900, 400});
			frontend.OnEvent({InputEvent::Type::MouseMove, 900 + dx, 400 + dy});
			float turned = view->Movement().heading - heading, pitched = view->Stats().camera_pitch - pitch;
			frontend.OnEvent({InputEvent::Type::RightUp, 900 + dx, 400 + dy});
			printf("[preview] %s: moved %d,%d turned %.1f pitched %.2f\n", what, dx, dy, turned, pitched);
			windows.Show("OptionsWindow", true);
		};
		state("to start");
		look("sensitivity 4", 20, 10);
		look("sensitivity 4, fast", 200, 200);
		if (SidlWindow::Control *slider = options->Find("OMP_MouseSensitivitySlider"))
			options->SetSlider(*slider, 0);
		run(100);
		state("slider to its left end");
		look("sensitivity 1, fast", 200, 200);
		if (SidlWindow::Control *slider = options->Find("OMP_MouseSensitivitySlider"))
			options->SetSlider(*slider, 99);
		run(100);
		state("slider to its right end");
		look("sensitivity 8, fast", 200, 200);
		click("OMP_InvertYAxisCheckbox");
		look("inverted", 0, 20);
		click("OMP_MouseLookCheckbox");
		look("mouse look off", 20, 20);
		click("OMP_MouseLookCheckbox");
		click("OMP_LookSpringCheckbox");
		// Look spring, in first person only.
		if (ZoneView *view = frontend.ZoneScene()) {
			view->Pitch(20);
			run(300);
			printf("[preview] look spring in the chase view: pitch %.1f\n", view->Stats().camera_pitch);
			view->SetCameraView(ZoneView::CameraView::FirstPerson);
			for (float degrees : {30.0f, -30.0f}) {
				view->Pitch(degrees);
				float from = view->Stats().camera_pitch;
				run(300);
				printf("[preview] look spring in first person: pitch %.1f to %.1f\n", from, view->Stats().camera_pitch);
			}
		}
		h.Snapshot("m1-mouse-page");
		return 0;
	}

	// Replay "keys": the keymap's commands that only show in the view, the chat line or a file.
	int KeysTest(FrontEnd &frontend, Harness &h, const std::string &settings_ini)
	{
		auto key = [&](int scan, bool shift = false, bool ctrl = false) {
			for (auto type : {InputEvent::Type::Key, InputEvent::Type::KeyUp}) {
				InputEvent event;
				event.type = type;
				event.scan = scan;
				event.shift = shift;
				event.ctrl = ctrl;
				frontend.OnEvent(event);
				frontend.Update(NowMs());
			}
		};
		size_t seen = 0;
		auto chat = [&] {
			for (; seen < frontend.Chat().Lines().size(); ++seen)
				printf("[preview] chat: %s (%06x)\n", frontend.Chat().Lines()[seen].text.c_str(),
					frontend.Chat().Lines()[seen].rgb);
		};
		h.RunUntil([] { return false; }, 500);
		seen = frontend.Chat().Lines().size();

		// Take a screenshot (NPAD -), twice: the next number each time.
		for (const char *name : {"k0-screenshot", "k1-screenshot"}) {
			key(0x4a);
			h.Snapshot(name);
			chat();
		}

		// /hitsmode: its usage, and what it keeps; /clearhits. Nothing else is said.
		auto say = [&](const std::string &line) {
			seen = frontend.Chat().Lines().size();
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			chat();
		};
		auto hits = [&] {
			IniFile ini;
			ini.Load(settings_ini);
			for (const char *kind : {"MyHits", "OtherHitsMe", "OtherHitsOther"}) {
				printf("[preview] %s:", kind);
				for (const char *k : {"Mode", "X", "Y", "Count", "FontSize", "ShowHeader", "ShowBG", "BGWidth", "AlwaysDraw"})
					printf(" %s=%s", k, ini.Get("HitsMode", std::string(kind) + k, "-").c_str());
				printf("\n");
			}
		};
		say("/hitsmode");
		say("/hitsmode you on");
		say("/hitsmode my loud");
		say("/hitsmode me off");
		say("/hitsmode my m5 100 200 5 2 0 1 250 1");
		say("/hitsmode other M5 5000 -3 11 3 2");
		hits();
		say("/hitsmode my m3 x 300");
		say("/clearhits");
		hits();

		// Toggle mouse look (F12), off and on.
		for (int i = 0; i < 2; ++i) {
			key(0x58);
			chat();
		}

		// /debug, the menu closed and open again by its place in the ini.
		for (int i = 0; i < 2; ++i) {
			say("/debug");
			h.Snapshot(i ? "k2-debug-again" : "k2-debug");
			IniFile ini;
			ini.Load(settings_ini);
			printf("[preview] [Debug] MenuOpen=%s\n", ini.Get("Debug", "MenuOpen", "-").c_str());
		}
		say("/deb");
		say("/deb");

		// F11 as the host sends it (its key and scan code): Toggle netstat, not the debug menu.
		h.Key(InputEvent::Key::F11);
		printf("[preview] netstat after F11: %s\n", frontend.NetStatusForTests() ? "on" : "off");
		h.Key(InputEvent::Key::F11);
		printf("[preview] netstat after F11: %s\n", frontend.NetStatusForTests() ? "on" : "off");

		// Toggle netstat (F11), on to start with, from made-up stats (a replay has no connection): some
		// loss, a lot of it with nothing for 4 s, nothing for 20 s; then off.
		RdpStats net;
		frontend.SetNetStatsForTests([&net](RdpStats &stats) {
			stats = net;
			return true;
		});
		net.last_arrival_ms = 1000;
		net.arrival_age_ms = 40;
		net.sequence_history = ~0ull & ~0x00ff0000a0000010ull;
		net.last_sequence = 1234;
		net.last_ping_ms = 87;
		net.input_rate = 2048;
		h.Snapshot("k3-netstat");
		h.Snapshot("k3-netstat-same-arrival"); // the same, texts and all
		net.last_arrival_ms = 1001;
		net.arrival_age_ms = 4000;
		net.sequence_history = 0xffffff0000ffffffull;
		net.last_ping_ms = 650;
		h.Snapshot("k3-netstat-stalled");
		net.arrival_age_ms = 20000;
		net.last_ping_ms = 950;
		h.Snapshot("k3-netstat-nothing");
		key(0x57);
		h.Snapshot("k3-netstat-off");
		frontend.SetNetStatsForTests(nullptr);

		// Clip plane in (Shift+-) and out (Shift+=), past both ends.
		ZoneView *clip_view = frontend.ZoneScene();
		printf("[preview] clip plane %.1f", clip_view->ClipPlane());
		for (auto [scan, presses] : {std::pair{0x0d, 2}, std::pair{0x0c, 3}, std::pair{0x0c, 25}, std::pair{0x0d, 4}}) {
			for (int i = 0; i < presses; ++i)
				key(scan, true);
			h.Render();
			printf(", %s x%d: %.1f", scan == 0x0d ? "out" : "in", presses, clip_view->ClipPlane());
		}
		printf("\n");
		for (int i = 0; i < 20; ++i)
			key(0x0d, true);

		// The chat line's caret: Shift+Left, Home, Right and End (its edit box's), and the keypad's, which
		// do nothing (the commands' other keys, the old UI's). Then Page up and down.
		auto type = [&](const char *text) {
			for (; *text; ++text) {
				InputEvent event;
				event.type = InputEvent::Type::Char;
				event.ch = static_cast<uint32_t>(*text);
				frontend.OnEvent(event);
			}
		};
		h.Key(InputEvent::Key::Enter);
		type("abc");
		for (auto [scan, what, ch] : {std::tuple{0xcb, "Shift+Left", "1"}, std::tuple{0xc7, "Shift+Home", "2"},
		         std::tuple{0xcd, "Shift+Right", "3"}, std::tuple{0xcf, "Shift+End", "4"},
		         std::tuple{0x4b, "Shift+NPAD 4", "5"}, std::tuple{0x47, "Shift+NPAD 7", "6"}}) {
			key(scan, true);
			type(ch);
			printf("[preview] chat line: %s then %s: '%s'\n", what, ch, frontend.Chat().InputText().c_str());
		}
		h.Key(InputEvent::Key::Escape);
		for (int i = 0; i < 60; ++i)
			frontend.ChatLineForTests("line " + std::to_string(i));
		h.Render();
		auto top = [&] { // the row at the top of the window
			std::string shown = frontend.Chat().ShownText();
			return shown.substr(0, shown.find('\n'));
		};
		printf("[preview] chat text from '%s'", top().c_str());
		for (auto [scan, what] : {std::pair{0xc9, "page up"}, std::pair{0xc9, "page up"}, std::pair{0xd1, "page down"}}) {
			key(scan, true);
			h.Render();
			printf(", %s: '%s'", what, top().c_str());
		}
		printf("\n");
		for (int i = 0; i < 2; ++i) {
			key(0x23, false, true);
			printf("[preview] Toggle help window: %s\n", frontend.Windows().Shown(HelpWindow::Screen) ? "shown" : "hidden");
		}
		seen = frontend.Chat().Lines().size();

		// Center view (NPAD 5) after Look up held (Page Up), in first person and in each other view.
		ZoneView *view = frontend.ZoneScene();
		for (int v = 0; v < ZoneView::CameraViews; ++v) {
			view->SetCameraView(static_cast<ZoneView::CameraView>(v));
			InputEvent look;
			look.type = InputEvent::Type::Key;
			look.scan = v == 0 || v == 2 ? 0xc9 : 0x49; // Look up, else Alt+NPAD 9's Pitch camera up
			look.alt = v != 0 && v != 2;
			frontend.OnEvent(look);
			h.RunUntil([] { return false; }, 300);
			float before = view->Stats().camera_pitch, table = view->CurrentCameraPitch();
			key(0x4c);
			h.RunUntil([] { return false; }, 200); // the key's still down, its state let go
			printf("[preview] view %d: pitch %.1f (table %.3f), centered %.1f (table %.3f)\n", v, before, table,
				view->Stats().camera_pitch, view->CurrentCameraPitch());
			look.type = InputEvent::Type::KeyUp;
			frontend.OnEvent(look);
		}

		// Use centerscreen (U) on the nearest spawns, each faced in first person from close by.
		view->SetCameraView(ZoneView::CameraView::FirstPerson);
		int used = 0, tried = 0;
		for (const auto &[id, spawn] : frontend.Zone().Spawns()) {
			if (id == frontend.Zone().MySpawnId() || used == 4 || ++tried > 30)
				continue;
			float size = std::max(spawn.size, 1.0f);
			view->SetPlayerPosition(spawn.x, spawn.y - 8 - size, spawn.z, 0);
			h.RunUntil([] { return false; }, 200);
			h.Render();
			h.Render();
			if (view->PickSpawn(frontend.ScreenWidth() / 2, frontend.ScreenHeight() / 2, frontend.Zone().MySpawnId()) != id)
				continue;
			key(0x16);
			h.RunUntil([] { return false; }, 100);
			++used;
			printf("[preview] used %s (type %d class %d race %d): target %d of %d\n", spawn.name.c_str(), spawn.npc,
				spawn.class_id, spawn.race, frontend.Target(), id);
			chat();
			if (used == 1) {
				h.Snapshot("k2-use");
				// /shownpcnames, not a GM and as one: the NPC's name over its head off and on.
				say("/shownpcnames off");
				frontend.ZoneForTests().EditSelf().gm = 1;
				for (const char *word : {"off", "", "OFFICE", "on"}) {
					say(std::string("/shownpcnames ") + word);
					h.Snapshot(std::string("k4-names-") + (*word ? word : "nothing"));
				}
				frontend.ZoneForTests().EditSelf().gm = 0;
			}
		}
		return 0;
	}

	// Replay "facepick": /facepick with every Luclin model on.
	int FacePickTest(FrontEnd &frontend, Harness &h)
	{
		ZoneSession &zone = frontend.ZoneForTests();
		WindowManager &windows = frontend.Windows();
		auto run = [&](int ms) { h.RunUntil([] { return false; }, ms); };
		size_t seen = 0;
		auto say = [&](const std::string &line) {
			seen = frontend.Chat().Lines().size();
			printf("[preview] typing %s\n", line.c_str());
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			run(200);
			h.Render();
			for (; seen < frontend.Chat().Lines().size(); ++seen)
				printf("[preview] chat: %s (%06x)\n", frontend.Chat().Lines()[seen].text.c_str(),
					frontend.Chat().Lines()[seen].rgb);
		};
		auto look = [&](const char *what) {
			const ZoneSpawn &me = zone.Self();
			printf("[preview] %s: window %s, view %d, face %u hair %u/%u beard %u/%u eyes %u %u\n", what,
				windows.Shown(FacePick::Screen) ? "up" : "down", static_cast<int>(frontend.ZoneScene()->View()), me.face,
				me.hair_style, me.hair_color, me.beard, me.beard_color, me.eye_color1, me.eye_color2);
		};
		auto click = [&](const char *id) {
			SidlWindow *window = windows.Find(FacePick::Screen);
			const SidlWindow::Control *c = window ? window->Find(id) : nullptr;
			if (!c || !c->visible) {
				printf("[preview] %s isn't there\n", id);
				return;
			}
			seen = frontend.Chat().Lines().size();
			h.Click(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
			run(200);
			look(id);
			for (; seen < frontend.Chat().Lines().size(); ++seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[seen].text.c_str());
		};
		run(500);
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		const ZoneProfile &profile = zone.Profile();
		printf("[preview] profile: race %u expansions %x face %u hair %u/%u beard %u/%u eyes %u %u\n", profile.race,
			profile.expansions, profile.face, profile.hair_style, profile.hair_color, profile.beard, profile.beard_color,
			profile.eye_color1, profile.eye_color2);
		look("to start");
		zone.EditProfile().expansions = 3;
		say("/facepick"); // without Luclin: nothing
		look("no Luclin");
		zone.EditProfile().expansions = 0xf;
		ZoneSpawn &me = zone.EditSelf();
		const uint16_t race = me.race;
		me.race = 128;
		say("/facepick"); // an illusion
		me.race = 75;
		say("/facepick"); // no Luclin model
		me.race = race;
		say("/facepick");
		look("/facepick");
		h.Snapshot("f0-facepick");
		for (const char *id : {"Face_Up_Button", "Hair_Up_Button", "Hair_Color_Up_Button", "Eyes_Up_Button", "Beard_Up_Button",
		         "Beard_Color_Up_Button", "Wode_Up_Button", "Random_Button"})
			click(id);
		h.Snapshot("f1-random");
		click("Cancel_Button");
		h.Snapshot("f2-cancelled");
		say("/facepick");
		click("Face_Down_Button");
		click("Accept_Button");
		h.Snapshot("f3-accepted");
		say("/facepick");
		click("Face_Down_Button");
		h.Key(InputEvent::Key::Escape); // Deactivate: the look stays
		run(100);
		look("Escape");
		return 0;
	}

	// Replay "videomodes": the Video Modes window with a made-up adapter, Accept, the host's switch
	// (TakeVideoModeRequest, VideoModeChanged), No to the question and the old mode back; then
	// Accept and Yes, and the window toggled by its command.
	int VideoModesTest(FrontEnd &frontend, Harness &h)
	{
		WindowManager &windows = frontend.Windows();
		VideoModesWindow &video = frontend.VideoModesForTests();
		auto dump = [&](const char *when) {
			SidlWindow *w = windows.Find(VideoModesWindow::Screen);
			if (!w)
				return;
			const SidlWindow::Control *list = w->Find("VIDW_VideoResolutionsList");
			const SidlWindow::Control *rate = w->Find("VIDW_RefreshRateCombobox");
			const SidlWindow::Control *depth = w->Find("VIDW_BitDepthCombobox");
			std::string rows, rates, depths;
			for (const auto &row : list->rows)
				rows += (rows.empty() ? "" : ", ") + row[0];
			for (const auto &c : rate->choices)
				rates += (rates.empty() ? "" : ", ") + c;
			for (const auto &c : depth->choices)
				depths += (depths.empty() ? "" : ", ") + c;
			printf("[preview] video %s: %s, rows [%s] selected %d; rates [%s] choice %d; depths [%s] choice %d; screen %dx%d\n",
				when, windows.Shown(VideoModesWindow::Screen) ? "shown" : "hidden", rows.c_str(), list->selected_row,
				rates.c_str(), rate->choice, depths.c_str(), depth->choice, frontend.ScreenWidth(), frontend.ScreenHeight());
		};
		auto click = [&](const char *window, const char *id) {
			SidlWindow *w = windows.Find(window);
			const SidlWindow::Control *c = w ? w->Find(id) : nullptr;
			if (!c)
				return;
			int x = c->rect.x + c->rect.w / 2, y = c->rect.y + c->rect.h / 2;
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			frontend.Update(NowMs());
		};
		auto host = [&](const char *snapshot) {
			VideoMode mode;
			if (!frontend.TakeVideoModeRequest(mode)) {
				printf("[preview] video: no mode asked for\n");
				return;
			}
			printf("[preview] video: host switches to %dx%d %d bit %d Hz\n", mode.width, mode.height, mode.BitsPerPixel(),
				mode.refresh);
			frontend.VideoModeChanged(mode);
			h.RunUntil([] { return false; }, 300);
			const SidlWindow *d = windows.Find("ConfirmationDialogBox");
			const SidlWindow::Control *t = d ? d->Find("TextOutput") : nullptr;
			printf("[preview] video: screen %dx%d, question %s '%s'\n", frontend.ScreenWidth(), frontend.ScreenHeight(),
				windows.Shown("ConfirmationDialogBox") ? "up" : "down", t ? t->text.c_str() : "");
			h.Snapshot(snapshot);
		};
		video.Activate();
		dump("opened");
		h.Snapshot("v0-videomodes");
		SidlWindow::Control *list = windows.Find(VideoModesWindow::Screen)->Find("VIDW_VideoResolutionsList");
		list->selected_row = 1; // 1920x1080
		video.Click(VideoModesWindow::Screen, "VIDW_VideoResolutionsList");
		dump("1920x1080 picked");
		windows.Find(VideoModesWindow::Screen)->Find("VIDW_RefreshRateCombobox")->choice = 1;
		click(VideoModesWindow::Screen, "VIDW_AcceptButton");
		host("v1-1920x1080");
		click("ConfirmationDialogBox", "No_Button");
		host("v2-restored");
		dump("after No");
		list->selected_row = 2; // 800x600
		video.Click(VideoModesWindow::Screen, "VIDW_VideoResolutionsList");
		click(VideoModesWindow::Screen, "VIDW_AcceptButton");
		host("v3-800x600");
		click("ConfirmationDialogBox", "Yes_Button");
		VideoMode none;
		printf("[preview] video after Yes: %s, screen %dx%d\n",
			frontend.TakeVideoModeRequest(none) ? "a mode asked for" : "kept", frontend.ScreenWidth(), frontend.ScreenHeight());
		h.Snapshot("v4-kept");
		return 0;
	}

	// Replay "options": the Options window's keyboard page, and keys through the keymap.
	int OptionsTest(FrontEnd &frontend, Harness &h, const std::string &settings_ini)
	{
		WindowManager &windows = frontend.Windows();
		auto key = [&](int scan, bool shift = false, bool ctrl = false, bool alt = false, bool up = false) {
			InputEvent event;
			event.type = up ? InputEvent::Type::KeyUp : InputEvent::Type::Key;
			event.scan = scan;
			event.shift = shift;
			event.ctrl = ctrl;
			event.alt = alt;
			frontend.OnEvent(event);
			frontend.Update(NowMs());
		};
		auto press = [&](int scan, bool shift = false, bool ctrl = false, bool alt = false) {
			key(scan, shift, ctrl, alt);
			key(scan, shift, ctrl, alt, true);
		};
		size_t chat_seen = frontend.Chat().Lines().size();
		auto chat = [&] {
			for (; chat_seen < frontend.Chat().Lines().size(); ++chat_seen)
				printf("[preview] chat: %s\n", frontend.Chat().Lines()[chat_seen].text.c_str());
		};
		auto click = [&](int x, int y) {
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			frontend.Update(NowMs());
		};
		// Alt+O: Toggle options window.
		printf("[preview] options before Alt+O: %s\n", windows.Shown("OptionsWindow") ? "shown" : "hidden");
		press(0x18, false, false, true);
		printf("[preview] options after Alt+O: %s\n", windows.Shown("OptionsWindow") ? "shown" : "hidden");
		SidlWindow *options = windows.Find("OptionsWindow");
		if (!options)
			return 1;
		printf("[preview] OptionsWindow %dx%d\n", options->Bounds().w, options->Bounds().h);
		SidlWindow::Control *tabs = options->Find("OPTW_OptionsSubwindows");
		for (int page : tabs->children) {
			int shown = 0;
			for (int piece : options->Item(page).children)
				shown += options->Item(piece).visible;
			printf("[preview] page %s: %d pieces shown\n", options->Item(page).def->screen_id.c_str(), shown);
		}
		// The Colors page: the buttons in their colors; the first's color picked, accepted and saved;
		// then Reset Default Colors and yes.
		int color_tab = -1;
		for (size_t i = 0; i < tabs->children.size(); ++i)
			if (options->Item(tabs->children[i]).def->screen_id == "OptionsColorPage")
				color_tab = static_cast<int>(i);
		auto colors = [&](const char *what) {
			printf("[preview] %s:", what);
			for (int i : {0, 1, 2, 3, 13, 71})
				if (const SidlWindow::Control *b = options->Find("UserColor" + std::to_string(i)))
					printf(" %s=%06x", b->text.c_str(), b->text_color);
			printf("\n");
		};
		auto ini_color = [&](int n) {
			IniFile ini;
			ini.Load(settings_ini);
			std::string key = "User_" + std::to_string(n) + "_";
			printf("[preview] ini User_%d: %s %s %s\n", n, ini.Get("TextColors", key + "Red", "-").c_str(),
				ini.Get("TextColors", key + "Green", "-").c_str(), ini.Get("TextColors", key + "Blue", "-").c_str());
		};
		if (color_tab >= 0) {
			options->SelectTab(*tabs, color_tab);
			frontend.Update(NowMs());
			colors("color page");
			h.Snapshot("o0-colors");
			if (SidlWindow::Control *page = options->Find("OptionsColorPage")) {
				InputEvent wheel;
				wheel.type = InputEvent::Type::Wheel;
				wheel.x = page->rect.x + page->rect.w / 2;
				wheel.y = page->rect.y + page->rect.h / 2;
				wheel.wheel = -10;
				frontend.OnEvent(wheel);
				frontend.Update(NowMs());
				printf("[preview] color page scrolled %d of %d\n", page->scroll_pos, page->scroll_max);
				h.Snapshot("o0-colors-scrolled");
				wheel.wheel = 10;
				frontend.OnEvent(wheel);
				frontend.Update(NowMs());
			}
			const SidlWindow::Control *say = options->Find("UserColor0");
			click(say->rect.x + say->rect.w / 2, say->rect.y + say->rect.h / 2);
			printf("[preview] picker after UserColor0: %s\n", windows.Shown("ColorPickerWnd") ? "shown" : "hidden");
			if (const SidlWindow *picker = windows.Find("ColorPickerWnd")) {
				if (const SidlWindow::Control *swatch = picker->Find("CPW_TC3Button")) {
					printf("[preview] swatch 3 %06x\n", swatch->text_color);
					click(swatch->rect.x + swatch->rect.w / 2, swatch->rect.y + swatch->rect.h / 2);
				}
				if (const SidlWindow::Control *accept = picker->Find("CPW_Accept_Button"))
					click(accept->rect.x + accept->rect.w / 2, accept->rect.y + accept->rect.h / 2);
			}
			frontend.Update(NowMs());
			colors("after Accept (as before until the tab's picked)");
			ini_color(1);
			options->SelectTab(*tabs, 0);
			frontend.Update(NowMs());
			options->SelectTab(*tabs, color_tab);
			frontend.Update(NowMs());
			colors("tab picked again");
			const SidlWindow::Control *reset = options->Find("UserColorDefault");
			click(reset->rect.x + reset->rect.w / 2, reset->rect.y + reset->rect.h / 2);
			printf("[preview] dialog after Reset Default Colors: %s\n", windows.Shown("ConfirmationDialogBox") ? "shown" : "hidden");
			if (const SidlWindow *dialog = windows.Find("ConfirmationDialogBox"))
				if (const SidlWindow::Control *yes = dialog->Find("Yes_Button"))
					click(yes->rect.x + yes->rect.w / 2, yes->rect.y + yes->rect.h / 2);
			ini_color(1);
			options->SelectTab(*tabs, 0);
			frontend.Update(NowMs());
			options->SelectTab(*tabs, color_tab);
			frontend.Update(NowMs());
			colors("after the defaults");
		}
		// The Display page: its settings; Show PC Names, the sky, the densities and near clip picked,
		// the gamma, fade delay, window transparency and clip plane sliders moved; then back.
		int display_tab = -1;
		for (size_t i = 0; i < tabs->children.size(); ++i)
			if (options->Item(tabs->children[i]).def->screen_id == "OptionsDisplayPage")
				display_tab = static_cast<int>(i);
		if (display_tab >= 0) {
			auto page = [&](const char *what) {
				printf("[preview] display %s:", what);
				for (const char *id : {"ODP_PCNamesCheckbox", "ODP_NPCNamesCheckbox", "ODP_LevelOfDetailCheckbox"})
					if (const SidlWindow::Control *b = options->Find(id))
						printf(" %s=%d", b->text.c_str(), b->checked);
				for (const char *id : {"ODP_SkyCombobox", "ODP_SpellParticlesNearClipCombobox", "ODP_SpellParticlesDensityCombobox",
					     "ODP_ParticleDensityCombobox"})
					if (const SidlWindow::Control *c = options->Find(id))
						printf(" %s=%s", id + 4,
							c->choice >= 0 && c->choice < static_cast<int>(c->choices.size()) ? c->choices[c->choice].c_str() : "?");
				for (const char *id : {"ODP_Gamma", "ODP_ClipPlane", "ODP_FadeDelay", "ODP_FadeDuration", "ODP_WindowAlpha",
					     "ODP_FadeToAlpha", "ODP_SpellParticlesOpacity"}) {
					const SidlWindow::Control *slider = options->Find(std::string(id) + "Slider");
					const SidlWindow::Control *label = options->Find(std::string(id) + "ValueLabel");
					if (slider && label)
						printf(" %s=%d/%d '%s'", id + 4, slider->slider_value, slider->slider_ticks, label->text.c_str());
				}
				printf("\n");
				const WindowManager::Globals &g = windows.Global();
				const WindowManager::Settings *chat = windows.SettingsOf("MainChat");
				printf("[preview]   globals alpha %d fade-to %d delay %d duration %d; ChatWindow alpha %d delay %d\n", g.alpha,
					g.fade_to, g.delay, g.duration, chat ? chat->alpha : -1, chat ? chat->delay : -1);
			};
			auto ini_display = [&] {
				IniFile ini;
				ini.Load(settings_ini);
				printf("[preview] ini PCNames=%s Sky=%s ParticleDensity=%s SpellParticleNearClipPlane=%s Gamma=%s ClipPlane=%s\n",
					ini.Get("Defaults", "PCNames", "-").c_str(), ini.Get("Defaults", "Sky", "-").c_str(),
					ini.Get("Defaults", "ParticleDensity", "-").c_str(), ini.Get("Defaults", "SpellParticleNearClipPlane", "-").c_str(),
					ini.Get("Defaults", "Gamma", "-").c_str(), ini.Get("Defaults", "ClipPlane", "-").c_str());
			};
			auto press_on = [&](const char *id) {
				if (const SidlWindow::Control *b = options->Find(id))
					click(b->rect.x + b->rect.w / 2, b->rect.y + b->rect.h / 2);
			};
			auto pick = [&](const char *id, int row) {
				if (const SidlWindow::Control *c = options->Find(id)) {
					click(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
					click(c->rect.x + 20, c->rect.Bottom() + 4 + 15 * row + 15 / 2 - 2);
				}
			};
			auto slide = [&](const char *id, float at) {
				if (const SidlWindow::Control *slider = options->Find(id))
					click(slider->rect.x + static_cast<int>(slider->rect.w * at), slider->rect.y + slider->rect.h / 2);
			};
			options->SelectTab(*tabs, display_tab);
			frontend.Update(NowMs());
			page("page picked");
			h.Snapshot("o0-display");
			press_on("ODP_PCNamesCheckbox");
			pick("ODP_SkyCombobox", 2);
			pick("ODP_SpellParticlesNearClipCombobox", 3);
			pick("ODP_ParticleDensityCombobox", 1);
			slide("ODP_GammaSlider", 0.9f);
			slide("ODP_FadeDelaySlider", 0.25f);
			slide("ODP_WindowAlphaSlider", 0.5f);
			slide("ODP_ClipPlaneSlider", 0.5f);
			for (int i = 0; i < 3; ++i)
				frontend.Update(NowMs()); // the page set again each frame: the moves stay
			chat();
			page("after the clicks");
			ini_display();
			h.Snapshot("o0-display-clicked");
			press_on("ODP_PCNamesCheckbox");
			pick("ODP_SkyCombobox", 1);
			pick("ODP_SpellParticlesNearClipCombobox", 0);
			pick("ODP_ParticleDensityCombobox", 3);
			slide("ODP_GammaSlider", 0.3f);
			slide("ODP_FadeDelaySlider", 0.2f);
			slide("ODP_WindowAlphaSlider", 0.99f);
			slide("ODP_ClipPlaneSlider", 0.99f);
			frontend.Update(NowMs());
			page("restored");
			ini_display();
		}
		// The General page: its settings as the page is picked; Fast Item Destroy, Anonymous and
		// Autosplit clicked, trading with no one, Fast Drop never, the music slider moved; the ini;
		// then back.
		int general_tab = -1;
		for (size_t i = 0; i < tabs->children.size(); ++i)
			if (options->Item(tabs->children[i]).def->screen_id == "OptionsGeneralPage")
				general_tab = static_cast<int>(i);
		if (general_tab >= 0) {
			auto page = [&](const char *what) {
				printf("[preview] general %s:", what);
				for (const char *id : {"OGP_FastItemDestroyCheckbox", "OGP_GuildInvitesCheckbox", "OGP_LootAutosplitCheckbox",
					     "OGP_AnonymousCheckbox", "OGP_RoleplayingCheckbox"})
					if (const SidlWindow::Control *b = options->Find(id))
						printf(" %s=%d", b->text.c_str(), b->checked);
				for (const char *id : {"OGP_PlayerTradeCombobox", "OGP_ItemDroppingCombobox"})
					if (const SidlWindow::Control *c = options->Find(id))
						printf(" %s=%s", id + 4,
							c->choice >= 0 && c->choice < static_cast<int>(c->choices.size()) ? c->choices[c->choice].c_str() : "?");
				for (const char *id : {"OGP_SoundRealism", "OGP_MusicVolume", "OGP_SoundVolume"}) {
					const SidlWindow::Control *slider = options->Find(std::string(id) + "Slider");
					const SidlWindow::Control *label = options->Find(std::string(id) + "ValueLabel");
					if (slider && label)
						printf(" %s=%d/%d '%s'", id + 4, slider->slider_value, slider->slider_ticks, label->text.c_str());
				}
				printf("\n");
			};
			auto ini_general = [&] {
				IniFile ini;
				ini.Load(settings_ini);
				printf("[preview] ini FastItemDestroy=%s PlayerTrade=%s FastDrop=%s MusicVolume=%s\n",
					ini.Get("Defaults", "FastItemDestroy", "-").c_str(), ini.Get("Defaults", "PlayerTrade", "-").c_str(),
					ini.Get("Defaults", "FastDrop", "-").c_str(), ini.Get("Sound", "MusicVolume", "-").c_str());
			};
			auto press_on = [&](const char *id) {
				if (const SidlWindow::Control *b = options->Find(id))
					click(b->rect.x + b->rect.w / 2, b->rect.y + b->rect.h / 2);
			};
			auto pick = [&](const char *id, int row) {
				if (const SidlWindow::Control *c = options->Find(id)) {
					click(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
					click(c->rect.x + 20, c->rect.Bottom() + 4 + 15 * row + 15 / 2 - 2);
				}
			};
			options->SelectTab(*tabs, general_tab);
			frontend.Update(NowMs());
			page("page picked");
			h.Snapshot("o0-general");
			press_on("OGP_FastItemDestroyCheckbox");
			press_on("OGP_AnonymousCheckbox");
			press_on("OGP_LootAutosplitCheckbox");
			pick("OGP_PlayerTradeCombobox", 2);
			pick("OGP_ItemDroppingCombobox", 2);
			if (const SidlWindow::Control *slider = options->Find("OGP_MusicVolumeSlider"))
				click(slider->rect.x + slider->rect.w * 3 / 4, slider->rect.y + slider->rect.h / 2);
			frontend.Update(NowMs());
			chat();
			page("after the clicks");
			ini_general();
			h.Snapshot("o0-general-clicked");
			options->SelectTab(*tabs, 0 == general_tab ? 1 : 0);
			frontend.Update(NowMs());
			options->SelectTab(*tabs, general_tab);
			frontend.Update(NowMs());
			page("picked again");
			press_on("OGP_FastItemDestroyCheckbox");
			press_on("OGP_AnonymousCheckbox");
			press_on("OGP_LootAutosplitCheckbox");
			pick("OGP_PlayerTradeCombobox", 0);
			pick("OGP_ItemDroppingCombobox", 0);
			if (const SidlWindow::Control *slider = options->Find("OGP_MusicVolumeSlider"))
				click(slider->rect.x + slider->rect.w / 2, slider->rect.y + slider->rect.h / 2);
			frontend.Update(NowMs());
			chat();
			page("restored");
			ini_general();
			// /autosplit and /roleplay, shown as the page is picked again; then back.
			auto typed = [&](const char *line) {
				h.Key(InputEvent::Key::Enter);
				h.Type(line);
				h.Key(InputEvent::Key::Enter);
				frontend.Update(NowMs());
			};
			for (const char *line : {"/autosplit", "/roleplay", "/roleplay on"})
				typed(line);
			chat();
			options->SelectTab(*tabs, general_tab == 0 ? 1 : 0);
			frontend.Update(NowMs());
			options->SelectTab(*tabs, general_tab);
			frontend.Update(NowMs());
			page("after /autosplit and /roleplay");
			for (const char *line : {"/autosplit off", "/roleplay", "/roleplay off", "/roleplay"})
				typed(line);
			chat();
			options->SelectTab(*tabs, general_tab == 0 ? 1 : 0);
			frontend.Update(NowMs());
			options->SelectTab(*tabs, general_tab);
			frontend.Update(NowMs());
			page("after /autosplit off, /roleplay, /roleplay off, /roleplay");
		}
		// The Filters page: the switches as the page is picked; Guild Chat and Damage Shields
		// clicked, Bard Songs set to Group; then the ini, and a /filter shown on the next pick.
		int filter_tab = -1;
		for (size_t i = 0; i < tabs->children.size(); ++i)
			if (options->Item(tabs->children[i]).def->screen_id == "OptionsChatPage")
				filter_tab = static_cast<int>(i);
		if (filter_tab >= 0) {
			auto page = [&](const char *what) {
				printf("[preview] filters %s:", what);
				for (int i = 0; i < 10; ++i)
					if (const SidlWindow::Control *b = options->Find("Chat" + std::to_string(i)))
						printf(" %s=%d", b->text.c_str(), b->checked);
				for (const char *id : {"DamageShields", "NPCSpells"})
					if (const SidlWindow::Control *b = options->Find(id))
						printf(" %s=%d", b->text.c_str(), b->checked);
				for (const char *id : {"PCSpellsComboBox", "BardSongsComboBox", "CriticalSpellsComboBox", "CriticalMeleeComboBox"})
					if (const SidlWindow::Control *c = options->Find(id))
						printf(" %s=%s", id, c->choice >= 0 && c->choice < static_cast<int>(c->choices.size()) ? c->choices[c->choice].c_str() : "?");
				printf("\n");
			};
			auto ini_filters = [&] {
				IniFile ini;
				ini.Load(settings_ini);
				printf("[preview] ini [Filters] GuildSay=%s DamageShields=%s BardSongs=%s Ooc=%s\n",
					ini.Get("Filters", "GuildSay", "-").c_str(), ini.Get("Filters", "DamageShields", "-").c_str(),
					ini.Get("Filters", "BardSongs", "-").c_str(), ini.Get("Filters", "Ooc", "-").c_str());
			};
			options->SelectTab(*tabs, filter_tab);
			frontend.Update(NowMs());
			page("page picked");
			h.Snapshot("o0-filters");
			for (const char *id : {"Chat0", "DamageShields"})
				if (const SidlWindow::Control *b = options->Find(id))
					click(b->rect.x + b->rect.w / 2, b->rect.y + b->rect.h / 2);
			if (SidlWindow::Control *bard = options->Find("BardSongsComboBox")) {
				click(bard->rect.x + bard->rect.w / 2, bard->rect.y + bard->rect.h / 2);
				int line = 15;
				click(bard->rect.x + 20, bard->rect.Bottom() + 4 + line * 2 + line / 2 - 2); // the third, Group
			}
			page("after the clicks");
			ini_filters();
			h.Snapshot("o0-filters-clicked");
			h.Key(InputEvent::Key::Enter);
			h.Type("/filter ooc");
			h.Key(InputEvent::Key::Enter);
			frontend.Update(NowMs());
			chat();
			page("after /filter ooc (as before until picked)");
			options->SelectTab(*tabs, 0);
			frontend.Update(NowMs());
			options->SelectTab(*tabs, filter_tab);
			frontend.Update(NowMs());
			page("picked again");
			ini_filters();
			// Back as they were.
			for (const char *id : {"Chat0", "Chat5", "DamageShields"})
				if (const SidlWindow::Control *b = options->Find(id))
					click(b->rect.x + b->rect.w / 2, b->rect.y + b->rect.h / 2);
			if (SidlWindow::Control *bard = options->Find("BardSongsComboBox")) {
				click(bard->rect.x + bard->rect.w / 2, bard->rect.y + bard->rect.h / 2);
				click(bard->rect.x + 20, bard->rect.Bottom() + 4 + 15 / 2 - 2); // the first, All
			}
			page("restored");
		}
		options->SelectTab(*tabs, 3);
		SidlWindow::Control *list = options->Find("OKP_KeyboardAssignmentList");
		SidlWindow::Control *combo = options->Find("OKP_KeyboardFilterCombobox");
		auto dump = [&](const char *what) {
			printf("[preview] %s: combo '%s', %zu rows\n", what,
				combo->choice >= 0 ? combo->choices[combo->choice].c_str() : "", list->rows.size());
			for (size_t i = 0; i < list->rows.size(); ++i) {
				const auto &row = list->rows[i];
				printf("[preview]   %-28s | %-12s | %-12s\n", row[0].c_str(), row[1].c_str(), row[2].c_str());
			}
		};
		dump("keyboard page");
		h.Snapshot("o1-keyboard");
		// The combo box: its list down, then "All".
		click(combo->rect.x + combo->rect.w / 2, combo->rect.y + combo->rect.h / 2);
		printf("[preview] combo list open: %d\n", combo->list_open);
		h.Snapshot("o2-combo-open");
		int line = 15; // font 3's height
		const Rect &r = combo->rect;
		click(r.x + 20, r.Bottom() + 4 + line * 8 + line / 2 - 2); // the ninth choice, All (inside the border)
		printf("[preview] combo after pick: open %d, choice %d (%s), %zu rows\n", combo->list_open, combo->choice,
			combo->choice >= 0 ? combo->choices[combo->choice].c_str() : "", list->rows.size());
		// A list ListHeight (300) cuts short: 30 more choices give it a scrollbar (InsertChoice's
		// style 1). The wheel, the down arrow, then a pick under the scrolled rows.
		{
			std::vector<std::string> saved = combo->choices;
			int saved_choice = combo->choice;
			for (int i = 0; i < 30; ++i)
				combo->choices.push_back("Extra " + std::to_string(i));
			click(combo->rect.x + combo->rect.w / 2, combo->rect.y + combo->rect.h / 2);
			int lx = r.x + 20, ly = r.Bottom() + 40;
			InputEvent wheel{InputEvent::Type::Wheel, lx, ly};
			wheel.wheel = -2;
			frontend.OnEvent(wheel);
			frontend.Update(NowMs());
			printf("[preview] long combo: open %d, scrolled %d after two notches down\n", combo->list_open, combo->list_scroll);
			h.Snapshot("o2b-combo-scroll");
			// The down arrow: bottom right of the list, inside its border.
			int list_bottom = r.Bottom() + 300;
			int arrow_x = r.x + (r.w - 20) - 12, arrow_y = list_bottom - 10;
			frontend.OnEvent({InputEvent::Type::MouseMove, arrow_x, arrow_y});
			frontend.OnEvent({InputEvent::Type::MouseDown, arrow_x, arrow_y});
			frontend.OnEvent({InputEvent::Type::MouseUp, arrow_x, arrow_y});
			frontend.Update(NowMs());
			printf("[preview] long combo: after the down arrow at %d,%d: open %d, scrolled %d\n", arrow_x, arrow_y,
				combo->list_open, combo->list_scroll);
			click(lx, ly);
			printf("[preview] long combo: picked %d (%s), open %d\n", combo->choice,
				combo->choice >= 0 ? combo->choices[combo->choice].c_str() : "", combo->list_open);
			combo->choices = saved;
			combo->choice = saved_choice;
			combo->list_scroll = 0;
		}
		// Down again, then a press off the options window: it goes away, and nothing else hears of it.
		click(combo->rect.x + combo->rect.w / 2, combo->rect.y + combo->rect.h / 2);
		{
			const Rect &b = options->Bounds();
			int ox = b.x > 20 ? b.x - 10 : b.Right() + 10, oy = b.y + 10;
			bool open = combo->list_open;
			click(ox, oy);
			printf("[preview] combo open %d, then a press at %d,%d (on '%s'): open %d\n", open, ox, oy,
				frontend.Windows().ScreenAt(ox, oy).c_str(), combo->list_open);
		}
		// Back to Movement, then bind Move forward's alternate to Shift+F.
		combo->choice = 0;
		frontend.Windows().Find("OptionsWindow");
		click(combo->rect.x + 20, combo->rect.y + 5);
		click(r.x + 20, r.Bottom() + 4 + line / 2); // Movement
		Rect content = options->ContentRect(*list);
		int header = 15 + 4, row_h = 15 + 2;
		auto cell = [&](int row, int column) {
			int x = content.x;
			for (int c = 0; c < column; ++c)
				x += list->columns[c].width;
			click(x + 10, content.y + header + row * row_h + row_h / 2);
		};
		cell(2, 2); // Move forward, Alternate
		printf("[preview] clicked forward alt: '%s'\n", list->rows[2][2].c_str());
		key(0x2a, true);       // Shift alone: still waiting
		printf("[preview] after Shift alone: '%s'\n", list->rows[2][2].c_str());
		press(0x21, true);     // Shift+F
		printf("[preview] after Shift+F: '%s'\n", list->rows[2][2].c_str());
		cell(0, 1); // Autorun/walk, Keypress: Escape unbinds it
		press(0x01);
		printf("[preview] Autorun after Escape: '%s'\n", list->rows[0][1].c_str());
		cell(1, 1); // Jump: Enter can't be bound
		press(0x1c);
		chat();
		printf("[preview] Jump after Enter: '%s'\n", list->rows[1][1].c_str());
		IniFile ini;
		ini.Load(settings_ini);
		printf("[preview] ini: FORWARD_2=%s AUTORUN=%s JUMP=%s\n", ini.Get("KeyMaps", "KEYMAP_FORWARD_2").c_str(),
			ini.Get("KeyMaps", "KEYMAP_AUTORUN").c_str(), ini.Get("KeyMaps", "KEYMAP_JUMP").c_str());
		h.Snapshot("o3-assigned");
		// Reload defaults: the question, then Yes.
		if (const SidlWindow::Control *button = options->Find("OKP_DefaultKeysButton"))
			click(button->rect.x + 5, button->rect.y + 5);
		printf("[preview] confirmation: %s\n", windows.Shown("ConfirmationDialogBox") ? "shown" : "hidden");
		if (SidlWindow *dialog = windows.Find("ConfirmationDialogBox"))
			if (const SidlWindow::Control *yes = dialog->Find("Yes_Button"))
				click(yes->rect.x + 5, yes->rect.y + 5);
		ini = IniFile{};
		ini.Load(settings_ini);
		printf("[preview] after defaults: forward alt '%s', autorun '%s', ini FORWARD_2 '%s'\n", list->rows[2][2].c_str(),
			list->rows[0][1].c_str(), ini.Get("KeyMaps", "KEYMAP_FORWARD_2", "(none)").c_str());
		// The keymap in the zone.
		press(0x18, false, false, true); // Alt+O closes it
		printf("[preview] options after Alt+O: %s\n", windows.Shown("OptionsWindow") ? "shown" : "hidden");
		{
			// As Windows sends Alt+O: Alt down a system key, O with Alt, then Alt let go as a plain
			// key up (no Key::Alt, just its scan code). W after it isn't Alt+W (the selector).
			InputEvent alt;
			alt.type = InputEvent::Type::Key;
			alt.key = InputEvent::Key::Alt;
			frontend.OnEvent(alt);
			press(0x18, false, false, true);
			InputEvent alt_up;
			alt_up.type = InputEvent::Type::KeyUp;
			alt_up.scan = 0x38;
			frontend.OnEvent(alt_up);
			bool selector = windows.Shown("SelectorWindow");
			press(0x11);
			printf("[preview] Alt+O, Alt up, W: options %s, selector %s -> %s\n",
				windows.Shown("OptionsWindow") ? "shown" : "hidden", selector ? "shown" : "hidden",
				windows.Shown("SelectorWindow") ? "shown" : "hidden");
			key(0x11, false, false, false, true);
			press(0x18, false, false, true);
		}
		press(0x13, false, true); // Ctrl+R
		chat();
		bool compass = windows.Shown("CompassWindow");
		press(0x20, false, false, true); // Alt+D
		printf("[preview] compass %s -> %s\n", compass ? "shown" : "hidden", windows.Shown("CompassWindow") ? "shown" : "hidden");
		press(0x17); // I: inventory
		printf("[preview] inventory after I: %s\n", windows.Shown("InventoryWindow") ? "shown" : "hidden");
		press(0x30, false, true); // Ctrl+B: spellbook
		printf("[preview] spellbook after Ctrl+B: %s\n", windows.Shown("SpellBookWnd") ? "shown" : "hidden");
		press(0x30, false, true);
		printf("[preview] spellbook after Ctrl+B again: %s\n", windows.Shown("SpellBookWnd") ? "shown" : "hidden");
		press(0x18, false, true); // Ctrl+O: actions social page
		if (SidlWindow *actions = windows.Find("ActionsWindow"))
			printf("[preview] actions %s, page %d\n", windows.Shown("ActionsWindow") ? "shown" : "hidden",
				actions->Find("ACTW_ActionsSubwindows")->tab);
		press(0x04, true); // Shift+3: hot button page 3
		if (SidlWindow *hot = windows.Find("HotButtonWnd"))
			frontend.Update(NowMs()), printf("[preview] hot page label '%s'\n", hot->Find("HB_CurrentPageLabel")->text.c_str());
		press(0x3b); // F1
		printf("[preview] target after F1: %u (me %u)\n", frontend.Target(), frontend.Zone().MySpawnId());
		// W held: moving; let go: stopped. Typing: W goes into the chat line, and Shift+Up brings back what was sent.
		ZoneView *view = frontend.ZoneScene();
		key(0x11);
		h.RunUntil([] { return false; }, 400);
		printf("[preview] W held: speed %.2f\n", view ? view->Movement().speed : -1.0f);
		key(0x11, false, false, false, true);
		h.RunUntil([] { return false; }, 400);
		printf("[preview] W let go: speed %.2f\n", view ? view->Movement().speed : -1.0f);
		// Num Lock: autorun on and off; on again, Move back (S) ends it.
		auto autorun = [&](const char *what) {
			h.RunUntil([] { return false; }, 400);
			printf("[preview] %s: speed %.2f\n", what, view ? view->Movement().speed : -1.0f);
		};
		key(0x45), key(0x45, false, false, false, true);
		autorun("Num Lock");
		key(0x45), key(0x45, false, false, false, true);
		autorun("Num Lock again");
		key(0x45), key(0x45, false, false, false, true);
		autorun("Num Lock a third time");
		key(0x1f), key(0x1f, false, false, false, true);
		autorun("then S tapped");
		h.Key(InputEvent::Key::Enter);
		h.Type("/loc");
		h.Key(InputEvent::Key::Enter);
		frontend.Update(NowMs());
		chat();
		h.Key(InputEvent::Key::Enter);
		key(0x11);
		h.Type("w");
		key(0x11, false, false, false, true);
		press(0xc8, true); // Shift+Up
		frontend.Update(NowMs());
		if (SidlWindow *chat_window = windows.Find("MainChat"))
			printf("[preview] chat input after W and Shift+Up: '%s'\n", chat_window->Find("CWChatInput")->text.c_str());
		h.Snapshot("o4-done");
		return 0;
	}
}

// F9 through eqgame's five views, the camera keys in a user camera, then the lost connection
// screen and the quit after it.
int CamerasTest(FrontEnd &frontend, Harness &h)
{
	ZoneView *view = frontend.ZoneScene();
	if (!view)
		return 1;
	auto key = [&](uint8_t scan, bool alt, bool down) {
		InputEvent event;
		event.type = down ? InputEvent::Type::Key : InputEvent::Type::KeyUp;
		event.scan = scan;
		event.alt = alt;
		frontend.OnEvent(event);
	};
	h.RunUntil([] { return false; }, 500);
	const char *names[] = {"first-person", "overhead", "chase", "user1", "user2"};
	printf("[preview] view %d to start\n", static_cast<int>(view->View()));
	for (int i = 0; i < 6; ++i) {
		int at = static_cast<int>(view->View());
		h.Snapshot("v" + std::to_string(i) + "-" + names[at]);
		printf("[preview] view %d (%s)\n", at, names[at]);
		key(0x43, false, true); // F9
		key(0x43, false, false);
		h.RunUntil([] { return false; }, 300);
	}
	// To user camera 1, then Raise camera and Tether-slide right held a second.
	while (view->View() != ZoneView::CameraView::User1) {
		key(0x43, false, true);
		key(0x43, false, false);
	}
	key(0x38, false, true); // Alt
	key(0x48, true, true);
	key(0x4d, true, true);
	h.RunUntil([] { return false; }, 1000);
	key(0x48, true, false);
	key(0x4d, true, false);
	key(0x38, false, false);
	h.RunUntil([] { return false; }, 200);
	h.Snapshot("v6-user1-raised-slid");
	printf("[preview] user camera 1 after the keys: view %d\n", static_cast<int>(view->View()));
	frontend.LoseConnectionForTests(false);
	h.Snapshot("x0-disconnected");
	h.RunUntil([&] { return frontend.QuitRequested(); }, 5000);
	printf("[preview] lost connection: shown %d, quit %d\n", frontend.LostConnectionShown() ? 1 : 0,
		frontend.QuitRequested() ? 1 : 0);
	return 0;

}

// --options: the start screen's OPTIONS (ours) over a fresh OUTDIR/Gnomebrew.ini: every page,
// a change on most, Cancel dropping them, Save writing them and the front end taking them in.
int OptionsScreenTest(FrontEnd &frontend, Harness &h, const std::string &settings_ini)
{
	using Page = settings::Page;
	OptionsScreen &screen = frontend.OptionsForTests();
	int failures = 0;
	auto expect = [&](bool ok, const std::string &what) {
		printf("[preview] options: %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
		failures += ok ? 0 : 1;
	};
	auto press = [&](const Rect &rect) {
		int x = rect.x + rect.w / 2, y = rect.y + rect.h / 2;
		frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
		frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
		frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
		h.Render();
	};
	auto page = [&](Page which) {
		press(screen.TabRect(which));
		return screen.CurrentPage() == which;
	};
	// A control scrolled into view (the wheel over the list), then where it is.
	auto find = [&](const char *section, const char *key, int column = 0) {
		Rect list = screen.ListRect();
		for (int i = 0; i < 40 && screen.ControlRect(section, key, column).w == 0; ++i) {
			InputEvent wheel{InputEvent::Type::Wheel, list.x + 4, list.y + list.h / 2};
			wheel.wheel = -1;
			frontend.OnEvent(wheel);
			h.Render();
		}
		return screen.ControlRect(section, key, column);
	};
	auto pick = [&](const char *section, const char *key, const std::string &label_value) {
		// The choices are in the table's order; find the one wanted by trying each in turn.
		for (int k = 0; k < 10; ++k) {
			press(find(section, key));
			Rect drop = screen.DropDownRect();
			if (drop.h == 0 || 2 + k * OptionsScreen::DropItemH >= drop.h - 2) {
				h.Key(InputEvent::Key::Escape); // shut it, if it opened
				return false;
			}
			press({drop.x + 4, drop.y + 2 + k * OptionsScreen::DropItemH, 10, OptionsScreen::DropItemH});
			if (screen.Value(section, key) == label_value)
				return true;
		}
		return false;
	};
	auto ini_value = [&](const char *section, const char *key) {
		IniFile ini;
		ini.Load(settings_ini);
		return ini.Get(section, key);
	};

	h.Render();
	h.Click(400 + 114, 0x159 + 17); // OPTIONS
	h.Render();
	expect(screen.IsOpen(), "OPTIONS opens the screen");
	for (Page which : settings::Pages) {
		expect(page(which), std::string("page ") + settings::PageName(which));
		h.Snapshot(std::string("opt-") + std::to_string(static_cast<int>(which)) + "-" + settings::PageName(which));
	}
	// The help under the list: the key's [section] and name, then its comment.
	page(Page::General);
	Rect drop = find("Defaults", "FastDrop");
	frontend.OnEvent({InputEvent::Type::MouseMove, drop.x - 40, drop.y + drop.h / 2});
	h.Render();
	h.Snapshot("opt-help");
	page(Page::Display);
	Rect gnome = find("Defaults", "UseLuclinGnomeMale");
	frontend.OnEvent({InputEvent::Type::MouseMove, gnome.x - 40, gnome.y + gnome.h / 2});
	h.Render();
	h.Snapshot("opt-help-luclin");
	page(Page::Gnomebrew);
	Rect renderer = find("Display", "Renderer");
	frontend.OnEvent({InputEvent::Type::MouseMove, renderer.x - 40, renderer.y + renderer.h / 2});
	h.Render();
	h.Snapshot("opt-help-restart");

	// Cancel drops what changed.
	page(Page::Display);
	press(find("Defaults", "PCNames"));
	expect(screen.Value("Defaults", "PCNames") == "0", "Player names unticked");
	h.Key(InputEvent::Key::Escape);
	expect(!screen.IsOpen() && ini_value("Defaults", "PCNames") == "1", "Esc closes, nothing written");

	// Changes on most pages, then Save.
	h.Click(400 + 114, 0x159 + 17);
	h.Render();
	page(Page::Display);
	press(find("Defaults", "PCNames"));
	expect(pick("Defaults", "Sky", "1"), "Sky: Single Layer");
	expect(pick("Defaults", "SpellParticleDensity", "0.500000"), "Spell particle density: Medium");
	page(Page::General);
	Rect music = find("Sound", "MusicVolume");
	frontend.OnEvent({InputEvent::Type::MouseMove, music.x + 2, music.y + music.h / 2});
	frontend.OnEvent({InputEvent::Type::MouseDown, music.x + 2, music.y + music.h / 2});
	frontend.OnEvent({InputEvent::Type::MouseMove, music.Right() + 40, music.y + music.h / 2});
	frontend.OnEvent({InputEvent::Type::MouseUp, music.Right() + 40, music.y + music.h / 2});
	expect(screen.Value("Sound", "MusicVolume") == "20", "Music volume dragged to 20");
	page(Page::Display);
	expect(pick("Display", "Width", "2560") && screen.Value("Display", "Height") == "1440", "Resolution 2560 x 1440");
	press(find("Defaults", "UseLuclinGnomeMale"));
	press(find("Defaults", "UseLuclinGnomeFemale"));
	h.Snapshot("opt-models-changed");
	page(Page::General);
	expect(pick("Defaults", "LootNoDrop", "2"), "Looting NO DROP: never ask");
	page(Page::Filters);
	press(find("Filters", "GuildSay"));
	page(Page::Gnomebrew);
	press(find("Login", "Server"));
	h.Type("not a host:1");
	h.Key(InputEvent::Key::Enter);
	h.Snapshot("opt-paths-bad-login");
	press(screen.SaveRect());
	expect(screen.IsOpen() && !screen.Status().empty(), "Save refused: " + screen.Status());
	press(find("Login", "Server"));
	for (int i = 0; i < 20; ++i)
		h.Key(InputEvent::Key::Backspace);
	h.Type("127.0.0.1");
	h.Key(InputEvent::Key::Enter);
	expect(screen.Value("Login", "Server") == "127.0.0.1:6000", "login server tidied: " + screen.Value("Login", "Server"));
	h.Snapshot("opt-before-save");
	press(screen.SaveRect());
	expect(!screen.IsOpen(), "Save closes the screen");
	expect(!frontend.DialogOpen(), "nothing there waits for a restart");
	expect(ini_value("Defaults", "PCNames") == "0", "PCNames=0");
	expect(ini_value("Defaults", "Sky") == "1", "Sky=1");
	expect(ini_value("Defaults", "SpellParticleDensity") == "0.500000", "SpellParticleDensity=0.500000");
	expect(ini_value("Sound", "MusicVolume") == "20", "MusicVolume=20");
	expect(ini_value("Display", "Width") == "2560" && ini_value("Display", "Height") == "1440", "2560x1440 saved");
	expect(ini_value("Defaults", "UseLuclinGnomeMale") == "1" && ini_value("Defaults", "UseLuclinGnomeFemale") == "1",
		"Gnome Luclin models on");
	expect(ini_value("Defaults", "LootNoDrop") == "2", "LootNoDrop=2");
	expect(ini_value("Filters", "GuildSay") == "0", "GuildSay=0");
	expect(ini_value("Login", "Server") == "127.0.0.1:6000", "login server saved");
	expect(frontend.LootNoDrop() == 2, "the front end took LootNoDrop in");
	expect(frontend.StartButtonEnabled(0), "CONNECT on with the login server");
	h.Render(); // the host's mode change, as the main loop does it between frames
	if (VideoMode mode; frontend.TakeVideoModeRequest(mode)) {
		expect(mode.width == 2560 && mode.height == 1440, "the resolution asked of the host");
		frontend.VideoModeChanged(mode);
	}
	else
		expect(false, "the resolution asked of the host");
	h.Snapshot("opt-after-save-1440");

	// A key read only as Gnomebrew starts: Save says so (no host to start again here).
	h.Click(400 + 114, 0x159 + 17);
	h.Render();
	page(Page::Gnomebrew);
	expect(pick("Display", "Renderer", "software"), "Renderer: software");
	h.Snapshot("opt-restart-key");
	press(screen.SaveRect());
	expect(frontend.DialogOpen() && frontend.DialogText().find("Renderer") != std::string::npos,
		"restart note: " + frontend.DialogText());
	h.Snapshot("opt-restart-note");
	h.Key(InputEvent::Key::Enter);
	expect(ini_value("Display", "Renderer") == "software", "Renderer=software");

	// Reset page puts a page back to its defaults (Save keeps it).
	h.Click(400 + 114, 0x159 + 17);
	h.Render();
	page(Page::Display);
	press(screen.ResetRect());
	press(screen.SaveRect());
	expect(ini_value("Defaults", "PCNames") == "1" && ini_value("Defaults", "Sky") == "2" &&
	           ini_value("Defaults", "UseLuclinGnomeMale") == "0",
		"Display reset to defaults");
	printf("[preview] options: %d failed\n", failures);
	return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
	bool replay = argc >= 5 && std::string(argv[3]) == "--replay";
	bool options_screen = argc == 4 && std::string(argv[3]) == "--options";
	if (!replay && !options_screen && argc != 3 && argc != 6 && argc != 7) {
		fprintf(stderr,
			"usage: %s EQDIR OUTDIR [HOST:PORT USER PASSWORD [charselect|create]]\n"
			"       %s EQDIR OUTDIR --options   (the start screen's OPTIONS over a fresh OUTDIR/Gnomebrew.ini)\n"
			"       %s EQDIR OUTDIR --replay FILE [SECONDS [options|settings|mounts|mountsluclin|mountshorse|packets|gm|inspect|tracking|breath|ladder|fall|vehicle]]\n"
			"       %s EQDIR OUTDIR --singleplayer BUNDLE_DIR ROOT   (SINGLE PLAYER to character select; sp_check's ROOT)\n",
			argv[0], argv[0], argv[0], argv[0]);
		return 2;
	}
	std::string eq_dir = argv[1];

	FrontEndArt art;
	std::string error;
	if (!art.Open(eq_dir, error)) {
		fprintf(stderr, "%s\n", error.c_str());
		return 1;
	}
	EqText strings;
	if (!strings.Load(eq_dir + "/eqtext.txt")) {
		fprintf(stderr, "can't read %s/eqtext.txt\n", eq_dir.c_str());
		return 1;
	}

	FrontEndConfig config;
	config.ui_dir = argv[2];
	if (std::getenv("GB_DEFAULT_UI")) // as Gnomebrew.exe has it; else the windows are where the skin puts them
		config.default_ui = DefaultUiLayout();
	// "settings": the plain replay, reading OUTDIR/Gnomebrew.ini (its [Filters] and the rest).
	if (replay && argc >= 7 && (std::string(argv[6]) == "options" || std::string(argv[6]) == "settings" || std::string(argv[6]) == "mouse" || std::string(argv[6]) == "alarm" || std::string(argv[6]) == "keys"))
		config.settings_ini = std::string(argv[2]) + "/Gnomebrew.ini"; // the keymap's saves
	// The game's [Defaults] UseLuclin* keys, from the Gnomebrew.ini those modes read; the modes below
	// that want Luclin models set their own over them.
	if (!config.settings_ini.empty()) {
		IniFile ini;
		if (ini.Load(config.settings_ini))
			config.luclin_models = ReadLuclinModels(ini);
	}
	if (replay && argc >= 7 && std::string(argv[6]) == "keys") {
		// Toggle help window isn't on the Keyboard page and has no default key: Ctrl+H, from the ini.
		IniFile ini;
		ini.Load(config.settings_ini);
		KeyBindings::Store(ini, KeyMap::ToggleHelpWin, false, KeyMap::Ctrl | 0x23);
		ini.Save(config.settings_ini);
	}
	bool stop_at_charselect = argc == 7 && std::string(argv[6]) == "charselect";
	bool explore = argc == 7 && std::string(argv[6]) == "explore";
	// createluclin: the same with every Luclin model on, a dwarf warrior whose face picker cycles
	// each feature (printing what the model has) before it's created.
	bool create_luclin = argc == 7 && std::string(argv[6]) == "createluclin";
	bool create = argc == 7 && (std::string(argv[6]) == "create" || create_luclin);
	if (create_luclin || (replay && argc >= 7 && std::string(argv[6]) == "facepick"))
		for (auto &race : config.luclin_models.use)
			race[0] = race[1] = true;
	bool shop = argc == 7 && std::string(argv[6]) == "shop";
	bool ground = argc == 7 && std::string(argv[6]) == "ground";
	bool commands = argc == 7 && std::string(argv[6]) == "commands";
	bool reports_test = argc == 7 && std::string(argv[6]) == "reports";
	bool passage = argc == 7 && std::string(argv[6]) == "passage";
	bool group_test = argc == 7 && std::string(argv[6]) == "group";
	bool duel_test = argc == 7 && std::string(argv[6]) == "duel";
	bool bazaar_test = argc == 7 && std::string(argv[6]) == "bazaar";
	// mounts: a replay's horses with the old models; mountsluclin with the human Luclin models (no
	// horse models: UseLuclinElementals off); mountshorse with both.
	bool mounts_test = argc == 7 && std::string(argv[6]).rfind("mounts", 0) == 0;
	if (mounts_test && std::string(argv[6]) != "mounts") {
		config.luclin_models.use[render::LuclinModels::Index(1)][0] = true;
		config.luclin_models.use[render::LuclinModels::Index(1)][1] = true;
		config.luclin_models.elementals = std::string(argv[6]) == "mountshorse";
	}
	// verify and boats with $GB_LUCLIN set: the human Luclin models and the horses' (riding a horse).
	if (argc == 7 && (std::string(argv[6]) == "verify" || std::string(argv[6]) == "boats") && std::getenv("GB_LUCLIN")) {
		config.luclin_models.use[render::LuclinModels::Index(1)][0] = true;
		config.luclin_models.use[render::LuclinModels::Index(1)][1] = true;
		config.luclin_models.elementals = true;
	}
	bool raid_test = argc == 7 && std::string(argv[6]) == "raid";
	bool pet_test = argc == 7 && std::string(argv[6]) == "pet";
	bool death_test = argc == 7 && (std::string(argv[6]) == "death" || std::string(argv[6]) == "rez");
	bool friends_test = argc == 7 && std::string(argv[6]) == "friends";
	bool inspect_test = argc == 7 && std::string(argv[6]) == "inspect";
	bool tracking_test = argc == 7 && std::string(argv[6]) == "tracking";
	bool breath_test = argc == 7 && std::string(argv[6]) == "breath";
	bool alarm_test = argc == 7 && std::string(argv[6]) == "alarm";
	bool gems_test = argc == 7 && std::string(argv[6]) == "gems";
	bool time_left_test = argc == 7 && std::string(argv[6]) == "timeleft";
	if (time_left_test)
		config.session_seconds = 90; // eqmain's +0x9b4, which TAKP's never sets
	bool help_test = argc == 7 && std::string(argv[6]) == "help";
	bool skin_test = argc == 7 && std::string(argv[6]) == "skin";
	bool ladder_test = argc == 7 && std::string(argv[6]) == "ladder";
	bool fall_test = argc == 7 && std::string(argv[6]) == "fall";
	bool vehicle_test = argc == 7 && std::string(argv[6]) == "vehicle";
	bool chat_windows_test = argc == 7 && std::string(argv[6]) == "chatwindows";
	bool multiline_test = argc == 7 && std::string(argv[6]) == "multiline";
	bool boats_test = argc == 7 && std::string(argv[6]) == "boats";
	bool aa_test = argc == 7 && std::string(argv[6]) == "aa";
	bool guild_test = argc == 7 && std::string(argv[6]) == "guild";
	bool skills_test = argc == 7 && std::string(argv[6]) == "skills";
	bool verify_test = argc == 7 && std::string(argv[6]) == "verify";
	const char *verify_char = std::getenv("GB_CHAR");
	const char *verify_steps = std::getenv("GB_STEPS");
	bool train_test = argc == 7 && std::string(argv[6]) == "train";
	bool cameras_test = argc == 7 && std::string(argv[6]) == "cameras";
	bool packets_test = argc == 7 && std::string(argv[6]) == "packets";
	bool spells_test = argc == 7 && std::string(argv[6]) == "spells";
	bool switches_test = argc == 7 && std::string(argv[6]) == "switches";
	bool slash_test = argc == 7 && std::string(argv[6]) == "slash";
	bool gm_test = argc == 7 && std::string(argv[6]) == "gm";
	bool quest_journal_test = argc >= 7 && std::string(argv[6]).rfind("questjournal", 0) == 0;
	bool item_display_test = argc == 7 && std::string(argv[6]) == "itemdisplay";
	// --singleplayer: the start screen's SINGLE PLAYER with the real launcher, on a bundle made from the
	// native server build (the server repo's singleplayer/linux-test-bundle.sh); its settings in
	// ROOT/sp_check.ini, as sp_check keeps them.
	bool sp_mode = argc == 6 && std::string(argv[3]) == "--singleplayer";
	if (argc >= 6 && !replay && !sp_mode) {
		std::string login = argv[3];
		size_t colon = login.rfind(':');
		config.login_host = login.substr(0, colon);
		if (colon != std::string::npos)
			config.login_port = static_cast<uint16_t>(atoi(login.c_str() + colon + 1));
	}

	std::string skin_name = "Default"; // [Defaults] UISkin's
	SidlSkin skin;
	GameData ui;
	ui.eq_dir = eq_dir;
	if (LoadSidlSkin(eq_dir, skin_name, skin, ui.skin_message, error)) {
		ui.definitions = skin.definitions.get();
		ui.textures = skin.textures.get();
		ui.skin = skin.name;
	}
	else
		ui.error = error;
	if (skin.definitions)
		for (const auto &warning : skin.definitions->Warnings())
			printf("[preview] SIDL: %s\n", warning.c_str());
	EqStr eqstr;
	if (eqstr.Load(eq_dir + "/eqstr_en.txt"))
		ui.eqstr = &eqstr;
	SpellFile spells;
	if (spells.Load(eq_dir + "/spells_en.txt"))
		ui.spells = &spells;

	// "videomodes": a made-up adapter's modes, as the host's.
	if (replay && argc >= 7 && std::string(argv[6]) == "videomodes") {
		ui.video_modes = [] {
			return std::vector<VideoMode>{{1280, 720, 60, 0x16}, {1920, 1080, 60, 0x16}, {1920, 1080, 144, 0x16},
				{1920, 1080, 60, 0x17}, {800, 600, 0, 0x16}, {640, 480, 60, 0x18}, {320, 240, 60, 0x16}};
		};
		ui.video_mode = [] { return VideoMode{0, 0, 60, 0x16}; };
		config.settings_ini = std::string(argv[2]) + "/Gnomebrew.ini";
	}
#ifdef GNOMEBREW_SINGLE_PLAYER
	std::unique_ptr<sp::Launcher> launcher;
	IniFile sp_ini;
	std::string sp_ini_path;
	if (sp_mode) {
		// SOURCE: a test bundle folder (BundleDir), or a singleplayer.ini whose releases_url lists
		// releases (the server repo's linux-test-release.sh), to pick one from the question.
		std::string source_arg = argv[4];
		bool releases = source_arg.size() > 4 && source_arg.compare(source_arg.size() - 4, 4, ".ini") == 0;
		sp::Pins pins;
		std::string source, pins_error;
		if (!sp::LoadPins(releases ? source_arg : "", pins, source, pins_error)) {
			fprintf(stderr, "[preview] %s\n", pins_error.c_str());
			return 1;
		}
		sp::Settings settings;
		if (!releases)
			settings.bundle_dir = source_arg;
		settings.root = argv[5];
		sp_ini_path = settings.root + "/sp_check.ini";
		sp_ini.Load(sp_ini_path);
		settings.release = sp_ini.Get("SinglePlayer", "Release");
		settings.account = sp_ini.Get("SinglePlayer", "Account");
		settings.password = sp_ini.Get("SinglePlayer", "Password");
		settings.db_password = sp_ini.Get("SinglePlayer", "DbPassword");
		launcher = std::make_unique<sp::Launcher>(pins, settings);
		launcher->log = [](const std::string &line) { printf("[preview] %s\n", line.c_str()); };
		launcher->save_settings = [&](const sp::Settings &saved) {
			sp_ini.Set("SinglePlayer", "Release", saved.release);
			sp_ini.Set("SinglePlayer", "Account", saved.account);
			sp_ini.Set("SinglePlayer", "Password", saved.password);
			sp_ini.Set("SinglePlayer", "DbPassword", saved.db_password);
			sp_ini.Save(sp_ini_path);
		};
		ui.single_player = sp::MakeHooks(*launcher);
	}
#else
	if (sp_mode) {
		fprintf(stderr, "[preview] built without GNOMEBREW_SINGLE_PLAYER\n");
		return 1;
	}
#endif
	// Arial (or Liberation Sans) through FreeType when it's found, else boxes.
	BoxTextRenderer boxes;
	FontTextRenderer fonts;
	TextRenderer *text_renderer = &boxes;
	{
		std::string regular, bold, font_error;
		if (!FontTextRenderer::FindArial(regular, bold))
			printf("[preview] no Arial or Liberation Sans found (MYCLIENT_FONT_DIR): text drawn as boxes\n");
		else if (!fonts.Open(regular, bold, font_error))
			printf("[preview] %s: text drawn as boxes\n", font_error.c_str());
		else {
			text_renderer = &fonts;
			printf("[preview] text: %s\n", regular.c_str());
		}
	}
	TextRenderer &text = *text_renderer;
	if (options_screen) {
		config.settings_ini = std::string(argv[2]) + "/Gnomebrew.ini";
		std::remove(config.settings_ini.c_str());
		std::string settings_error;
		if (!WriteDefaultSettings(config.settings_ini, settings_error)) {
			fprintf(stderr, "[preview] %s\n", settings_error.c_str());
			return 1;
		}
		IniFile ini;
		ini.Load(config.settings_ini);
		ini.Set("Paths", "EQDir", eq_dir);
		ini.Save(config.settings_ini);
		FrontEnd::ReadConfigSettings(ini, config);
		ui.video_modes = [] {
			return std::vector<VideoMode>{{1280, 720, 60, 0x16}, {1920, 1080, 60, 0x16}, {1920, 1080, 144, 0x16},
				{2560, 1440, 60, 0x16}, {800, 600, 0, 0x16}};
		};
		ui.video_mode = [] { return VideoMode{0, 0, 60, 0x16}; };
	}
	// The bots (/bot), with any login here; $GB_BOT, USER:PASS:NAME, is brought in once we're in a zone.
	if (std::getenv("GB_BOT") && config.settings_ini.empty())
		config.settings_ini = std::string(argv[2]) + "/Gnomebrew.ini"; // where the bots there are is kept
	BotRunner bots(&spells, [](const std::string &line) { printf("[bots] %s\n", line.c_str()); });
	bots.SetStringTable(ui.eqstr);
	if (const char *maps = std::getenv("GB_MAPS")) // the server's Maps, for the bots' routes
		bots.SetMapsDir(maps);
	if (!replay) {
		ui.bots = bots.Hooks();
		ui.bots.any_login = true;
	}
	FrontEnd frontend(art, strings, text, config, ui);
	if (quest_journal_test && std::string(argv[6]) != "questjournal-off") // before the zone's windows are made
		frontend.SinglePlayerForTests();
	frontend.log = [](const std::string &line) { printf("%s\n", line.c_str()); };
	frontend.SetGameResolution(1280, 720); // character select is drawn at this size
	Harness h{frontend, argv[2], {}};
	using Screen = FrontEnd::Screen;
	if (options_screen)
		return OptionsScreenTest(frontend, h, config.settings_ini);

	if (replay) {
		int seconds = argc >= 6 ? atoi(argv[5]) : 10;
		std::string replay_error;
		if (!frontend.StartReplay(argv[4], replay_error)) {
			fprintf(stderr, "[preview] %s\n", replay_error.c_str());
			return 1;
		}
		if (argc >= 7 && std::string(argv[6]) == "reload") {
			// The zone loaded twice without leaving the world (as a zone line does): the second time
			// InitWorld's global models are already there (FrontEnd's, ZoneView::SetWorldModels).
			for (int pass = 1; pass <= 2; ++pass) {
				if (pass == 2 && !frontend.StartReplay(argv[4], replay_error)) {
					fprintf(stderr, "[preview] %s\n", replay_error.c_str());
					return 1;
				}
				uint64_t started = NowMs();
				h.RunUntil([&] { return frontend.ZoneScene() && frontend.ZoneScene()->Loaded(); }, 60000);
				printf("[preview] reload: pass %d loaded in %llu ms\n", pass,
					static_cast<unsigned long long>(NowMs() - started));
				h.RunUntil([&] { return frontend.Zone().GetState() == ZoneSession::State::InZone; });
				h.RunUntil([] { return false; }, 2000);
				if (const ZoneView *view = frontend.ZoneScene()) {
					ZoneView::DebugStats stats = view->Stats();
					printf("[preview] reload: pass %d: %zu of %zu spawns drawn, %zu built, %zu models (%zu KB); "
					       "archives %lld KB, textures %lld KB\n", pass, stats.spawns_drawn, stats.spawns,
						stats.spawns_built, stats.models_cached, stats.models_bytes / 1024,
						static_cast<long long>(load_stats::archive_bytes.load() / 1024),
						static_cast<long long>(load_stats::texel_bytes.load() / 1024));
				}
				h.Snapshot("reload" + std::to_string(pass));
			}
			return 0;
		}
		if (cameras_test) {
			// The loading screen part way: its picture, bar and line.
			auto loading = [&](int at_least) {
				return [&frontend, at_least] {
					const ZoneView *view = frontend.ZoneScene();
					return frontend.Loading().Percent() >= at_least || (view && view->Loaded());
				};
			};
			h.Snapshot("l0-loading-start");
			printf("[preview] loading: picture %s, %d%% \"%s\"\n", frontend.Loading().Picture().c_str(),
				frontend.Loading().Percent(), frontend.Loading().Text().c_str());
			uint64_t started = NowMs();
			for (int at : {10, 40, 50, 60, 90}) {
				h.RunUntil(loading(at), 30000);
				printf("[preview] loading: %d%% \"%s\" at %llu ms\n", frontend.Loading().Percent(),
					frontend.Loading().Text().c_str(), static_cast<unsigned long long>(NowMs() - started));
				if (frontend.ZoneScene() && frontend.ZoneScene()->Loaded())
					break;
				h.Snapshot("l" + std::to_string(at) + "-loading");
			}
		}
		if (!h.RunUntil([&] { return frontend.Zone().GetState() == ZoneSession::State::InZone; })) {
			fprintf(stderr, "[preview] the replay never got in the zone\n");
			return 1;
		}
		h.RunUntil([&] { return frontend.ZoneScene() && frontend.ZoneScene()->Loaded(); }, 30000);
		if (mounts_test)
			return MountsTest(frontend, h, seconds);
		if (pet_test)
			return PetTest(frontend, h, seconds);
		if (death_test)
			return DeathTest(frontend, h, seconds, std::string(argv[6]) == "rez");
		if (friends_test)
			return FriendsTest(frontend, h, argv[2]);
		if (inspect_test)
			return InspectTest(frontend, h);
		if (tracking_test)
			return TrackingTest(frontend, h);
		if (breath_test)
			return BreathTest(frontend, h);
		if (alarm_test)
			return AlarmTest(frontend, h, argv[2]);
		if (gems_test)
			return GemsTest(frontend, h, argv[2]);
		if (time_left_test)
			return TimeLeftTest(frontend, h);
		if (help_test)
			return HelpTest(frontend, h);
		if (skin_test)
			return SkinTest(frontend, h, argv[1]);
		if (ladder_test)
			return LadderTest(frontend, h);
		if (fall_test)
			return FallTest(frontend, h);
		if (vehicle_test)
			return VehicleTest(frontend, h);
		if (chat_windows_test)
			return ChatWindowsTest(frontend, h);
		if (multiline_test)
			return MultilineTest(frontend, h);
		if (boats_test)
			return BoatsTest(frontend, h, seconds);
		if (cameras_test)
			return CamerasTest(frontend, h);
		if (packets_test)
			return PacketsTest(frontend, h);
		if (replay && argc >= 7 && std::string(argv[6]) == "pvp")
			return PvpTest(frontend, h, eq_dir);
		if (spells_test)
			return SpellsTest(frontend, h);
		if (switches_test)
			return SwitchesTest(frontend, h);
		if (replay && argc >= 7 && std::string(argv[6]) == "mouse")
			return MouseTest(frontend, h, config.settings_ini);
		if (replay && argc >= 7 && std::string(argv[6]) == "keys")
			return KeysTest(frontend, h, config.settings_ini);
		if (replay && argc >= 7 && std::string(argv[6]) == "facepick")
			return FacePickTest(frontend, h);
		if (gm_test)
			return GmTest(frontend, h);
		if (slash_test)
			return SlashTest(frontend, h);
		if (quest_journal_test)
			return QuestJournalTest(frontend, h, std::vector<std::string>(argv + 7, argv + argc));
		if (item_display_test)
			return ItemDisplayTest(frontend, h);
		h.RunUntil([] { return false; }, 500);
		h.Snapshot("r0-zone");
		// Toggle UI Display (F10, ExecuteCmd 0x15): the windows and cursor gone, then back.
		auto ui_toggle = [&] {
			InputEvent down;
			down.type = InputEvent::Type::Key;
			down.scan = 0x44;
			frontend.OnEvent(down);
			InputEvent up = down;
			up.type = InputEvent::Type::KeyUp;
			frontend.OnEvent(up);
			h.RunUntil([] { return false; }, 100);
		};
		ui_toggle();
		h.Snapshot("r0-ui-hidden");
		ui_toggle();
		for (int t = 3; t <= seconds; t += 3) {
			h.RunUntil([] { return false; }, 3000);
			h.Snapshot("r" + std::to_string(t) + "s");
		}

		WindowManager &windows = frontend.Windows();
		auto drag = [&](int x0, int y0, int x1, int y1) {
			frontend.OnEvent({InputEvent::Type::MouseMove, x0, y0});
			frontend.OnEvent({InputEvent::Type::MouseDown, x0, y0});
			for (int i = 1; i <= 4; ++i)
				frontend.OnEvent({InputEvent::Type::MouseMove, x0 + (x1 - x0) * i / 4, y0 + (y1 - y0) * i / 4});
			frontend.OnEvent({InputEvent::Type::MouseUp, x1, y1});
			frontend.Update(NowMs());
		};
		auto click = [&](int x, int y) { drag(x, y, x, y); };
		auto where = [&](const char *screen) {
			const SidlWindow *w = windows.Find(screen);
			if (w)
				printf("[preview] %s %s at %d,%d %dx%d%s\n", screen, windows.Shown(screen) ? "shown" : "hidden",
					w->Bounds().x, w->Bounds().y, w->Bounds().w, w->Bounds().h, w->Minimized() ? " (minimized)" : "");
			return w;
		};
		printf("[preview] %d windows, layout %s\n", windows.Count(), frontend.UiLayoutPath().c_str());
		// The keys at the end of the buttons' tooltips (CXWnd::SetKeyTooltip).
		for (auto [screen, control] : {std::pair{"SelectorWindow", "SELW_InventoryToggleButton"},
		         std::pair{"CastSpellWnd", "CSPW_SpellBook"}, std::pair{"GroupWindow", "InviteButton"},
		         std::pair{"ActionsWindow", "ActionsMainPage"}, std::pair{"ActionsWindow", "AMP_SitButton"},
		         std::pair{"ActionsWindow", "ACP_MeleeAttackButton"}})
			if (const SidlWindow *w = windows.Find(screen))
				if (const SidlWindow::Control *c = w->Find(control))
					printf("[preview] tooltip %s.%s: '%s'\n", screen, control, c->tooltip.c_str());
		frontend.ToggleDebugMenu(); // the debug menu out of the way
		// A book's window (CBookWnd) with the zone's text for the Quintessence book: its pages as
		// ParseAndFormatBookContent lays them out, Right and Left, Escape.
		{
			BookWindow &book = frontend.Book();
			auto pages = [&](const char *when) {
				const SidlWindow *w = windows.Find("BookWindow");
				const SidlWindow::Control *right = w ? w->Find("RightButton") : nullptr;
				const SidlWindow::Control *left = w ? w->Find("LeftButton") : nullptr;
				printf("[preview] book %s: %s '%s', page %d, left %d right %d\n", when,
					windows.Shown("BookWindow") ? "shown" : "hidden", w ? w->Root().text.c_str() : "", book.Page(),
					left ? left->enabled : -1, right ? right->enabled : -1);
			};
			book.Check("preview", "Quintessence of the Elements");
			book.SetBook("Soon after the creation of the`elder gods by the Nameless,`while the gods were placing`their "
			             "creations onto Norrath,`the elemental gods gathered to`make their own creation.`Unlike what "
			             "the other gods`created on Norrath, Fennin Ro,`Tarew Marr, The Rathe Council,`and Xegony gathered "
			             "for their`own creation. They combined`the very essence of their`beings and created an object`of "
			             "infinite power, the`Quintessence of the Elements.`Once created the gods realized`the danger any "
			             "wielder of it`would possess, so they locked`it away in the Rathe's vault. A line with no breaks in "
			             "it runs on and on until it wraps.");
			frontend.Update(NowMs());
			pages("opened");
			for (int p = 0; p < 4 && !book.PageText(p).empty(); ++p) {
				printf("[preview] page %d:\n", p + 1);
				const std::string &text = book.PageText(p);
				for (size_t start = 0; start < text.size();) {
					size_t nl = text.find('\n', start);
					printf("[preview]   |%s|\n", text.substr(start, nl - start).c_str());
					start = nl + 1;
				}
			}
			h.Snapshot("k1-book");
			// CBookWnd::HandleKeyboardMsg: Shift with the arrows, the window having the keys from
			// its Activate (CXWnd::SetFocus).
			h.Key(InputEvent::Key::Right);
			pages("after Right (no Shift)");
			h.Key(InputEvent::Key::Right, true);
			pages("after Shift+Right");
			h.Key(InputEvent::Key::Right, true);
			pages("after Shift+Right again");
			h.Key(InputEvent::Key::Left, true);
			pages("after Shift+Left");
			h.Key(InputEvent::Key::Escape);
			pages("after Escape");
			while (book.Page() > 0) // as it was for the rest
				book.Click("BookWindow", "LeftButton");
		}
		// The buff window: Alt held over it shows every buff's tooltip (CBuffWindow::PostDraw), and
		// alt+click on a buff shows its spell's name and icon in the item display.
		if (const SidlWindow *buffs = windows.Find("BuffWindow"); buffs && buffs->Find("Buff0"))
			h.RunUntil([&] { return !buffs->Find("Buff0")->tooltip.empty(); }, 2000); // a buff landing soon
		if (const SidlWindow *buffs = windows.Find("BuffWindow"))
			printf("[preview] buff window %s, Buff0 '%s'\n", windows.Shown("BuffWindow") ? "shown" : "hidden",
				buffs->Find("Buff0") ? buffs->Find("Buff0")->tooltip.c_str() : "(none)");
		// The time left on each icon (ours).
		if (const SidlWindow *buffs = windows.Find("BuffWindow"); buffs && windows.Shown("BuffWindow")) {
			for (int i = 0; i < Buffs::Slots; ++i)
				if (const SidlWindow::Control *b = buffs->Find("Buff" + std::to_string(i)); b && !b->tooltip.empty())
					printf("[preview]   buff %d '%s': %d ticks, label '%s'\n", i, b->tooltip.c_str(),
						frontend.BuffsForTests().Slot(i).duration, b->badge.c_str());
			h.Snapshot("q0-buff-timers");
		}
		if (const SidlWindow *buffs = windows.Find("BuffWindow"); buffs && windows.Shown("BuffWindow"))
			if (const SidlWindow::Control *b = buffs->Find("Buff0"); b && !b->tooltip.empty()) {
				int bx = b->rect.x + b->rect.w / 2, by = b->rect.y + b->rect.h / 2;
				Rect area = frontend.ScreenArea();
				frontend.OnEvent({InputEvent::Type::MouseMove, area.x + bx, area.y + by});
				h.Key(InputEvent::Key::Alt);
				h.RunUntil([] { return false; }, 200);
				printf("[preview] buff 0 '%s' at %d,%d with Alt held\n", b->tooltip.c_str(), b->rect.x, b->rect.y);
				h.Snapshot("q1-buff-tooltips");
				InputEvent event{InputEvent::Type::MouseDown, area.x + bx, area.y + by};
				event.alt = true;
				frontend.OnEvent(event);
				event.type = InputEvent::Type::MouseUp;
				frontend.OnEvent(event);
				frontend.Update(NowMs());
				h.KeyUp(InputEvent::Key::Alt);
				const SidlWindow *display = windows.Find("ItemDisplayWindow");
				const SidlWindow::Control *text = display ? display->Find("ItemDescription") : nullptr;
				printf("[preview] alt+click on buff 0: item display %s '%s', text '%s'\n",
					windows.Shown("ItemDisplayWindow") ? "shown" : "hidden", display ? display->Root().text.c_str() : "",
					text ? text->text.c_str() : "");
				windows.Show("ItemDisplayWindow", false);
			}
		// /afk with a message, then tells from Somebody: answered with it; an AFK answer isn't
		// answered; after /afk off, nothing is.
		{
			auto tell = [&](const std::string &text) {
				std::vector<uint8_t> body(136 + text.size() + 1, 0);
				const std::string me = frontend.Zone().Profile().name, from = "Somebody";
				memcpy(&body[0], me.c_str(), me.size());
				memcpy(&body[64], from.c_str(), from.size());
				uint16_t channel = 7, skill = 100;
				memcpy(&body[130], &channel, 2);
				memcpy(&body[134], &skill, 2);
				memcpy(&body[136], text.c_str(), text.size());
				frontend.ZoneForTests().InjectReplayPacket(static_cast<uint16_t>(ZoneOp::ChannelMessage), body.data(), body.size());
				h.RunUntil([] { return false; }, 300);
			};
			// The / key opens the chat line with a / (ExecuteCmd 0x82); its character isn't typed again.
			auto slash = [&] {
				InputEvent key;
				key.type = InputEvent::Type::Key;
				key.scan = 0x35;
				frontend.OnEvent(key);
				key.type = InputEvent::Type::KeyUp;
				frontend.OnEvent(key);
			};
			slash();
			h.Type("/afk gone fishing");
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 200);
			printf("[preview] afk: %d\n", frontend.Zone().Self().afk);
			tell("are you there?");
			tell("Sorry, I am A.F.K. (Away From Keyboard) right now.");
			slash();
			h.Type("/afk off");
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 200);
			printf("[preview] afk: %d\n", frontend.Zone().Self().afk);
			tell("now?");
		}
		// Destroy: the first general slot's item onto the cursor, Destroy and No, then Destroy and Yes.
		if (SidlWindow *inv = windows.Find("InventoryWindow")) {
			windows.Show("InventoryWindow", true);
			windows.Raise("InventoryWindow");
			frontend.Update(NowMs());
			int16_t slot = -1;
			for (int16_t s = Inventory::FirstGeneral; s <= Inventory::LastGeneral && slot < 0; ++s)
				if (frontend.Zone().Items().count(s) && frontend.Zone().Items().at(s).item_class == 0)
					slot = s;
			auto press = [&](const char *id) {
				SidlWindow *w = windows.Find(id[0] == 'I' ? "InventoryWindow" : "ConfirmationDialogBox");
				const SidlWindow::Control *c = w ? w->Find(id) : nullptr;
				if (!c)
					return;
				int x = c->rect.x + c->rect.w / 2, y = c->rect.y + c->rect.h / 2;
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
				frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
				frontend.Update(NowMs());
			};
			auto report = [&](const char *when) {
				const SidlWindow *d = windows.Find("ConfirmationDialogBox");
				const SidlWindow::Control *t = d ? d->Find("TextOutput") : nullptr;
				auto held = frontend.Zone().Items().find(Inventory::Cursor);
				printf("[preview] destroy %s: dialog %s '%s', cursor '%s'\n", when,
					windows.Shown("ConfirmationDialogBox") ? "up" : "down", t ? t->text.c_str() : "",
					held != frontend.Zone().Items().end() ? held->second.name.c_str() : "");
			};
			if (slot >= 0) {
				press(("InvSlot" + std::to_string(slot)).c_str());
				report("picked up");
				press("IW_Destroy");
				report("asked");
				h.Snapshot("x1-destroy");
				press("No_Button");
				report("no");
				press("IW_Destroy");
				press("Yes_Button");
				report("yes");
			}
			windows.Show("InventoryWindow", false);
		}
		if (argc >= 7 && std::string(argv[6]) == "options")
			return OptionsTest(frontend, h, config.settings_ini);
		if (argc >= 7 && std::string(argv[6]) == "videomodes")
			return VideoModesTest(frontend, h);
		// The window menu: a right press on the player window off its controls, Background's
		// submenu, Tint Color, a swatch and Accept; then Texture off, and Lock.
		if (const SidlWindow *player = where("PlayerWindow")) {
			const Rect &c = player->Root().client;
			int px = -1, py = -1;
			for (int y = c.y + 2; y < c.Bottom() && px < 0; y += 2)
				for (int x = c.x + 2; x < c.Right() && px < 0; x += 2)
					if (!player->InteractiveAt(x, y)) {
						px = x;
						py = y;
					}
			auto at = [&](const Rect &r) { return std::make_pair(r.x + r.w / 2, r.y + r.h / 2); };
			auto move = [&](const Rect &r) {
				auto [x, y] = at(r);
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.Update(NowMs());
			};
			auto pick = [&](const Rect &r) {
				auto [x, y] = at(r);
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
				frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
				frontend.Update(NowMs());
			};
			auto menu = [&] {
				frontend.OnEvent({InputEvent::Type::MouseMove, px, py});
				frontend.OnEvent({InputEvent::Type::RightDown, px, py});
				frontend.OnEvent({InputEvent::Type::RightUp, px, py});
				frontend.Update(NowMs());
				h.RunUntil([] { return false; }, 100); // drawn: laid out
			};
			// CPlayerWnd::CreateLocalMenu: its own menu, "Window" (the window menu) over Pet Display.
			menu();
			h.RunUntil([] { return false; }, 100);
			printf("[preview] player window menu at %d,%d: open %d, rows '%s' '%s' '%s'\n", px, py, windows.MenuOpen(),
				windows.MenuRowText(0, 0).c_str(), windows.MenuRowText(0, 1).c_str(), windows.MenuRowText(0, 2).c_str());
			auto window_menu = [&] { // the window menu, as level 1
				menu();
				move(windows.MenuRowRect(0, 0));
				h.RunUntil([] { return false; }, 100);
			};
			window_menu();
			printf("[preview] window menu: row 0 %d,%d %dx%d\n", windows.MenuRowRect(1, 0).x, windows.MenuRowRect(1, 0).y,
				windows.MenuRowRect(1, 0).w, windows.MenuRowRect(1, 0).h);
			h.Snapshot("m1-window-menu");
			move(windows.MenuRowRect(1, 0)); // Background
			h.RunUntil([] { return false; }, 100);
			printf("[preview] Background's submenu: %d\n", windows.MenuRowRect(2, 1).w > 0);
			h.Snapshot("m2-background-submenu");
			move(windows.MenuRowRect(2, 0));
			pick(windows.MenuRowRect(2, 1)); // Tint Color
			h.RunUntil([] { return false; }, 100);
			printf("[preview] color picker %s, menu open %d\n", windows.Shown("ColorPickerWnd") ? "shown" : "hidden",
				windows.MenuOpen());
			h.Snapshot("m3-color-picker");
			if (const SidlWindow *picker = windows.Find("ColorPickerWnd")) {
				if (const SidlWindow::Control *swatch = picker->Find("CPW_TC0Button"))
					click(swatch->rect.x + swatch->rect.w / 2, swatch->rect.y + swatch->rect.h / 2);
				if (const SidlWindow::Control *accept = picker->Find("CPW_Accept_Button"))
					click(accept->rect.x + accept->rect.w / 2, accept->rect.y + accept->rect.h / 2);
			}
			h.RunUntil([] { return false; }, 100);
			const WindowManager::Settings *s = windows.SettingsOf("PlayerWindow");
			printf("[preview] after Accept: picker %s, PlayerWindow tint %06x\n",
				windows.Shown("ColorPickerWnd") ? "shown" : "hidden", s ? s->tint : 0);
			h.Snapshot("m4-tinted");
			window_menu();
			move(windows.MenuRowRect(1, 0));
			pick(windows.MenuRowRect(2, 0)); // Texture
			h.RunUntil([] { return false; }, 100);
			printf("[preview] after Texture: texture %d\n", s ? s->texture : -1);
			h.Snapshot("m5-no-texture");
			window_menu();
			pick(windows.MenuRowRect(1, 3)); // Lock
			printf("[preview] after Lock: locked %d\n", s ? s->locked : -1);
			window_menu();
			pick(windows.MenuRowRect(1, 3));
			printf("[preview] after Lock again: locked %d\n", s ? s->locked : -1);
			window_menu();
			move(windows.MenuRowRect(1, 1)); // Alpha
			pick(windows.MenuRowRect(2, 0)); // Normal Level
			if (const SidlWindow *quantity = windows.Find("QuantityWnd")) {
				const SidlWindow::Control *edit = quantity->Find("QTYW_SliderInput");
				printf("[preview] Normal Level: quantity %s at '%s'\n", windows.Shown("QuantityWnd") ? "shown" : "hidden",
					edit ? edit->text.c_str() : "?");
			}
			windows.Show("QuantityWnd", false);
			windows.SetTint("PlayerWindow", 0xffffff);
			if (s && !s->texture) {
				window_menu();
				move(windows.MenuRowRect(1, 0));
				pick(windows.MenuRowRect(2, 0));
			}
			// Pet Display (CPlayerWnd::WndNotification's 0x32): off and on again, kept in the UI ini as
			// Petbars when it's written.
			auto petbars = [&](const char *when) {
				frontend.SaveUiLayoutForTests();
				IniFile ini;
				ini.Load(frontend.UiLayoutPath());
				printf("[preview] Pet Display %s: PlayerWindow Petbars=%s\n", when, ini.Get("PlayerWindow", "Petbars").c_str());
			};
			menu();
			pick(windows.MenuRowRect(0, 2));
			petbars("picked");
			menu();
			pick(windows.MenuRowRect(0, 2));
			petbars("picked again");
		}
		if (const SidlWindow *selector = where("SelectorWindow")) {
			const Rect &title = selector->Root().title;
			drag(title.x + 20, title.y + title.h / 2, title.x + 220, title.y + title.h / 2 + 120);
			where("SelectorWindow");
			int x, y;
			if (const SidlWindow::Control *button = selector->Find("SELW_InventoryToggleButton")) {
				x = button->rect.x + button->rect.w / 2;
				y = button->rect.y + button->rect.h / 2;
				click(x, y);
			}
		}
		h.RunUntil([] { return false; }, 300);
		h.Snapshot("w1-inventory");
		if (where("InventoryWindow")) {
			SidlWindow *inventory = windows.Find("InventoryWindow");
			for (int i = Friends::Slots - 4; i < Friends::Slots; ++i)
				if (const SidlWindow::Control *money = inventory->Find("IW_Money" + std::to_string(i)))
					printf("[preview] IW_Money%d: %s\n", i, money->text.c_str());
			{
				// The stats the inventory window's labels show (EQTypes 5..16 and 22..25).
				GameValues values;
				values.zone = &frontend.Zone();
				std::string shown[11];
				uint32_t color = 0;
				const int types[11] = {5, 6, 7, 8, 9, 10, 11, 22, 23, 24, 25};
				for (int i = 0; i < 11; ++i)
					values.Label(types[i], shown[i], color);
				printf("[preview] STR %s STA %s DEX %s AGI %s WIS %s INT %s CHA %s  AC %s ATK %s  weight %s / %s\n",
					shown[0].c_str(), shown[1].c_str(), shown[2].c_str(), shown[3].c_str(), shown[4].c_str(),
					shown[5].c_str(), shown[6].c_str(), shown[7].c_str(), shown[8].c_str(), shown[9].c_str(),
					shown[10].c_str());
				std::string resist[5];
				for (int i = 0; i < 5; ++i)
					values.Label(12 + i, resist[i], color);
				printf("[preview] PR %s DR %s FR %s CR %s MR %s\n", resist[0].c_str(), resist[1].c_str(),
					resist[2].c_str(), resist[3].c_str(), resist[4].c_str());
			}
			// Alt+click on a slot with an item shows it in the item display (each one printed;
			// Escape closes it first); the right button held on the first shows it too, and letting
			// go closes it.
			bool first = true;
			for (int slot = 1; slot <= 29; ++slot) {
				const SidlWindow::Control *c = inventory->Find("InvSlot" + std::to_string(slot));
				if (!c || c->cell < 0)
					continue;
				int x = c->rect.x + c->rect.w / 2, y = c->rect.y + c->rect.h / 2;
				InputEvent event{InputEvent::Type::MouseMove, x, y};
				frontend.OnEvent(event);
				event.alt = true;
				event.type = InputEvent::Type::MouseDown;
				frontend.OnEvent(event);
				event.type = InputEvent::Type::MouseUp;
				frontend.OnEvent(event);
				frontend.Update(NowMs());
				if (const SidlWindow *display = where("ItemDisplayWindow")) {
					const SidlWindow::Control *description = display->Find("ItemDescription");
					printf("[preview] InvSlot%d item display '%s':\n", slot, display->Root().text.c_str());
					std::string text = description ? description->text : "";
					for (size_t start = 0; start <= text.size();) {
						size_t br = text.find("<BR>", start);
						printf("[preview]   %s\n", text.substr(start, br == std::string::npos ? std::string::npos : br - start).c_str());
						if (br == std::string::npos)
							break;
						start = br + 4;
					}
					if (first)
						h.Snapshot("w1-item-display");
				}
				if (!first)
					continue;
				first = false;
				h.Key(InputEvent::Key::Escape);
				where("ItemDisplayWindow");
				frontend.OnEvent({InputEvent::Type::RightDown, x, y});
				h.RunUntil([] { return false; }, 900);
				where("ItemDisplayWindow");
				frontend.OnEvent({InputEvent::Type::RightUp, x, y});
				frontend.Update(NowMs());
				where("ItemDisplayWindow");
			}
			h.Key(InputEvent::Key::Escape); // the last item's display
			where("ItemDisplayWindow");
			// The Skills button opens the skills window; escape closes it before the inventory.
			if (const SidlWindow::Control *button = inventory->Find("IW_Skills"))
				click(button->rect.x + button->rect.w / 2, button->rect.y + button->rect.h / 2);
			h.RunUntil([] { return false; }, 300);
			if (where("SkillsWindow")) {
				const SidlWindow *skills = windows.Find("SkillsWindow");
				h.Snapshot("w1-skills");
				if (const SidlWindow::Control *list = skills->Find("SkillList")) {
					printf("[preview] skills list: %zu rows, scroll 0..%d, a page of %d\n", list->rows.size(), list->scroll_max,
						list->scroll_page);
					for (const auto &row : list->rows)
						printf("[preview]   %-24s %-12s %s\n", row[0].c_str(), row[1].c_str(), row[2].c_str());
					// A press on the list's third row selects it (CListWnd's own selection).
					Rect content = skills->ContentRect(*list);
					click(content.x + 30, content.y + 40);
					h.RunUntil([] { return false; }, 100);
					printf("[preview] skills list: row %d selected\n", list->selected_row);
					h.Snapshot("w2-skills-selected");
				}
				h.Key(InputEvent::Key::Escape);
				where("SkillsWindow");
			}
			// Items onto the cursor and back (each step printing what's where): a click picks the
			// first lone item up and puts it in the first empty general slot; a click on the first
			// stack opens the quantity window, the slider goes halfway and Enter takes that many,
			// which the character view puts away again; Ctrl takes one, which goes back on its stack.
			auto items = [&](const char *when) {
				printf("[preview] items %s:", when);
				for (const auto &[slot, item] : frontend.Zone().Items())
					printf(" %d=%s%s", slot, item.name.c_str(),
						Inventory::Stacks(item) ? ("x" + std::to_string(Inventory::Count(item))).c_str() : "");
				printf("\n");
			};
			auto slot_click = [&](int slot, bool ctrl) {
				const SidlWindow::Control *c = inventory->Find("InvSlot" + std::to_string(slot));
				if (!c)
					return;
				int x = c->rect.x + c->rect.w / 2, y = c->rect.y + c->rect.h / 2;
				InputEvent event{InputEvent::Type::MouseMove, x, y};
				frontend.OnEvent(event);
				event.ctrl = ctrl;
				event.type = InputEvent::Type::MouseDown;
				frontend.OnEvent(event);
				event.type = InputEvent::Type::MouseUp;
				frontend.OnEvent(event);
				frontend.Update(NowMs());
			};
			int lone = -1, stack = -1, empty = -1;
			for (const auto &[slot, item] : frontend.Zone().Items()) {
				if (slot < Inventory::FirstGeneral || slot > Inventory::LastGeneral)
					continue;
				if (Inventory::Count(item) > 1 && stack < 0)
					stack = slot;
				else if (!Inventory::Stacks(item) && item.item_class == 0 && lone < 0)
					lone = slot;
			}
			for (int slot = Inventory::FirstGeneral; slot <= Inventory::LastGeneral && empty < 0; ++slot)
				if (!frontend.Zone().Items().count(static_cast<int16_t>(slot)))
					empty = slot;
			items("before");
			if (lone >= 0 && empty >= 0) {
				slot_click(lone, false);
				items("picked up");
				frontend.OnEvent({InputEvent::Type::MouseMove, 600, 400});
				h.RunUntil([] { return false; }, 200);
				h.Snapshot("w1-cursor-item");
				// Escape can't take an item off the cursor, so it closes the inventory (as eqgame's
				// CDisplay_NewUIProcessEscape goes on when RemoveAttachment won't); the selector opens
				// it again.
				h.Key(InputEvent::Key::Escape);
				items("after Escape");
				where("InventoryWindow");
				if (const SidlWindow::Control *button = windows.Find("SelectorWindow")->Find("SELW_InventoryToggleButton"))
					click(button->rect.x + button->rect.w / 2, button->rect.y + button->rect.h / 2);
				where("InventoryWindow");
				slot_click(empty, false);
				items("put down");
			}
			if (stack >= 0) {
				slot_click(stack, false);
				if (const SidlWindow *quantity = where("QuantityWnd")) {
					h.RunUntil([] { return false; }, 200);
					h.Snapshot("w1-quantity");
					const SidlWindow::Control *slider = quantity->Find("QTYW_Slider");
					const SidlWindow::Control *edit = quantity->Find("QTYW_SliderInput");
					printf("[preview] quantity: slider %d of %d, box '%s'\n", slider->slider_value, slider->slider_ticks - 1,
						edit->text.c_str());
					drag(slider->rect.x + 5, slider->rect.y + slider->rect.h / 2, slider->rect.x + slider->rect.w / 2,
						slider->rect.y + slider->rect.h / 2);
					printf("[preview] quantity: slider %d, box '%s'\n", slider->slider_value, edit->text.c_str());
					h.Snapshot("w1-quantity-half");
					h.Key(InputEvent::Key::Enter);
					where("QuantityWnd");
					items("took some");
					frontend.OnEvent({InputEvent::Type::MouseMove, 600, 400});
					h.RunUntil([] { return false; }, 200);
					h.Snapshot("w1-cursor-stack");
					if (const SidlWindow::Control *view = inventory->Find("IW_CharacterView"))
						click(view->rect.x + view->rect.w / 2, view->rect.y + view->rect.h / 2);
					items("put away");
				}
				slot_click(stack, true);
				items("ctrl took one");
				slot_click(stack, false);
				items("put back");
			}
			// A bag: the right button on it opens its window (its slots, Done, its size), an item
			// goes from the inventory into it and back out, then Done closes it; Escape closes them all.
			int bag = -1;
			for (const auto &[slot, item] : frontend.Zone().Items())
				if (slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral && item.item_class == 1 && bag < 0)
					bag = slot;
			// Without one, a backpack (8 slots) in the first empty general slot: the replay's zone
			// hears nothing of it.
			for (int16_t slot = Inventory::FirstGeneral; slot <= Inventory::LastGeneral && bag < 0; ++slot)
				if (!frontend.Zone().Items().count(slot)) {
					ZoneItem backpack;
					backpack.slot = slot;
					backpack.id = 17005;
					backpack.item_class = 1;
					backpack.name = "Backpack";
					backpack.icon = 565;
					backpack.size = 2;
					backpack.bag_slots = 8;
					backpack.bag_size = 2;
					backpack.bag_type = 1;
					const_cast<ZoneSession &>(frontend.Zone()).EditItems()[slot] = backpack;
					bag = slot;
				}
			if (bag >= 0) {
				const SidlWindow::Control *c = inventory->Find("InvSlot" + std::to_string(bag));
				int x = c->rect.x + c->rect.w / 2, y = c->rect.y + c->rect.h / 2;
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({InputEvent::Type::RightDown, x, y});
				frontend.OnEvent({InputEvent::Type::RightUp, x, y});
				frontend.Update(NowMs());
				std::string name = Containers::WindowName(static_cast<int16_t>(bag));
				if (const SidlWindow *bag_wnd = where(name.c_str())) {
					const Rect &r = bag_wnd->Bounds();
					printf("[preview] %s '%s': %dx%d at %d,%d\n", name.c_str(), bag_wnd->Root().text.c_str(), r.w, r.h, r.x, r.y);
					for (int n = 1; n <= 10; ++n)
						if (const SidlWindow::Control *s = bag_wnd->Find("ContainerSlot" + std::to_string(n)); s && s->visible)
							printf("[preview]   ContainerSlot%d: item slot %d, at %d,%d, '%s'\n", n, s->item_slot, s->rect.x - r.x,
								s->rect.y - r.y, s->tooltip.c_str());
					for (const char *id : {"Container_Combine", "DoneButton"})
						if (const SidlWindow::Control *b = bag_wnd->Find(id))
							printf("[preview]   %s: %s, at %d,%d\n", id, b->visible ? "shown" : "hidden", b->rect.x - r.x,
								b->rect.y - r.y);
					h.RunUntil([] { return false; }, 200);
					h.Snapshot("w1-bag");
					auto bag_click = [&](const SidlWindow *wnd, const std::string &id) {
						if (const SidlWindow::Control *s = wnd->Find(id))
							click(s->rect.x + s->rect.w / 2, s->rect.y + s->rect.h / 2);
					};
					int lone_now = -1;
					for (const auto &[slot, item] : frontend.Zone().Items())
						if (slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral && item.item_class == 0 &&
						    !Inventory::Stacks(item) && lone_now < 0)
							lone_now = slot;
					if (lone_now >= 0) {
						slot_click(lone_now, false);
						bag_click(bag_wnd, "ContainerSlot1");
						items("into the bag");
						bag_click(bag_wnd, "ContainerSlot1");
						slot_click(lone_now, false);
						items("back out");
					}
					bag_click(bag_wnd, "DoneButton");
					where(name.c_str());
					frontend.OnEvent({InputEvent::Type::RightDown, x, y});
					frontend.OnEvent({InputEvent::Type::RightUp, x, y});
					frontend.Update(NowMs());
					where(name.c_str());
					h.Key(InputEvent::Key::Escape); // the bags close before the inventory does
					where(name.c_str());
					where("InventoryWindow");
				}
			}
			// No room: every general slot and bag slot filled (stand-ins the replay's zone never
			// hears of), an item on the cursor put away on the character view drops to the ground
			// (OP_GroundSpawn, eqstr 12937); then the inventory as it was.
			{
				std::map<int16_t, ZoneItem> &edit = const_cast<ZoneSession &>(frontend.Zone()).EditItems();
				std::map<int16_t, ZoneItem> kept = edit;
				ZoneItem filler;
				filler.id = 13005;
				filler.name = "Filler";
				filler.icon = 600;
				filler.no_drop = 1;
				for (int16_t slot = Inventory::FirstGeneral; slot <= Inventory::LastGeneral; ++slot) {
					if (!edit.count(slot))
						edit[slot] = filler, edit[slot].slot = slot;
					if (edit[slot].item_class == 1)
						for (int n = 0; n < edit[slot].bag_slots; ++n)
							if (int16_t inside = Inventory::BagSlot(slot, n); !edit.count(inside))
								edit[inside] = filler, edit[inside].slot = inside;
				}
				ZoneItem held = filler;
				held.name = "Dropped Filler";
				held.slot = Inventory::Cursor;
				held.slots = 0; // nowhere to wear it
				edit[Inventory::Cursor] = held;
				size_t chat_before = frontend.Chat().Lines().size();
				h.RunUntil([] { return false; }, 100); // the character view takes clicks with an item held
				if (const SidlWindow::Control *view = inventory->Find("IW_CharacterView"))
					click(view->rect.x + view->rect.w / 2, view->rect.y + view->rect.h / 2);
				printf("[preview] no room: cursor %s\n", frontend.Zone().Items().count(Inventory::Cursor) ? "busy" : "free");
				for (size_t i = chat_before; i < frontend.Chat().Lines().size(); ++i)
					printf("[preview] no room chat: %s\n", frontend.Chat().Lines()[i].text.c_str());
				edit = kept;
			}
			h.Key(InputEvent::Key::Escape); // eqgame's escape closes the inventory
			where("InventoryWindow");
		}
		// The actions window has a minimize box: down to its title bar and back.
		if (const SidlWindow::Control *button = windows.Find("SelectorWindow")->Find("SELW_ActionsToggleButton"))
			click(button->rect.x + button->rect.w / 2, button->rect.y + button->rect.h / 2);
		if (const SidlWindow *actions = where("ActionsWindow")) {
			Rect box = actions->TitleBoxRect(SidlWindow::TitleBox::Minimize);
			click(box.x + box.w / 2, box.y + box.h / 2);
			where("ActionsWindow");
			h.RunUntil([] { return false; }, 300);
			h.Snapshot("w2-minimized");
			click(box.x + box.w / 2, box.y + box.h / 2);
			where("ActionsWindow");
		}
		// Hot buttons. Holding is the left button down 750 ms; letting go after that isn't a click.
		auto hold = [&](int x, int y) {
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
			h.RunUntil([] { return false; }, 900);
			frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
			frontend.Update(NowMs());
		};
		auto at = [&](const char *screen, const std::string &id, int &x, int &y) {
			SidlWindow *w = windows.Find(screen);
			const SidlWindow::Control *c = w ? w->Find(id) : nullptr;
			if (!c)
				return false;
			x = c->rect.x + c->rect.w / 2;
			y = c->rect.y + c->rect.h / 2;
			return true;
		};
		auto hot_text = [&](int n) {
			const SidlWindow::Control *c = windows.Find("HotButtonWnd")->Find("HB_Button" + std::to_string(n));
			return c ? c->text : std::string("?");
		};
		auto report = [&](const char *step) {
			const GameWindowState &s = frontend.WindowState();
			printf("[preview] hot buttons %s: cursor %d/%d \"%s\", HB1 \"%s\", HB2 \"%s\"\n", step, s.cursor.type,
				s.cursor.value, s.cursor_text.c_str(), hot_text(1).c_str(), hot_text(2).c_str());
		};
		int camp_x, camp_y, walk_x, walk_y, hb1_x, hb1_y, hb2_x, hb2_y;
		if (where("HotButtonWnd") && at("ActionsWindow", "AMP_CampButton", camp_x, camp_y) &&
		    at("ActionsWindow", "AMP_WalkButton", walk_x, walk_y) && at("HotButtonWnd", "HB_Button1", hb1_x, hb1_y) &&
		    at("HotButtonWnd", "HB_Button2", hb2_x, hb2_y)) {
			hold(camp_x, camp_y);
			report("Camp held");
			click(hb1_x, hb1_y);
			report("dropped on 1");
			hold(walk_x, walk_y);
			frontend.OnEvent({InputEvent::Type::MouseMove, hb1_x, hb1_y});
			h.Snapshot("h1-walk-attached");
			click(hb1_x, hb1_y);
			report("Walk dropped on 1 (Camp back on the cursor)");
			h.Snapshot("h2-swapped");
			click(hb2_x, hb2_y);
			report("dropped on 2");
			click(hb1_x, hb1_y);
			frontend.Update(NowMs());
			report("1 used (walking)");
			hold(hb2_x, hb2_y);
			report("2 held");
			h.Key(InputEvent::Key::Escape);
			report("Escape");
			click(hb1_x, hb1_y);
			frontend.Update(NowMs());
			report("1 used again (running)");
			h.Snapshot("h3-hot-buttons");
			// The gems' book button and an inventory slot held onto hot buttons 4 and 5
			// (CCastSpellWnd's 0x16, CInvSlot::HandleLButtonHeld), then 5 shown and used.
			int book_x, book_y, hb4_x, hb4_y, hb5_x, hb5_y;
			windows.Show("CastSpellWnd", true);
			windows.Show("InventoryWindow", true);
			windows.Raise("InventoryWindow");
			frontend.Update(NowMs());
			int first = -1;
			for (int slot = 22; slot <= 29 && first < 0; ++slot)
				if (frontend.Zone().Items().count(static_cast<int16_t>(slot)))
					first = slot;
			std::string slot_id;
			if (SidlWindow *inventory = windows.Find("InventoryWindow"))
				for (int n = 1; n <= 30 && first >= 0 && slot_id.empty(); ++n)
					if (const SidlWindow::Control *c = inventory->Find("InvSlot" + std::to_string(n)); c && c->ItemSlot() == first)
						slot_id = c->def->screen_id;
			int inv_x, inv_y;
			if (at("CastSpellWnd", "CSPW_SpellBook", book_x, book_y) && at("HotButtonWnd", "HB_Button4", hb4_x, hb4_y) &&
			    at("HotButtonWnd", "HB_Button5", hb5_x, hb5_y)) {
				hold(book_x, book_y);
				report("book button held");
				click(hb4_x, hb4_y);
				printf("[preview] HB4 \"%s\" type %d value %d\n", hot_text(4).c_str(),
					frontend.WindowState().hot_buttons[frontend.WindowState().hot_button_page * 10 + 3].type,
					frontend.WindowState().hot_buttons[frontend.WindowState().hot_button_page * 10 + 3].value);
				if (!slot_id.empty() && at("InventoryWindow", slot_id, inv_x, inv_y)) {
					hold(inv_x, inv_y);
					report(("slot " + std::to_string(first) + " held").c_str());
					windows.Raise("HotButtonWnd");
					click(hb5_x, hb5_y);
					frontend.Update(NowMs());
					const SidlWindow::Control *shown = windows.Find("HotButtonWnd")->Find("HB_InvSlot5");
					const HotButton &b5 = frontend.WindowState().hot_buttons[frontend.WindowState().hot_button_page * 10 + 4];
					printf("[preview] HB5 type %d value %d, its slot %s cell %d \"%s\"\n", b5.type, b5.value,
						shown && shown->visible ? "shown" : "hidden", shown ? shown->cell : -1, shown ? shown->tooltip.c_str() : "");
					h.Snapshot("h4-item-hot-button");
				}
			}
		}
		// Socials: the first page's defaults, one edited (right click, Clear, a name, two lines, a
		// color, Accept), done from the Actions window, then put on hot button 3 and done from there.
		auto right_click = [&](int x, int y) {
			frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
			frontend.OnEvent({InputEvent::Type::RightDown, x, y});
			frontend.OnEvent({InputEvent::Type::RightUp, x, y});
			frontend.Update(NowMs());
		};
		auto social_report = [&](const char *step) {
			const GameWindowState &s = frontend.WindowState();
			const SidlWindow::Control *b1 = windows.Find("ActionsWindow")->Find("ASP_SocialButton1");
			const SidlWindow::Control *b12 = windows.Find("ActionsWindow")->Find("ASP_SocialButton12");
			printf("[preview] socials %s: 1 \"%s\" %06x, 12 \"%s\" %06x, going %d line %d wait %d, HB3 \"%s\", editor %s\n",
				step, b1 ? b1->text.c_str() : "?", b1 ? b1->text_color : 0, b12 ? b12->text.c_str() : "?",
				b12 ? b12->text_color : 0, s.current_social, s.social_line, s.social_wait, hot_text(3).c_str(),
				windows.Shown("SocialEditWnd") ? "shown" : "hidden");
		};
		if (SidlWindow *actions = windows.Find("ActionsWindow"))
			if (SidlWindow::Control *tabs = actions->Find("ACTW_ActionsSubwindows")) {
				actions->SelectTab(*tabs, 3);
				frontend.Update(NowMs());
				social_report("defaults");
				h.Snapshot("s1-socials-page");
				int s1_x, s1_y, x, y;
				if (at("ActionsWindow", "ASP_SocialButton1", s1_x, s1_y)) {
					right_click(s1_x, s1_y);
					where("SocialEditWnd");
					h.RunUntil([] { return false; }, 300);
					h.Snapshot("s2-editor-afk");
					if (at("SocialEditWnd", "SEW_Clear_Button", x, y))
						click(x, y);
					if (at("SocialEditWnd", "SEW_NameInput", x, y)) {
						click(x, y);
						h.Type("Testing123456789"); // 15 at most
					}
					if (at("SocialEditWnd", "SEW_Line0Input", x, y)) {
						click(x, y);
						h.Type("/pause 3, /loc");
					}
					if (at("SocialEditWnd", "SEW_Line2Input", x, y)) {
						click(x, y);
						h.Type("wasd from a social");
					}
					if (at("SocialEditWnd", "SEW_TC3Button", x, y))
						click(x, y);
					h.RunUntil([] { return false; }, 300);
					h.Snapshot("s3-editor-typed");
					if (at("SocialEditWnd", "SEW_Accept_Button", x, y))
						click(x, y);
					social_report("accepted");
					size_t chat_before = frontend.Chat().Lines().size();
					click(s1_x, s1_y);
					for (int i = 0; i < 12; ++i) {
						h.RunUntil([] { return false; }, 105);
						social_report("running");
					}
					for (size_t i = chat_before; i < frontend.Chat().Lines().size(); ++i)
						printf("[preview] social chat: %s\n", frontend.Chat().Lines()[i].text.c_str());
					int hb3_x, hb3_y;
					if (at("HotButtonWnd", "HB_Button3", hb3_x, hb3_y)) {
						hold(s1_x, s1_y);
						click(hb3_x, hb3_y);
						social_report("on hot button 3");
						h.RunUntil([] { return false; }, 300);
						h.Snapshot("s4-hot-button");
						click(hb3_x, hb3_y);
						social_report("hot button 3 used");
						click(hb3_x, hb3_y);
						social_report("hot button 3 again (still going: nothing)");
						right_click(hb3_x, hb3_y);
						social_report("hot button 3 right clicked");
						h.Key(InputEvent::Key::Escape);
						social_report("Escape");
					}
				}
			}
		// The target window is sizable: its bottom right corner, 60 right and 40 down.
		if (const SidlWindow *target = where("TargetWindow")) {
			Rect b = target->Bounds();
			drag(b.Right() - 1, b.Bottom() - 1, b.Right() + 59, b.Bottom() + 39);
			where("TargetWindow");
		}
		// The chat window sized from its border: the right side alone, then the bottom right corner
		// both ways, with the resize cursor over the corner.
		if (const SidlWindow *chat = where("MainChat")) {
			Rect b = chat->Bounds();
			drag(b.Right() - 2, b.y + b.h / 2, b.Right() + 38, b.y + b.h / 2);
			where("MainChat");
			b = chat->Bounds();
			frontend.OnEvent({InputEvent::Type::MouseMove, b.Right() - 2, b.Bottom() - 2});
			h.Snapshot("w4-resize-cursor");
			drag(b.Right() - 2, b.Bottom() - 2, b.Right() - 42, b.Bottom() - 32);
			where("MainChat");
		}
		h.RunUntil([] { return false; }, 300);
		h.Snapshot("w3-closed");

		// Chat: a say, a command that isn't one, an abbreviation, /loc, /target, and a line too
		// long for the input box.
		auto send = [&](const std::string &line) {
			h.Key(InputEvent::Key::Enter);
			h.Type(line);
			h.Key(InputEvent::Key::Enter);
			frontend.Update(NowMs());
		};
		send("hello there");
		send("/nosuchcommand");
		send("/s");
		send("/loc");
		send("/g hi group");
		send("/target a");
		h.RunUntil([] { return false; }, 300);
		printf("[preview] target after /target: %u\n", frontend.Target());
		// The names over heads: stand 25 units south of the target, facing it, then from 60 out
		// (the names smaller), and in the chase view (ours too).
		auto target = frontend.Zone().Spawns().find(frontend.Target());
		if (target != frontend.Zone().Spawns().end() && frontend.ZoneScene()) {
			const ZoneSpawn &t = target->second;
			const char *names[] = {"n1-names-25", "n2-names-60"};
			float backs[] = {25, 60};
			for (int i = 0; i < 2; ++i) {
				frontend.ZoneScene()->SetPlayerPosition(t.x, t.y - backs[i], t.z, 0);
				h.RunUntil([] { return false; }, 400);
				h.Snapshot(names[i]);
			}
			frontend.ZoneScene()->SetPlayerPosition(t.x, t.y - 25, t.z, 0);
			ZoneView::CameraView was = frontend.ZoneScene()->View();
			frontend.ZoneScene()->SetCameraView(was == ZoneView::CameraView::FirstPerson ? ZoneView::CameraView::Chase
			                                                                             : ZoneView::CameraView::FirstPerson);
			h.RunUntil([] { return false; }, 400);
			h.Snapshot("n3-names-chase");
			frontend.ZoneScene()->SetCameraView(was);
			for (const auto &tag : frontend.ZoneScene()->NameTags(std::numeric_limits<float>::max())) {
				auto it = frontend.Zone().Spawns().find(tag.id);
				const ZoneSpawn &s = tag.id == 0 || it == frontend.Zone().Spawns().end() ? frontend.Zone().Self() : it->second;
				printf("[preview] name tag %u at %d,%d depth %.1f: '%s' %06x\n", tag.id, tag.x, tag.y, tag.depth,
					NameSpriteText(s, 4, frontend.Zone().Guilds(), &eqstr).c_str(), NameSpriteColor(s, 0));
			}
		}
		// What a player's name says with everything on.
		ZoneSpawn player;
		player.name = "Soandso";
		player.surname = "Smith";
		player.class_id = 3;
		player.aa_title = 2;
		player.gender = 1;
		player.guild_id = 7;
		player.lfg = 1;
		player.afk = 1;
		player.linkdead = 1;
		GuildNames guilds{{7, "Knights of Thunder"}};
		for (int level = 0; level <= NameSprite::ShowNamesMax; ++level)
			printf("[preview] shownames %d: '%s'\n", level, NameSpriteText(player, level, guilds, &eqstr).c_str());
		player.anon = 1;
		printf("[preview] anonymous: '%s' %06x\n", NameSpriteText(player, 4, guilds, &eqstr).c_str(), NameSpriteColor(player, 0));
		player.anon = 2;
		printf("[preview] roleplaying: '%s' %06x\n", NameSpriteText(player, 4, guilds, &eqstr).c_str(), NameSpriteColor(player, 0));
		player.anon = 0;
		player.pvp = 1;
		printf("[preview] pvp: '%s' %06x\n", NameSpriteText(player, 4, {}, &eqstr).c_str(), NameSpriteColor(player, 0));
		for (int step = 0; step < NameSprite::PulseSteps; step += 5)
			printf("[preview] target pulse %d: %06x\n", step, NameSpritePulse(0x17b8ad, step));
		frontend.OnEvent({InputEvent::Type::Char, 0, 0, 0, 0});
		// A spawn clicked: the first name tag in view, a little under the name.
		if (const ZoneView *view = frontend.ZoneScene()) {
			for (const auto &tag : view->NameTags(120))
				if (tag.id != 0) {
					click(tag.x, tag.y + 12);
					printf("[preview] clicked spawn %u at %d,%d: target %u\n", tag.id, tag.x, tag.y + 12, frontend.Target());
					break;
				}
		}
		for (int i = 0; i < 30; ++i)
			frontend.OnEvent({InputEvent::Type::Char, 0, 0, 0, 0}); // nothing: not typing
		h.Key(InputEvent::Key::Enter);
		h.Type(std::string(120, 'x'));
		h.RunUntil([] { return false; }, 300);
		h.Snapshot("c1-chat");
		h.Key(InputEvent::Key::Escape); // closes the chat line, not a window
		if (const SidlWindow *chat = where("MainChat")) {
			Rect b = chat->Bounds();
			InputEvent wheel;
			wheel.type = InputEvent::Type::Wheel;
			wheel.x = b.x + b.w / 2;
			wheel.y = b.y + b.h / 2;
			wheel.wheel = 1;
			frontend.OnEvent(wheel);
			if (const SidlWindow::Control *output = chat->Find("CWChatOutput"))
				printf("[preview] chat output scroll %d of %d, page %d\n", output->scroll_pos, output->scroll_max, output->scroll_page);
		}
		for (const auto &line : frontend.Chat().Lines())
			printf("[preview] chat %06x %s\n", line.rgb, line.text.c_str());
		h.Snapshot("c2-target");

		// The bank: stand by a banker, find it on the screen and right click it; its window, its
		// coins and the inventory come up; an item goes into a bank slot and back; coins (some put
		// in our purse, as the replay's zone hears nothing) go into the bank as gold, changed at
		// the bank; then walking away closes it.
		{
			const ZoneSpawn *banker = nullptr;
			for (const auto &[id, spawn] : frontend.Zone().Spawns())
				if (spawn.npc == 1 && spawn.class_id == 16 && !banker)
					banker = &spawn;
			ZoneView *view = frontend.ZoneScene();
			if (banker && view) {
				uint16_t banker_id = banker->id;
				windows.Show("InventoryWindow", false);
				view->SetPlayerPosition(banker->x, banker->y - 12, banker->z, 0);
				h.RunUntil([] { return false; }, 1500);
				h.Snapshot("k0-at-banker"); // rendered: PickSpawn looks at the last frame
				int bx = -1, by = -1;
				for (int y = 8; y < frontend.ScreenHeight() && bx < 0; y += 8)
					for (int x = 8; x < frontend.ScreenWidth() && bx < 0; x += 8)
						if (view->PickSpawn(x, y, frontend.Zone().MySpawnId()) == banker_id && !windows.Over(x, y))
							bx = x, by = y;
				printf("[preview] banker %s (%d) on the screen at %d,%d, %.1f away\n", banker->name.c_str(), banker_id, bx, by,
					frontend.Zone().SpawnDistance(banker_id));
				size_t chat_before = frontend.Chat().Lines().size();
				if (bx >= 0) {
					frontend.OnEvent({InputEvent::Type::MouseMove, bx, by});
					frontend.OnEvent({InputEvent::Type::RightDown, bx, by});
					frontend.OnEvent({InputEvent::Type::RightUp, bx, by});
					frontend.Update(NowMs());
					if (const SidlWindow *bank = where("BankWnd")) {
						where("InventoryWindow");
						auto text_of = [&](const char *id) {
							const SidlWindow::Control *c = bank->Find(id);
							return c ? c->text : std::string("(none)");
						};
						h.RunUntil([] { return false; }, 200);
						printf("[preview] bank: '%s', coins %s %s %s %s\n", text_of("BW_BankerName").c_str(),
							text_of("BW_Money0").c_str(), text_of("BW_Money1").c_str(), text_of("BW_Money2").c_str(),
							text_of("BW_Money3").c_str());
						h.Snapshot("k1-bank");
						auto control_click = [&](const char *window, const std::string &id) {
							const SidlWindow *wnd = windows.Find(window);
							if (const SidlWindow::Control *c = wnd ? wnd->Find(id) : nullptr)
								click(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
						};
						int lone = -1;
						for (const auto &[slot, item] : frontend.Zone().Items())
							if (slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral && item.item_class == 0 &&
							    !Inventory::Stacks(item) && lone < 0)
								lone = slot;
						auto bank_items = [&](const char *when) {
							printf("[preview] bank %s:", when);
							for (const auto &[slot, item] : frontend.Zone().Items())
								if (slot >= Inventory::FirstBank)
									printf(" %d=%s", slot, item.name.c_str());
							printf("\n");
						};
						if (lone >= 0) {
							control_click("InventoryWindow", "InvSlot" + std::to_string(lone));
							control_click("BankWnd", "BW_BankSlot0");
							bank_items("an item in");
							control_click("BankWnd", "BW_BankSlot0");
							control_click("InventoryWindow", "InvSlot" + std::to_string(lone));
							bank_items("and out");
						}
						ZoneProfile &me = const_cast<ZoneSession &>(frontend.Zone()).EditProfile();
						me.copper += 250;
						auto coins = [&](const char *when) {
							printf("[preview] coins %s: purse %d %d %d %d, bank %d %d %d %d, cursor %d %d %d %d\n", when, me.platinum,
								me.gold, me.silver, me.copper, me.bank_platinum, me.bank_gold, me.bank_silver, me.bank_copper,
								me.cursor_platinum, me.cursor_gold, me.cursor_silver, me.cursor_copper);
						};
						coins("before");
						control_click("InventoryWindow", "IW_Money3");
						if (where("QuantityWnd")) {
							h.Snapshot("k2-coin-quantity");
							h.Key(InputEvent::Key::Enter);
						}
						coins("all the copper on the cursor");
						frontend.OnEvent({InputEvent::Type::MouseMove, 600, 400});
						h.RunUntil([] { return false; }, 200);
						h.Snapshot("k3-coins-on-cursor");
						control_click("BankWnd", "BW_Money1");
						coins("into the bank as gold");
						frontend.Update(NowMs());
						printf("[preview] bank coins %s %s %s %s\n", text_of("BW_Money0").c_str(), text_of("BW_Money1").c_str(),
							text_of("BW_Money2").c_str(), text_of("BW_Money3").c_str());
						view->SetPlayerPosition(banker->x, banker->y - 60, banker->z, 0);
						h.RunUntil([] { return false; }, 800);
						where("BankWnd");
						where("InventoryWindow");
					}
				}
				for (size_t i = chat_before; i < frontend.Chat().Lines().size(); ++i)
					printf("[preview] bank chat: %s\n", frontend.Chat().Lines()[i].text.c_str());
			}
		}

		// The give window: an item picked up and the left button on an NPC (no merchant or banker)
		// with it, the replay's zone saying yes as the zone does for an NPC; the item's in the give
		// window; Give, and the zone's OP_FinishTrade closes it. Then again with Cancel.
		{
			const ZoneSpawn *npc = nullptr;
			const ZoneSpawn &me_spawn = frontend.Zone().Self();
			(void)me_spawn;
			for (const auto &[id, spawn] : frontend.Zone().Spawns())
				if (spawn.npc == 1 && spawn.class_id != 16 && spawn.class_id != 32 && spawn.race >= 1 && spawn.race <= 12 &&
				    !npc)
					npc = &spawn;
			ZoneView *view = frontend.ZoneScene();
			if (npc && view) {
				uint16_t npc_id = npc->id;
				size_t chat_before = frontend.Chat().Lines().size();
				auto give_round = [&](const char *finish) {
					windows.Show("InventoryWindow", true);
					SidlWindow *inventory = windows.Find("InventoryWindow");
					int lone = -1;
					for (const auto &[slot, item] : frontend.Zone().Items())
						if (slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral && item.item_class == 0 &&
						    !Inventory::Stacks(item) && lone < 0)
							lone = slot;
					if (lone < 0 || !inventory)
						return;
					windows.Raise("InventoryWindow");
					if (const SidlWindow::Control *c = inventory->Find("InvSlot" + std::to_string(lone))) {
						printf("[preview] give: picking up slot %d at %d,%d, under it %s\n", lone, c->rect.x + c->rect.w / 2,
							c->rect.y + c->rect.h / 2, windows.ScreenAt(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2).c_str());
						click(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
					}
					printf("[preview] give: quantity %d (up %d), busy %d, coins on the cursor %d\n",
						windows.Shown("QuantityWnd"), frontend.WindowState().QuantityUp(), frontend.WindowState().busy,
						Inventory::CursorMoneyType(frontend.Zone().Profile()));
					printf("[preview] give: %s on the cursor\n",
						frontend.Zone().Items().count(Inventory::Cursor) ? frontend.Zone().Items().at(Inventory::Cursor).name.c_str()
						                                                 : "nothing");
					windows.Show("InventoryWindow", false);
					view->SetPlayerPosition(npc->x, npc->y - 8, npc->z, 0);
					h.RunUntil([] { return false; }, 1000);
					h.Snapshot("g0-at-npc");
					int nx = -1, ny = -1;
					for (int y = 8; y < frontend.ScreenHeight() && nx < 0; y += 8)
						for (int x = 8; x < frontend.ScreenWidth() && nx < 0; x += 8)
							if (view->PickSpawn(x, y, frontend.Zone().MySpawnId()) == npc_id && !windows.Over(x, y))
								nx = x, ny = y;
					printf("[preview] give: %s on the screen at %d,%d, %.1f away\n", npc->name.c_str(), nx, ny,
						frontend.Zone().SpawnDistance(npc_id));
					if (nx < 0)
						return;
					click(nx, ny);
					h.RunUntil([&] { return windows.Shown("GiveWnd"); }, 2000);
					if (const SidlWindow *give = where("GiveWnd")) {
						const SidlWindow::Control *slot0 = give->Find("GVW_MyItemSlot0");
						printf("[preview] give: slot 0 shows '%s', target %d\n", slot0 ? slot0->tooltip.c_str() : "(none)",
							frontend.Target());
						h.RunUntil([] { return false; }, 200);
						h.Snapshot(std::string("g1-give-") + finish);
						if (const SidlWindow::Control *b = give->Find(finish))
							click(b->rect.x + b->rect.w / 2, b->rect.y + b->rect.h / 2);
						h.RunUntil([&] { return !windows.Shown("GiveWnd"); }, 2000);
						where("GiveWnd");
						printf("[preview] give: after %s, trade slots %zu, cursor %s\n", finish,
							static_cast<size_t>(std::count_if(frontend.Zone().Items().begin(), frontend.Zone().Items().end(),
								[](const auto &p) { return p.first >= Inventory::FirstTrade && p.first < 4000; })),
							frontend.Zone().Items().count(Inventory::Cursor) ? "busy" : "free");
					}
				};
				give_round("GVW_Give_Button");
				give_round("GVW_Cancel_Button");
				for (size_t i = chat_before; i < frontend.Chat().Lines().size(); ++i)
					printf("[preview] give chat: %s\n", frontend.Chat().Lines()[i].text.c_str());
			}
		}

		// Item links: Shift+click an item into the chat line while typing (printed, the tags'
		// markers as '|'), send it, then light the link in the chat under the mouse and click it
		// (OP_ItemLinkResponse goes out); and the item display's icon links its item.
		auto input_text = [&] {
			const SidlWindow *chat = windows.Find("MainChat");
			const SidlWindow::Control *input = chat ? chat->Find("CWChatInput") : nullptr;
			std::string text = input ? input->text : "";
			std::replace(text.begin(), text.end(), ItemTags::Marker, '|');
			return text;
		};
		windows.Show("InventoryWindow", true);
		windows.Raise("InventoryWindow");
		const SidlWindow::Control *linked_slot = nullptr;
		if (SidlWindow *inventory = windows.Find("InventoryWindow")) {
			h.Key(InputEvent::Key::Enter);
			h.Type("look at ");
			for (int slot = 1; slot <= 29 && !linked_slot; ++slot) {
				const SidlWindow::Control *c = inventory->Find("InvSlot" + std::to_string(slot));
				if (!c || c->cell < 0)
					continue;
				InputEvent event{InputEvent::Type::MouseMove, c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2};
				frontend.OnEvent(event);
				event.shift = true;
				event.type = InputEvent::Type::MouseDown;
				frontend.OnEvent(event);
				event.type = InputEvent::Type::MouseUp;
				frontend.OnEvent(event);
				frontend.Update(NowMs());
				linked_slot = c;
			}
			h.Type(" ok");
			printf("[preview] chat input with a link: '%s'\n", input_text().c_str());
			h.RunUntil([] { return false; }, 300);
			h.Snapshot("l1-link-input");
			h.Key(InputEvent::Key::Enter);
			frontend.Update(NowMs());
		}
		windows.Show("InventoryWindow", false);
		auto link_clicks = [&] {
			int count = 0;
			for (const auto &packet : frontend.Zone().RecentPackets())
				if (packet.outgoing && packet.opcode == ZoneOp::ItemLinkResponse)
					count += static_cast<int>(packet.count);
			return count;
		};
		if (const SidlWindow *chat = windows.Find("MainChat"); chat && linked_slot) {
			Rect b = chat->Bounds(); // taller first, from its top border: the sizing above left it a title bar
			drag(b.x + b.w / 2, b.y + 1, b.x + b.w / 2, b.y - 160);
			where("MainChat");
			const SidlWindow::Control *output = chat->Find("CWChatOutput");
			Rect area = output ? chat->ContentRect(*output) : Rect{};
			InputEvent wheel; // back down to the newest line
			wheel.type = InputEvent::Type::Wheel;
			wheel.x = area.x + area.w / 2;
			wheel.y = area.y + area.h / 2;
			wheel.wheel = -10;
			frontend.OnEvent(wheel);
			h.Snapshot("l2-link-chat"); // drawn: the chat's rows laid out for its size
			int before = link_clicks();
			bool found = false;
			for (int y = area.Bottom() - 4; y > area.y && !found; y -= 3)
				for (int x = area.x + 2; x < area.Right() && !found; x += 3) {
					click(x, y);
					if (link_clicks() > before) {
						found = true;
						frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
						h.RunUntil([] { return false; }, 300);
						h.Snapshot("l3-link-hover");
						printf("[preview] clicked the chat's link at %d,%d: OP_ItemLinkResponse sent\n", x, y);
					}
				}
			if (!found)
				printf("[preview] no link found to click in the chat\n");
			frontend.OnEvent({InputEvent::Type::MouseMove, 2, 2});
		}
		// The item display's icon: the alt+clicked item's tag in the chat line.
		windows.Show("InventoryWindow", true);
		windows.Raise("InventoryWindow");
		if (linked_slot) {
			InputEvent event{InputEvent::Type::MouseMove, linked_slot->rect.x + 4, linked_slot->rect.y + 4};
			frontend.OnEvent(event);
			event.alt = true;
			event.type = InputEvent::Type::MouseDown;
			frontend.OnEvent(event);
			event.type = InputEvent::Type::MouseUp;
			frontend.OnEvent(event);
			frontend.Update(NowMs());
			if (const SidlWindow *display = windows.Find("ItemDisplayWindow"))
				if (const SidlWindow::Control *icon = display->Find("IconButton")) {
					click(icon->rect.x + icon->rect.w / 2, icon->rect.y + icon->rect.h / 2);
					printf("[preview] chat input after the item display's icon: '%s'\n", input_text().c_str());
				}
			h.Key(InputEvent::Key::Escape);
		}
		for (const auto &line : frontend.Chat().Lines())
			if (!line.links.empty())
				printf("[preview] chat line with %zu link(s): %s\n", line.links.size(), line.text.c_str());

		// The spellbook, for a caster (the replay answers what we ask as the zone would): the gems'
		// book button opens it, sitting; two right clicks swap the first two slots; a click puts the
		// first spell on the cursor and a click on an empty gem memorizes it; a right click on the
		// gem forgets it; a scroll from the inventory scribes into the first empty slot; a right
		// click and Delete ask to delete it, and Yes does; Done closes the book and stands us up.
		const ZoneProfile &me = frontend.Zone().Profile();
		auto spell_name = [&](int id) {
			const SpellInfo *spell = spells.Find(id);
			return spell ? spell->name : std::string(id == -1 ? "-" : "?");
		};
		auto book = [&](const char *when) {
			printf("[preview] book %s: stance %d, open %d, cursor spell %d;", when, frontend.Zone().Self().stance,
				frontend.SpellBookState().Activated(), frontend.WindowState().cursor_spell);
			for (int i = 0; i < 10; ++i)
				printf(" %d=%s", i, spell_name(me.spell_book[i]).c_str());
			printf("; gems:");
			for (int i = 0; i < ZoneProfile::Gems; ++i)
				printf(" %s", spell_name(me.mem_spells[i]).c_str());
			printf("\n");
		};
		auto run_until = [&](auto done, int ms) { return h.RunUntil(done, ms); };
		int x, y;
		book("at first");
		if (at("CastSpellWnd", "CSPW_SpellBook", x, y)) {
			click(x, y);
			h.RunUntil([] { return false; }, 300);
			book("opened");
			h.Snapshot("b1-book");
			// The spell display: alt+click on the first book slot and on the first gem with a spell
			// (printed, then closed by a second), and the right button held on the slot and let go.
			{
				auto alt_click = [&](int ax, int ay) {
					InputEvent event{InputEvent::Type::MouseMove, ax, ay};
					frontend.OnEvent(event);
					event.alt = true;
					event.type = InputEvent::Type::MouseDown;
					frontend.OnEvent(event);
					event.type = InputEvent::Type::MouseUp;
					frontend.OnEvent(event);
					frontend.Update(NowMs());
				};
				auto show = [&](const char *what) {
					const SidlWindow *display = windows.Find("ItemDisplayWindow");
					if (!display)
						return;
					printf("[preview] %s: item display %s '%s'\n", what, windows.Shown("ItemDisplayWindow") ? "shown" : "hidden",
						display->Root().text.c_str());
					if (!windows.Shown("ItemDisplayWindow"))
						return;
					const SidlWindow::Control *description = display->Find("ItemDescription");
					std::string text = description ? description->text : "";
					for (size_t start = 0; start < text.size();) {
						size_t br = text.find("<BR>", start);
						printf("[preview]   %s\n", text.substr(start, br == std::string::npos ? std::string::npos : br - start).c_str());
						if (br == std::string::npos)
							break;
						start = br + 4;
					}
				};
				int sx, sy;
				windows.Show("ItemDisplayWindow", false); // the icon test's item, else the first click closes it
				if (me.spell_book[0] != -1 && at("SpellBookWnd", "SBW_Spell0", sx, sy)) {
					alt_click(sx, sy);
					show("alt+click on book slot 0");
					h.Snapshot("s1-spell-display");
					alt_click(sx, sy);
					show("alt+click on it again");
					frontend.OnEvent({InputEvent::Type::RightDown, sx, sy});
					h.RunUntil([] { return false; }, 900);
					show("right button held on it");
					frontend.OnEvent({InputEvent::Type::RightUp, sx, sy});
					frontend.Update(NowMs());
					show("let go");
				}
				for (int g = 0; g < ZoneProfile::Gems; ++g)
					if (spells.Find(me.mem_spells[g]) && at("CastSpellWnd", "CSPW_Spell" + std::to_string(g), sx, sy)) {
						alt_click(sx, sy);
						show(("alt+click on gem " + std::to_string(g)).c_str());
						frontend.OnEvent({InputEvent::Type::RightDown, sx, sy});
						h.RunUntil([] { return false; }, 900);
						show("right button held on it");
						frontend.OnEvent({InputEvent::Type::RightUp, sx, sy});
						frontend.Update(NowMs());
						show("let go");
						break;
					}
			}
			int bx, by, cx, cy;
			if (frontend.SpellBookState().Activated() && at("SpellBookWnd", "SBW_Spell0", bx, by) &&
			    at("SpellBookWnd", "SBW_Spell1", cx, cy)) {
				right_click(bx, by);
				h.RunUntil([] { return false; }, 100);
				h.Snapshot("b2-selected");
				right_click(cx, cy);
				h.RunUntil([] { return false; }, 100);
				book("swapped 0 and 1");
				right_click(bx, by);
				right_click(cx, cy);
				h.RunUntil([] { return false; }, 100);
				book("swapped back");
				// Memorizing: into the first empty gem.
				int gem = -1;
				for (int i = 0; i < ZoneProfile::Gems && gem < 0; ++i)
					if (me.mem_spells[i] == -1)
						gem = i;
				click(bx, by);
				frontend.OnEvent({InputEvent::Type::MouseMove, 600, 400});
				h.RunUntil([] { return false; }, 100);
				book("spell picked up");
				h.Snapshot("b3-spell-on-cursor");
				int gx, gy;
				if (gem >= 0 && me.spell_book[0] != -1 && at("CastSpellWnd", "CSPW_Spell" + std::to_string(gem), gx, gy)) {
					click(gx, gy);
					h.RunUntil([] { return false; }, 3000);
					h.Snapshot("b4-memorizing");
					bool done = run_until([&] { return me.mem_spells[gem] != -1; }, 70000);
					book(done ? "memorized" : "memorize timed out");
					// Dim until it can be cast (a second and its recast time after), then bright again.
					auto fade = [&] {
						const SidlWindow::Control *c = windows.Find("CastSpellWnd")->Find("CSPW_Spell" + std::to_string(gem));
						return c ? c->gem_fade : -1;
					};
					h.RunUntil([] { return false; }, 400);
					printf("[preview] gem %d fade just memorized: %d\n", gem, fade());
					h.Snapshot("b5-memorized");
					h.RunUntil([] { return false; }, 4000);
					printf("[preview] gem %d fade 4 s later: %d\n", gem, fade());
					h.Snapshot("b5-memorized-ready");
					// Tooltips: the gem's after the mouse rests on it 500 ms, and every gem's with Alt held.
					auto tip = [&](const char *screen, int tx, int ty) {
						const SidlWindow *w = windows.Find(screen);
						const SidlWindow::Control *c = w ? w->ControlAt(tx, ty) : nullptr;
						return c ? c->tooltip : std::string("(no control)");
					};
					frontend.OnEvent({InputEvent::Type::MouseMove, 700, 500});
					h.RunUntil([] { return false; }, 100);
					frontend.OnEvent({InputEvent::Type::MouseMove, gx, gy});
					h.RunUntil([] { return false; }, 300);
					h.Snapshot("t1-gem-300ms");
					h.RunUntil([] { return false; }, 400);
					printf("[preview] tooltip on gem %d: '%s'\n", gem, tip("CastSpellWnd", gx, gy).c_str());
					h.Snapshot("t2-gem-700ms");
					h.Key(InputEvent::Key::Alt);
					frontend.OnEvent({InputEvent::Type::MouseMove, 700, 500});
					h.RunUntil([] { return false; }, 100);
					h.Snapshot("t3-gems-alt");
					h.KeyUp(InputEvent::Key::Alt);
					right_click(gx, gy);
					h.RunUntil([] { return false; }, 200);
					book("gem right clicked");
				}
				// Scribing: the first scroll in the general slots onto the cursor, then an empty slot.
				int scroll = -1;
				for (const auto &[slot, item] : frontend.Zone().Items())
					if (slot >= Inventory::FirstGeneral && slot <= Inventory::LastGeneral && item.item_type == 20 && scroll < 0)
						scroll = slot;
				int empty = -1;
				for (int i = 0; i < 16 && empty < 0; ++i)
					if (me.spell_book[i] == -1)
						empty = i;
				SidlWindow *inventory = windows.Find("InventoryWindow");
				if (scroll >= 0 && empty >= 0 && inventory) {
					windows.Show("InventoryWindow", true);
					windows.Raise("InventoryWindow");
					frontend.Update(NowMs());
					if (const SidlWindow::Control *c = inventory->Find("InvSlot" + std::to_string(scroll)))
						click(c->rect.x + c->rect.w / 2, c->rect.y + c->rect.h / 2);
					windows.Show("InventoryWindow", false);
					windows.Raise("SpellBookWnd");
					frontend.Update(NowMs());
					printf("[preview] scroll from slot %d on the cursor: %d\n", scroll,
						static_cast<int>(frontend.Zone().Items().count(Inventory::Cursor)));
					int ex, ey;
					if (at("SpellBookWnd", "SBW_Spell" + std::to_string(empty), ex, ey)) {
						click(ex, ey);
						h.RunUntil([] { return false; }, 3000);
						h.Snapshot("b6-scribing");
						bool done = run_until([&] { return me.spell_book[empty] != -1; }, 70000);
						h.RunUntil([] { return false; }, 200);
						book(done ? "scribed" : "scribe timed out");
						printf("[preview] the cursor after scribing: %d\n",
							static_cast<int>(frontend.Zone().Items().count(Inventory::Cursor)));
						h.Snapshot("b7-scribed");
						// Deleting it: selected, Delete, Yes.
						right_click(ex, ey);
						h.Key(InputEvent::Key::Delete);
						h.RunUntil([] { return false; }, 200);
						where("ConfirmationDialogBox");
						h.Snapshot("b8-confirm-delete");
						int yx, yy;
						if (at("ConfirmationDialogBox", "Yes_Button", yx, yy))
							click(yx, yy);
						h.RunUntil([] { return false; }, 200);
						where("ConfirmationDialogBox");
						book("deleted");
					}
				}
				else
					printf("[preview] no scroll (%d) or empty slot (%d) to scribe with\n", scroll, empty);
				// Inventory tooltips: an item's name, an empty worn slot's name.
				if (inventory) {
					windows.Show("InventoryWindow", true);
					windows.Raise("InventoryWindow");
					frontend.Update(NowMs());
					for (int slot : {1, 13, 22, 23, 29}) {
						const SidlWindow::Control *c = inventory->Find("InvSlot" + std::to_string(slot));
						if (!c)
							continue;
						int ix = c->rect.x + c->rect.w / 2, iy = c->rect.y + c->rect.h / 2;
						const SidlWindow::Control *under = inventory->ControlAt(ix, iy);
						printf("[preview] tooltip on InvSlot%d: '%s'\n", slot, under ? under->tooltip.c_str() : "(none)");
						if (slot == 22) {
							frontend.OnEvent({InputEvent::Type::MouseMove, ix, iy});
							h.RunUntil([] { return false; }, 700);
							h.Snapshot("t4-inventory-item");
						}
					}
					windows.Show("InventoryWindow", false);
				}
				int dx, dy;
				if (at("SpellBookWnd", "DoneButton", dx, dy))
					click(dx, dy);
				h.RunUntil([] { return false; }, 1500);
				book("done");
				h.Snapshot("b9-closed");
			}
		}
		// Casting from the gems (a caster with spells memorized; the replay answers as the zone
		// would): with the nearest NPC targeted the gem casts, the casting window up and emptying;
		// once it's gone off the window goes and the gems dim for the recovery, and a click then
		// hasn't recovered; /cast 9 shows the format. On the Qeynos dock, so there's a floor to
		// stand on and see from (a new character falls through South Qeynos at 0, 0, 0).
		{
			if (ZoneView *view = frontend.ZoneScene(); view && frontend.Zone().Info().short_name == "qeynos") {
				view->SetPlayerPosition(0, 10, 5, 0);
				h.RunUntil([] { return false; }, 1500);
			}
			const ZoneProfile &self = frontend.Zone().Profile();
			int gem = -1;
			for (int i = 0; i < ZoneProfile::Gems && gem < 0; ++i)
				if (spells.Find(self.mem_spells[i]))
					gem = i;
			int gx, gy;
			if (gem >= 0 && at("CastSpellWnd", "CSPW_Spell" + std::to_string(gem), gx, gy)) {
				auto last_line = [&] {
					const auto &lines = frontend.Chat().Lines();
					return lines.empty() ? std::string() : lines.back().text;
				};
				auto cast_report = [&](const char *when) {
					const SidlWindow *bar = windows.Find("CastingWindow");
					const SidlWindow *gems = windows.Find("CastSpellWnd");
					printf("[preview] cast %s: casting window %d, mana %d, gem fades", when,
						bar && windows.Shown("CastingWindow"), self.mana);
					for (int i = 0; gems && i < ZoneProfile::Gems; ++i)
						if (const SidlWindow::Control *c = gems->Find("CSPW_Spell" + std::to_string(i)))
							printf(" %d", c->gem_fade);
					printf("; chat: '%s'\n", last_line().c_str());
				};
				const SpellInfo *spell = spells.Find(self.mem_spells[gem]);
				printf("[preview] casting gem %d: %s (%d ms, %d mana, recovery %d ms)\n", gem + 1, spell->name.c_str(),
					spell->cast_ms, spell->mana, spell->recovery_ms);
				// The nearest NPC (no invisible markers), and us standing 8 away from it where we can see it.
				const ZoneSpawn *nearest = nullptr;
				float best = 0;
				for (const auto &[id, spawn] : frontend.Zone().Spawns()) {
					float d = std::hypot(spawn.x - self.x, spawn.y - self.y);
					if (spawn.npc == 1 && spawn.race != 127 && (!nearest || d < best)) {
						nearest = &spawn;
						best = d;
					}
				}
				if (nearest && frontend.ZoneScene()) {
					frontend.ZoneScene()->SetPlayerPosition(nearest->x + 8, nearest->y, nearest->z + 2, 0);
					h.RunUntil([] { return false; }, 1500);
					best = std::hypot(nearest->x - self.x, nearest->y - self.y);
					printf("[preview] standing by it, can see it: %d\n",
						frontend.ZoneScene()->CanSee({self.y, self.x, self.z}, {nearest->y, nearest->x, nearest->z}));
				}
				if (nearest) {
					printf("[preview] targeting %s, %.0f away\n", nearest->name.c_str(), best);
					h.Key(InputEvent::Key::Enter);
					h.Type("/target " + nearest->name);
					h.Key(InputEvent::Key::Enter);
					h.RunUntil([] { return false; }, 300);
					click(gx, gy);
					h.RunUntil([] { return false; }, spell->cast_ms / 3);
					cast_report("a third in");
					h.Snapshot("c1-casting");
					h.RunUntil([&] { return !windows.Shown("CastingWindow"); }, spell->cast_ms + 2000);
					h.RunUntil([] { return false; }, 300);
					cast_report("gone off");
					h.Snapshot("c2-gone-off");
					click(gx, gy);
					h.RunUntil([] { return false; }, 100);
					cast_report("clicked again");
					h.RunUntil([] { return false; }, spell->recovery_ms + 1000);
					cast_report("recovered");
					h.Snapshot("c3-recovered");
				}
				h.Key(InputEvent::Key::Enter);
				h.Type("/cast 9");
				h.Key(InputEvent::Key::Enter);
				h.RunUntil([] { return false; }, 100);
				cast_report("/cast 9");
			}
		}
		// Auto attack: Q (Autoattack) turns it on and off standing, said; /attack on and off say
		// nothing; sitting turns it off ("Auto attack is off."); while it's on the player window's red
		// lasso blinks, an eighth of a second on and off.
		{
			auto attack_key = [&] {
				InputEvent e;
				e.type = InputEvent::Type::Key;
				e.scan = 0x10; // Q
				frontend.OnEvent(e);
				e.type = InputEvent::Type::KeyUp;
				frontend.OnEvent(e);
				frontend.Update(NowMs());
			};
			auto attack_report = [&](const char *when) {
				SidlWindow *player = frontend.Windows().Find("PlayerWindow");
				int lit = 0;
				for (int i = 0; i < 20; ++i) { // half a second: two blinks
					frontend.Update(NowMs());
					lit += player && player->Root().lasso != 0;
					std::this_thread::sleep_for(std::chrono::milliseconds(25));
				}
				const auto &lines = frontend.Chat().Lines();
				printf("[preview] auto attack %s: %d, stance %d, lasso %d of 20 frames, last chat '%s'\n", when,
					frontend.AutoAttack(), frontend.Zone().Self().stance, lit, lines.empty() ? "" : lines.back().text.c_str());
			};
			if (frontend.Chat().Typing())
				h.Key(InputEvent::Key::Escape); // the chat line's left open: Q would type
			attack_report("at first");
			attack_key();
			attack_report("after Q");
			if (SidlWindow *player = frontend.Windows().Find("PlayerWindow")) {
				for (int i = 0; i < 20 && player->Root().lasso == 0; ++i) {
					std::this_thread::sleep_for(std::chrono::milliseconds(25));
					frontend.Update(NowMs());
				}
				h.Snapshot("q1-auto-attack-lasso");
			}
			attack_key();
			attack_report("after Q again");
			h.Key(InputEvent::Key::Enter);
			h.Type("/attack on");
			h.Key(InputEvent::Key::Enter);
			attack_report("after /attack on");
			h.Key(InputEvent::Key::Enter);
			h.Type("/sit");
			h.Key(InputEvent::Key::Enter);
			attack_report("after /sit");
			h.Key(InputEvent::Key::Enter);
			h.Type("/stand");
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 300);
			h.Key(InputEvent::Key::Enter);
			h.Type("/attack");
			h.Key(InputEvent::Key::Enter);
			attack_report("after /attack");
			h.Key(InputEvent::Key::Enter);
			h.Type("/attack off");
			h.Key(InputEvent::Key::Enter);
			attack_report("after /attack off");
		}
		// The combat page's skill buttons: the right button on the first lists what it can take
		// (SkillsSelectWindow), Kick (if we have it) goes on it, and a click uses it: the combat
		// timer, CanIHitTarget's say, OP_CombatAbility. /doability 7 is the same button.
		if (SidlWindow *actions = frontend.Windows().Find("ActionsWindow")) {
			WindowManager &windows = frontend.Windows();
			windows.Show("ActionsWindow", true);
			windows.MoveTo("ActionsWindow", 20, 20);
			windows.Raise("ActionsWindow");
			if (SidlWindow::Control *tabs = actions->Find("ACTW_ActionsSubwindows"))
				for (int i = 0; i < static_cast<int>(tabs->children.size()); ++i)
					if (actions->Item(tabs->children[i]).def->screen_id == "ActionsCombatPage")
						actions->SelectTab(*tabs, i);
			frontend.Update(NowMs());
			auto press = [&](const Rect &r, bool right) {
				Rect area = frontend.ScreenArea();
				int x = area.x + r.x + r.w / 2, y = area.y + r.y + r.h / 2;
				frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
				frontend.OnEvent({right ? InputEvent::Type::RightDown : InputEvent::Type::MouseDown, x, y});
				frontend.OnEvent({right ? InputEvent::Type::RightUp : InputEvent::Type::MouseUp, x, y});
				frontend.Update(NowMs());
			};
			size_t seen = frontend.Chat().Lines().size();
			auto new_chat = [&](const char *when) {
				for (; seen < frontend.Chat().Lines().size(); ++seen)
					printf("[preview] skills %s chat: %s\n", when, frontend.Chat().Lines()[seen].text.c_str());
			};
			// Whatever drag an earlier step left going (it keeps the mouse from the windows) ends.
			frontend.OnEvent({InputEvent::Type::RightUp, 1, 1});
			frontend.OnEvent({InputEvent::Type::MouseUp, 1, 1});
			frontend.Update(NowMs());
			if (const SidlWindow::Control *button = actions->Find("ACP_FirstAbilityButton")) {
				printf("[preview] combat button at %d,%d %dx%d, shown %d, window shown %d\n", button->rect.x, button->rect.y,
					button->rect.w, button->rect.h, actions->Shown(*button), windows.Shown("ActionsWindow"));
				printf("[preview] combat button enabled %d\n", button->enabled);
				press(button->rect, true);
				SidlWindow *select = windows.Find("SkillsSelectWindow");
				SidlWindow::Control *list = select ? select->Find("SKSW_SkillSelectorList") : nullptr;
				printf("[preview] skill select shown %d:", windows.Shown("SkillsSelectWindow"));
				int kick = -1;
				if (list)
					for (size_t r = 0; r < list->rows.size(); ++r) {
						printf(" '%s'", list->rows[r][0].c_str());
						if (list->rows[r][0] == "Kick")
							kick = static_cast<int>(r);
					}
				printf("\n");
				if (list && kick >= 0) {
					press(select->ListRowRect(*list, kick), false);
					printf("[preview] first combat button now '%s', select shown %d\n", button->text.c_str(),
						windows.Shown("SkillsSelectWindow"));
					h.Snapshot("s1-combat-skill-button");
					// The nearest NPC (not an invisible camp marker) as the target, and us stood 6 in
					// front of it facing it.
					const ZoneSession &zone = frontend.Zone();
					const ZoneSpawn *npc = nullptr;
					float best = 0;
					for (const auto &[id, spawn] : zone.Spawns()) {
						float d = std::hypot(spawn.x - zone.Profile().x, spawn.y - zone.Profile().y);
						if (spawn.npc == 1 && spawn.race != 127 && spawn.race != 240 && (!npc || d < best))
							npc = &spawn, best = d;
					}
					ZoneView *view = frontend.ZoneScene();
					if (npc && view && frontend.Zone().Profile().cur_hp > 0) {
						h.Key(InputEvent::Key::Enter);
						h.Type("/target " + npc->name);
						h.Key(InputEvent::Key::Enter);
						h.RunUntil([] { return false; }, 300);
						printf("[preview] target %u (%s)\n", frontend.Target(), npc->DisplayName().c_str());
						view->SetPlayerPosition(npc->x, npc->y - 6, npc->z, 0);
						h.RunUntil([] { return false; }, 1000);
					}
					press(button->rect, false);
					printf("[preview] kick used: button down %d\n", button->checked);
					new_chat("first use");
					press(button->rect, false); // still on its timer: nothing
					new_chat("second use");
					h.Key(InputEvent::Key::Enter);
					h.Type("/doability 7");
					h.Key(InputEvent::Key::Enter);
					new_chat("/doability 7");
					h.Key(InputEvent::Key::Enter);
					h.Type("/doability");
					h.Key(InputEvent::Key::Enter);
					new_chat("/doability");
					// /filter: a toggle, a three-way, the bard songs' four, the usage; /serverfilter.
					for (const char *line : {"/filter othersmisses", "/filter othersmisses", "/filter pcspells",
						     "/filter bardsongs", "/filter dmgshield", "/filter nonsense", "/serverfilter on",
						     "/serverfilter off", "/filter dmgshield", "/filter pcspells", "/filter pcspells",
						     "/filter bardsongs", "/filter bardsongs", "/filter bardsongs"}) {
						h.Key(InputEvent::Key::Enter);
						h.Type(line);
						h.Key(InputEvent::Key::Enter);
						new_chat(line);
					}
				}
			}
		}
		// Sitting: /sit lowers the first person view with our head; Space, the back key and turning
		// with the right button do nothing; W stands us up and we run at once, getting up playing out.
		if (ZoneView *view = frontend.ZoneScene()) {
			auto sit_report = [&](const char *when) {
				ZoneMovement m = view->Movement();
				printf("[preview] sitting %s: stance %d, standing up %d, eye drop %.2f, at %.2f,%.2f,%.2f\n", when,
					frontend.Zone().Self().stance, view->StandingUp(), view->EyeDrop(), m.x, m.y, m.z);
			};
			// On the Qeynos dock: a new character starts at 0, 0, 0 in South Qeynos, over nothing.
			if (frontend.Zone().Info().short_name == "qeynos") {
				view->SetPlayerPosition(0, 10, 5, 0);
				h.RunUntil([] { return false; }, 1500);
			}
			sit_report("standing");
			view->SetCameraView(ZoneView::CameraView::FirstPerson);
			h.Key(InputEvent::Key::Enter);
			h.Type("/sit");
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 300);
			sit_report("down 0.3 s");
			h.Snapshot("p1-sitting-first-person");
			h.RunUntil([] { return false; }, 1500);
			sit_report("down 1.8 s");
			h.Snapshot("p2-sat-first-person");
			h.Key(InputEvent::Key::Space);
			h.Key(InputEvent::Key::S);
			h.RunUntil([] { return false; }, 500);
			h.KeyUp(InputEvent::Key::S);
			float heading = view->Movement().heading;
			frontend.OnEvent({InputEvent::Type::MouseMove, 640, 360});
			frontend.OnEvent({InputEvent::Type::RightDown, 640, 360});
			for (int i = 1; i <= 4; ++i)
				frontend.OnEvent({InputEvent::Type::MouseMove, 640 + 40 * i, 360});
			frontend.OnEvent({InputEvent::Type::RightUp, 800, 360});
			frontend.Update(NowMs());
			printf("[preview] sitting right drag: heading %.1f -> %.1f\n", heading, view->Movement().heading);
			sit_report("after Space and S");
			h.Key(InputEvent::Key::W);
			h.RunUntil([] { return false; }, 200);
			sit_report("W pressed 0.2 s");
			h.RunUntil([&] { return !view->StandingUp(); }, 5000);
			sit_report("up");
			h.RunUntil([] { return false; }, 500);
			sit_report("W held 0.5 s more");
			h.KeyUp(InputEvent::Key::W);
			view->SetCameraView(ZoneView::CameraView::Chase);
		}
		for (const auto &line : frontend.Chat().Lines())
			if (line.text.find("pell") != std::string::npos || line.text.find("scrib") != std::string::npos ||
			    line.text.find("memoriz") != std::string::npos || line.text.find("forget") != std::string::npos)
				printf("[preview] chat: %s\n", line.text.c_str());
		return 0;
	}

#ifdef GNOMEBREW_SINGLE_PLAYER
	if (sp_mode) {
		h.Snapshot("sp-1-start");
		h.Click(400 + 114, 0xff + 17); // SINGLE PLAYER: the question
		NoticePanel &notice = frontend.NoticeForTests();
		// The list from the releases (or what's here), then the player's release picked, or else the
		// last row (the oldest, so a later run can show changing to the newer one).
		h.RunUntil([&] { return notice.ChoiceCount() > 0 || frontend.NoticeText().find("BundleDir") != std::string::npos; }, 30000);
		h.RunUntil([] { return false; }, 500);
		h.Render();
		if (notice.ChoiceCount() > 0 && !notice.ButtonEnabled(0)) {
			Rect row = notice.ChoiceRect(notice.ChoiceCount() - 1);
			frontend.OnEvent({InputEvent::Type::MouseMove, row.x + 40, row.y + row.h / 2});
			frontend.OnEvent({InputEvent::Type::MouseDown, row.x + 40, row.y + row.h / 2});
			frontend.OnEvent({InputEvent::Type::MouseUp, row.x + 40, row.y + row.h / 2});
		}
		h.RunUntil([&] { return notice.ButtonEnabled(0); }, 30000);
		h.RunUntil([] { return false; }, 500);
		printf("[preview] sp: question %s, %d releases, OK %s:\n%s\n", frontend.NoticeOpen() ? "open" : "NOT open",
			notice.ChoiceCount(), notice.ButtonEnabled(0) ? "on" : "off", frontend.NoticeText().c_str());
		h.Snapshot("sp-2-question");
		frontend.OnEvent({InputEvent::Type::Wheel, 640, 600, -3});
		h.Snapshot("sp-2-question-scrolled");
		h.Key(InputEvent::Key::Enter); // OK
		std::string last;
		// Then who to play: the list from the database, the one played last picked. $GB_SP_PICK picks
		// another by its name, or "new" for New character.
		bool asked = h.RunUntil([&] {
			if (frontend.NoticeOpen() && frontend.NoticeText() != last) {
				last = frontend.NoticeText();
				printf("[preview] sp: dialog \"%s\" (screen %d)\n", last.c_str(), static_cast<int>(frontend.CurrentScreen()));
				if (last.find("Loading the world") != std::string::npos)
					h.Snapshot("sp-3-working");
			}
			return frontend.NoticeOpen() && last.rfind("Pick who to play", 0) == 0 && notice.ButtonEnabled(0);
		}, 300000);
		if (!asked) {
			printf("[preview] sp: the characters' question DIDN'T come\n");
			launcher->Stop();
			return 1;
		}
		h.Render();
		auto rows = [&] {
			for (int i = 0; i < notice.ChoiceCount(); ++i)
				printf("[preview] sp:   %s %s%s%s\n", i == notice.Selected() ? ">" : " ", notice.Choices()[i].label.c_str(),
					notice.Choices()[i].badge.empty() ? "" : "  [", notice.Choices()[i].badge.empty() ? "" : (notice.Choices()[i].badge + "]").c_str());
		};
		printf("[preview] sp: characters' question, %d rows:\n", notice.ChoiceCount());
		rows();
		h.Snapshot("sp-3b-characters");
		if (const char *pick = std::getenv("GB_SP_PICK")) {
			for (int i = 0; i < notice.ChoiceCount(); ++i) {
				const std::string &label = notice.Choices()[i].label;
				if (std::string(pick) == "new" ? label == "New character" : label.rfind(std::string(pick) + " ", 0) == 0) {
					Rect row = notice.ChoiceRect(i);
					frontend.OnEvent({InputEvent::Type::MouseMove, row.x + 40, row.y + row.h / 2});
					frontend.OnEvent({InputEvent::Type::MouseDown, row.x + 40, row.y + row.h / 2});
					frontend.OnEvent({InputEvent::Type::MouseUp, row.x + 40, row.y + row.h / 2});
				}
			}
			h.RunUntil([] { return false; }, 300);
			printf("[preview] sp: picked %s, Play %s:\n", pick, notice.ButtonEnabled(0) ? "on" : "off");
			rows();
		}
		h.Key(InputEvent::Key::Enter); // Play
		bool ok = h.RunUntil([&] {
			if (frontend.NoticeOpen() && frontend.NoticeText() != last) {
				last = frontend.NoticeText();
				printf("[preview] sp: dialog \"%s\" (screen %d)\n", last.c_str(), static_cast<int>(frontend.CurrentScreen()));
			}
			return frontend.CurrentScreen() == Screen::CharacterSelect;
		}, 120000);
		h.RunUntil([] { return false; }, 1500);
		printf("[preview] sp: %s, screen %d, %zu characters\n", ok ? "at character select" : "DIDN'T get to character select",
			static_cast<int>(frontend.CurrentScreen()), frontend.Characters().size());
		for (const auto &c : frontend.Characters())
			printf("[preview] sp:   %s\n", c.name.c_str());
		for (int i = 1; i <= 8; ++i)
			if (const SidlWindow::Control *button = frontend.CharacterSelectWindow().Find("Char" + std::to_string(i) + "_Button"))
				if (button->visible)
					printf("[preview] sp: slot %d shown: \"%s\"%s\n", i, button->text.c_str(), button->checked ? " (selected)" : "");
		h.Snapshot("sp-4-charselect");
		// $GB_SP_ADD: into the world, then /bot add that character (on an account of its own) and /bot list.
		if (const char *add = std::getenv("GB_SP_ADD"); add && ok && !frontend.Characters().empty()) {
			h.Key(InputEvent::Key::Enter); // Enter World
			bool in = h.RunUntil([&] {
				return frontend.CurrentScreen() == Screen::Zone && frontend.Zone().GetState() == ZoneSession::State::InZone;
			}, 120000);
			printf("[preview] sp: %s the zone\n", in ? "in" : "NOT in");
			h.RunUntil([] { return false; }, 3000);
			size_t seen = frontend.Chat().Lines().size();
			auto command = [&](const std::string &line, int wait_ms, const std::function<bool(const std::string &)> &done) {
				h.Key(InputEvent::Key::Enter);
				h.Type(line);
				h.Key(InputEvent::Key::Enter);
				h.RunUntil([&] {
					const auto &lines = frontend.Chat().Lines();
					for (size_t i = seen; i < lines.size(); ++i)
						if (done(lines[i].text))
							return true;
					return false;
				}, wait_ms);
				const auto &lines = frontend.Chat().Lines();
				for (; seen < lines.size(); ++seen)
					printf("[preview] sp: chat: %s\n", lines[seen].text.c_str());
			};
			const std::string name = std::string(add).substr(0, std::string(add).find(' ')); // "NAME [CLASS [RACE]]"
			command(std::string("/bot add ") + add, 90000, [&](const std::string &text) {
				return text.rfind(name, 0) == 0 && (text.find(" is in ") != std::string::npos || text.find("left") != std::string::npos);
			});
			command("/bot list", 2000, [](const std::string &) { return false; });
			command("/bot camp all", 40000, [&](const std::string &text) { return text.find("has left") != std::string::npos; });
		}
		launcher->Stop();
		return ok ? 0 : 1;
	}
#endif

	// The setup screen alone (no TAKP folder yet: no art at all), as the host shows it first.
	{
		SetupPanel panel;
		panel.Configure({}, "", false, "");
		panel.Layout(1280, 720, nullptr, text);
		std::vector<uint32_t> pixels(1280 * 720, 0);
		Canvas canvas(pixels.data(), 1280, 720, 1280);
		panel.Draw(canvas, text, 0);
		std::string path = std::string(argv[2]) + "/0-setup.png";
		printf("[preview] %s %s\n", WritePng(path, pixels, 1280, 720) ? "wrote" : "FAILED", path.c_str());
	}

	// The start screen: CONNECT off until there's a login server, SINGLE PLAYER off without a launcher
	// (the preview has none). The panel beside it, at the default 1920x1080 and at 1280x720.
	printf("[preview] start: CONNECT %s, SINGLE PLAYER %s\n", frontend.StartButtonEnabled(0) ? "on" : "off",
		frontend.StartButtonEnabled(1) ? "on" : "off");
	frontend.SetGameResolution(1920, 1080);
	h.Snapshot("1-start-1080");
	frontend.SetGameResolution(1280, 720);
	h.Snapshot("1-start");
	if (!frontend.StartButtonEnabled(0)) {
		// The login server typed into the panel turns CONNECT on.
		h.Render();
		Rect field = frontend.Setup().LoginField();
		int x = field.x + field.w / 2, y = field.y + field.h / 2;
		frontend.OnEvent({InputEvent::Type::MouseMove, x, y});
		frontend.OnEvent({InputEvent::Type::MouseDown, x, y});
		frontend.OnEvent({InputEvent::Type::MouseUp, x, y});
		h.Type("127.0.0.1:6000");
		h.Key(InputEvent::Key::Enter);
		printf("[preview] login server \"%s\": CONNECT %s\n", frontend.Setup().LoginServer().c_str(),
			frontend.StartButtonEnabled(0) ? "on" : "off");
		h.Snapshot("1b-start-login-set");
	}
	h.Click(400 + 114, 300 + 17); // CREDITS -> "not implemented" dialog
	h.Snapshot("2-dialog");
	h.Key(InputEvent::Key::Enter);
	h.Click(400 + 114, 0xd2 + 17); // CONNECT
	h.Snapshot("3-login");

	if (argc >= 6) {
		h.Type(argv[4]);
		h.Key(InputEvent::Key::Enter); // to the password field
		h.Type(argv[5]);
		h.Snapshot("4-login-filled");

		for (int attempt = 0; attempt < 2; ++attempt) {
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([&] { return frontend.CurrentScreen() == Screen::ServerSelect || frontend.DialogOpen(); });
			if (!frontend.DialogOpen())
				break;
			printf("[preview] dialog: %s\n", frontend.DialogText().c_str());
			h.Snapshot("5-login-error");
			h.Key(InputEvent::Key::Enter); // close; a new account needs a second try
		}

		if (frontend.CurrentScreen() != Screen::ServerSelect) {
			fprintf(stderr, "[preview] never reached server select\n");
			return 1;
		}
		h.RunUntil([] { return false; }, 2500); // the banner's text well into its slot
		h.Snapshot("6-server-select");

		h.Key(InputEvent::Key::Enter); // PLAY the selected server
		h.RunUntil([&] {
			return frontend.DialogOpen() || frontend.CurrentScreen() == Screen::Loading ||
			       frontend.CurrentScreen() == Screen::CharacterSelect;
		});
		// DoLogin's InitWorld: the loading screen with the global files' bar, then character select.
		if (frontend.CurrentScreen() == Screen::Loading) {
			uint64_t started = NowMs();
			h.RunUntil([&] { return frontend.Loading().Percent() >= 30 || frontend.CurrentScreen() != Screen::Loading; }, 60000);
			printf("[preview] startup loading: %d%% '%s'\n", frontend.Loading().Percent(), frontend.Loading().Text().c_str());
			h.Snapshot("6b-loading");
			h.RunUntil([&] { return frontend.DialogOpen() || frontend.CurrentScreen() != Screen::Loading; }, 120000);
			printf("[preview] startup loading took %llu ms\n", static_cast<unsigned long long>(NowMs() - started));
		}
		if (frontend.DialogOpen()) {
			printf("[preview] dialog: %s\n", frontend.DialogText().c_str());
			h.Snapshot("7-play-result");
			return 1;
		}
		h.frontend.OnEvent({InputEvent::Type::MouseMove, 400, 300});
		if (const CharacterSelectView *scene = frontend.CharacterScene())
			h.RunUntil([&] { return scene->Loaded(); }, 10000);
		h.RunUntil([] { return false; }, 300);
		h.Snapshot("7-character-select");
		for (const auto &c : frontend.Characters())
			if (!c.Empty())
				printf("[preview] character: %s level %u %s %s zone %u, holding %u and %u\n", c.name.c_str(), c.level, RaceName(c.race),
					ClassName(c.class_id), c.zone, c.equip[7], c.equip[8]);

		if (create) {
			// Character creation from the first empty slot: an Erudite wizard with a random name,
			// a snapshot of each screen, then submitted. The new character is deleted afterwards.
			const auto &slots = frontend.Characters();
			int empty = 0;
			while (empty < static_cast<int>(slots.size()) && !slots[empty].Empty())
				++empty;
			h.ClickId("Char" + std::to_string(empty + 1) + "_Button");
			if (frontend.CurrentScreen() != Screen::CharacterCreate) {
				printf("[preview] creation didn't open%s\n", frontend.DialogOpen() ? (": " + frontend.DialogText()).c_str() : "");
				return 1;
			}
			h.RunUntil([] { return false; }, 300);
			h.Snapshot("c0-random");
			if (create_luclin) {
				// Each race and gender in turn: what the model wears before any face is picked.
				for (int race = 0; race < 14; ++race)
					for (const char *gender : {"CC0_Male_Button", "CC0_Female_Button"}) {
						h.ClickId("CC0_Race" + std::to_string(race) + "_Button");
						h.ClickId(gender);
						h.RunUntil([] { return false; }, 50);
						render::CharacterAppearance a = frontend.Creation()->Appearance();
						printf("[preview] race %u gender %u: face %u hair %u/%u beard %u/%u eyes %u/%u\n", a.race, a.gender, a.face,
							a.hair_style, a.hair_color, a.beard, a.beard_color, a.eye_color1, a.eye_color2);
						if (race == 0 && gender[8] == 'M')
							h.Snapshot("c0-human-male");
					}
				h.ClickId("CC0_Race2_Button");   // Dwarf
				h.ClickId("CC0_Class13_Button"); // Warrior
				h.ClickId("CC0_Male_Button");
			}
			else {
				h.ClickId("CC0_Race3_Button");  // Erudite
				h.ClickId("CC0_Class14_Button"); // Wizard
				h.ClickId("CC0_Female_Button");
			}
			h.ClickId("CC0_Face_Button");
			h.RunUntil([] { return false; }, 200);
			h.Snapshot("c0-face");
			auto features = [&](const char *what) {
				render::CharacterAppearance a = frontend.Creation()->Appearance();
				printf("[preview] %-22s face %u hair %u/%u beard %u/%u eyes %u/%u\n", what, a.face, a.hair_style, a.hair_color,
					a.beard, a.beard_color, a.eye_color1, a.eye_color2);
			};
			{
				std::string rows;
				for (const char *row : {"Face", "Hair", "Hair_Color", "Eyes", "Beard", "Beard_Color", "Wode"}) {
					const auto *control = frontend.Creation()->Window().Find(std::string(row) + "_Up_Button");
					if (control && control->visible)
						rows += std::string(rows.empty() ? "" : ", ") + row;
				}
				printf("[preview] face picker rows: %s\n", rows.c_str());
			}
			features("picker opened");
			for (const char *button : {"Face_Up_Button", "Hair_Up_Button", "Hair_Up_Button", "Hair_Up_Button", "Hair_Up_Button",
					 "Hair_Color_Up_Button", "Hair_Color_Down_Button", "Eyes_Up_Button", "Eyes_Down_Button", "Beard_Up_Button",
					 "Beard_Up_Button", "Beard_Color_Up_Button", "Random_Button"})
				if (h.ClickId(button))
					features(button);
			h.ClickId("Face_Up_Button");
			features("Face_Up_Button");
			h.RunUntil([] { return false; }, 200);
			h.Snapshot("c0-face-picked");
			h.ClickId("Accept_Button");
			h.ClickId("CC0_Stat0_Up_Button");
			h.ClickId("CC0_Stat5_Button"); // the rest into intelligence, up to its maximum
			h.ClickId("CC0_Stat1_Button"); // and whatever's left into stamina
			std::string created;
			for (int attempt = 0; attempt < 3 && created.empty(); ++attempt) {
				h.ClickId("CC0_Get_Name_Button");
				h.RunUntil([] { return false; }, 200);
				h.Snapshot("c0-erudite-wizard");
				h.ClickId("CC_Next_Button");
				if (frontend.DialogOpen() || frontend.ConfirmationOpen()) {
					printf("[preview] dialog: %s\n",
						(frontend.DialogOpen() ? frontend.DialogText() : frontend.ConfirmationText()).c_str());
					return 1;
				}
				h.Snapshot("c1-deity");
				h.ClickId("CC1_Deity10_Button"); // Quellious
				h.ClickId("CC_Next_Button");
				h.Snapshot("c2-city");
				h.ClickId("CC_Next_Button");
				h.Snapshot("c3-welcome");
				std::string name = frontend.Creation()->Character().name;
				const StartPoint start = frontend.Creation()->Character().start;
				printf("[preview] creating %s, start zone %u at %.0f, %.0f, %.0f\n", name.c_str(), start.zone, start.y, start.x,
					start.z);
				NewCharacter sent = frontend.Creation()->Character();
				printf("[preview] sending face %u hair %u/%u beard %u/%u eyes %u/%u\n", sent.face, sent.hair_style, sent.hair_color,
					sent.beard, sent.beard_color, sent.eye_color1, sent.eye_color2);
				h.ClickId("CC_Next_Button");
				h.RunUntil([&] { return frontend.CurrentScreen() == Screen::CharacterSelect; }, 10000);
				if (frontend.CurrentScreen() == Screen::CharacterSelect)
					created = name;
				else {
					printf("[preview] dialog: %s\n",
						(frontend.DialogOpen() ? frontend.DialogText() : frontend.ConfirmationText()).c_str());
					if (!h.ClickId("OK_Button"))
						h.Key(InputEvent::Key::Enter);
				}
			}
			if (created.empty())
				return 1;
			h.RunUntil([] { return false; }, 300);
			h.Snapshot("c4-created");
			for (const auto &c : frontend.Characters())
				if (!c.Empty())
					printf("[preview] character: %s level %u %s %s zone %u face %u hair %u/%u beard %u/%u eyes %u/%u\n", c.name.c_str(),
						c.level, RaceName(c.race), ClassName(c.class_id), c.zone, c.face, c.hair_style, c.hair_color, c.beard,
						c.beard_color, c.eye_color1, c.eye_color2);
			// Clean up: delete it again.
			if (frontend.SelectedCharacter() >= 0 && frontend.Characters()[frontend.SelectedCharacter()].name == created) {
				h.ClickId("Delete_Button");
				printf("[preview] delete asks: %s (buttons %s)\n", frontend.ConfirmationText().c_str(),
					frontend.ButtonsEnabled() ? "on" : "off");
				h.ClickId("Yes_Button");
				h.RunUntil([&] {
					for (const auto &c : frontend.Characters())
						if (c.name == created)
							return false;
					return true;
				}, 5000);
				printf("[preview] deleted %s\n", created.c_str());
				h.RunUntil([] { return false; }, 100);
				printf("[preview] buttons after the dialog: %s\n", frontend.ButtonsEnabled() ? "on" : "off");
			}
			h.Key(InputEvent::Key::Escape);
			return 0;
		}

		if (explore) {
			// Explore mode: in, the chase camera, a walk forward, a click on another character,
			// then out with Escape.
			h.RunUntil([&] { return frontend.CharacterScene() && frontend.CharacterScene()->Loaded(); }, 20000);
			h.Snapshot("x0-select");
			const CharacterSelectView *view = frontend.CharacterScene();
			printf("[preview] doors: %zu\n", view->DoorCount());
			h.ClickId("Explore_Button");
			printf("[preview] exploring: %d\n", frontend.Exploring());
			{
				// CExploreModeWnd::Activate's CXWnd::Bottom: the hint box in the bottom left corner.
				int hx, hy;
				if (frontend.ControlCenter("EXW_ExploreModeWindow3", hx, hy))
					printf("[preview] hint box centered at %d, %d (screen %d high)\n", hx, hy, frontend.ScreenHeight());
			}
			h.Snapshot("x1-explore");
			auto frames = [&](int ms) {
				uint64_t end = NowMs() + static_cast<uint64_t>(ms);
				int w = frontend.ScreenWidth(), hh = frontend.ScreenHeight();
				std::vector<uint32_t> pixels(static_cast<size_t>(w) * hh);
				Canvas canvas(pixels.data(), w, hh, w);
				while (NowMs() < end) {
					frontend.Update(NowMs());
					frontend.Render(canvas, NowMs());
				}
			};
			h.Key(InputEvent::Key::F9);
			frames(300);
			h.Snapshot("x2-chase");
			for (const auto &tag : view->NameTags())
				printf("[preview] name tag: slot %d at %d, %d\n", tag.slot, tag.x, tag.y);
			int selected = frontend.SelectedCharacter();
			for (const auto &tag : view->NameTags())
				if (tag.slot >= 0) {
					// On the body, under the name.
					for (int dy = 20; dy <= 120 && frontend.SelectedCharacter() == selected; dy += 10)
						h.Click(tag.x, tag.y + dy);
					break;
				}
			printf("[preview] selected slot %d -> %d, exploring %d\n", selected, frontend.SelectedCharacter(), frontend.Exploring());
			frames(300);
			render::Vec3 before = view->Position();
			h.Key(InputEvent::Key::Up);
			frames(1500);
			h.KeyUp(InputEvent::Key::Up);
			frames(300);
			render::Vec3 after = view->Position();
			printf("[preview] walked from %.1f, %.1f, %.1f to %.1f, %.1f, %.1f\n", before.x, before.y, before.z, after.x,
				after.y, after.z);
			h.Snapshot("x3-walked");
			// The right button and then the left: a run while both are held, and no click as they let go.
			selected = frontend.SelectedCharacter();
			frontend.OnEvent({InputEvent::Type::RightDown, 640, 360});
			frames(300);
			render::Vec3 looked = view->Position();
			frontend.OnEvent({InputEvent::Type::MouseDown, 640, 360});
			frames(700);
			render::Vec3 ran = view->Position();
			frontend.OnEvent({InputEvent::Type::MouseUp, 640, 360});
			frames(300);
			render::Vec3 stopped = view->Position();
			frames(300);
			render::Vec3 still = view->Position();
			frontend.OnEvent({InputEvent::Type::RightUp, 640, 360});
			printf("[preview] mouse run: right %.1f, both %.1f, left let go %.1f, selected slot %d -> %d\n",
				render::Length(looked - after), render::Length(ran - looked), render::Length(still - stopped), selected,
				frontend.SelectedCharacter());
			h.Snapshot("x4-clicked");
			// The wheel: 4 notches out, then 30 in (back to first person).
			frontend.OnEvent({InputEvent::Type::Wheel, 400, 300, -4});
			frames(100);
			h.Snapshot("x4-zoomed-out");
			printf("[preview] wheel out 4: first person %d\n", view->FirstPerson());
			frontend.OnEvent({InputEvent::Type::Wheel, 400, 300, 30});
			frames(100);
			printf("[preview] wheel in 30: first person %d\n", view->FirstPerson());
			// Every bound key goes through ExecuteCmd (ProcessMovementKeys): Autorun (Num Lock) on,
			// Look up (Page Up) held past the old 60 degrees, Center view (keypad 5), F9 to the chase
			// camera and Zoom out (keypad 1) held, then Autorun off.
			auto scan = [&](int code, bool down) {
				InputEvent event;
				event.type = down ? InputEvent::Type::Key : InputEvent::Type::KeyUp;
				event.scan = code;
				frontend.OnEvent(event);
			};
			before = view->Position();
			scan(0x45, true), scan(0x45, false);
			frames(1000);
			after = view->Position();
			printf("[preview] autorun: moved %.1f\n", render::Length(after - before));
			scan(0x49, true);
			frames(1500);
			printf("[preview] look up held: pitch %.1f\n", view->ExplorePitch());
			scan(0x49, false);
			scan(0x4c, true), scan(0x4c, false);
			printf("[preview] center view: pitch %.1f\n", view->ExplorePitch());
			h.Key(InputEvent::Key::F9);
			frames(100);
			float near = view->ExploreDistance();
			scan(0x4f, true);
			frames(500);
			scan(0x4f, false);
			printf("[preview] zoom out held: first person %d, distance %.1f -> %.1f\n", view->FirstPerson(), near,
				view->ExploreDistance());
			scan(0x45, true), scan(0x45, false);
			before = view->Position();
			frames(500);
			printf("[preview] autorun off: moved %.1f\n", render::Length(view->Position() - before));
			h.Key(InputEvent::Key::Escape);
			printf("[preview] after Escape exploring: %d\n", frontend.Exploring());
			frames(300);
			h.Snapshot("x5-left");
			h.Key(InputEvent::Key::Escape);
			return 0;
		}

		if (stop_at_charselect) {
			h.RunUntil([] { return false; }, 2000);
			h.Snapshot("7-character-select-turned");
			// Down to the next character, with what it holds (its emitters: a torch's flame).
			h.Key(InputEvent::Key::Down);
			h.RunUntil([] { return false; }, 2000);
			h.Snapshot("7-character-select-next");
			if (const CharacterSelectView *scene = frontend.CharacterScene(); scene && scene->Model())
				printf("[preview] next character: %s, %zu emitters, holding %u and %u\n", scene->Model()->Code().c_str(),
					scene->Model()->Emitters().size(), scene->Shown() ? scene->Shown()->equip[7] : 0, scene->Shown() ? scene->Shown()->equip[8] : 0);
			if (const CharSelectAnimWindow *anims = frontend.AnimationsWindow()) {
				// The Animations window: the second row double clicked plays it; then Play on the
				// third, and All + emotes.
				const SidlWindow &window = anims->Window();
				const SidlWindow::Control *list = window.Find("AnimList");
				const SidlWindow::Control *play = window.Find("PlayButton");
				const SidlWindow::Control *all = window.Find("AllButton");
				if (list && play && all) {
					printf("[preview] animations window: %zu animations\n", list->rows.size());
					Rect content = window.ContentRect(*list);
					int font = SidlFontHeight(list->def->font);
					int y = content.y + font + 4 + (font + 2) + (font + 2) / 2;
					Rect area = frontend.ScreenArea();
					frontend.OnEvent({InputEvent::Type::MouseMove, area.x + content.x + 20, area.y + y});
					frontend.OnEvent({InputEvent::Type::MouseDown, area.x + content.x + 20, area.y + y});
					frontend.OnEvent({InputEvent::Type::MouseUp, area.x + content.x + 20, area.y + y});
					frontend.OnEvent({InputEvent::Type::DoubleClick, area.x + content.x + 20, area.y + y});
					frontend.OnEvent({InputEvent::Type::MouseUp, area.x + content.x + 20, area.y + y});
					// The scene takes the request as it next draws.
					h.RunUntil([] { return false; }, 300);
					h.Snapshot("7-character-select-animation");
					printf("[preview] double clicked %s: playing %s\n", render::AnimationCode(anims->Selected()),
						render::AnimationCode(frontend.CharacterScene()->Animation()));
					// Play on the next row down.
					y += font + 2;
					h.Click(content.x + 20, y);
					h.Click(play->rect.x + play->rect.w / 2, play->rect.y + play->rect.h / 2);
					h.Snapshot("7-character-select-play");
					printf("[preview] Play %s: playing %s\n", render::AnimationCode(anims->Selected()),
						render::AnimationCode(frontend.CharacterScene()->Animation()));
					h.Click(all->rect.x + all->rect.w / 2, all->rect.y + all->rect.h / 2);
					printf("[preview] All + emotes: %d (CharSelectEmotes %d)\n", anims->AllAnimations(), frontend.CharSelectEmotes());
				}
			}
			h.Key(InputEvent::Key::Escape); // Quit back to the start screen
			return 0;
		}
		// skills: the account's rogue (Replayrogue), picked with Down; train and guild: its warrior
		// (Replaytest).
		for (int i = 0; (skills_test || train_test || guild_test || aa_test || verify_test) && i < 10; ++i) {
			int sel = frontend.SelectedCharacter();
			std::string wanted = verify_test ? (verify_char ? verify_char : "Replaytest")
			                     : train_test || guild_test || aa_test ? "Replaytest" : "Replayrogue";
			if (sel >= 0 && sel < static_cast<int>(frontend.Characters().size()) && frontend.Characters()[sel].name == wanted)
				break;
			h.Key(InputEvent::Key::Down);
			h.RunUntil([] { return false; }, 300);
		}
		if (std::getenv("GB_SINGLE_PLAYER"))
			frontend.SinglePlayerForTests(); // the login's over, the zone's windows not made yet
		if (frontend.SelectedCharacter() >= 0) {
			h.Key(InputEvent::Key::Enter); // Enter World
			h.RunUntil([&] {
				return frontend.DialogOpen() || frontend.Zone().GetState() == ZoneSession::State::InZone;
			});
			if (frontend.DialogOpen()) {
				printf("[preview] dialog: %s\n", frontend.DialogText().c_str());
				h.Snapshot("8-enter-world");
				return 1;
			}
			// The zone's bar, the global files in since server select: the zone's own steps only.
			std::vector<std::string> bar;
			h.RunUntil([&] {
				std::string step = std::to_string(frontend.Loading().Percent()) + "% " + frontend.Loading().Text();
				if (frontend.ZoneLoadingShown() && (bar.empty() || bar.back() != step))
					bar.push_back(step);
				return frontend.ZoneScene() && frontend.ZoneScene()->Loaded();
			}, 15000);
			for (const std::string &step : bar)
				printf("[preview] zone loading: %s\n", step.c_str());
			h.RunUntil([] { return false; }, 1500); // let spawn updates and messages arrive
			h.Snapshot("8-zone");
			if (const ZoneView *view = frontend.ZoneScene()) {
				printf("[preview] zone view: %s %s, %zu triangles drawn\n", view->ZoneName().c_str(),
					view->Error().empty() ? "loaded" : view->Error().c_str(), view->TrianglesDrawn());
				if (view->Model())
					printf("[preview] our model %s, feet at %.2f, %.2f, %.2f (WLD)\n", view->Model()->Code().c_str(),
						view->Feet().x, view->Feet().y, view->Feet().z);
			}
			if (shop)
				return ShopTest(frontend, h);
			if (train_test)
				return TrainTest(frontend, h);
			if (ground)
				return GroundTest(frontend, h);
			if (commands)
				return CommandsTest(frontend, h);
			if (reports_test)
				return ReportsTest(frontend, h);
			if (passage)
				return PassageTest(frontend, h);
			if (group_test)
				return GroupTest(frontend, h);
			if (duel_test)
				return DuelTest(frontend, h);
			if (bazaar_test)
				return BazaarTest(frontend, h);
			if (raid_test)
				return RaidTest(frontend, h);
			if (aa_test)
				return AATest(frontend, h);
			if (guild_test)
				return GuildTest(frontend, h);
			if (skills_test)
				return SkillsTest(frontend, h);
			if (const char *bot = std::getenv("GB_BOT")) {
				std::vector<std::string> parts(1);
				for (const char *c = bot; *c; ++c)
					if (*c == ':')
						parts.emplace_back();
					else
						parts.back() += *c;
				BotAccount account;
				if (parts.size() >= 3) {
					account.user = parts[0], account.password = parts[1], account.character = parts[2];
					account.login_port = config.login_port;
					account.world_port = config.world_port;
					if (parts.size() > 3) { // as /bot add takes them: "druid", "warrior dwarf"
						NewBot made;
						std::mt19937 random{std::random_device{}()};
						if (std::string why = ParseNewBot(parts[3], CreationRules(), random, made); !why.empty())
							printf("[preview] bot: %s\n", why.c_str());
						account.create_class = made.class_id;
						account.create_race = made.race;
						account.create_gender = made.gender;
						account.create_face = made.face;
					}
				}
				if (std::string why = bots.Add(account); !why.empty())
					printf("[preview] bot: %s\n", why.c_str());
			}
			if (verify_test)
			{
				int result = VerifyTest(frontend, h, verify_steps ? verify_steps : "");
				// The bots camp when we do, but one that was zoning starts late: left behind, it's linkdead.
				auto list = bots.Hooks().list;
				auto gone = [&] {
					for (const std::string &line : list())
						if (line.size() < 9 || line.compare(line.size() - 9, 9, ": offline") != 0)
							return false;
					return true;
				};
				if (!h.RunUntil(gone, 45000))
					printf("[preview] a bot is still in\n");
				return result;
			}
			h.Key(InputEvent::Key::F9);
			h.Snapshot("8-zone-first-person");
			h.Key(InputEvent::Key::F9);
			// Right-drag: turn around about a third of a turn.
			frontend.OnEvent({InputEvent::Type::RightDown, 600, 300});
			frontend.OnEvent({InputEvent::Type::MouseMove, 320, 300});
			frontend.OnEvent({InputEvent::Type::RightUp, 320, 300});
			h.Snapshot("8-zone-turned");

			// Run forward for 3 seconds, turn right for one, jump, then stop.
			auto loc = [&](const char *when) {
				const ZoneProfile &me = frontend.Zone().Profile();
				printf("[preview] %s: loc %.1f, %.1f, %.1f heading %.0f\n", when, me.y, me.x, me.z, me.heading);
			};
			loc("before moving");
			h.Key(InputEvent::Key::Up);
			h.RunUntil([] { return false; }, 3000);
			loc("after 3 s forward");
			h.Snapshot("8-zone-running");
			h.Key(InputEvent::Key::Right);
			h.RunUntil([] { return false; }, 1000);
			h.KeyUp(InputEvent::Key::Right);
			h.Key(InputEvent::Key::Space);
			h.RunUntil([] { return false; }, 150);
			h.Snapshot("8-zone-jump");
			h.RunUntil([] { return false; }, 1000);
			h.KeyUp(InputEvent::Key::Up);
			h.RunUntil([] { return false; }, 1500);
			h.RunUntil([] { return false; }, 1200); // the next periodic update reaches the server
			loc("stopped");
			h.Snapshot("8-zone-moved");

			h.Key(InputEvent::Key::Enter); // open the chat line
			h.Type("hello from the GUI");
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([] { return false; }, 1500);
			h.Snapshot("9-zone-chat");

			// /target asks the zone, which answers with the target it set.
			h.Key(InputEvent::Key::Enter);
			h.Type("/target guard");
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([&] { return frontend.Target() != 0; }, 3000);
			printf("[preview] target %u; our hp %d (+%d worn) of %d\n", frontend.Target(), frontend.Zone().BaseHp(),
				GameValues::WornHp(frontend.Zone().Items()), frontend.Zone().MaxHp());
			h.RunUntil([] { return false; }, 500);
			h.Snapshot("9b-zone-target");

			// /consider the guard (the zone answers), /time, /played, /motd, /afk and /anonymous
			// on and off, /assist the guard (who has no target: nothing changes), /particledensity's
			// words, numbers and refusal, /inspect, /rtarget with no tells yet, and two of the
			// commands that do nothing.
			for (const char *line : {"/consider", "/time", "/played", "/motd", "/afk", "/afk", "/anonymous", "/anonymous",
				     "/assist", "/particledensity", "/particledensity med", "/particledensity 1", "/particledensity high",
				     "/inspect", "/inspect off", "/inspect on", "/rtarget", "/reverb", "/alias x y"}) {
				h.Key(InputEvent::Key::Enter);
				h.Type(line);
				h.Key(InputEvent::Key::Enter);
				h.RunUntil([] { return false; }, 400);
			}
			h.RunUntil([] { return false; }, 1000);
			printf("[preview] target after /assist: %u\n", frontend.Target());
			h.Snapshot("9c-zone-commands");

			h.Key(InputEvent::Key::Enter); // camp
			h.Type("/camp");
			h.Key(InputEvent::Key::Enter);
			h.RunUntil([&] { return frontend.DialogOpen(); }, 45000);
			printf("[preview] dialog: %s\n", frontend.DialogText().c_str());
			for (const auto &line : frontend.Chat().Lines())
				printf("[preview] chat %06x %s\n", line.rgb, line.text.c_str());
			h.Snapshot("10-camped");
		}
		else {
			h.Click(2 + 4 + 40, 20 + 4 + 105 + 16); // Char1_Button: an empty slot
			printf("[preview] dialog: %s\n", frontend.DialogText().c_str());
			h.Snapshot("8-empty-slot");
			h.Key(InputEvent::Key::Enter);
			h.Key(InputEvent::Key::Escape); // Quit back to the start screen
			printf("[preview] after Esc: screen %d\n", static_cast<int>(frontend.CurrentScreen()));
		}
	}

	for (const auto &name : art.Missing())
		printf("[preview] missing art: %s\n", name.c_str());
	if (const SidlTextures *textures = frontend.UiTextures())
		for (const auto &name : textures->Missing())
			printf("[preview] missing UI texture: %s\n", name.c_str());
	return 0;
}
