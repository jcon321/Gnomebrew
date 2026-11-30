#pragma once

// SINGLE PLAYER's messages (ours): its plan with OK and CANCEL, how it's going with CANCEL, and why
// it failed with OK. In the setup panel's style and type, sized to its text and centered on the
// window, over the screen darkened by half. eqmain's dialog (dialogmedium.bmp) holds far less text,
// and in smaller type. While it's open it takes all the input.

#include "panel_style.h"
#include "widgets.h"

#include <functional>
#include <string>
#include <vector>

class NoticePanel
{
public:
	// buttons: their labels, left to right; on_button(index) after the panel closes (it may open again).
	void Open(const std::string &title, const std::string &text, std::vector<std::string> buttons,
		std::function<void(int)> on_button);
	void SetText(const std::string &text) { m_text = text; }
	void Close();
	bool IsOpen() const { return m_open; }
	const std::string &Text() const { return m_text; }

	// Lays it out for the window and draws it (window pixels).
	void Draw(Canvas &canvas, TextRenderer &text);
	// Window pixels. Enter is the first button (unless it's Cancel), Escape the last.
	void OnEvent(const InputEvent &event);

private:
	struct Button
	{
		std::string label;
		Rect rect;
		bool hover = false, pressed = false;
	};
	void Press(int index);

	bool m_open = false;
	std::string m_title, m_text;
	std::vector<Button> m_buttons;
	std::function<void(int)> m_on_button;
	Rect m_rect;
};
