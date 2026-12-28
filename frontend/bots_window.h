#pragma once

// The bots' window (ours: HeadlessClientBots.md): /bot. One of eqgame's own kind, so it moves, sizes,
// minimizes, fades, locks and is kept in the character's layout as the others are; its screen is written here,
// from the skin's own pieces. Five pages: the bots there are and what they're doing, which buffs each casts, the
// groups kept, making a new one, and the brain's log. Each button is a /bot command.
//
// Its background can be made see-through by itself, its text left as it is (the window menu's Alpha takes the
// text along): the log page's slider, kept as [BotsWindow] Background in the character's layout. So are the Bots
// page's Show offline (Offline) and the column it's sorted by (Sort, and SortDown).

#include "bot_groups.h"
#include "bot_hooks.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

class CreationRules;
class SidlDefinitions;
class WindowManager;

// The Bots page's list, a row each.
struct BotRow
{
	std::vector<std::string> cells;
	uint32_t color = 0xffffff;
};
// By a column: levels and percents as numbers, blanks last either way round, and by name where they're the same.
void SortBotRows(std::vector<BotRow> &rows, int column, bool down);

// The kinds of buff one knows, and what it's been told about others: the kind, always, never or auto, the spell and the group's.
struct BuffRow
{
	std::vector<std::string> cells;
	bool can = false; // here and now
};
std::vector<BuffRow> BuffChoices(const BotHooks::Info &bot);
std::string BuffTitle(std::string kind); // "Heal over Time"

class BotsWindow
{
public:
	static constexpr const char *Screen = "BotsWindow";

	struct Host
	{
		std::function<void(const std::string &)> command; // what goes after /bot
		std::function<bool(const std::string &)> member;  // in the player's group
		std::function<std::vector<BotHooks::Note>(uint64_t after)> notes;
		std::function<std::string(const std::string &)> load; // the layout's [BotsWindow]
		std::function<void(const std::string &, const std::string &)> save;
	};

	static void AddDefinitions(SidlDefinitions &defs);
	void Attach(WindowManager &windows, const BotGroups &groups, const CreationRules &rules, Host host); // just built
	void Toggle();
	bool Shown() const;
	void SetBots(const std::vector<BotHooks::Info> &bots);
	void Frame(uint64_t now_ms);
	void ShowGroups(const std::string &select = ""); // they changed
	bool Click(const std::string &window, const std::string &control);
	bool Enter(); // in one of its boxes

private:
	std::string Selected(const char *list) const; // the row's first column
	void ShowBots();
	void ShowBuffs(); // of the one picked on its page
	void ShowBuffBots(); // whom there is to pick there
	const BotHooks::Info *BuffsBot() const;
	std::string BuffPicked() const; // the kind, as /bot buffs has it
	void SortBy(int column); // the other way round if it's by that already
	void ShowOffline(bool show);
	void Keep(const char *key, const std::string &value);
	void ShowRaces();
	void ShowLog(bool again);
	void EnableButtons();
	void SaveGroup();
	void MakeBot();

	WindowManager *m_windows = nullptr;
	const BotGroups *m_groups = nullptr;
	const CreationRules *m_rules = nullptr;
	Host m_host;
	std::vector<BotHooks::Info> m_bots;
	bool m_offline = true; // those that aren't in the game are listed too
	std::vector<std::string> m_buff_bots; // whom the Buffs page's list has: Name (Class)
	std::string m_buff_bot, m_buff_next;  // the one it shows, and the one clicked on the Bots page, until it's there to show
	int m_sort = -1;       // the column; -1 as they were made
	bool m_sort_down = false;
	std::deque<BotHooks::Note> m_notes;
	uint64_t m_note = 0; // the last one's serial
	uint64_t m_log_ms = 0;
	bool m_log_follows = true; // it's at its end, and stays there
	int m_log_pos = 0;         // where it was scrolled to last frame
	std::string m_log_who;     // "" everyone
	bool m_filtered = false;
	int m_background = 100, m_saved_background = 100;
	uint64_t m_background_ms = 0; // when the slider last moved
};
