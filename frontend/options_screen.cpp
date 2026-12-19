#include "options_screen.h"

#include "ini_file.h"
#include "login_guard.h"
#include "setup_panel.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace
{
	using namespace PanelStyle;
	using settings::Kind;
	using settings::Page;

	constexpr int Margin = 24;   // around the panel
	constexpr int MaxW = 1200, MaxH = 900;
	constexpr int TabW = 210;
	constexpr int RowH = BoxH + 10;
	constexpr int SecondX = 130; // the second checkbox's column, from the first's
	constexpr int ItemH = OptionsScreen::DropItemH; // a drop-down list's row
	constexpr int DropRows = 10; // the most a drop-down list shows at once
	constexpr int ScrollW = 8;
	constexpr size_t HelpLines = 5; // the help under the list, at most: the key, then what it does
	constexpr uint32_t RowHover = 0x1f1c16;

	std::string Trim(const std::string &value)
	{
		size_t a = 0, b = value.size();
		while (a < b && std::isspace(static_cast<unsigned char>(value[a])))
			++a;
		while (b > a && std::isspace(static_cast<unsigned char>(value[b - 1])))
			--b;
		return value.substr(a, b - a);
	}

	bool SameText(const std::string &a, const std::string &b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); ++i)
			if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
				return false;
		return true;
	}

	// A whole number, or not (`out` untouched).
	bool ParseNumber(const std::string &text, double &out)
	{
		if (text.empty())
			return false;
		char *end = nullptr;
		double value = std::strtod(text.c_str(), &end);
		if (!end || *end != '\0')
			return false;
		out = value;
		return true;
	}

	// Whether the file's `value` is the choice `option`: the same text, or the same number ("1" and
	// "1.000000").
	bool SameValue(const std::string &value, const std::string &option)
	{
		if (SameText(value, option))
			return true;
		double a = 0, b = 0;
		return ParseNumber(value, a) && ParseNumber(option, b) && std::fabs(a - b) < 1e-4;
	}

	void AppendUtf8(std::string &text, uint32_t ch)
	{
		if (ch < 0x80)
			text += static_cast<char>(ch);
		else if (ch < 0x800) {
			text += static_cast<char>(0xc0 | (ch >> 6));
			text += static_cast<char>(0x80 | (ch & 0x3f));
		}
		else {
			text += static_cast<char>(0xe0 | (ch >> 12));
			text += static_cast<char>(0x80 | ((ch >> 6) & 0x3f));
			text += static_cast<char>(0x80 | (ch & 0x3f));
		}
	}

	void PopUtf8(std::string &text)
	{
		while (!text.empty()) {
			unsigned char last = static_cast<unsigned char>(text.back());
			text.pop_back();
			if ((last & 0xc0) != 0x80)
				break;
		}
	}

	bool IsDropDown(Kind kind)
	{
		return kind == Kind::Choice || kind == Kind::Skin || kind == Kind::Resolution;
	}
	bool HasBrowse(Kind kind)
	{
		return kind == Kind::Folder || kind == Kind::File || kind == Kind::EqDir;
	}
	// UseLuclin<Race>Male or UseLuclin<Race>Female (not UseLuclinElementals).
	bool IsLuclinModelKey(const std::string &key)
	{
		auto ends = [&](const char *tail) {
			size_t n = std::char_traits<char>::length(tail);
			return key.size() > n && key.compare(key.size() - n, n, tail) == 0;
		};
		return key.rfind("UseLuclin", 0) == 0 && (ends("Male") || ends("Female"));
	}
}

// ---------------------------------------------------------------- opening and closing

void OptionsScreen::Open(const IniFile &ini, Hooks hooks, bool eq_dir_fixed)
{
	m_hooks = std::move(hooks);
	m_eq_dir_fixed = eq_dir_fixed;
	auto all = settings::All();
	m_values.assign(all.size(), "");
	m_errors.assign(all.size(), "");
	for (size_t i = 0; i < all.size(); ++i)
		m_values[i] = ini.Has(all[i].section, all[i].key) ? ini.Get(all[i].section, all[i].key) : all[i].value;
	m_saved = m_values;
	m_status.clear();
	m_status_bad = false;
	m_open = true;
	m_field_row = m_drag_row = m_drop_row = -1;
	m_drag_scroll = false;
	ShowPage(settings::Pages[0]);
}

void OptionsScreen::Close()
{
	m_open = false;
	m_field_row = m_drag_row = m_drop_row = -1;
	m_drag_scroll = false;
}

void OptionsScreen::ShowPage(Page page)
{
	m_page = page;
	m_scroll = 0;
	m_hover_row = -1;
	m_field_row = m_drag_row = m_drop_row = -1;
	BuildRows();
}

void OptionsScreen::BuildRows()
{
	m_rows.clear();
	auto all = settings::All();
	for (size_t i = 0; i < all.size(); ++i) {
		const settings::Ui &ui = all[i].ui;
		if (ui.page != m_page)
			continue;
		if (ui.column == 1 && !m_rows.empty() && m_rows.back().b < 0) {
			m_rows.back().b = static_cast<int>(i);
			continue;
		}
		if (ui.heading) {
			Row heading;
			heading.type = Row::Type::Heading;
			heading.a = static_cast<int>(i);
			m_rows.push_back(heading);
		}
		// Before the first of a run of two-checkbox rows: the buttons that set them all (the Luclin
		// models'), then the columns' headings.
		bool pair = i + 1 < all.size() && all[i + 1].ui.column == 1 && all[i + 1].ui.page == m_page;
		bool after_pair = !m_rows.empty() && m_rows.back().b >= 0;
		if (pair && !after_pair) {
			if (IsLuclinModelKey(all[i].key)) {
				Row presets;
				presets.type = Row::Type::Presets;
				presets.a = static_cast<int>(i);
				m_rows.push_back(presets);
			}
			Row header;
			header.type = Row::Type::Header;
			header.a = static_cast<int>(i);
			m_rows.push_back(header);
		}
		Row row;
		row.a = static_cast<int>(i);
		m_rows.push_back(row);
	}
}

int OptionsScreen::IndexOf(const char *section, const char *key) const
{
	const settings::Setting *setting = settings::Find(section, key);
	return setting ? static_cast<int>(setting - settings::All().data()) : -1;
}

// ---------------------------------------------------------------- values

void OptionsScreen::SetValue(int index, const std::string &value)
{
	m_values[index] = value;
	m_errors[index].clear();
	m_status.clear();
}

bool OptionsScreen::IsOn(int index) const
{
	return settings::BoolValue(At(index), m_values[index]);
}

float OptionsScreen::Number(int index) const
{
	const settings::Ui &ui = At(index).ui;
	double value = 0;
	if (!ParseNumber(Trim(m_values[index]), value) && !ParseNumber(At(index).value, value))
		value = ui.low;
	return std::clamp(static_cast<float>(value), ui.low, ui.high);
}

void OptionsScreen::SetNumber(int index, float value)
{
	const settings::Ui &ui = At(index).ui;
	value = std::clamp(value, ui.low, ui.high);
	if (ui.step > 0)
		value = std::clamp(ui.low + std::round((value - ui.low) / ui.step) * ui.step, ui.low, ui.high);
	if (ui.kind == Kind::Int) {
		SetValue(index, std::to_string(static_cast<int>(std::lround(value))));
		return;
	}
	char text[32];
	snprintf(text, sizeof(text), "%f", value); // as SetDisplayOption writes them
	SetValue(index, text);
}

std::string OptionsScreen::ResolutionValue() const
{
	int width = IndexOf("Display", "Width"), height = IndexOf("Display", "Height");
	return Trim(m_values[width]) + "x" + Trim(m_values[height]);
}

std::vector<OptionsScreen::Option> OptionsScreen::Options(int index) const
{
	const settings::Setting &setting = At(index);
	std::vector<Option> options;
	std::string current = m_values[index];
	switch (setting.ui.kind) {
	case Kind::Choice:
		for (const settings::Choice &choice : setting.ui.choices)
			options.push_back({choice.value, choice.label});
		break;
	case Kind::Skin:
		if (m_hooks.skins)
			for (const std::string &skin : m_hooks.skins())
				options.push_back({skin, skin});
		break;
	case Kind::Resolution:
		current = ResolutionValue();
		if (m_hooks.resolutions)
			for (auto [w, h] : m_hooks.resolutions()) {
				std::string value = std::to_string(w) + "x" + std::to_string(h);
				bool seen = std::any_of(options.begin(), options.end(), [&](const Option &o) { return o.value == value; });
				if (!seen)
					options.push_back({value, std::to_string(w) + " x " + std::to_string(h)});
			}
		break;
	default:
		break;
	}
	// What the file says, when it's none of them, stays a choice.
	bool listed = std::any_of(options.begin(), options.end(), [&](const Option &o) { return SameValue(current, o.value); });
	if (!listed) {
		std::string label = current.empty() ? "(not set)" : current;
		if (setting.ui.kind == Kind::Resolution) {
			size_t x = current.find('x');
			label = current.substr(0, x) + " x " + (x == std::string::npos ? "" : current.substr(x + 1));
		}
		options.push_back({current, label + " (as set)"});
	}
	return options;
}

std::string OptionsScreen::ChoiceLabel(int index) const
{
	std::string current = At(index).ui.kind == Kind::Resolution ? ResolutionValue() : m_values[index];
	for (const Option &option : Options(index))
		if (SameValue(current, option.value))
			return option.label;
	return current;
}

void OptionsScreen::PickOption(int index, const Option &option)
{
	if (At(index).ui.kind != Kind::Resolution) {
		SetValue(index, option.value);
		return;
	}
	size_t x = option.value.find('x');
	if (x == std::string::npos)
		return;
	SetValue(IndexOf("Display", "Width"), option.value.substr(0, x));
	SetValue(IndexOf("Display", "Height"), option.value.substr(x + 1));
}

void OptionsScreen::CommitField()
{
	if (m_field_row < 0 || m_field_row >= static_cast<int>(m_rows.size())) {
		m_field_row = -1;
		return;
	}
	int index = m_rows[m_field_row].a;
	m_field_row = -1;
	std::string value = Trim(m_values[index]);
	std::string error;
	switch (At(index).ui.kind) {
	case Kind::LoginServer: {
		// As the setup panel's CommitLogin: host or host:port, and not a host that's turned away.
		std::string normalized = SetupPanel::NormalizeLoginServer(value);
		if (!value.empty() && normalized.empty())
			error = "That isn't host:port (like 127.0.0.1:6000).";
		else if (!normalized.empty())
			error = LoginGuard::DeniedByName(normalized.substr(0, normalized.rfind(':')));
		if (error.empty())
			value = normalized;
		break;
	}
	case Kind::EqDir:
		error = SetupPanel::CheckEqDir(value);
		break;
	default:
		break;
	}
	m_values[index] = value;
	m_errors[index] = error;
	m_status.clear();
}

void OptionsScreen::Browse(int index)
{
	const settings::Setting &setting = At(index);
	std::string current = m_values[index];
	std::string picked;
	if (setting.ui.kind == Kind::File) {
		if (!m_hooks.pick_file)
			return;
		picked = m_hooks.pick_file(current);
	}
	else {
		if (!m_hooks.pick_folder)
			return;
		picked = m_hooks.pick_folder(current);
	}
	if (picked.empty())
		return;
	// A SoundFont in the EQ folder is kept by its name, as the key's default is.
	if (setting.ui.kind == Kind::File && SameText(setting.section, "Sound")) {
		namespace fs = std::filesystem;
		std::error_code ec;
		fs::path file = fs::u8path(picked), eq = fs::u8path(m_values[IndexOf("Paths", "EQDir")]);
		if (!eq.empty() && fs::equivalent(file.parent_path(), eq, ec))
			picked = file.filename().u8string();
	}
	SetValue(index, picked);
	if (setting.ui.kind == Kind::EqDir)
		m_errors[index] = SetupPanel::CheckEqDir(picked);
}

void OptionsScreen::ResetPage()
{
	// The page's keys back to their defaults, but for the TAKP folder and the login server (empty:
	// nothing works) and what's being typed.
	m_field_row = -1;
	for (const Row &row : m_rows) {
		if (row.type != Row::Type::Setting)
			continue;
		for (int index : {row.a, row.b}) {
			if (index < 0)
				continue;
			Kind kind = At(index).ui.kind;
			if (kind == Kind::EqDir || kind == Kind::LoginServer)
				continue;
			SetValue(index, At(index).value);
			if (kind == Kind::Resolution) {
				int height = IndexOf("Display", "Height");
				SetValue(height, At(height).value);
			}
		}
	}
	m_status = "This page is back to its defaults (Save keeps them).";
	m_status_bad = false;
}

void OptionsScreen::SetLuclin(bool on)
{
	auto all = settings::All();
	for (size_t i = 0; i < all.size(); ++i)
		if (IsLuclinModelKey(all[i].key))
			SetValue(static_cast<int>(i), settings::BoolText(all[i], on));
}

bool OptionsScreen::Changed() const
{
	return m_values != m_saved;
}

std::string OptionsScreen::Value(const char *section, const char *key) const
{
	int index = IndexOf(section, key);
	return index >= 0 ? m_values[index] : "";
}

void OptionsScreen::Save()
{
	CommitField();
	auto all = settings::All();
	for (size_t i = 0; i < all.size(); ++i)
		if (!m_errors[i].empty()) {
			if (all[i].ui.page != m_page)
				ShowPage(all[i].ui.page);
			m_status = std::string(all[i].ui.label) + ": " + m_errors[i];
			m_status_bad = true;
			return;
		}
	std::vector<Change> changes;
	for (size_t i = 0; i < all.size(); ++i)
		if (m_values[i] != m_saved[i])
			changes.push_back({&all[i], m_values[i]});
	Close();
	if (!changes.empty() && on_save)
		on_save(changes);
}

// ---------------------------------------------------------------- layout

void OptionsScreen::Layout(int window_w, int window_h, TextRenderer &text)
{
	int w = std::max(std::min(window_w - 2 * Margin, MaxW), 600);
	int h = std::max(std::min(window_h - 2 * Margin, MaxH), 420);
	m_rect = {std::max(0, (window_w - w) / 2), std::max(0, (window_h - h) / 2), w, h};

	m_title_y = m_rect.y + Pad;
	int top = m_title_y + LineHeight(text, Title) + 14;
	m_tabs.resize(std::size(settings::Pages));
	for (size_t i = 0; i < m_tabs.size(); ++i) {
		m_tabs[i].first = settings::Pages[i];
		m_tabs[i].second.rect = {m_rect.x + Pad, top + static_cast<int>(i) * (BoxH + 6), TabW, BoxH};
	}

	int bottom = m_rect.Bottom() - Pad - BoxH;
	m_save.rect = {m_rect.Right() - Pad - ButtonW, bottom, ButtonW, BoxH};
	m_cancel.rect = {m_save.rect.x - 10 - ButtonW, bottom, ButtonW, BoxH};
	int list_x = m_rect.x + Pad + TabW + Pad;
	int list_w = m_rect.Right() - Pad - list_x;
	m_reset.rect = {list_x, bottom, ButtonW + 20, BoxH};
	int help_h = HelpLines * LineHeight(text, Small) + 4;
	m_help = {list_x, bottom - 12 - help_h, list_w, help_h};
	m_list = {list_x, top, list_w, m_help.y - 12 - top};
	m_scrollbar = {m_list.Right() - ScrollW, m_list.y, ScrollW, m_list.h};
	m_label_w = std::clamp(m_list.w * 45 / 100, 240, 420);

	// The rows, top to bottom (in the list's coordinates).
	const int control_x = m_label_w;
	const int control_w = m_list.w - ScrollW - 12 - control_x;
	int y = 0;
	for (Row &row : m_rows) {
		row.y = y;
		row.h = row.type == Row::Type::Header    ? LineHeight(text, Body) + 4
		        : row.type == Row::Type::Heading ? LineHeight(text, Body) + 18 // room over it
		                                         : RowH;
		row.label = {14, y, m_label_w - 24, row.h};
		int box_y = y + (row.h - BoxH) / 2;
		row.control = row.second = {};
		if (row.type == Row::Type::Presets) {
			row.preset_on.rect = {control_x, box_y, 160, BoxH};
			row.preset_off.rect = {control_x + 170, box_y, 160, BoxH};
		}
		else if (row.type == Row::Type::Heading)
			row.label = {14, y + 14, m_list.w - ScrollW - 28, row.h - 14};
		else if (row.type == Row::Type::Header) {
			row.control = {control_x, y, SecondX, row.h};
			row.second = {control_x + SecondX, y, SecondX, row.h};
		}
		else {
			Kind kind = At(row.a).ui.kind;
			if (kind == Kind::Bool) {
				row.control = {control_x, y + (row.h - CheckSize) / 2, CheckSize, CheckSize};
				if (row.b >= 0)
					row.second = {control_x + SecondX, row.control.y, CheckSize, CheckSize};
			}
			else if (kind == Kind::Int || kind == Kind::Real)
				row.control = {control_x, box_y, std::max(120, std::min(control_w - 80, 360)), BoxH};
			else if (IsDropDown(kind))
				row.control = {control_x, box_y, std::max(160, std::min(control_w, 360)), BoxH};
			else if (HasBrowse(kind)) {
				int field_w = std::max(160, std::min(control_w - ButtonW - 8, 520));
				row.control = {control_x, box_y, field_w, BoxH};
				row.browse.rect = {control_x + field_w + 8, box_y, ButtonW, BoxH};
			}
			else
				row.control = {control_x, box_y, std::max(160, std::min(control_w, 520)), BoxH};
		}
		y += row.h;
	}
	m_list_h = y;
	m_scroll = std::clamp(m_scroll, 0, MaxScroll());

	// What the bottom says: the save's trouble, the field's, or what the setting under the mouse
	// does.
	std::string help, key; // key: the setting's [section] and key, a gold line over the help
	bool bad = false;
	if (!m_status.empty()) {
		help = m_status;
		bad = m_status_bad;
	}
	else {
		int row = m_field_row >= 0 ? m_field_row : m_drop_row >= 0 ? m_drop_row : m_hover_row;
		if (row >= 0 && row < static_cast<int>(m_rows.size())) {
			int index = m_rows[row].a;
			if (!m_errors[index].empty()) {
				help = m_errors[index];
				bad = true;
			}
			else if (m_rows[row].type == Row::Type::Presets)
				help = "All Luclin: every race and sex below with its Luclin model (1). All classic: all of them "
				       "with the old models (0).";
			else if (m_rows[row].type == Row::Type::Heading)
				help = "These are eqgame's settings too, but its Options window has no control for them: it keeps "
				       "them in eqclient.ini, and slash commands set them.";
			else {
				// The key it is in Gnomebrew.ini, then what it does.
				const settings::Setting &setting = At(index);
				key = "[" + std::string(setting.section) + "] " + setting.key;
				if (m_rows[row].b >= 0)
					key += ", " + std::string(At(m_rows[row].b).key);
				else if (setting.ui.kind == Kind::Resolution)
					key += ", Height";
				help = settings::Help(setting);
				if (setting.ui.restart) // its comment says it's read as Gnomebrew starts (parser_tests)
					help += ". Save offers to start Gnomebrew again.";
				if (m_field_row == row)
					help = "Enter keeps it, Esc puts it back. " + help;
			}
		}
		else
			help = "Every setting here is a key in Gnomebrew.ini, next to Gnomebrew.exe. Point at one to see its "
			       "[section] and key, what its values do and its default. Save writes what you changed, Cancel "
			       "(or Esc) drops it.";
	}
	m_help_lines = Wrap(text, help, Small, m_help.w);
	for (auto &line : m_help_lines)
		line.heading = false;
	if (!key.empty())
		m_help_lines.insert(m_help_lines.begin(), {FitFromStart(text, key, Small, m_help.w), 0, true});
	if (m_help_lines.size() > HelpLines) {
		m_help_lines.resize(HelpLines);
		m_help_lines.back().text = FitFromStart(text, m_help_lines.back().text + " ...", Small, m_help.w);
	}
	m_status_bad = bad;
	if (m_drop_row >= 0 && m_drop_row < static_cast<int>(m_rows.size())) {
		Rect control = Scrolled(m_rows[m_drop_row].control);
		int shown = std::min(static_cast<int>(m_drop_options.size()), DropRows);
		int list_h = shown * ItemH + 4;
		int y_below = control.Bottom() + 2;
		int drop_y = y_below + list_h <= m_rect.Bottom() ? y_below : std::max(m_rect.y, control.y - 2 - list_h);
		m_drop_rect = {control.x, drop_y, control.w, list_h};
	}
}

Rect OptionsScreen::Scrolled(const Rect &rect) const
{
	return {m_list.x + rect.x, m_list.y + rect.y - m_scroll, rect.w, rect.h};
}

bool OptionsScreen::RowVisible(const Row &row) const
{
	int top = m_list.y + row.y - m_scroll;
	return top + row.h > m_list.y && top < m_list.Bottom();
}

int OptionsScreen::MaxScroll() const
{
	return std::max(0, m_list_h - m_list.h);
}

void OptionsScreen::ScrollBy(int pixels)
{
	m_scroll = std::clamp(m_scroll + pixels, 0, MaxScroll());
}

Rect OptionsScreen::TabRect(Page page) const
{
	for (const auto &[tab_page, box] : m_tabs)
		if (tab_page == page)
			return box.rect;
	return {};
}

Rect OptionsScreen::ControlRect(const char *section, const char *key, int column) const
{
	int index = IndexOf(section, key);
	for (const Row &row : m_rows) {
		// Only a row wholly in the list (a press on its clipped part does nothing).
		int top = m_list.y + row.y - m_scroll;
		if (row.type != Row::Type::Setting || top < m_list.y || top + row.h > m_list.Bottom())
			continue;
		if (row.a == index && column == 0)
			return Scrolled(row.control);
		if (row.a == index && column == 1)
			return Scrolled(row.browse.rect);
		if (row.b == index)
			return Scrolled(row.second);
	}
	return {};
}

// ---------------------------------------------------------------- drawing

void OptionsScreen::Draw(Canvas &canvas, TextRenderer &text, uint64_t now_ms)
{
	if (!m_open)
		return;
	const Rect &r = m_rect;
	canvas.Fill(r, Background);
	canvas.Frame(r, Border);
	text.Draw(canvas, r.x + Pad, m_title_y, "GNOMEBREW OPTIONS", Title, Gold);
	std::string note = "These are Gnomebrew.ini's settings, in its order";
	text.Draw(canvas, r.Right() - Pad - text.Measure(note, Small).w, m_title_y + 6, note, Small, Dim);

	// The tabs, a dot on those with changes.
	auto all = settings::All();
	for (const auto &[page, box] : m_tabs) {
		bool selected = page == m_page;
		canvas.Fill(box.rect, selected ? ButtonHover : box.hover ? ButtonFill : Background);
		canvas.Frame(box.rect, selected ? Border : BoxBorder);
		int ty = box.rect.y + (box.rect.h - text.Measure("Ag", Body).h) / 2;
		text.Draw(canvas, box.rect.x + 12, ty, settings::PageName(page), Body, selected ? Gold : Light);
		bool changed = false;
		for (size_t i = 0; i < all.size(); ++i)
			changed |= all[i].ui.page == page && m_values[i] != m_saved[i];
		if (changed)
			canvas.Fill({box.rect.Right() - 16, box.rect.y + box.rect.h / 2 - 3, 6, 6}, Gold);
	}

	// The rows, clipped to the list.
	canvas.SetClip(m_list);
	bool caret = (now_ms / 500) % 2 == 0;
	for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
		Row &row = m_rows[i];
		if (!RowVisible(row))
			continue;
		Rect whole = Scrolled({0, row.y, m_list.w - ScrollW - 4, row.h});
		if (i == m_hover_row && row.type != Row::Type::Header && row.type != Row::Type::Heading)
			canvas.Fill(whole, RowHover);
		Rect label = Scrolled(row.label);
		int label_y = label.y + (label.h - text.Measure("Ag", Body).h) / 2;

		if (row.type == Row::Type::Heading) {
			canvas.Fill({label.x, label.y - 6, label.w, 1}, BoxBorder);
			text.Draw(canvas, label.x, label_y, At(row.a).ui.heading, Body, Gold);
			continue;
		}
		if (row.type == Row::Type::Header) {
			text.Draw(canvas, label.x, label_y, "Luclin models", Body, Gold);
			Rect male = Scrolled(row.control), female = Scrolled(row.second);
			text.Draw(canvas, male.x, label_y + 2, "Male", Small, Dim);
			text.Draw(canvas, female.x, label_y + 2, "Female", Small, Dim);
			continue;
		}
		if (row.type == Row::Type::Presets) {
			text.Draw(canvas, label.x, label_y, "Set them all", Body, Light);
			Rect on = Scrolled(row.preset_on.rect), off = Scrolled(row.preset_off.rect);
			DrawButton(canvas, text, on, "All Luclin", row.preset_on.hover, row.preset_on.pressed);
			DrawButton(canvas, text, off, "All classic", row.preset_off.hover, row.preset_off.pressed);
			continue;
		}

		const settings::Setting &setting = At(row.a);
		Kind kind = setting.ui.kind;
		bool changed = m_values[row.a] != m_saved[row.a] || (row.b >= 0 && m_values[row.b] != m_saved[row.b]);
		if (kind == Kind::Resolution)
			changed |= m_values[IndexOf("Display", "Height")] != m_saved[IndexOf("Display", "Height")];
		if (changed)
			canvas.Fill({label.x - 10, label.y + label.h / 2 - 3, 6, 6}, Gold);
		int label_room = label.w;
		if (setting.ui.restart) {
			std::string tag = "restart";
			int tag_w = text.Measure(tag, Small).w;
			text.Draw(canvas, label.Right() - tag_w, label_y + 2, tag, Small, Dim);
			label_room -= tag_w + 10;
		}
		bool bad = !m_errors[row.a].empty();
		text.Draw(canvas, label.x, label_y, FitFromStart(text, setting.ui.label, Body, label_room), Body, bad ? Bad : Light);

		Rect control = Scrolled(row.control);
		bool hover = control.Contains(m_mouse_x, m_mouse_y) && m_list.Contains(m_mouse_x, m_mouse_y);
		switch (kind) {
		case Kind::Bool:
			DrawCheckBox(canvas, control, IsOn(row.a), hover);
			if (row.b >= 0) {
				Rect second = Scrolled(row.second);
				DrawCheckBox(canvas, second, IsOn(row.b), second.Contains(m_mouse_x, m_mouse_y));
			}
			break;
		case Kind::Int:
		case Kind::Real: {
			const settings::Ui &ui = setting.ui;
			float value = Number(row.a);
			DrawSlider(canvas, control, ui.high > ui.low ? (value - ui.low) / (ui.high - ui.low) : 0,
				hover || m_drag_row == i);
			char shown[32];
			if (kind == Kind::Int)
				snprintf(shown, sizeof(shown), "%d", static_cast<int>(std::lround(value)));
			else
				snprintf(shown, sizeof(shown), "%.2f", value);
			int vy = control.y + (control.h - text.Measure("Ag", Body).h) / 2;
			text.Draw(canvas, control.Right() + 14, vy, shown, Body, Light);
			break;
		}
		case Kind::Choice:
		case Kind::Skin:
		case Kind::Resolution:
			DrawDropBox(canvas, text, control, ChoiceLabel(row.a), hover, m_drop_row == i);
			break;
		default: {
			bool fixed = kind == Kind::EqDir && m_eq_dir_fixed;
			const char *placeholder = kind == Kind::LoginServer ? "host:port"
			                        : kind == Kind::EqDir       ? "Not set"
			                        : kind == Kind::Folder      ? "Not set (the default)"
			                        : kind == Kind::File        ? "Not set"
			                                                    : "";
			bool focused = m_field_row == i;
			DrawField(canvas, text, control, m_values[row.a], placeholder, focused, focused && caret, bad);
			if (HasBrowse(kind)) {
				Rect browse = Scrolled(row.browse.rect);
				if (fixed) {
					int by = browse.y + (browse.h - text.Measure("Ag", Small).h) / 2;
					text.Draw(canvas, browse.x, by, "Set by --eqdir", Small, Dim);
				}
				else if ((kind == Kind::File ? m_hooks.pick_file : m_hooks.pick_folder))
					DrawButton(canvas, text, browse, "Browse...", row.browse.hover, row.browse.pressed);
			}
			break;
		}
		}
	}
	canvas.ResetClip();

	// The scrollbar, when the page is longer than the list.
	if (int max = MaxScroll(); max > 0) {
		canvas.Fill(m_scrollbar, BoxFill);
		int thumb_h = std::max(30, m_list.h * m_list.h / std::max(1, m_list_h));
		int thumb_y = m_list.y + (m_list.h - thumb_h) * m_scroll / max;
		canvas.Fill({m_scrollbar.x, thumb_y, ScrollW, thumb_h}, m_drag_scroll ? Gold : Border);
	}

	// What the setting does, and the buttons.
	canvas.Fill({m_help.x, m_help.y - 6, m_help.w, 1}, BoxBorder);
	DrawLines(canvas, text, m_help_lines, m_help.x, m_help.y, Small, m_status_bad ? Bad : Dim);
	DrawButton(canvas, text, m_reset.rect, "Reset page", m_reset.hover, m_reset.pressed);
	DrawButton(canvas, text, m_cancel.rect, "Cancel", m_cancel.hover, m_cancel.pressed);
	DrawButton(canvas, text, m_save.rect, Changed() ? "Save *" : "Save", m_save.hover, m_save.pressed);

	// The drop-down list over everything.
	if (m_drop_row >= 0) {
		canvas.Fill(m_drop_rect, BoxFill);
		canvas.Frame(m_drop_rect, BoxFocus);
		int index = m_rows[m_drop_row].a;
		std::string current = At(index).ui.kind == Kind::Resolution ? ResolutionValue() : m_values[index];
		int shown = std::min(static_cast<int>(m_drop_options.size()), DropRows);
		for (int k = 0; k < shown; ++k) {
			int option = m_drop_top + k;
			if (option >= static_cast<int>(m_drop_options.size()))
				break;
			Rect item{m_drop_rect.x + 2, m_drop_rect.y + 2 + k * ItemH, m_drop_rect.w - 4, ItemH};
			if (option == m_drop_hover)
				canvas.Fill(item, ButtonHover);
			int iy = item.y + (item.h - text.Measure("Ag", Small).h) / 2;
			bool is_current = SameValue(current, m_drop_options[option].value);
			text.Draw(canvas, item.x + 8, iy, FitFromStart(text, m_drop_options[option].label, Small, item.w - 16), Small,
				is_current ? Gold : Light);
		}
		if (static_cast<int>(m_drop_options.size()) > DropRows) {
			// Where the shown rows are in the whole list.
			int track_h = m_drop_rect.h - 4;
			int thumb_h = std::max(16, track_h * DropRows / static_cast<int>(m_drop_options.size()));
			int max_top = static_cast<int>(m_drop_options.size()) - DropRows;
			int thumb_y = m_drop_rect.y + 2 + (track_h - thumb_h) * m_drop_top / std::max(1, max_top);
			canvas.Fill({m_drop_rect.Right() - 6, thumb_y, 4, thumb_h}, Border);
		}
	}
}

// ---------------------------------------------------------------- input

bool OptionsScreen::Click(Box &box, const InputEvent &event)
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

void OptionsScreen::SliderTo(int row, int x)
{
	const Row &r = m_rows[row];
	const settings::Ui &ui = At(r.a).ui;
	Rect control = Scrolled(r.control);
	float fraction = static_cast<float>(x - control.x - ThumbW / 2) / std::max(1, control.w - ThumbW);
	SetNumber(r.a, ui.low + std::clamp(fraction, 0.0f, 1.0f) * (ui.high - ui.low));
}

void OptionsScreen::OpenDropDown(int row)
{
	m_drop_row = row;
	m_drop_options = Options(m_rows[row].a);
	m_drop_hover = -1;
	// The current choice in view.
	int index = m_rows[row].a;
	std::string current = At(index).ui.kind == Kind::Resolution ? ResolutionValue() : m_values[index];
	int at = 0;
	for (int i = 0; i < static_cast<int>(m_drop_options.size()); ++i)
		if (SameValue(current, m_drop_options[i].value))
			at = i;
	int max_top = std::max(0, static_cast<int>(m_drop_options.size()) - DropRows);
	m_drop_top = std::clamp(at - DropRows / 2, 0, max_top);
	// Where it goes is Layout's (it's below the box, or above when there's no room).
	Rect control = Scrolled(m_rows[row].control);
	m_drop_rect = {control.x, control.Bottom() + 2, control.w,
		std::min(static_cast<int>(m_drop_options.size()), DropRows) * ItemH + 4};
}

void OptionsScreen::OnEvent(const InputEvent &event)
{
	if (!m_open)
		return;
	if (event.type == InputEvent::Type::Char) {
		if (m_field_row < 0 || event.ch < 32 || event.ch == 127)
			return;
		std::string &value = m_values[m_rows[m_field_row].a];
		if (value.size() < 512)
			AppendUtf8(value, event.ch);
		m_errors[m_rows[m_field_row].a].clear();
		return;
	}
	if (event.type == InputEvent::Type::Key) {
		if (m_field_row >= 0) {
			int index = m_rows[m_field_row].a;
			switch (event.key) {
			case InputEvent::Key::Backspace:
				PopUtf8(m_values[index]);
				m_errors[index].clear();
				break;
			case InputEvent::Key::Enter:
			case InputEvent::Key::Tab:
				CommitField();
				break;
			case InputEvent::Key::Escape:
				m_values[index] = m_field_before;
				m_errors[index].clear();
				m_field_row = -1;
				break;
			default:
				break;
			}
			return;
		}
		if (m_drop_row >= 0) {
			if (event.key == InputEvent::Key::Escape)
				m_drop_row = -1;
			return;
		}
		switch (event.key) {
		case InputEvent::Key::Escape:
			Close();
			break;
		case InputEvent::Key::PageUp:
			ScrollBy(-m_list.h + RowH);
			break;
		case InputEvent::Key::PageDown:
			ScrollBy(m_list.h - RowH);
			break;
		case InputEvent::Key::Up:
			ScrollBy(-RowH);
			break;
		case InputEvent::Key::Down:
			ScrollBy(RowH);
			break;
		default:
			break;
		}
		return;
	}
	if (!event.IsMouse())
		return;

	m_mouse_x = event.x;
	m_mouse_y = event.y;
	const bool down = event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick;
	const bool in_list = m_list.Contains(event.x, event.y);
	auto row_at = [&](int x, int y) {
		if (!m_list.Contains(x, y))
			return -1;
		for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
			int top = m_list.y + m_rows[i].y - m_scroll;
			if (y >= top && y < top + m_rows[i].h)
				return i;
		}
		return -1;
	};

	// The drop-down list takes the mouse while it's open.
	if (m_drop_row >= 0) {
		int shown = std::min(static_cast<int>(m_drop_options.size()), DropRows);
		int item = -1;
		if (m_drop_rect.Contains(event.x, event.y)) {
			int k = (event.y - m_drop_rect.y - 2) / ItemH;
			if (k >= 0 && k < shown)
				item = m_drop_top + k;
		}
		if (event.type == InputEvent::Type::Wheel && m_drop_rect.Contains(event.x, event.y)) {
			int max_top = std::max(0, static_cast<int>(m_drop_options.size()) - DropRows);
			m_drop_top = std::clamp(m_drop_top - event.wheel, 0, max_top);
			return;
		}
		if (event.type == InputEvent::Type::MouseMove) {
			m_drop_hover = item;
			return;
		}
		if (down) {
			if (item >= 0 && item < static_cast<int>(m_drop_options.size()))
				PickOption(m_rows[m_drop_row].a, m_drop_options[item]);
			m_drop_row = -1;
			return;
		}
		return;
	}

	// The buttons (a press and a release on one).
	if (Click(m_save, event)) {
		Save();
		return;
	}
	if (Click(m_cancel, event)) {
		Close();
		return;
	}
	if (Click(m_reset, event)) {
		ResetPage();
		return;
	}
	for (auto &[page, box] : m_tabs) {
		Click(box, event);
		if (down && box.rect.Contains(event.x, event.y)) {
			CommitField();
			if (page != m_page)
				ShowPage(page);
			return;
		}
	}
	for (int i = 0; i < static_cast<int>(m_rows.size()); ++i) {
		Row &row = m_rows[i];
		auto row_click = [&](Box &box) {
			Box scrolled = box;
			scrolled.rect = Scrolled(box.rect);
			bool clicked = Click(scrolled, event) && in_list;
			box.hover = scrolled.hover && in_list;
			box.pressed = scrolled.pressed;
			return clicked;
		};
		if (row.type == Row::Type::Presets) {
			if (row_click(row.preset_on))
				SetLuclin(true);
			if (row_click(row.preset_off))
				SetLuclin(false);
		}
		else if (row.type == Row::Type::Setting && HasBrowse(At(row.a).ui.kind) &&
		         !(At(row.a).ui.kind == Kind::EqDir && m_eq_dir_fixed)) {
			if (row_click(row.browse)) {
				CommitField();
				Browse(row.a);
				return;
			}
		}
	}

	switch (event.type) {
	case InputEvent::Type::MouseMove:
		m_hover_row = row_at(event.x, event.y);
		if (m_drag_row >= 0)
			SliderTo(m_drag_row, event.x);
		if (m_drag_scroll && MaxScroll() > 0) {
			int thumb_h = std::max(30, m_list.h * m_list.h / std::max(1, m_list_h));
			int travel = std::max(1, m_list.h - thumb_h);
			m_scroll = std::clamp(m_drag_scroll_start + (event.y - m_drag_scroll_y) * MaxScroll() / travel, 0, MaxScroll());
		}
		return;
	case InputEvent::Type::MouseUp:
		m_drag_row = -1;
		m_drag_scroll = false;
		return;
	case InputEvent::Type::Wheel: {
		int row = row_at(event.x, event.y);
		if (row >= 0 && m_rows[row].type == Row::Type::Setting) {
			const settings::Ui &ui = At(m_rows[row].a).ui;
			if ((ui.kind == Kind::Int || ui.kind == Kind::Real) &&
				Scrolled(m_rows[row].control).Contains(event.x, event.y)) {
				SetNumber(m_rows[row].a, Number(m_rows[row].a) + event.wheel * ui.step);
				return;
			}
		}
		if (in_list || m_scrollbar.Contains(event.x, event.y))
			ScrollBy(-event.wheel * RowH);
		return;
	}
	default:
		break;
	}
	if (!down)
		return;

	// A press elsewhere ends the typing (keeping what was typed).
	if (m_field_row >= 0 && !Scrolled(m_rows[m_field_row].control).Contains(event.x, event.y))
		CommitField();

	if (m_scrollbar.Contains(event.x, event.y) && MaxScroll() > 0) {
		// The thumb under the mouse, then dragged.
		int thumb_h = std::max(30, m_list.h * m_list.h / std::max(1, m_list_h));
		int travel = std::max(1, m_list.h - thumb_h);
		int thumb_y = m_list.y + travel * m_scroll / MaxScroll();
		if (event.y < thumb_y || event.y >= thumb_y + thumb_h)
			m_scroll = std::clamp((event.y - m_list.y - thumb_h / 2) * MaxScroll() / travel, 0, MaxScroll());
		m_drag_scroll = true;
		m_drag_scroll_y = event.y;
		m_drag_scroll_start = m_scroll;
		return;
	}

	int row = row_at(event.x, event.y);
	if (row < 0 || m_rows[row].type != Row::Type::Setting)
		return;
	Row &r = m_rows[row];
	Kind kind = At(r.a).ui.kind;
	Rect control = Scrolled(r.control);
	switch (kind) {
	case Kind::Bool:
		// The box, or a single checkbox's label.
		if (r.b >= 0 && Scrolled(r.second).Contains(event.x, event.y))
			SetValue(r.b, settings::BoolText(At(r.b), !IsOn(r.b)));
		else if (control.Contains(event.x, event.y) || (r.b < 0 && Scrolled(r.label).Contains(event.x, event.y)))
			SetValue(r.a, settings::BoolText(At(r.a), !IsOn(r.a)));
		break;
	case Kind::Int:
	case Kind::Real:
		if (control.Contains(event.x, event.y)) {
			m_drag_row = row;
			SliderTo(row, event.x);
		}
		break;
	case Kind::Choice:
	case Kind::Skin:
	case Kind::Resolution:
		if (control.Contains(event.x, event.y))
			OpenDropDown(row);
		break;
	default:
		if (control.Contains(event.x, event.y) && m_field_row != row && !(kind == Kind::EqDir && m_eq_dir_fixed)) {
			m_field_row = row;
			m_field_before = m_values[r.a];
		}
		break;
	}
}
