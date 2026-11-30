#include "notice_panel.h"

#include <algorithm>

using namespace PanelStyle;

void NoticePanel::Open(const std::string &title, const std::string &text, std::vector<std::string> buttons,
	std::function<void(int)> on_button)
{
	m_open = true;
	m_title = title;
	m_text = text;
	m_buttons.clear();
	for (auto &label : buttons)
		m_buttons.push_back({std::move(label), {}, false, false});
	m_on_button = std::move(on_button);
}

void NoticePanel::Close()
{
	m_open = false;
	m_on_button = nullptr;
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
	const int w = std::min(window_w - 40, 860);
	const int width = w - 2 * Pad - 8;
	std::vector<Line> lines = Wrap(text, m_text, Body, width);
	const int title = LineHeight(text, Title), body = LineHeight(text, Body);
	int h = Pad + title + 14 + static_cast<int>(lines.size()) * body + 20 + BoxH + Pad;
	h = std::min(h, window_h - 20);
	m_rect = {(window_w - w) / 2, std::max(10, (window_h - h) / 2), w, h};

	canvas.Fill(m_rect, Background);
	canvas.Frame(m_rect, Border);
	const int left = m_rect.x + Pad + 4;
	text.Draw(canvas, left, m_rect.y + Pad, m_title, Title, Gold);
	int text_bottom = m_rect.y + m_rect.h - Pad - BoxH - 20;
	canvas.SetClip({m_rect.x, m_rect.y, m_rect.w, text_bottom - m_rect.y});
	DrawLines(canvas, text, lines, left, m_rect.y + Pad + title + 14, Body, Light);
	canvas.ResetClip();

	// The buttons at the bottom right, the last rightmost.
	int x = m_rect.x + m_rect.w - Pad - 4;
	for (auto it = m_buttons.rbegin(); it != m_buttons.rend(); ++it) {
		x -= ButtonW;
		it->rect = {x, m_rect.y + m_rect.h - Pad - BoxH, ButtonW, BoxH};
		DrawButton(canvas, text, it->rect, it->label, it->hover, it->pressed);
		x -= 12;
	}
}

void NoticePanel::OnEvent(const InputEvent &event)
{
	if (!m_open)
		return;
	if (event.type == InputEvent::Type::Key) {
		// Enter is the first button, but never Cancel (a setup at work isn't stopped by a stray Enter).
		if (event.key == InputEvent::Key::Enter && !m_buttons.empty() && m_buttons[0].label != "Cancel")
			Press(0);
		else if (event.key == InputEvent::Key::Escape && !m_buttons.empty())
			Press(static_cast<int>(m_buttons.size()) - 1);
		return;
	}
	if (!event.IsMouse())
		return;
	for (size_t i = 0; i < m_buttons.size(); ++i) {
		Button &button = m_buttons[i];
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
