#pragma once

// eqgame's time left window, CTimeLeftWnd (@00437c5b on): a label of its own (no SIDL) over the
// 640x480 at the top left, on Z layer 999, counting a session's time down.
//   - CDisplay::InitGameUI makes it, and Activates it, only when DAT_00807dcc is above 0: the last
//     dword (+0x9b4) of the 0x9b8-byte block eqgame hands eqmain.dll's new_dll_main (0x807418).
//     TAKP's eqmain.dll never writes it (nothing in it stores at +0x9b4), and eqgame zeroes it at
//     startup (WinMain's memset of 0x5eac0 from __HWnd) and only reads it, so in TAKP's client it's
//     never made; EQMacEmu's login packets carry no such time either. Ours hands over 0 the same
//     (FrontEndConfig::session_seconds).
//   - The constructor: it ends `seconds` * 1000 after GameTimeMs; its font CXWndManager's seventh
//     (font 6) when there are seven, else its first.
//   - OnProcessFrame (@00437e49), while active (+0x114), every 500 ms: "%d:%02d:%02d" of the hours,
//     minutes and seconds left (0 once it's past), green (0xff00ff00); yellow (0xffffff00) under 30
//     minutes, red (0xffff0000) under 1.
//   - Draw (@00437dad): the text right-aligned at the top of its 640x480 (its client right less the
//     text's width).
//   - Deactivate (@00437d9c) hides it; nothing calls it.

#include <cstdint>
#include <string>

class Canvas;
class TextRenderer;

class TimeLeftWindow
{
public:
	void Make(int seconds, uint64_t now_ms); // the constructor and Activate
	bool Made() const { return m_made; }
	bool Active() const { return m_active; }
	void Frame(uint64_t now_ms); // OnProcessFrame
	void Draw(Canvas &canvas, TextRenderer &text) const;
	const std::string &Text() const { return m_text; }
	uint32_t Color() const { return m_color; }

private:
	bool m_made = false, m_active = false; // +0x114
	uint64_t m_shown_ms = 0;                // last updated (+0x60)
	uint64_t m_end_ms = 0;                  // +0x50
	std::string m_text;
	uint32_t m_color = 0;
};
