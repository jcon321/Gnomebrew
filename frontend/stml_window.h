#pragma once

// CStmlWnd::HandleStmlAction (@00588410), a click on a link in an STMLbox:
//   0, a page (FILE:///): CStmlWnd_LoadPage (@005889b0) into the box, or with TARGET="_BLANK" into a
//      window of its own, a CStmlWnd 200 square at (100, 100) with the page's <TITLE> on its title bar;
//   5, a SOVREPORT: HandleStmlPageRequest (@00588640): a report page nothing in the client makes
//      (processSTMLPageReference @005abac0 always comes back empty), so the box, or the new window,
//      is left empty;
//   6, a WNDNOTIFY: HandleStmlCommandWithId (@005887f0) tells the box's window (its WndNotification,
//      with the number and the text); only the chat's, whose item links those are, does anything;
//   anything else: nothing.

#include <string>

class SidlDefinitions;
class WindowManager;

class StmlWindows
{
public:
	static constexpr const char *Screen = "StmlWnd"; // then StmlWnd2 and on, one for each at once

	static void AddDefinitions(SidlDefinitions &defs);
	void Attach(WindowManager &windows, const std::string &eq_dir);
	// A click on `control`: true when it was one of an STMLbox's links. The help window's own pages
	// are its to load (HelpWindow::Click).
	bool Click(const std::string &window, const std::string &control);
	static bool Is(const std::string &window) { return window.rfind(Screen, 0) == 0; }

private:
	void Open(const std::string &stml);
	WindowManager *m_windows = nullptr;
	std::string m_eq_dir;
};

// LoadPage's read of a page: `file` in the EQ folder, its UTF-8 mark off. False when there's none.
bool ReadStmlPage(const std::string &eq_dir, const std::string &file, std::string &stml);
