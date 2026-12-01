#pragma once

// Gnomebrew's setup panel (ours, not eqmain's): the two things the start screen needs before its
// buttons work, in the black beside the 640x480 art. The TAKP install folder (required: the art,
// the strings and the zones all come from it, so without it there's no start screen at all and the
// panel is all there is) and the login server CONNECT logs in to ([Login] Server). Drawn with
// plain fills and the TrueType text, no EQ art, so it works before the folder's known. Everything
// is in window pixels.

#include "canvas.h"
#include "panel_style.h"
#include "text.h"
#include "widgets.h"

#include <cstdint>
#include <functional>
#include <string>

class SetupPanel
{
public:
	struct Hooks
	{
		// A folder picked in the host's own dialog (empty: cancelled), starting at `current`.
		std::function<std::string(const std::string &current)> pick_folder;
		// Kept in Gnomebrew.ini.
		std::function<void(const std::string &)> save_eq_dir;
		std::function<void(const std::string &)> save_login_server;
	};

	void Configure(Hooks hooks, const std::string &eq_dir, bool eq_dir_fixed, const std::string &login_server);

	// The panel goes in the window's black left of `art` (the 640x480 screen), or over the art's
	// top left corner when there isn't room; centered in the window when there's no art. Its size
	// follows its text (PanelStyle's sizes), so it's laid out again each frame before it's drawn.
	void Layout(int window_w, int window_h, const Rect *art, TextRenderer &text);
	void Draw(Canvas &canvas, TextRenderer &text, uint64_t now_ms) const;
	// True when the panel took the event (a click on it, or a key while its field has the keyboard).
	bool OnEvent(const InputEvent &event);
	bool HasKeyboard() const { return m_login.focused; }
	Rect Area() const { return m_rect; }
	Rect LoginField() const { return m_login.rect; } // for the preview tool's clicks

	// The folder as it stands, and whether it holds the TAKP client (eqfeart1.pak and eqtext.txt).
	const std::string &EqDir() const { return m_eq_dir; }
	bool EqDirReady() const { return m_eq_ok; }
	// The login server as saved: host:port (empty: not set, CONNECT stays off).
	const std::string &LoginServer() const { return m_login_saved; }

	// Called when a folder that holds the client is picked (the host loads it, or restarts to).
	std::function<void(const std::string &)> on_eq_dir;
	// Called when the login server is saved (empty when it's cleared).
	std::function<void(const std::string &)> on_login_server;

	// What's wrong with `dir` as the TAKP folder (empty: nothing).
	static std::string CheckEqDir(const std::string &dir);
	// host or host:port, tidied (a missing port is 6000); empty if it isn't one.
	static std::string NormalizeLoginServer(const std::string &value);

private:
	struct Box
	{
		Rect rect;
		bool hover = false, pressed = false;
	};
	void SetEqDir(const std::string &dir);
	void CommitLogin();
	bool Click(Box &box, const InputEvent &event);

	Hooks m_hooks;
	Rect m_rect;
	std::string m_eq_dir;
	bool m_eq_ok = false;
	bool m_eq_fixed = false; // --eqdir gave it: shown, not changed
	std::string m_eq_status;
	Box m_browse;
	Rect m_eq_box;
	struct Field
	{
		Rect rect;
		std::string text;
		bool focused = false;
	} m_login;
	std::string m_login_saved;
	std::string m_login_status;
	// Layout's: the wrapped lines and where things go (y from the panel's top).
	std::vector<PanelStyle::Line> m_eq_lines, m_hint_lines;
	bool m_hint_bad = false;
	int m_title_y = 0, m_eq_heading_y = 0, m_eq_status_y = 0, m_login_heading_y = 0, m_hint_y = 0, m_footer_y = 0;
};
