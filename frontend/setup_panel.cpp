#include "setup_panel.h"

#include "panel_style.h"
#include "login_guard.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace
{
	namespace fs = std::filesystem;

	using namespace PanelStyle;
	constexpr int PanelW = 440; // narrower beside the art in a smaller window (Layout)

	fs::path Path(const std::string &utf8)
	{
		return fs::u8path(utf8);
	}

	std::string Trim(const std::string &value)
	{
		size_t a = 0, b = value.size();
		while (a < b && std::isspace(static_cast<unsigned char>(value[a])))
			++a;
		while (b > a && std::isspace(static_cast<unsigned char>(value[b - 1])))
			--b;
		return value.substr(a, b - a);
	}

	// `text` cut from the front to fit `width`, "..." in front of what's left.
	std::string FitFromEnd(TextRenderer &text, const std::string &value, int height, int width)
	{
		if (text.Measure(value, height).w <= width)
			return value;
		for (size_t cut = 1; cut < value.size(); ++cut) {
			// Don't cut a UTF-8 sequence in half.
			if ((static_cast<unsigned char>(value[cut]) & 0xc0) == 0x80)
				continue;
			std::string shown = "..." + value.substr(cut);
			if (text.Measure(shown, height).w <= width)
				return shown;
		}
		return "...";
	}
}

std::string SetupPanel::CheckEqDir(const std::string &dir)
{
	if (dir.empty())
		return "Not set. Pick the folder TAKP is installed in (the one with eqgame.exe and eqfeart1.pak).";
	std::error_code error;
	fs::path path = Path(dir);
	if (!fs::is_directory(path, error))
		return "That folder isn't there.";
	if (!fs::is_regular_file(path / "eqfeart1.pak", error))
		return "No eqfeart1.pak in that folder, so it isn't the TAKP client.";
	if (!fs::is_regular_file(path / "eqtext.txt", error))
		return "No eqtext.txt in that folder, so it isn't the TAKP client.";
	return "";
}

std::string SetupPanel::NormalizeLoginServer(const std::string &value)
{
	std::string text = Trim(value);
	if (text.empty())
		return "";
	std::string host = text, port = "6000";
	size_t colon = text.rfind(':');
	if (colon != std::string::npos) {
		host = Trim(text.substr(0, colon));
		port = Trim(text.substr(colon + 1));
	}
	if (host.empty() || port.empty() || port.size() > 5)
		return "";
	for (char c : host)
		if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_')
			return "";
	for (char c : port)
		if (!std::isdigit(static_cast<unsigned char>(c)))
			return "";
	int number = std::stoi(port);
	if (number < 1 || number > 65535)
		return "";
	return host + ":" + std::to_string(number);
}

void SetupPanel::Configure(Hooks hooks, const std::string &eq_dir, bool eq_dir_fixed, const std::string &login_server)
{
	m_hooks = std::move(hooks);
	m_eq_fixed = eq_dir_fixed;
	m_eq_dir = eq_dir;
	m_eq_status = CheckEqDir(eq_dir);
	m_eq_ok = m_eq_status.empty();
	if (m_eq_ok)
		m_eq_status = "Found the TAKP client.";
	m_login_saved = NormalizeLoginServer(login_server);
	m_login_status.clear();
	if (!m_login_saved.empty()) {
		std::string host = m_login_saved.substr(0, m_login_saved.rfind(':'));
		if (std::string why = LoginGuard::DeniedByName(host); !why.empty()) {
			m_login_saved.clear();
			m_login_status = why;
		}
	}
	m_login.text = m_login_saved;
	m_login.focused = false;
}

void SetupPanel::Layout(int window_w, int window_h, const Rect *art, TextRenderer &text)
{
	// Beside the art, narrower (down to MinW) in a smaller window; over its corner when even that
	// doesn't fit; centered with no art.
	constexpr int MinW = 280, Margin = 10;
	int w = PanelW;
	if (art && art->x >= MinW + 2 * Margin)
		w = std::min(PanelW, art->x - 2 * Margin);
	const int width = w - 2 * Pad;
	m_eq_lines = Wrap(text, m_eq_status, Small, width);
	std::string hint = !m_login_status.empty() ? m_login_status
	                 : m_login.focused       ? "Enter saves it, Esc puts it back."
	                                         : "The server CONNECT logs in to, like 127.0.0.1:6000. Single Player doesn't need it.";
	m_hint_lines = Wrap(text, hint, Small, width);
	m_hint_bad = !m_login_status.empty() && m_login_status != "Saved." && m_login_status.rfind("Cleared", 0) != 0;

	// Top to bottom, from the panel's top.
	const int title = LineHeight(text, Title), body = LineHeight(text, Body), small = LineHeight(text, Small);
	int y = Pad;
	m_title_y = y;
	y += title + 12;
	m_eq_heading_y = y;
	y += body + 4;
	int eq_box_y = y;
	y += BoxH + 8;
	int browse_y = y;
	y += BoxH + 8;
	m_eq_status_y = y;
	y += static_cast<int>(std::max<size_t>(m_eq_lines.size(), 2)) * small + 16;
	m_login_heading_y = y;
	y += body + 4;
	int login_y = y;
	y += BoxH + 8;
	m_hint_y = y;
	y += static_cast<int>(std::max<size_t>(m_hint_lines.size(), 2)) * small + 12;
	m_footer_y = y;
	y += small + Pad - 4;
	const int h = y;

	int x, top;
	if (!art) {
		x = (window_w - w) / 2;
		top = (window_h - h) / 2;
	}
	else if (art->x >= MinW + 2 * Margin) {
		x = (art->x - w) / 2;
		top = std::max(Margin, art->y + (art->h - h) / 2);
	}
	else {
		x = art->x + Margin;
		top = art->y + Margin;
	}
	m_rect = {std::max(0, x), std::max(0, top), w, h};
	const int left = m_rect.x + Pad;
	m_eq_box = {left, m_rect.y + eq_box_y, width, BoxH};
	m_browse.rect = {left, m_rect.y + browse_y, ButtonW, BoxH};
	m_login.rect = {left, m_rect.y + login_y, width, BoxH};
}

void SetupPanel::Draw(Canvas &canvas, TextRenderer &text, uint64_t now_ms) const
{
	const Rect &r = m_rect;
	canvas.Fill(r, Background);
	canvas.Frame(r, Border);
	const int left = r.x + Pad, width = r.w - 2 * Pad;

	text.Draw(canvas, left, r.y + m_title_y, "GNOMEBREW SETUP", Title, Gold);

	auto heading = [&](int y, const std::string &label, const std::string &note, uint32_t note_color) {
		text.Draw(canvas, left, y, label, Body, Light);
		TextSize size = text.Measure(note, Small);
		text.Draw(canvas, left + width - size.w, y + 2, note, Small, note_color);
	};
	auto box_text_y = [&](const Rect &box, int height) { return box.y + (box.h - text.Measure("Ag", height).h) / 2; };

	// The TAKP folder.
	heading(r.y + m_eq_heading_y, "TAKP install folder", m_eq_ok ? "OK" : "required", m_eq_ok ? Good : Bad);
	canvas.Fill(m_eq_box, BoxFill);
	canvas.Frame(m_eq_box, BoxBorder);
	std::string shown = m_eq_dir.empty() ? "Not set" : FitFromEnd(text, m_eq_dir, Small, m_eq_box.w - 12);
	text.Draw(canvas, m_eq_box.x + 6, box_text_y(m_eq_box, Small), shown, Small, m_eq_dir.empty() ? Dim : Light);
	if (m_eq_fixed)
		text.Draw(canvas, left, box_text_y(m_browse.rect, Small), "Set by --eqdir", Small, Dim);
	else
		DrawButton(canvas, text, m_browse.rect, "Browse...", m_browse.hover, m_browse.pressed);
	DrawLines(canvas, text, m_eq_lines, left, r.y + m_eq_status_y, Small, m_eq_ok ? Dim : Bad);

	// The login server.
	bool login_set = !m_login_saved.empty();
	heading(r.y + m_login_heading_y, "Login server", login_set ? "OK" : "for CONNECT", login_set ? Good : Dim);
	canvas.Fill(m_login.rect, BoxFill);
	canvas.Frame(m_login.rect, m_login.focused ? BoxFocus : BoxBorder);
	int text_x = m_login.rect.x + 6, text_y = box_text_y(m_login.rect, Body);
	if (m_login.text.empty() && !m_login.focused)
		text.Draw(canvas, text_x, text_y, "host:port", Body, Dim);
	else {
		std::string value = FitFromEnd(text, m_login.text, Body, m_login.rect.w - 16);
		text.Draw(canvas, text_x, text_y, value, Body, Light);
		if (m_login.focused && (now_ms / 500) % 2 == 0) {
			int caret = text_x + text.Measure(value, Body).w + 1;
			canvas.Fill({caret, m_login.rect.y + 6, 2, m_login.rect.h - 12}, Light);
		}
	}
	DrawLines(canvas, text, m_hint_lines, left, r.y + m_hint_y, Small, m_hint_bad ? Bad : Dim);

	text.Draw(canvas, left, r.y + m_footer_y, "Kept in Gnomebrew.ini.", Small, Dim);
}

bool SetupPanel::Click(Box &box, const InputEvent &event)
{
	bool inside = box.rect.Contains(event.x, event.y);
	switch (event.type) {
	case InputEvent::Type::MouseMove:
		box.hover = inside;
		return false;
	case InputEvent::Type::MouseDown:
	case InputEvent::Type::DoubleClick:
		box.hover = inside;
		box.pressed = inside;
		return false;
	case InputEvent::Type::MouseUp: {
		bool clicked = box.pressed && inside;
		box.pressed = false;
		return clicked;
	}
	default:
		return false;
	}
}

void SetupPanel::SetEqDir(const std::string &dir)
{
	m_eq_dir = dir;
	m_eq_status = CheckEqDir(dir);
	m_eq_ok = m_eq_status.empty();
	if (!m_eq_ok)
		return;
	m_eq_status = "Found the TAKP client.";
	if (m_hooks.save_eq_dir)
		m_hooks.save_eq_dir(dir);
	if (on_eq_dir)
		on_eq_dir(dir);
}

void SetupPanel::CommitLogin()
{
	std::string value = Trim(m_login.text);
	std::string normalized = NormalizeLoginServer(value);
	if (!value.empty() && normalized.empty()) {
		m_login_status = "That isn't host:port (like 127.0.0.1:6000).";
		return;
	}
	if (!normalized.empty()) {
		if (std::string why = LoginGuard::DeniedByName(normalized.substr(0, normalized.rfind(':'))); !why.empty()) {
			m_login_status = why;
			return;
		}
	}
	m_login.focused = false;
	m_login.text = normalized;
	if (normalized == m_login_saved) {
		m_login_status.clear();
		return;
	}
	m_login_saved = normalized;
	m_login_status = normalized.empty() ? "Cleared: CONNECT is off until it's set." : "Saved.";
	if (m_hooks.save_login_server)
		m_hooks.save_login_server(normalized);
	if (on_login_server)
		on_login_server(normalized);
}

bool SetupPanel::OnEvent(const InputEvent &event)
{
	if (event.type == InputEvent::Type::Char) {
		if (!m_login.focused)
			return false;
		if (event.ch >= 32 && event.ch < 127 && m_login.text.size() < 64)
			m_login.text += static_cast<char>(event.ch);
		m_login_status.clear();
		return true;
	}
	if (event.type == InputEvent::Type::Key) {
		if (!m_login.focused)
			return false;
		switch (event.key) {
		case InputEvent::Key::Backspace:
			if (!m_login.text.empty())
				m_login.text.pop_back();
			m_login_status.clear();
			break;
		case InputEvent::Key::Enter:
		case InputEvent::Key::Tab:
			CommitLogin();
			break;
		case InputEvent::Key::Escape:
			m_login.text = m_login_saved;
			m_login.focused = false;
			m_login_status.clear();
			break;
		default:
			break;
		}
		return true;
	}
	if (event.type == InputEvent::Type::KeyUp)
		return m_login.focused;
	if (!event.IsMouse())
		return false;

	bool inside = m_rect.Contains(event.x, event.y);
	if (!m_eq_fixed && Click(m_browse, event) && m_hooks.pick_folder) {
		std::string picked = m_hooks.pick_folder(m_eq_dir);
		if (!picked.empty())
			SetEqDir(picked);
	}
	if (event.type == InputEvent::Type::MouseDown) {
		if (m_login.rect.Contains(event.x, event.y)) {
			m_login.focused = true;
			m_login_status.clear();
		}
		else if (m_login.focused)
			CommitLogin();
	}
	return inside;
}
