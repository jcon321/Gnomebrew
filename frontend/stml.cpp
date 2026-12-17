#include "stml.h"

#include "sidl.h"
#include "text.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <utility>

namespace
{
	using namespace Stml;

	constexpr int LineGap = 2; // CStmlWnd::CStmlWnd's +0x154

	bool Space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

	// ParseTagUntilTerminator: s from `from` to `end`, upper case but for what's in quotes.
	std::string TagText(const std::string &s, size_t from, size_t end)
	{
		std::string out;
		bool quoted = false;
		for (size_t i = from; i < end && i < s.size(); ++i) {
			if (s[i] == '"')
				quoted = !quoted;
			out.push_back(quoted ? s[i] : static_cast<char>(std::toupper(static_cast<unsigned char>(s[i]))));
		}
		return out;
	}

	std::string Upper(const std::string &s)
	{
		std::string out;
		for (char c : s)
			out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
		return out;
	}

	// ParseTagContent up to the first whitespace: the tag's name.
	std::string TagName(const std::string &tag)
	{
		size_t end = 0;
		while (end < tag.size() && !Space(tag[end]))
			++end;
		return tag.substr(0, end);
	}

	// ParseAttributeValue: past the whitespace and the quote there, up to the next quote; `at` left
	// after it.
	std::string Value(const std::string &tag, size_t &at)
	{
		while (at < tag.size() && Space(tag[at]))
			++at;
		++at;
		size_t from = std::min(at, tag.size()), end = std::min(tag.find('"', from), tag.size());
		at = end + 1;
		return tag.substr(from, end - from);
	}

	std::vector<std::pair<std::string, std::string>> Attributes(const std::string &tag)
	{
		std::vector<std::pair<std::string, std::string>> out;
		size_t at = TagName(tag).size();
		while (at < tag.size()) {
			if (Space(tag[at])) {
				++at;
				continue;
			}
			std::string name;
			for (; at < tag.size() && tag[at] != '='; ++at)
				if (!Space(tag[at]))
					name.push_back(tag[at]);
			if (at >= tag.size())
				break;
			++at; // the '='
			std::string value = Value(tag, at);
			out.emplace_back(name, value);
		}
		return out;
	}

	class Parser
	{
	public:
		Parser(Document &doc, uint32_t color, int font, TextRenderer &text) : m_doc(doc), m_color(color), m_font(font), m_text(text) {}
		Block Parse(const std::string &s, int limit, bool wrap);

	private:
		struct Style
		{
			int font;
			uint32_t color;
		};
		int Width(int font, const std::string &character);
		int MakeTable(const std::string &s, size_t &at);
		Link MakeLink(const std::string &tag) const;

		Document &m_doc;
		uint32_t m_color; // <BODY>'s TEXT
		int m_font;
		TextRenderer &m_text;
		std::map<std::pair<int, std::string>, int> m_widths;
	};

	int Parser::Width(int font, const std::string &character)
	{
		auto [it, added] = m_widths.try_emplace({font, character}, 0);
		if (added)
			it->second = m_text.Measure(character, SidlFontHeight(font), SidlFontWeight(font)).w;
		return it->second;
	}

	Link Parser::MakeLink(const std::string &tag) const
	{
		Link link;
		for (const auto &[name, value] : Attributes(tag)) {
			if (name == "HREF") {
				if (Upper(value.substr(0, 8)) == "FILE:///") {
					link.action = Link::Action::Page;
					link.value = value.substr(8);
				}
			}
			else if (name == "SOVREPORT") {
				link.action = Link::Action::SovReport;
				link.value = value;
			}
			else if (name == "WNDNOTIFY") {
				link.action = Link::Action::Notify;
				link.value = value;
			}
			else if (name == "TARGET") // ParseLinkTarget
				link.blank = Upper(value) == "_BLANK" || (link.blank && Upper(value) != "_SELF");
		}
		return link;
	}

	// SParseVariables as ParseSTML goes along.
	struct State
	{
		std::vector<Run> runs;
		Run run;
		int x = 0, height = 0, top = 0;
		long line_start = 0;
		long last_break = -1; // the last whitespace's or tag's end
		size_t at_break = 0;  // the run's length then
		bool after_space = false;
	};

	Block Parser::Parse(const std::string &s, int limit, bool wrap)
	{
		Block block;
		if (wrap && limit < 4)
			return block;
		std::vector<Style> styles;
		std::vector<int> links;
		State at;

		auto style = [&] { // updateTextLayoutStyle
			at.run = Run{};
			at.run.font = styles.empty() ? m_font : styles.back().font;
			at.run.color = styles.empty() ? m_color : styles.back().color;
			at.run.link = links.empty() ? -1 : links.back();
			at.run.x = at.x;
			at.at_break = 0;
		};
		auto save = [&] { // saveTextLayoutState
			if (!at.run.text.empty() || at.run.table >= 0)
				at.runs.push_back(at.run);
			at.run.text.clear();
		};
		auto end_line = [&] { // updateStyledTextContainer
			block.height = at.top + at.height;
			block.width = std::max(block.width, at.x);
			block.lines.push_back({std::move(at.runs), at.top, block.height});
			at.runs.clear();
		};
		auto new_line = [&](long from) {
			end_line();
			at.x = at.height = 0;
			at.top = block.height + LineGap;
			at.line_start = from;
		};
		auto after_tag = [&](size_t begin, size_t end) {
			at.after_space = at.after_space && at.last_break == static_cast<long>(begin) - 1;
			at.last_break = static_cast<long>(end);
		};
		// A character of the text, written at `pos`: false when the line broke for it, and `pos` is
		// what to go on after.
		auto put = [&](const std::string &character, size_t &pos) {
			int w = Width(at.run.font, character);
			bool empty = at.runs.empty() && at.run.text.empty(); // one too wide for any line goes on anyway
			if (!wrap || empty || at.x + w < limit) {
				at.x += w;
				at.height = std::max(at.height, SidlFontHeight(at.run.font));
				at.run.text += character;
				return true;
			}
			long from = static_cast<long>(pos) - 1;
			if (at.line_start < at.last_break) {
				at.run.text.resize(std::min(at.at_break, at.run.text.size()));
				from = at.last_break;
			}
			save();
			new_line(from);
			style();
			pos = static_cast<size_t>(from + 1);
			return false;
		};

		style();
		for (size_t i = 0; i < s.size();) {
			char c = s[i];
			if (Space(c)) {
				if ((at.last_break != static_cast<long>(i) - 1 || !at.after_space) && (!at.runs.empty() || !at.run.text.empty())) {
					int w = Width(at.run.font, " ");
					if (!wrap || at.x + w < limit) {
						at.x += w;
						at.height = std::max(at.height, SidlFontHeight(at.run.font));
						at.run.text += ' ';
					}
					else {
						save();
						new_line(static_cast<long>(i));
						style();
					}
				}
				at.after_space = true;
				at.last_break = static_cast<long>(i);
				at.at_break = at.run.text.size();
				++i;
				continue;
			}
			if (c == '&') {
				static const std::pair<const char *, const char *> entities[] = {
					{"LT", "<"}, {"GT", ">"}, {"AMP", "&"}, {"NBSP", " "}, {"QUOT", "\""}, {"PCT", "%"}};
				size_t end = std::min(s.find(';', i), s.size());
				std::string name = TagText(s, i + 1, end), character = "&";
				size_t next = i + 1;
				for (const auto &[entity, means] : entities)
					if (name == entity) {
						character = means;
						next = end + 1;
					}
				size_t pos = i;
				i = put(character, pos) ? next : pos;
				continue;
			}
			if (c != '<') {
				size_t length = 1; // a UTF-8 character whole
				while (i + length < s.size() && (static_cast<unsigned char>(s[i + length]) & 0xc0) == 0x80)
					++length;
				size_t pos = i;
				i = put(s.substr(i, length), pos) ? i + length : pos;
				continue;
			}

			size_t end = std::min(s.find('>', i), s.size());
			std::string tag = TagText(s, i + 1, end), name = TagName(tag);
			Style now{styles.empty() ? m_font : styles.back().font, styles.empty() ? 0 : styles.back().color};
			if (!name.empty() && name[0] == '/') {
				save();
				if ((name == "/C" || name == "/FONT" || name == "/F") && !styles.empty())
					styles.pop_back();
				else if (name == "/A" && !links.empty())
					links.pop_back();
				after_tag(i, end);
			}
			else if (name == "C") {
				save();
				size_t value = name.size();
				ParseColor(Value(tag, value), now.color);
				styles.push_back(now);
				after_tag(i, end);
			}
			else if (name == "F") {
				save();
				size_t value = name.size();
				std::string number = Value(tag, value);
				if (!number.empty() && number[0] >= '1' && number[0] <= '7') {
					now.font = number[0] - '1';
					if (styles.empty())
						now.color = m_color;
					styles.push_back(now);
				}
				after_tag(i, end);
			}
			else if (name == "FONT") {
				save();
				bool any = false;
				for (const auto &[attribute, value] : Attributes(tag)) {
					if (attribute == "COLOR")
						ParseColor(value, now.color);
					else if (attribute != "FACE")
						continue;
					else if (value == "Arial") // FindFontByName: the first of that name, and all seven are
						now.font = 0;
					any = true;
				}
				if (any)
					styles.push_back(now);
				after_tag(i, end);
			}
			else if (name == "BR" || name == "P") {
				save();
				at.after_space = true;
				at.last_break = static_cast<long>(end);
				at.height = std::max(at.height, SidlFontHeight(m_font));
				new_line(static_cast<long>(end));
			}
			else if (name == "B" || name == "U") {
				save();
				after_tag(i, end);
			}
			else if (name == "A") {
				save();
				links.push_back(static_cast<int>(m_doc.links.size()));
				m_doc.links.push_back(MakeLink(tag));
				after_tag(i, end);
			}
			else if (name == "HEAD") {
				// Its <TITLE> is Title's. Up to </HEAD>, which is read on from after its '<' (<BODY> clears what that shows).
				save();
				size_t close = end;
				do
					close = s.find('<', close + 1);
				while (close != std::string::npos && TagName(TagText(s, close + 1, s.find('>', close))) != "/HEAD");
				end = close == std::string::npos ? s.size() : close;
			}
			else if (name == "BODY") {
				for (const auto &[attribute, value] : Attributes(tag)) {
					if (attribute == "TEXT")
						ParseColor(value, m_color);
					else if (attribute == "LINK")
						ParseColor(value, m_doc.link_color);
					else if (attribute == "ALINK")
						ParseColor(value, m_doc.alink_color);
					else if (attribute == "MLINK")
						ParseColor(value, m_doc.mlink_color);
					else if (attribute == "BACKGROUND")
						m_doc.background = value;
				}
				block = Block{};
				at.runs.clear();
				at.x = at.height = at.top = 0;
				at.line_start = static_cast<long>(end);
			}
			else if (name == "TABLE") {
				save();
				new_line(static_cast<long>(end));
				style();
				size_t from = end + 1;
				int table = MakeTable(s, from);
				end = from;
				at.run.table = table;
				at.x += m_doc.tables[table].width;
				at.height = std::max(at.height, m_doc.tables[table].height);
				save();
				new_line(static_cast<long>(end));
			}
			else {
				size_t pos = i;
				i = put("<", pos) ? i + 1 : pos;
				continue;
			}
			style();
			i = end + 1;
		}
		save();
		if (!at.runs.empty())
			end_line();
		return block;
	}

	// The table from `at` (after <TABLE>'s '>') to </TABLE>'s '>', where `at` is left.
	int Parser::MakeTable(const std::string &s, size_t &at)
	{
		struct Slot
		{
			std::string text;
			int rows = 1, columns = 1; // ROWSPAN, COLSPAN
			bool covered = false;      // by a cell that spans it
		};
		std::vector<std::vector<Slot>> rows;
		int r = -1, c = -1;
		auto slot = [&]() -> Slot * {
			return r >= 0 && c >= 0 && r < static_cast<int>(rows.size()) && c < static_cast<int>(rows[r].size()) ? &rows[r][c] : nullptr;
		};
		auto at_least = [](auto &list, int size) {
			if (static_cast<int>(list.size()) < size)
				list.resize(static_cast<size_t>(size));
		};
		constexpr int MostSpan = 256; // ours: eqgame makes whatever's asked for
		for (; at < s.size(); ++at) {
			if (s[at] != '<') {
				if (Slot *cell = slot())
					cell->text += s[at];
				continue;
			}
			size_t end = std::min(s.find('>', at), s.size());
			std::string tag = TagText(s, at + 1, end), name = TagName(tag);
			at = end;
			if (name == "/TABLE")
				break;
			if (name == "TR") {
				++r;
				at_least(rows, r + 1);
				c = -1;
			}
			else if ((name == "TD" || name == "TH") && r >= 0) {
				rows[r].emplace_back();
				do
					++c;
				while (c < static_cast<int>(rows[r].size()) && rows[r][c].covered);
				if (c >= static_cast<int>(rows[r].size()))
					c = static_cast<int>(rows[r].size()) - 1;
				for (const auto &[attribute, value] : Attributes(tag)) {
					int count = std::clamp(std::atoi(value.c_str()), 0, MostSpan);
					if (attribute == "ROWSPAN") {
						rows[r][c].rows = count;
						if (count <= 1)
							continue;
						int columns = rows[r][c].columns;
						at_least(rows, r + count + 1);
						for (int down = r + 1; down < r + count; ++down) {
							at_least(rows[down], c + columns + 1);
							for (int across = c; across < c + columns; ++across)
								rows[down][across].covered = true;
						}
					}
					else if (attribute == "COLSPAN") {
						rows[r][c].columns = count;
						if (count <= 1)
							continue;
						int down_to = r + rows[r][c].rows;
						at_least(rows, down_to + 1);
						for (int down = r; down < down_to; ++down) {
							at_least(rows[down], c + count + 1);
							for (int across = c + 1; across < c + count; ++across)
								rows[down][across].covered = true;
						}
					}
				}
			}
			else if (name == "TD" || name == "TH" || name == "/TD" || name == "/TH" || name == "/TR" || name == "COLGROUP" ||
			         name == "/COLGROUP" || name == "COL" || name == "TBODY" || name == "/TBODY" || name == "THEAD" ||
			         name == "/THEAD" || name == "TFOOT" || name == "/TFOOT" || name == "CAPTION" || name == "/CAPTION")
				;
			else if (Slot *cell = slot())
				cell->text += "<" + tag + ">"; // the cell's own
		}

		size_t columns = 0;
		for (const auto &row : rows)
			columns = std::max(columns, row.size());
		std::vector<int> widths(columns, 0);
		Table table;
		std::vector<int> heights;
		for (const auto &row : rows) {
			int height = 0;
			for (size_t column = 0; column < row.size(); ++column) {
				Cell cell;
				cell.block = Parse(row[column].text, 0, false);
				height = std::max(height, cell.block.height + 2);
				widths[column] = std::max(widths[column], cell.block.width + 8);
				table.cells.push_back(std::move(cell));
			}
			heights.push_back(height);
		}
		size_t next = 0;
		for (size_t row = 0; row < rows.size(); ++row) {
			int x = 0;
			for (size_t column = 0; column < rows[row].size(); ++column) {
				Cell &cell = table.cells[next++];
				cell.x = x;
				cell.y = table.height;
				x += widths[column];
			}
			table.width = std::max(table.width, x);
			table.height += heights[row];
		}
		m_doc.tables.push_back(std::move(table));
		return static_cast<int>(m_doc.tables.size()) - 1;
	}
}

bool Stml::ParseColor(const std::string &value, uint32_t &color)
{
	if (!value.empty() && value[0] == '#') {
		color = static_cast<uint32_t>(std::strtoul(value.substr(1, 6).c_str(), nullptr, 16));
		return true;
	}
	static const std::pair<const char *, uint32_t> names[] = {{"BLACK", 0x000000}, {"SILVER", 0xc0c0c0}, {"GRAY", 0x808080},
		{"GREY", 0x808080}, {"WHITE", 0xffffff}, {"MAROON", 0x800000}, {"RED", 0xff0000}, {"PURPLE", 0x800080},
		{"FUCHSIA", 0xff00ff}, {"GREEN", 0x008000}, {"LIME", 0x00ff00}, {"OLIVE", 0x808000}, {"YELLOW", 0xffff00},
		{"NAVY", 0x000080}, {"BLUE", 0x0000ff}, {"TEAL", 0x008080}, {"AQUA", 0x00ffff}};
	std::string upper = Upper(value);
	for (const auto &[name, rgb] : names)
		if (upper == name) {
			color = rgb;
			return true;
		}
	return false;
}

std::string Stml::Title(const std::string &stml)
{
	bool head = false;
	for (size_t lt = stml.find('<'); lt != std::string::npos; lt = stml.find('<', lt + 1)) {
		size_t gt = stml.find('>', lt);
		if (gt == std::string::npos)
			break;
		std::string name = TagName(TagText(stml, lt + 1, gt));
		if (name == "HEAD")
			head = true;
		else if (name == "/HEAD")
			head = false;
		else if (head && name == "TITLE") {
			size_t stop = stml.find('<', gt);
			if (stop != std::string::npos && TagName(TagText(stml, stop + 1, stml.find('>', stop))) == "/TITLE")
				return stml.substr(gt + 1, stop - gt - 1);
		}
	}
	return "";
}

Stml::Document Stml::Layout(const std::string &stml, uint32_t color, int font, int width, TextRenderer &text)
{
	Document doc;
	doc.body = Parser(doc, color, font, text).Parse(stml, width, true);
	return doc;
}
