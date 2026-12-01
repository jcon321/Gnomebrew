#include "notice_panel.h"

#include <algorithm>

using namespace PanelStyle;

namespace
{
	constexpr int RowH = 34;
	constexpr int MaxRows = 5; // rows shown; the list scrolls past that
}

void NoticePanel::Open(const std::string &title, const std::string &text, std::vector<std::string> buttons,
	std::function<void(int)> on_button)
{
	m_open = true;
	m_title = title;
	m_text = text;
	m_scroll = 0;
	m_buttons.clear();
	for (auto &label : buttons)
		m_buttons.push_back({std::move(label), {}, false, false, true});
	m_on_button = std::move(on_button);
	m_choices.clear();
	m_choice_rects.clear();
	m_choice_heading.clear();
	m_note.clear();
	m_selected = m_hover_choice = -1;
	m_choice_top = 0;
	on_choose = nullptr;
}

void NoticePanel::SetText(const std::string &text, bool from_top)
{
	m_text = text;
	if (from_top)
		m_scroll = 0;
}

void NoticePanel::SetChoices(const std::string &heading, std::vector<Choice> choices, int selected, const std::string &note)
{
	m_choice_heading = heading;
	m_choices = std::move(choices);
	m_selected = selected;
	m_note = note;
	// The picked row stays in sight.
	if (m_selected >= 0) {
		if (m_selected < m_choice_top)
			m_choice_top = m_selected;
		if (m_selected >= m_choice_top + MaxRows)
			m_choice_top = m_selected - MaxRows + 1;
	}
	m_choice_top = std::clamp(m_choice_top, 0, std::max(0, static_cast<int>(m_choices.size()) - MaxRows));
}

void NoticePanel::EnableButton(int index, bool enabled)
{
	if (index >= 0 && index < static_cast<int>(m_buttons.size()))
		m_buttons[index].enabled = enabled;
}

bool NoticePanel::ButtonEnabled(int index) const
{
	return index >= 0 && index < static_cast<int>(m_buttons.size()) && m_buttons[index].enabled;
}

Rect NoticePanel::ChoiceRect(int index) const
{
	int row = index - m_choice_top;
	return row >= 0 && row < static_cast<int>(m_choice_rects.size()) ? m_choice_rects[row] : Rect{};
}

void NoticePanel::Close()
{
	m_open = false;
	m_on_button = nullptr;
	on_choose = nullptr;
}

void NoticePanel::Press(int index)
{
	auto on_button = std::move(m_on_button);
	Close();
	if (on_button)
		on_button(index);
}

void NoticePanel::Draw(Canvas &canvas, TextRenderer &text)
{
	if (!m_open)
		return;
	const int window_w = canvas.Width(), window_h = canvas.Height();
	const int w = std::min(window_w - 40, 940);
	const int inner = w - 2 * Pad - 8;
	const int text_width = inner - 14; // room for the scroll bar
	std::vector<Line> lines = Wrap(text, m_text, Body, text_width);
	std::vector<Line> note = Wrap(text, m_note, Small, inner);
	const int title = LineHeight(text, Title), body = LineHeight(text, Body), small = LineHeight(text, Small);
	m_line_step = body;

	// Top to bottom: the title, the list (its heading, rows, note), the text, the buttons.
	const bool list = !m_choice_heading.empty();
	const int rows = std::min(static_cast<int>(m_choices.size()), MaxRows);
	int list_h = list ? body + 4 + rows * RowH + (note.empty() ? 0 : 6 + static_cast<int>(note.size()) * small) + 16 : 0;
	int text_h = static_cast<int>(lines.size()) * body;
	int chrome = Pad + title + 14 + list_h + 20 + BoxH + Pad;
	int h = std::min(chrome + text_h, window_h - 20);
	int shown_text_h = std::max(body * 3, h - chrome);
	h = chrome + shown_text_h;
	m_rect = {(window_w - w) / 2, std::max(10, (window_h - h) / 2), w, h};

	canvas.Fill(m_rect, Background);
	canvas.Frame(m_rect, Border);
	const int left = m_rect.x + Pad + 4;
	int y = m_rect.y + Pad;
	text.Draw(canvas, left, y, m_title, Title, Gold);
	y += title + 14;

	m_choice_rects.clear();
	if (list) {
		text.Draw(canvas, left, y, m_choice_heading, Body, Gold);
		y += body + 4;
		m_list_area = {left, y, inner, rows * RowH};
		for (int row = 0; row < rows; ++row) {
			int index = m_choice_top + row;
			const Choice &choice = m_choices[index];
			Rect r{left, y, inner, RowH - 2};
			m_choice_rects.push_back(r);
			bool picked = index == m_selected;
			canvas.Fill(r, picked ? ButtonFill : index == m_hover_choice ? 0x221e16 : BoxFill);
			canvas.Frame(r, picked ? BoxFocus : BoxBorder);
			// A round-ish mark: filled when it's the one picked.
			Rect mark{r.x + 10, r.y + (r.h - 14) / 2, 14, 14};
			canvas.Frame(mark, picked ? Gold : Dim);
			if (picked)
				canvas.Fill({mark.x + 3, mark.y + 3, 8, 8}, Gold);
			int text_y = r.y + (r.h - text.Measure("Ag", Body).h) / 2;
			text.Draw(canvas, r.x + 34, text_y, choice.label, Body, Light);
			if (!choice.badge.empty()) {
				TextSize size = text.Measure(choice.badge, Small);
				text.Draw(canvas, r.x + r.w - 12 - size.w, r.y + (r.h - size.h) / 2, choice.badge, Small, Good);
			}
			y += RowH;
		}
		if (static_cast<int>(m_choices.size()) > rows) {
			std::string more = "(" + std::to_string(m_choices.size() - rows) + " more: scroll the list)";
			TextSize size = text.Measure(more, Small);
			text.Draw(canvas, left + inner - size.w, m_list_area.y - body - 2, more, Small, Dim);
		}
		if (!note.empty())
			y = DrawLines(canvas, text, note, left, y + 6, Small, Dim);
		y += 8;
		canvas.Fill({left, y, inner, 1}, BoxBorder);
		y += 8;
	}

	// The text, scrolled.
	m_text_area = {left, y, inner, shown_text_h};
	m_max_scroll = std::max(0, text_h - shown_text_h);
	m_scroll = std::clamp(m_scroll, 0, m_max_scroll);
	canvas.SetClip(m_text_area);
	DrawLines(canvas, text, lines, left, y - m_scroll, Body, Light);
	canvas.ResetClip();
	if (m_max_scroll > 0) {
		// The scroll bar, and a hint while there's more below.
		Rect track{left + inner - 6, y, 6, shown_text_h};
		canvas.Fill(track, BoxFill);
		int thumb_h = std::max(24, shown_text_h * shown_text_h / text_h);
		int thumb_y = y + (shown_text_h - thumb_h) * m_scroll / m_max_scroll;
		canvas.Fill({track.x, thumb_y, track.w, thumb_h}, Border);
	}

	// The buttons at the bottom right, the last rightmost; the scroll hint at the left.
	int by = m_rect.y + m_rect.h - Pad - BoxH;
	if (m_scroll < m_max_scroll)
		text.Draw(canvas, left, by + (BoxH - text.Measure("Ag", Small).h) / 2, "More below: scroll with the mouse wheel.", Small, Dim);
	int x = m_rect.x + m_rect.w - Pad - 4;
	for (auto it = m_buttons.rbegin(); it != m_buttons.rend(); ++it) {
		x -= ButtonW;
		it->rect = {x, by, ButtonW, BoxH};
		if (it->enabled)
			DrawButton(canvas, text, it->rect, it->label, it->hover, it->pressed);
		else {
			canvas.Fill(it->rect, BoxFill);
			canvas.Frame(it->rect, BoxBorder);
			TextSize size = text.Measure(it->label, Body);
			text.Draw(canvas, it->rect.x + (it->rect.w - size.w) / 2, it->rect.y + (it->rect.h - size.h) / 2, it->label, Body, 0x5a564e);
		}
		x -= 12;
	}
}

void NoticePanel::OnEvent(const InputEvent &event)
{
	if (!m_open)
		return;
	if (event.type == InputEvent::Type::Key) {
		// Enter is the first button, but never Cancel (a setup at work isn't stopped by a stray Enter).
		if (event.key == InputEvent::Key::Enter && !m_buttons.empty() && m_buttons[0].enabled && m_buttons[0].label != "Cancel")
			Press(0);
		else if (event.key == InputEvent::Key::Escape && !m_buttons.empty())
			Press(static_cast<int>(m_buttons.size()) - 1);
		else if (event.key == InputEvent::Key::PageDown || event.key == InputEvent::Key::Down)
			m_scroll = std::min(m_max_scroll, m_scroll + (event.key == InputEvent::Key::Down ? m_line_step : m_text_area.h - m_line_step));
		else if (event.key == InputEvent::Key::PageUp || event.key == InputEvent::Key::Up)
			m_scroll = std::max(0, m_scroll - (event.key == InputEvent::Key::Up ? m_line_step : m_text_area.h - m_line_step));
		return;
	}
	if (event.type == InputEvent::Type::Wheel) {
		int rows = std::min(static_cast<int>(m_choices.size()), MaxRows);
		if (m_list_area.Contains(event.x, event.y) && static_cast<int>(m_choices.size()) > rows)
			m_choice_top = std::clamp(m_choice_top - event.wheel, 0, static_cast<int>(m_choices.size()) - rows);
		else
			m_scroll = std::clamp(m_scroll - event.wheel * m_line_step * 3, 0, m_max_scroll);
		return;
	}
	if (!event.IsMouse())
		return;

	// The list: a row is picked on the click.
	m_hover_choice = -1;
	for (size_t row = 0; row < m_choice_rects.size(); ++row)
		if (m_choice_rects[row].Contains(event.x, event.y)) {
			int index = m_choice_top + static_cast<int>(row);
			m_hover_choice = index;
			if (event.type == InputEvent::Type::MouseDown && on_choose) {
				m_selected = index;
				on_choose(index);
			}
		}

	for (size_t i = 0; i < m_buttons.size(); ++i) {
		Button &button = m_buttons[i];
		if (!button.enabled) {
			button.hover = button.pressed = false;
			continue;
		}
		bool inside = button.rect.Contains(event.x, event.y);
		switch (event.type) {
		case InputEvent::Type::MouseMove:
			button.hover = inside;
			break;
		case InputEvent::Type::MouseDown:
		case InputEvent::Type::DoubleClick:
			button.hover = button.pressed = inside;
			break;
		case InputEvent::Type::MouseUp: {
			bool clicked = button.pressed && inside;
			button.pressed = false;
			if (clicked) {
				Press(static_cast<int>(i));
				return;
			}
			break;
		}
		default:
			break;
		}
	}
}
