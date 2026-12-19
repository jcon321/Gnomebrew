#pragma once

// Gnomebrew's OPTIONS screen (ours, not eqmain's): the start screen's OPTIONS button. eqmain's was
// the Luclin models by race and sex and the texture and memory settings
// (handleModelPreferencesOptionsScreen, ShowGraphicsAndMemorySettingsDialog); ours sets every
// Gnomebrew.ini key the settings table puts on a page (settings_file.h), each with the control the
// table names, in PanelStyle's look over the whole window.
//
// It works on a copy of the file's values: Save hands what changed to `on_save` (the front end
// writes it and applies what it can), Cancel and Escape drop it. Keys read only as Gnomebrew starts
// carry a "restart" note; the front end offers to start again when one of them changed.

#include "canvas.h"
#include "panel_style.h"
#include "settings_file.h"
#include "text.h"
#include "widgets.h"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

class IniFile;

class OptionsScreen
{
public:
	struct Hooks
	{
		// The host's folder and file pickers (empty: cancelled), starting at `current`; unset: no
		// Browse.
		std::function<std::string(const std::string &current)> pick_folder;
		std::function<std::string(const std::string &current)> pick_file;
		// The resolutions the host can switch to (width, height), and the UI skins (the EQ folder's
		// uifiles folders).
		std::function<std::vector<std::pair<int, int>>()> resolutions;
		std::function<std::vector<std::string>()> skins;
	};
	struct Change
	{
		const settings::Setting *setting;
		std::string value;
	};

	// The values as `ini` has them (a missing key: its default). `eq_dir_fixed`: --eqdir gave the
	// folder, so it's shown and not changed.
	void Open(const IniFile &ini, Hooks hooks, bool eq_dir_fixed);
	void Close();
	bool IsOpen() const { return m_open; }

	// Over the whole window; laid out again each frame (its size follows the window).
	void Layout(int window_w, int window_h, TextRenderer &text);
	void Draw(Canvas &canvas, TextRenderer &text, uint64_t now_ms);
	// Everything goes here while it's open.
	void OnEvent(const InputEvent &event);

	// Save: what changed, in the table's order (the screen closes after).
	std::function<void(const std::vector<Change> &)> on_save;

	// For the preview tool: the page, where things are (window pixels; empty when not on the page
	// or scrolled out), and what a key holds now.
	settings::Page CurrentPage() const { return m_page; }
	void ShowPage(settings::Page page);
	Rect TabRect(settings::Page page) const;
	Rect ControlRect(const char *section, const char *key, int column = 0) const;
	Rect SaveRect() const { return m_save.rect; }
	Rect CancelRect() const { return m_cancel.rect; }
	Rect ResetRect() const { return m_reset.rect; }
	Rect ListRect() const { return m_list; }
	Rect DropDownRect() const { return m_drop_row >= 0 ? m_drop_rect : Rect{}; } // its rows ItemH apart
	static constexpr int DropItemH = 30;
	std::string Value(const char *section, const char *key) const;
	bool Changed() const;
	const std::string &Status() const { return m_status; }

private:
	struct Box
	{
		Rect rect;
		bool hover = false, pressed = false;
	};
	struct Row
	{
		enum class Type { Setting, Header, Presets, Heading } type = Type::Setting; // Heading: a Ui::heading
		int a = -1, b = -1; // settings::All() indexes: the setting, and a second checkbox's
		int y = 0, h = 0;   // from the list's top, unscrolled
		Rect label, control, second; // unscrolled, in the list's coordinates
		Box browse, preset_on, preset_off;
	};

	void BuildRows();
	const settings::Setting &At(int index) const { return settings::All()[index]; }
	int IndexOf(const char *section, const char *key) const;
	Rect Scrolled(const Rect &rect) const;
	bool RowVisible(const Row &row) const;
	int MaxScroll() const;
	void ScrollBy(int pixels);

	// The values.
	void SetValue(int index, const std::string &value);
	bool IsOn(int index) const;
	float Number(int index) const;
	void SetNumber(int index, float value);
	struct Option
	{
		std::string value, label;
	};
	std::vector<Option> Options(int index) const; // a drop-down's
	std::string ChoiceLabel(int index) const;
	void PickOption(int index, const Option &option);
	std::string ResolutionValue() const; // "<width>x<height>"
	void CommitField();
	void Browse(int index);
	void ResetPage();
	void SetLuclin(bool on);
	void Save();

	// Input.
	bool Click(Box &box, const InputEvent &event); // a button's press and release on it
	void SliderTo(int row, int x);
	void OpenDropDown(int row);

	bool m_open = false;
	Hooks m_hooks;
	bool m_eq_dir_fixed = false;
	std::vector<std::string> m_values, m_saved; // by settings::All() index
	std::vector<std::string> m_errors;          // what's wrong with a typed value (empty: nothing)
	settings::Page m_page = settings::Page::General;
	std::vector<Row> m_rows;
	int m_scroll = 0, m_list_h = 0;
	int m_hover_row = -1;
	int m_mouse_x = -1, m_mouse_y = -1;
	std::string m_status;
	bool m_status_bad = false;

	// Layout's, in window pixels.
	Rect m_rect, m_list, m_help, m_scrollbar;
	std::vector<std::pair<settings::Page, Box>> m_tabs;
	Box m_save, m_cancel, m_reset;
	int m_label_w = 0, m_title_y = 0;
	std::vector<PanelStyle::Line> m_help_lines;

	// The text field being typed in (a row; -1: none), and what it held before.
	int m_field_row = -1;
	std::string m_field_before;
	// A slider being dragged (a row; -1: none), the scrollbar being dragged.
	int m_drag_row = -1;
	bool m_drag_scroll = false;
	int m_drag_scroll_y = 0, m_drag_scroll_start = 0;
	// The drop-down list open (a row; -1: none): its choices, where it is, the one under the mouse.
	int m_drop_row = -1;
	std::vector<Option> m_drop_options;
	Rect m_drop_rect;
	int m_drop_top = 0, m_drop_hover = -1;
};
