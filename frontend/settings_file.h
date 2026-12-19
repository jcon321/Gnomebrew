#pragma once

// Gnomebrew.ini: every setting, its default and what it does. A new file is written with each
// key under a comment saying what its values do and its default (the raw value, as the file holds
// it); a key missing from an existing file is added the same way, and the rest of the file (the
// player's own comments too) is left as it is.
//
// The same table is the start screen's OPTIONS screen (ours, `options_screen.*`): each key says
// which page it's on, what control sets it and whether it waits for Gnomebrew to start again, so a
// key added here shows up there too (parser_tests checks every key says where it goes).

#include "character_model.h"

#include <cstddef>
#include <string>
#include <string_view>

class IniFile;

namespace settings
{
	// The OPTIONS screen's pages, in order: eqgame's Options window's tabs that have keys here
	// (General, Display, Mouse, Filters; not Keyboard's [KeyMaps] or Colors' [TextColors]), then ours,
	// then the debug menu's. Hidden: only kept in the file (state Gnomebrew writes itself, like
	// LastCharSel or Single Player's passwords). Unset: a key nobody placed yet.
	enum class Page { Unset, Hidden, General, Display, Mouse, Filters, Gnomebrew, Debug };
	constexpr Page Pages[] = {Page::General, Page::Display, Page::Mouse, Page::Filters, Page::Gnomebrew, Page::Debug};
	const char *PageName(Page page);

	enum class Kind
	{
		Bool,        // a checkbox; written as the default is spelled (1/0, TRUE/FALSE, true/false)
		Int,         // a slider, low..high
		Real,        // a slider, low..high by step, written as "%f"
		Choice,      // a drop-down of `choices`
		Text,        // a text field
		Folder,      // a text field and Browse (a folder)
		File,        // a text field and Browse (a file)
		Resolution,  // [Display] Width (Height goes with it): the host's video modes
		LoginServer, // host:port, checked as the setup panel checks it
		EqDir,       // the TAKP folder, checked as the setup panel checks it
		Skin,        // a folder of the EQ folder's uifiles
	};

	struct Choice
	{
		const char *value, *label;
	};

	// A run of entries in a table (the project's C++17 has no std::span).
	template <typename T>
	struct List
	{
		const T *items = nullptr;
		size_t count = 0;
		constexpr List() = default;
		constexpr List(const T *first, size_t n) : items(first), count(n) {}
		template <size_t N>
		constexpr List(const T (&array)[N]) : items(array), count(N)
		{
		}
		const T *begin() const { return items; }
		const T *end() const { return items + count; }
		const T *data() const { return items; }
		size_t size() const { return count; }
		const T &operator[](size_t i) const { return items[i]; }
	};

	struct Ui
	{
		Page page = Page::Unset;
		Kind kind = Kind::Text;
		const char *label = "";
		float low = 0, high = 0, step = 1;
		List<Choice> choices;
		bool restart = false; // read once as Gnomebrew starts: Save offers to start it again
		int column = 0;       // 1: a second checkbox on the row before it (the same label), as Female
		const char *heading = nullptr; // a heading over this key's row, starting a group on its page
	};

	struct Setting
	{
		const char *section, *key, *value;
		const char *comment; // lines split at \n; empty: none (it goes right under the key above)
		Ui ui;
	};

	// Every key, in the OPTIONS screen's order (pages in turn); the file keeps it within each section.
	List<Setting> All();
	const Setting *Find(std::string_view section, std::string_view key);
	// What the setting does: its own comment, or the one of the key above it that has one (the
	// Luclin model pairs, and Height under Width, share one), on one line.
	std::string Help(const Setting &setting);
	// A checkbox's value as the default spells it: 1/0, TRUE/FALSE or true/false.
	std::string BoolText(const Setting &setting, bool on);
	// What the file's value means for a checkbox: T, t or 1 first is on; empty is the default.
	bool BoolValue(const Setting &setting, const std::string &value);
}

// False when the file can't be written (`error` says why).
bool WriteDefaultSettings(const std::string &path, std::string &error);

// [Defaults]' UseLuclin<Race><Male|Female> and friends (UseLuclinElementals, AllLuclinPcModelsOff,
// LoadVeliousArmorsWithLuclin, LoadOldSkeletons), as eqclient.ini spells them: TRUE or 1 is on.
render::LuclinModels ReadLuclinModels(const IniFile &ini);
