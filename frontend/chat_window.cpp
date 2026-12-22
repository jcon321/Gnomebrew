#include "chat_window.h"
#include "edit_box.h"

#include <algorithm>

namespace
{
	Rect Intersect(const Rect &a, const Rect &b)
	{
		int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
		int x1 = std::min(a.Right(), b.Right()), y1 = std::min(a.Bottom(), b.Bottom());
		return {x0, y0, std::max(x1 - x0, 0), std::max(y1 - y0, 0)};
	}

	const char *const OutputId = "CWChatOutput";
	const char *const InputId = "CWChatInput";
}

void ChatWindow::Attach(SidlWindow *window)
{
	m_window = window;
	m_wrap_width = -1; // wrap everything again for this one
	if (!m_window)
		return;
	if (SidlWindow::Control *output = Output()) {
		int font = m_font_index >= 0 ? m_font_index : output->def->font;
		m_font = SidlFontHeight(font);
		m_weight = SidlFontWeight(font);
		output->draw_content = [this](Canvas &canvas, TextRenderer &text, const Rect &area) { DrawOutput(canvas, text, area); };
	}
	if (SidlWindow::Control *input = Input()) {
		input->max_chars = MaxInput;
		input->text_color = 0xffffff;
		input->link_color = m_link_rgb;
	}
	m_hover = m_pressed = {};
}

SidlWindow::Control *ChatWindow::Output() const
{
	return m_window ? m_window->Find(OutputId) : nullptr;
}

SidlWindow::Control *ChatWindow::Input() const
{
	return m_window ? m_window->Find(InputId) : nullptr;
}

void ChatWindow::Add(const std::string &text, uint32_t rgb)
{
	// A line per '\n', like <br> in the STML.
	size_t start = 0;
	while (start <= text.size()) {
		size_t end = text.find('\n', start);
		Line line;
		line.text = ShowItemTags(text.substr(start, end == std::string::npos ? std::string::npos : end - start), &line.links);
		line.rgb = rgb;
		m_lines.push_back(std::move(line));
		if (end == std::string::npos)
			break;
		start = end + 1;
	}
	while (m_lines.size() > MaxLines) {
		m_lines.pop_front();
		++m_dropped;
	}
}

void ChatWindow::TakeLines(ChatWindow &from)
{
	Clear();
	m_lines = std::move(from.m_lines);
	m_history = std::move(from.m_history);
	from.Clear();
}

void ChatWindow::Clear()
{
	m_dropped += m_lines.size();
	m_lines.clear();
	m_rows.clear();
	m_wrapped = m_dropped;
	m_hover = m_pressed = {};
	if (SidlWindow::Control *output = Output())
		output->scroll_pos = output->scroll_max = 0;
}

void ChatWindow::Wrap(TextRenderer &text, const std::string &s, std::vector<std::pair<size_t, size_t>> &rows) const
{
	// Word wrap at spaces; a word wider than the whole row is broken where it has to be.
	rows.clear();
	auto width = [&](size_t from, size_t to) { return text.Measure(s.substr(from, to - from), m_font, m_weight).w; };
	size_t row = 0; // where the row being filled starts
	size_t i = 0;
	while (i < s.size()) {
		size_t end = s.find(' ', i);
		size_t next = end == std::string::npos ? s.size() : end + 1; // the word and its space
		if (width(row, next) > m_wrap_width) {
			if (row < i) {
				rows.push_back({row, i});
				row = i;
			}
			while (width(row, next) > m_wrap_width) {
				size_t fit = row + 1;
				while (fit < next && width(row, fit + 1) <= m_wrap_width)
					++fit;
				rows.push_back({row, fit});
				row = fit;
			}
		}
		i = next;
	}
	if (row < s.size() || rows.empty())
		rows.push_back({row, s.size()});
}

void ChatWindow::Layout(TextRenderer &text)
{
	SidlWindow::Control *output = Output();
	if (!output)
		return;
	Rect area = m_window->ContentRect(*output);
	int width = std::max(area.w - 4, 8);
	m_row_height = std::max(text.Measure("Wg", m_font, m_weight).h, 1);
	if (width != m_wrap_width) {
		m_wrap_width = width;
		m_rows.clear();
		m_wrapped = m_dropped;
	}
	// Rows of lines that dropped off the front go, and new lines are wrapped onto the end.
	size_t gone = 0;
	while (gone < m_rows.size() && m_rows[gone].line < m_dropped)
		++gone;
	m_rows.erase(m_rows.begin(), m_rows.begin() + static_cast<long>(gone));
	m_wrapped = std::max(m_wrapped, m_dropped);
	std::vector<std::pair<size_t, size_t>> rows;
	for (; m_wrapped < m_dropped + m_lines.size(); ++m_wrapped) {
		const Line &line = m_lines[m_wrapped - m_dropped];
		Wrap(text, line.text, rows);
		for (const auto &range : rows) {
			Row row{m_wrapped, line.rgb, {}};
			for (const ItemTagPiece &cut : SplitAtItemTags(line.links, range.first, range.second)) {
				Piece piece;
				piece.text = line.text.substr(cut.begin, cut.end - cut.begin);
				piece.x = cut.begin > range.first ? text.Measure(line.text.substr(range.first, cut.begin - range.first), m_font, m_weight).w : 0;
				piece.w = text.Measure(piece.text, m_font, m_weight).w;
				piece.link = cut.tag;
				row.pieces.push_back(std::move(piece));
			}
			m_rows.push_back(std::move(row));
		}
	}

	// Scrolled to the bottom, it stays there as lines come in. In pixels, as the STML box's
	// UpdateVerticalScrollPosition has it: the text's height past the box's, 2 pixels in.
	bool bottom = output->scroll_pos >= output->scroll_max;
	int inside = std::max(area.h - 4, 1);
	output->scroll_unit = m_row_height;
	output->scroll_page = inside;
	output->scroll_max = std::max(static_cast<int>(m_rows.size()) * m_row_height - inside, 0);
	output->scroll_pos = bottom ? output->scroll_max : std::min(output->scroll_pos, output->scroll_max);
}

void ChatWindow::DrawOutput(Canvas &canvas, TextRenderer &text, const Rect &area) const
{
	const SidlWindow::Control *output = Output();
	if (!output)
		return;
	// Up by VScrollPos pixels, cut at the box 2 pixels in (DrawInRect).
	Rect inner{area.x + 2, area.y + 2, area.w - 4, area.h - 4};
	int pos = std::max(output->scroll_pos, 0);
	const Rect saved = canvas.Clip();
	canvas.SetClip(Intersect(saved, inner));
	int y = inner.y - pos % m_row_height;
	for (int i = pos / m_row_height; i < static_cast<int>(m_rows.size()) && y < inner.Bottom(); ++i, y += m_row_height) {
		const Row &row = m_rows[i];
		for (const Piece &piece : row.pieces) {
			uint32_t rgb = row.rgb;
			if (piece.link >= 0) {
				// CStmlWnd::DrawInRect: the one under the mouse blue, navy while it's pressed there.
				LinkAt at{row.line, piece.link};
				rgb = !(at == m_hover) ? m_link_rgb : at == m_pressed ? ItemTags::PressedColor : ItemTags::HoverColor;
			}
			text.Draw(canvas, area.x + 2 + piece.x, y, piece.text, m_font, rgb, m_weight);
		}
	}
	canvas.SetClip(saved);
}

std::string ChatWindow::ShownText() const
{
	std::string shown;
	const SidlWindow::Control *output = Output();
	if (!output || !m_window)
		return shown;
	Rect area = m_window->ContentRect(*output);
	int pos = std::max(output->scroll_pos, 0);
	int y = area.y + 2 - pos % m_row_height;
	int count = 0;
	for (int i = pos / m_row_height; i < static_cast<int>(m_rows.size()) && y < area.Bottom() - 2 && count < 20;
	     ++i, y += m_row_height, ++count) {
		for (const Piece &piece : m_rows[i].pieces)
			shown += piece.text;
		shown += '\n';
	}
	return shown;
}

ChatWindow::LinkAt ChatWindow::LinkUnder(int x, int y) const
{
	const SidlWindow::Control *output = Output();
	if (!output || m_window->Minimized() || !m_window->Shown(*output))
		return {};
	Rect area = m_window->ContentRect(*output);
	if (!area.Contains(x, y) || y < area.y + 2)
		return {};
	if (y >= area.Bottom() - 2)
		return {};
	int i = (y - area.y - 2 + std::max(output->scroll_pos, 0)) / m_row_height;
	if (i >= static_cast<int>(m_rows.size()))
		return {};
	const Row &row = m_rows[i];
	for (const Piece &piece : row.pieces)
		if (piece.link >= 0 && x >= area.x + 2 + piece.x && x < area.x + 2 + piece.x + piece.w)
			return {row.line, piece.link};
	return {};
}

void ChatWindow::SetLinkColor(uint32_t rgb)
{
	m_link_rgb = rgb;
	if (SidlWindow::Control *input = Input())
		input->link_color = rgb;
}

bool ChatWindow::OnMouse(const InputEvent &event, bool over, ItemTag &clicked)
{
	LinkAt under = over && m_window ? LinkUnder(event.x, event.y) : LinkAt{};
	switch (event.type) {
	case InputEvent::Type::MouseMove:
		m_hover = under;
		return false;
	case InputEvent::Type::MouseDown:
	case InputEvent::Type::DoubleClick:
		m_hover = m_pressed = under;
		return false;
	case InputEvent::Type::MouseUp: {
		LinkAt pressed = m_pressed;
		m_pressed = {};
		m_hover = under;
		if (pressed.link < 0 || !(pressed == under) || pressed.line < m_dropped)
			return false;
		const Line &line = m_lines[pressed.line - m_dropped];
		if (pressed.link >= static_cast<int>(line.links.size()))
			return false;
		clicked = line.links[pressed.link];
		return true;
	}
	default:
		return false;
	}
}

bool ChatWindow::Typing() const
{
	return m_window && m_window->Focused(InputId);
}

void ChatWindow::Open(const std::string &text)
{
	if (!m_window)
		return;
	m_window->Focus(InputId);
	if (SidlWindow::Control *input = Input())
		input->text = text;
	m_history_pos = -1;
}

std::string ChatWindow::InputText() const
{
	SidlWindow::Control *input = Input();
	return input ? input->text : std::string();
}

void ChatWindow::Close()
{
	if (m_window && Typing())
		m_window->Focus("");
}

void ChatWindow::OnChar(uint32_t ch)
{
	SidlWindow::Control *input = Input();
	if (input && ch >= 0x20 && ch < 0x7f) {
		input->max_chars = MaxInput;
		EditBox::ReplaceSelection(*input, std::string(1, static_cast<char>(ch)), true);
	}
}

void ChatWindow::AddItemTag(uint16_t id, const std::string &name)
{
	SidlWindow::Control *input = Input();
	if (!input)
		return;
	if (!Typing()) {
		m_window->Focus(InputId);
		m_history_pos = -1;
	}
	std::string tag = MakeItemTag(id, name);
	if (CountItemTags(input->text) < ItemTags::MaxPerLine && input->text.size() + tag.size() <= MaxInput)
		input->text += tag;
}

bool ChatWindow::OnKey(const InputEvent &event, std::string &line)
{
	SidlWindow::Control *input = Input();
	if (!input || !Typing())
		return false;
	switch (event.key) {
	case InputEvent::Key::Enter:
		line = input->text;
		input->text.clear();
		// AddHistory (@004149d4): not a line starting as /safelock does (eqstr 14193's first 4, case
		// and all): its password.
		if (!line.empty() && line.compare(0, 4, "/saf") != 0) {
			m_history.push_back(line);
			if (m_history.size() > MaxHistory)
				m_history.erase(m_history.begin());
		}
		m_history_pos = -1;
		Close();
		return true;
	case InputEvent::Key::Escape:
		input->text.clear();
		Close();
		return true;
	case InputEvent::Key::Backspace: // a tag goes whole (EditBox)
		input->max_chars = MaxInput;
		return EditBox::Key(*input, event);
	case InputEvent::Key::Up:
	case InputEvent::Key::Down: {
		// Back through what was sent, newest first; past the newest, an empty line.
		if (m_history.empty())
			return true;
		int count = static_cast<int>(m_history.size());
		if (event.key == InputEvent::Key::Up)
			m_history_pos = m_history_pos < 0 ? count - 1 : std::max(m_history_pos - 1, 0);
		else if (m_history_pos >= 0)
			m_history_pos = m_history_pos + 1 < count ? m_history_pos + 1 : -1;
		input->text = m_history_pos >= 0 ? m_history[m_history_pos] : "";
		return true;
	}
	default:
		// Delete, and the caret keys with Shift (CEditWnd::HandleKeyboardMsg).
		input->max_chars = MaxInput;
		return EditBox::Key(*input, event);
	}
}

void ChatWindow::History(bool up)
{
	// CChatWindow::ScrollChatHistoryUp and HandleKeyboardInput's down: back through what was sent,
	// newest first; past the newest, an empty line.
	SidlWindow::Control *input = Input();
	if (!input || !Typing() || m_history.empty())
		return;
	int count = static_cast<int>(m_history.size());
	if (up)
		m_history_pos = m_history_pos < 0 ? count - 1 : std::max(m_history_pos - 1, 0);
	else if (m_history_pos >= 0)
		m_history_pos = m_history_pos + 1 < count ? m_history_pos + 1 : -1;
	input->text = m_history_pos >= 0 ? m_history[m_history_pos] : "";
}

void ChatWindow::SetFont(int font)
{
	if (font < 0 || font > 6)
		return;
	m_font_index = font;
	m_font = SidlFontHeight(font);
	m_weight = SidlFontWeight(font);
	m_wrap_width = -1; // SetSTMLText, CompleteParse: all of it again
	if (SidlWindow::Control *output = Output())
		output->scroll_pos = output->scroll_max = 0x7fffff; // to the bottom (VScrollMax)
}

void ChatWindow::PageUp()
{
	SidlWindow::Control *output = Output();
	if (!output || !m_window)
		return;
	// ScrollChatWindowUp (@00414ad9): a page of the output's height less 8, in pixels.
	output->scroll_pos = std::max(output->scroll_pos - std::max(m_window->ContentRect(*output).h - 8, 1), 0);
}

void ChatWindow::PageDown()
{
	SidlWindow::Control *output = Output();
	if (!output || !m_window)
		return;
	output->scroll_pos = std::min(output->scroll_pos + std::max(m_window->ContentRect(*output).h - 8, 1),
		std::max(output->scroll_max, 0));
}
