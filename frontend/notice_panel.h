#pragma once

// SINGLE PLAYER's messages (ours): the question (the server releases to pick from, and everything
// starting the picked one does, with OK and Cancel), how it's going (Cancel), and why it failed
// (OK). In the setup panel's style and type, centered on the window over the screen darkened by
// half, as tall as its text up to the window; past that the text scrolls (the wheel). eqmain's
// dialog (dialogmedium.bmp) holds far less, in smaller type. While it's open it takes all the input.

#include "panel_style.h"
#include "widgets.h"

#include <functional>
#include <string>
#include <vector>

class NoticePanel
{
public:
	struct Choice
	{
		std::string label; // left
		std::string badge; // right, in green
	};

	// buttons: their labels, left to right; on_button(index) after the panel closes (it may open again).
	void Open(const std::string &title, const std::string &text, std::vector<std::string> buttons,
		std::function<void(int)> on_button);
	// The text again; from the top when `from_top`, else where it was scrolled to.
	void SetText(const std::string &text, bool from_top = false);
	// A list to pick from, above the text: its heading, the rows, the one picked (-1: none), and a
	// note under it. A click on a row calls on_choose(row); the panel stays open.
	void SetChoices(const std::string &heading, std::vector<Choice> choices, int selected, const std::string &note);
	std::function<void(int)> on_choose;
	void EnableButton(int index, bool enabled);
	void Close();
	bool IsOpen() const { return m_open; }
	const std::string &Text() const { return m_text; }
	int ChoiceCount() const { return static_cast<int>(m_choices.size()); }
	const std::vector<Choice> &Choices() const { return m_choices; }
	int Selected() const { return m_selected; }
	Rect ChoiceRect(int index) const; // last drawn, window pixels (the preview tool clicks it)
	bool ButtonEnabled(int index) const;

	// Lays it out for the window and draws it (window pixels).
	void Draw(Canvas &canvas, TextRenderer &text);
	// Window pixels. Enter is the first button (unless it's off, or Cancel), Escape the last.
	void OnEvent(const InputEvent &event);

private:
	struct Button
	{
		std::string label;
		Rect rect;
		bool hover = false, pressed = false, enabled = true;
	};
	void Press(int index);

	bool m_open = false;
	std::string m_title, m_text;
	std::vector<Button> m_buttons;
	std::function<void(int)> m_on_button;
	Rect m_rect;

	std::string m_choice_heading, m_note;
	std::vector<Choice> m_choices;
	std::vector<Rect> m_choice_rects;
	int m_selected = -1, m_hover_choice = -1;
	int m_choice_top = 0; // the first row shown, when there are more than fit
	Rect m_list_area;

	Rect m_text_area;
	int m_scroll = 0, m_max_scroll = 0, m_line_step = 1;
};
