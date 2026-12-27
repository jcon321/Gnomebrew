#pragma once

// The quest journal (ours, SINGLE PLAYER only: QuestJournal in Gnomebrew.ini): what the server's quest scripts do,
// as pages to click through. /journal opens it, and so does QUEST ITEM in the item display. eqgame has none of it.
//
// QuestPages makes the pages, of quest_data.h's tables. Each has an address, which its links carry
// (WNDNOTIFY="0,quest item 1234"):
//   home                what there is, by letter, and this zone's
//   look ID             no page: the zone's asked for the item, as a click on a link in the chat does, for the
//                       item display
//   item ID, npc N      an item: who wants it, who gives it, where else it's from; an NPC: all it does
//   zone NAME           a zone's NPCs
//   steps ID            every step to an item, first to last: each one's reward is handed in at another
//   rewards A, wanted A, npcs A, zones   the lists: rewards nobody wants any further (a quest is called after
//                       its last one: the scripts have no names for them), what's handed in, NPCs, zones
//   carried             what the player has for a quest, and what can be handed in now
//   find TEXT           items, NPCs and zones with that in their names
// Faction and the quest flags (qglobals) aren't sent to the client: they're told as conditions, not as progress.

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

class SidlDefinitions;
class WindowManager;

namespace QuestPages
{
	struct Player
	{
		std::string name, zone; // the zone's short name
		int class_id = 0, race = 0, level = 0;
		std::map<int, int> carried, banked; // by item id, how many
	};
	enum class Label { None, Reward, QuestItem };

	Label ItemLabel(int item);
	// What the item display says for one, a link to its page; "" for none.
	std::string ItemLink(int item);
	// "" for an address there's no page for. `hide`: phrases and rewards aren't told, but there's a link to do so.
	std::string Page(const std::string &address, const Player &player, bool hide);
	// The page a link's value goes to; "" when it isn't the journal's.
	std::string Address(const std::string &notify);
}

class QuestJournal
{
public:
	static constexpr const char *Screen = "QuestJournalWindow";

	struct Host
	{
		std::function<QuestPages::Player()> player;
		std::function<void(bool hide)> save_hide;
		std::function<void(int item, const std::string &name)> look; // the item in the item display
	};

	static void AddDefinitions(SidlDefinitions &defs);
	void Attach(WindowManager &windows, bool hide, Host host); // just built
	void Toggle();
	void Open(const std::string &address);
	bool Click(const std::string &window, const std::string &control); // also a QUEST ITEM in the item display
	bool Enter();                                                       // in its search box
	void Frame(uint64_t now_ms);

private:
	struct Visit
	{
		std::string address;
		int scroll = 0;
		bool revealed = false; // its "show them" clicked
	};
	void Show(bool keep_scroll);
	void Find();
	void SetHide(bool hide);

	WindowManager *m_windows = nullptr;
	Host m_host;
	bool m_hide = false;
	std::vector<Visit> m_visits; // the last is the one showing
	QuestPages::Player m_player; // as the page was made for
	uint64_t m_checked_ms = 0;
};
