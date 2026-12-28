#include "bots_window.h"

#include "creation_rules.h"
#include "sidl.h"
#include "sidl_xml.h"
#include "window_manager.h"
#include "world_client.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <utility>

namespace
{
	constexpr size_t LogLines = 200;
	constexpr uint32_t Gray = 0x808080, White = 0xffffff, Green = 0x80ff80, Yellow = 0xffff80;
	constexpr const char *BotList = "BOTW_Bots", *GroupList = "BOTW_Groups", *BuffList = "BOTW_Buffs", *Log = "BOTW_Log";

	std::string Xml()
	{
		using SidlXml::Anchors, SidlXml::Box, SidlXml::Button, SidlXml::Checkbox, SidlXml::Combo, SidlXml::Fill, SidlXml::Head, SidlXml::Label,
			SidlXml::List, SidlXml::Page;
		std::string x = "<?xml version=\"1.0\"?>\n<XML ID=\"EQInterfaceDefinitionLanguage\">\n";
		// The bots.
		x += List(BotList, 92, {{"Name", 78}, {"Lvl", 28}, {"Class", 78}, {"HP", 34}, {"Mana", 40}, {"Orders", 104}, {"Doing", 160}, {"Zone", 200}});
		x += Button("BOTW_Login", "Log in", "Brings the bot into the game, where it was left", {2, 89, 58, 20});
		x += Button("BOTW_Invite", "Invite", "Into your group: it has to be in your zone", {62, 89, 58, 20});
		x += Button("BOTW_Come", "Come", "Brings the bot to you, from any zone", {122, 89, 58, 20});
		x += Button("BOTW_Sync", "Sync", "Up to your level, with your keys and zone flags", {182, 89, 58, 20});
		x += Button("BOTW_Switch", "Switch", "You become that bot, and it plays the one you were", {242, 89, 58, 20});
		x += Button("BOTW_Camp", "Camp", "Sends the bot out of the game", {302, 89, 58, 20});
		x += Button("BOTW_DeleteBot", "Delete", "Deletes the bot's character for good; asks first", {362, 89, 58, 20});
		x += Checkbox("BOTW_Offline", "Show offline", "Lists the bots that aren't in the game too", {428, 89, 108, 20});
		auto orders = [&](const std::string &all, int y) {
			x += Button("BOTW_Stay" + all, "Stay", "Stays where it is, and fights only what comes near", {62, y, 58, 20});
			x += Button("BOTW_Follow" + all, "Follow", "Follows you again", {122, y, 58, 20});
			x += Button("BOTW_Active" + all, "Active", "Fights, heals and all", {182, y, 58, 20});
			x += Button("BOTW_Permissive" + all, "Permissive", "Keeps out of fights, but heals and buffs", {242, y, 74, 20});
			x += Button("BOTW_Passive" + all, "Passive", "No fighting, and no spells", {318, y, 58, 20});
		};
		x += Label("BOTW_OrderLabel", "Orders:", {6, 64, 54, 16});
		orders("", 67);
		x += Label("BOTW_AllLabel", "All:", {6, 42, 54, 16});
		x += Button("BOTW_InviteAll", "Invite", "Every bot in your zone, into your group", {62, 45, 58, 20});
		x += Button("BOTW_ComeAll", "Come", "Brings every bot in the game to you", {122, 45, 58, 20});
		x += Button("BOTW_SyncAll", "Sync", "Every bot up to your level", {182, 45, 58, 20});
		x += Button("BOTW_BuffAll", "Buff", "All the buffs they can cast, now", {242, 45, 58, 20});
		x += Button("BOTW_CampAll", "Camp", "Sends every bot out of the game", {302, 45, 58, 20});
		orders("All", 23);
		x += Page("BOTW_BotsPage", "Bots", {BotList, "BOTW_Login", "BOTW_Invite", "BOTW_Come", "BOTW_Sync", "BOTW_Switch", "BOTW_Camp", "BOTW_DeleteBot", "BOTW_Offline",
			"BOTW_OrderLabel", "BOTW_Stay", "BOTW_Follow", "BOTW_Active", "BOTW_Permissive", "BOTW_Passive",
			"BOTW_AllLabel", "BOTW_InviteAll", "BOTW_ComeAll", "BOTW_SyncAll", "BOTW_BuffAll", "BOTW_CampAll",
			"BOTW_StayAll", "BOTW_FollowAll", "BOTW_ActiveAll", "BOTW_PermissiveAll", "BOTW_PassiveAll"});
		// Who casts what.
		x += List(BuffList, 48, {{"Buff", 112}, {"Cast", 50}, {"Spell", 190}, {"Group spell", 300}});
		x += Label("BOTW_BuffLabel", "Bot:", {6, 20, 30, 16});
		x += Button("BOTW_BuffAlways", "Always", "Casts it before any other bot does; a resist or a rune on everyone, needed or not", {2, 45, 70, 20});
		x += Button("BOTW_BuffAuto", "Auto", "As the bots see fit: whoever does it best, for whoever needs it", {74, 45, 70, 20});
		x += Button("BOTW_BuffNever", "Never", "Leaves it to others, or to nobody", {146, 45, 70, 20});
		x += Combo("BOTW_BuffBot", "Whose buffs to show", {38, 24, 220, 22});
		x += Page("BOTW_BuffsPage", "Buffs", {BuffList, "BOTW_BuffAlways", "BOTW_BuffAuto", "BOTW_BuffNever", "BOTW_BuffLabel", "BOTW_BuffBot"});
		// The groups kept.
		x += List(GroupList, 48, {{"Group", 130}, {"Bots", 500}});
		x += Button("BOTW_Recall", "Recall", "Logs its bots in, brings them to you and invites them", {2, 45, 88, 20});
		x += Button("BOTW_Delete", "Delete", "Forgets the group (not the bots)", {92, 45, 88, 20});
		x += Label("BOTW_GroupLabel", "Name:", {6, 20, 36, 16});
		x += Box("BOTW_GroupName", {44, 24, 136, 22});
		x += Button("BOTW_Save", "Save my group", "Keeps the bots that are in your group now, under this name", {184, 23, 100, 20});
		x += Page("BOTW_GroupsPage", "Groups", {GroupList, "BOTW_Recall", "BOTW_Delete", "BOTW_GroupLabel", "BOTW_GroupName", "BOTW_Save"});
		// A new one.
		x += Label("BOTW_NameLabel", "Name:", {8, 14, 50, 16, true});
		x += Box("BOTW_NewName", {60, 10, 150, 22, true});
		x += Label("BOTW_ClassLabel", "Class:", {8, 42, 50, 16, true});
		x += Combo("BOTW_Class", "What the bot will be", {60, 38, 150, 22, true});
		x += Label("BOTW_RaceLabel", "Race:", {8, 70, 50, 16, true});
		x += Combo("BOTW_Race", "The races that can be that class", {60, 66, 150, 22, true});
		x += Button("BOTW_Make", "Make bot", "Makes the bot, and brings it to you", {60, 96, 100, 20, true});
		// Its combo boxes' lists go over whatever's drawn before them.
		x += Page("BOTW_NewPage", "New", {"BOTW_NameLabel", "BOTW_NewName", "BOTW_ClassLabel", "BOTW_RaceLabel", "BOTW_Make", "BOTW_Race",
			"BOTW_Class"});
		// The log.
		x += Head("STMLbox", Log) + "<Font>3</Font><DrawTemplate>WDT_Inner</DrawTemplate>" + Fill(26) +
			"<Style_Border>true</Style_Border><Style_VScroll>true</Style_VScroll></STMLbox>\n";
		x += Combo("BOTW_Who", "Whose doings to show", {2, 24, 120, 22});
		x += Label("BOTW_BackLabel", "Background:", {130, 20, 78, 16});
		x += Head("Slider", "BOTW_Background") + Anchors({210, 22, 100, 20}) +
			"<TooltipReference>How solid this window's background is; the text stays as it is</TooltipReference>"
			"<SliderArt>SDT_DefSlider</SliderArt></Slider>\n";
		x += Page("BOTW_LogPage", "Log", {Log, "BOTW_Who", "BOTW_BackLabel", "BOTW_Background"});

		x += Head("TabBox", "BOTW_Tabs") + "<RelativePosition>true</RelativePosition><AutoStretch>true</AutoStretch>"
			"<RightAnchorToLeft>false</RightAnchorToLeft><BottomAnchorToTop>false</BottomAnchorToTop>"
			"<TabBorderTemplate>FT_DefTabBorder</TabBorderTemplate><PageBorderTemplate>FT_DefPageBorder</PageBorderTemplate>"
			"<Pages>BOTW_BotsPage</Pages><Pages>BOTW_BuffsPage</Pages><Pages>BOTW_GroupsPage</Pages><Pages>BOTW_NewPage</Pages><Pages>BOTW_LogPage</Pages></TabBox>\n";
		x += std::string("<Screen item=\"") + BotsWindow::Screen + "\"><RelativePosition>false</RelativePosition><Location><X>120</X><Y>90</Y></Location>"
			"<Size><CX>560</CX><CY>320</CY></Size><Text>Bots</Text><Style_Transparent>false</Style_Transparent>"
			"<DrawTemplate>WDT_Rounded</DrawTemplate><Style_Titlebar>true</Style_Titlebar><Style_Closebox>true</Style_Closebox>"
			"<Style_Minimizebox>true</Style_Minimizebox><Style_Border>true</Style_Border><Style_Sizable>true</Style_Sizable>"
			"<Pieces>BOTW_Tabs</Pieces></Screen>\n</XML>\n";
		return x;
	}

	std::string OrdersText(const BotOrders &orders)
	{
		std::string stance = orders.stance == BotStance::Active ? "active" : orders.stance == BotStance::Passive ? "passive" : "permissive";
		return stance + (orders.stay ? ", stay" : "");
	}

	std::string Escaped(const std::string &text)
	{
		std::string out;
		for (char c : text)
			out += c == '<' ? "&LT;" : c == '>' ? "&GT;" : c == '&' ? "&AMP;" : std::string(1, c);
		return out;
	}

	std::string Clock(uint64_t ms) // a steady_clock time, as the wall clock had it
	{
		using namespace std::chrono;
		auto ago = steady_clock::now().time_since_epoch() - milliseconds(ms);
		std::time_t when = system_clock::to_time_t(system_clock::now() - duration_cast<system_clock::duration>(ago));
		char text[16] = "";
		if (const std::tm *local = std::localtime(&when))
			std::strftime(text, sizeof(text), "%H:%M:%S", local);
		return text;
	}
}

void SortBotRows(std::vector<BotRow> &rows, int column, bool down)
{
	const bool number = column == 1 || column == 3 || column == 4;
	auto text = [](const BotRow &row, int c) {
		std::string out = c >= 0 && c < static_cast<int>(row.cells.size()) ? row.cells[c] : "";
		for (char &ch : out)
			ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
		return out;
	};
	std::stable_sort(rows.begin(), rows.end(), [&](const BotRow &a, const BotRow &b) {
		const std::string x = text(a, column), y = text(b, column);
		if (x.empty() != y.empty())
			return y.empty();
		const int order = number ? std::atoi(x.c_str()) - std::atoi(y.c_str()) : x.compare(y);
		return order != 0 ? (down ? order > 0 : order < 0) : text(a, 0) < text(b, 0);
	});
}

std::string BuffTitle(std::string kind)
{
	for (size_t i = 0; i < kind.size(); ++i)
		if ((i == 0 || kind[i - 1] == ' ') && kind.compare(i, 5, "over ") != 0)
			kind[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(kind[i])));
	return kind;
}

std::vector<BuffRow> BuffChoices(const BotHooks::Info &bot)
{
	std::vector<BuffRow> rows;
	auto choice = [&](const std::string &kind) {
		auto it = bot.orders.buffs.find(kind);
		return it == bot.orders.buffs.end() ? "auto" : it->second ? "always" : "never";
	};
	for (const BotHooks::Buff &buff : bot.buffs)
		rows.push_back({{BuffTitle(buff.kind), choice(buff.kind), buff.one, buff.group}, buff.can});
	for (const auto &told : bot.orders.buffs) { // it hasn't the spell
		const std::string &kind = told.first;
		if (std::none_of(bot.buffs.begin(), bot.buffs.end(), [&](const BotHooks::Buff &b) { return b.kind == kind; }))
			rows.push_back({{BuffTitle(kind), choice(kind), "", ""}, false});
	}
	return rows;
}

void BotsWindow::AddDefinitions(SidlDefinitions &defs)
{
	if (defs.WindowTemplate("WDT_Rounded") && !defs.Piece(Screen))
		defs.LoadText(Xml(), Screen);
}

void BotsWindow::Attach(WindowManager &windows, const BotGroups &groups, const CreationRules &rules, Host host)
{
	m_windows = &windows;
	m_groups = &groups;
	m_rules = &rules;
	m_host = std::move(host);
	m_log_ms = 0;
	m_notes.clear();
	m_note = 0;
	m_log_follows = true;
	m_log_who.clear();
	m_filtered = false;
	SidlWindow *wnd = windows.Find(Screen);
	if (!wnd)
		return;
	for (const char *id : {BotList, GroupList, BuffList})
		if (SidlWindow::Control *list = wnd->Find(id)) {
			list->header_color = 0x8aa3ff; // the raid window's
			list->select_color = 0x304070; // offline bots are gray
			list->column_sizing = true;
		}
	auto kept_as = [&](const char *key) { return m_host.load ? m_host.load(key) : std::string(); };
	if (SidlWindow::Control *list = wnd->Find(BotList)) {
		list->justification = {0, 1, 0, 1, 1, 0, 0, 0};
		list->column_clicks = true;
		const std::string sort = kept_as("Sort");
		m_sort = sort.empty() ? -1 : std::clamp(std::atoi(sort.c_str()), -1, static_cast<int>(list->columns.size()) - 1);
		m_sort_down = kept_as("SortDown") == "1";
	}
	ShowOffline(kept_as("Offline") != "0");
	if (SidlWindow::Control *box = wnd->Find("BOTW_GroupName"))
		box->max_chars = BotGroups::MaxName;
	if (SidlWindow::Control *box = wnd->Find("BOTW_NewName")) {
		box->max_chars = 15;
		box->edit_filter = 1; // letters
	}
	if (SidlWindow::Control *combo = wnd->Find("BOTW_Class")) {
		combo->choices.clear();
		for (uint8_t id : CreationRules::ClassButtons)
			combo->choices.push_back(ClassName(id));
		combo->choice = 0;
	}
	if (SidlWindow::Control *combo = wnd->Find("BOTW_Who"))
		combo->choices = {"Everyone", "The brain"};
	const std::string kept = kept_as("Background");
	m_background = m_saved_background = kept.empty() ? 100 : std::clamp(std::atoi(kept.c_str()), 0, 100);
	if (SidlWindow::Control *slider = wnd->Find("BOTW_Background")) {
		slider->slider_ticks = 101;
		wnd->SetSlider(*slider, m_background);
	}
	wnd->SetBackgroundAlpha(m_background * 255 / 100);
	ShowRaces();
	ShowGroups();
	EnableButtons();
}

bool BotsWindow::Shown() const
{
	return m_windows && m_windows->Shown(Screen);
}

void BotsWindow::Toggle()
{
	if (!m_windows)
		return;
	m_windows->Toggle(Screen);
	if (Shown())
		m_windows->Raise(Screen);
	m_log_ms = 0;
}

std::string BotsWindow::Selected(const char *id) const
{
	const SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	const SidlWindow::Control *list = wnd ? wnd->Find(id) : nullptr;
	if (!list || list->selected_row < 0 || list->selected_row >= static_cast<int>(list->rows.size()) || list->rows[list->selected_row].empty())
		return "";
	return list->rows[list->selected_row][0];
}

void BotsWindow::SetBots(const std::vector<BotHooks::Info> &bots)
{
	m_bots = bots;
	ShowBots();
}

void BotsWindow::ShowBots()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	SidlWindow::Control *list = wnd ? wnd->Find(BotList) : nullptr;
	if (!list)
		return;
	const std::string selected = Selected(BotList);
	list->rows.clear();
	list->row_colors.clear();
	list->selected_row = -1;
	std::vector<BotRow> rows;
	for (const BotHooks::Info &bot : m_bots) {
		if (!bot.online && !m_offline)
			continue;
		const bool here = bot.online && bot.zone != 0;
		auto percent = [&](int value) { return here && value >= 0 ? std::to_string(value) + "%" : std::string(); };
		rows.push_back({{bot.name, bot.level > 0 ? std::to_string(bot.level) : "", bot.class_id > 0 ? ClassName(static_cast<uint8_t>(bot.class_id)) : "",
			percent(bot.hp), percent(bot.mana), bot.online && !bot.you ? OrdersText(bot.orders) : "", bot.you ? "played by you" : bot.doing, bot.place},
			!bot.online ? Gray : bot.you || m_host.member(bot.name) ? Green : bot.zone == 0 ? Yellow : White});
	}
	if (m_sort >= 0)
		SortBotRows(rows, m_sort, m_sort_down);
	for (BotRow &row : rows) {
		if (row.cells[0] == selected)
			list->selected_row = static_cast<int>(list->rows.size());
		list->rows.push_back(std::move(row.cells));
		list->row_colors.push_back(row.color);
	}
	wnd->UpdateListScroll(*list);
	// Whose doings: the bots in the game, whatever was picked still so.
	if (SidlWindow::Control *who = wnd->Find("BOTW_Who"); who && !who->list_open) {
		std::vector<std::string> names = {"Everyone", "The brain"};
		for (const BotHooks::Info &bot : m_bots)
			if (bot.online)
				names.push_back(bot.name);
		std::string now = who->choice >= 0 && who->choice < static_cast<int>(who->choices.size()) ? who->choices[who->choice] : names[0];
		auto at = std::find(names.begin(), names.end(), now);
		if (at == names.end())
			at = names.insert(names.end(), now);
		who->choice = static_cast<int>(at - names.begin());
		who->choices = names;
	}
	ShowBuffBots();
	ShowBuffs();
	EnableButtons();
}

void BotsWindow::ShowBuffBots()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	SidlWindow::Control *who = wnd ? wnd->Find("BOTW_BuffBot") : nullptr;
	if (!who || who->list_open)
		return;
	m_buff_bots.clear();
	who->choices.clear();
	for (const BotHooks::Info &bot : m_bots)
		if (bot.online && !bot.you && !bot.buffs.empty()) {
			m_buff_bots.push_back(bot.name);
			who->choices.push_back(bot.name + (bot.class_id > 0 ? std::string(" (") + ClassName(static_cast<uint8_t>(bot.class_id)) + ")" : ""));
		}
	auto there = [&](const std::string &name) { return std::find(m_buff_bots.begin(), m_buff_bots.end(), name); };
	if (there(m_buff_next) != m_buff_bots.end())
		m_buff_bot = std::exchange(m_buff_next, "");
	else if (!m_buff_bots.empty() && there(m_buff_bot) == m_buff_bots.end())
		m_buff_bot = m_buff_bots[0];
	who->choice = m_buff_bots.empty() ? -1 : static_cast<int>(there(m_buff_bot) - m_buff_bots.begin());
}

const BotHooks::Info *BotsWindow::BuffsBot() const
{
	if (std::find(m_buff_bots.begin(), m_buff_bots.end(), m_buff_bot) == m_buff_bots.end())
		return nullptr;
	for (const BotHooks::Info &bot : m_bots)
		if (bot.name == m_buff_bot)
			return &bot;
	return nullptr;
}

std::string BotsWindow::BuffPicked() const
{
	std::string kind = Selected(BuffList);
	for (char &c : kind)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return kind;
}

void BotsWindow::ShowBuffs()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	SidlWindow::Control *list = wnd ? wnd->Find(BuffList) : nullptr;
	if (!list)
		return;
	const std::string selected = Selected(BuffList);
	list->rows.clear();
	list->row_colors.clear();
	list->selected_row = -1;
	if (const BotHooks::Info *bot = BuffsBot())
		for (BuffRow &row : BuffChoices(*bot)) {
			if (row.cells[0] == selected)
				list->selected_row = static_cast<int>(list->rows.size());
			list->row_colors.push_back(!row.can || row.cells[1] == "never" ? Gray : row.cells[1] == "always" ? Green : White);
			list->rows.push_back(std::move(row.cells));
		}
	wnd->UpdateListScroll(*list);
}

void BotsWindow::Keep(const char *key, const std::string &value)
{
	if (m_host.save)
		m_host.save(key, value);
}

void BotsWindow::SortBy(int column)
{
	m_sort_down = column == m_sort && !m_sort_down;
	m_sort = column;
	Keep("Sort", std::to_string(m_sort));
	Keep("SortDown", m_sort_down ? "1" : "0");
	ShowBots();
}

void BotsWindow::ShowOffline(bool show)
{
	m_offline = show;
	SidlWindow *wnd = m_windows->Find(Screen);
	if (SidlWindow::Control *box = wnd ? wnd->Find("BOTW_Offline") : nullptr) {
		box->checked = show;
		box->decal = show ? "A_CheckBoxPressed" : "A_CheckBoxNormal";
	}
}

void BotsWindow::EnableButtons()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd)
		return;
	auto enable = [&](const char *id, bool on) {
		if (SidlWindow::Control *button = wnd->Find(id))
			button->enabled = on;
	};
	const std::string name = Selected(BotList);
	const BotHooks::Info *bot = nullptr;
	bool any = false;
	for (const BotHooks::Info &b : m_bots) {
		if (b.name == name)
			bot = &b;
		any |= b.online && b.zone != 0 && !b.you;
	}
	const bool here = bot && bot->online && bot->zone != 0 && !bot->you;
	enable("BOTW_Login", bot && !bot->online);
	enable("BOTW_Invite", here && !m_host.member(name));
	for (const char *id : {"BOTW_Come", "BOTW_Sync", "BOTW_Switch"})
		enable(id, here);
	enable("BOTW_Camp", bot && bot->online && !bot->you && !bot->deleting);
	enable("BOTW_DeleteBot", bot && bot->made && !bot->you && !bot->deleting);
	for (const char *id : {"BOTW_InviteAll", "BOTW_ComeAll", "BOTW_SyncAll", "BOTW_BuffAll", "BOTW_CampAll", "BOTW_StayAll", "BOTW_FollowAll", "BOTW_ActiveAll",
		     "BOTW_PermissiveAll", "BOTW_PassiveAll"})
		enable(id, any);
	// The ones it hasn't been given already.
	enable("BOTW_Stay", here && !bot->orders.stay);
	enable("BOTW_Follow", here && bot->orders.stay);
	enable("BOTW_Active", here && bot->orders.stance != BotStance::Active);
	enable("BOTW_Permissive", here && bot->orders.stance != BotStance::Permissive);
	enable("BOTW_Passive", here && bot->orders.stance != BotStance::Passive);
	const bool group = !Selected(GroupList).empty();
	enable("BOTW_Recall", group);
	const BotHooks::Info *buffs = BuffsBot();
	const std::string kind = BuffPicked();
	auto told = buffs ? buffs->orders.buffs.find(kind) : std::map<std::string, bool>::const_iterator();
	const bool pick = buffs && !kind.empty(), any_told = pick && told != buffs->orders.buffs.end();
	enable("BOTW_BuffAlways", pick && !(any_told && told->second));
	enable("BOTW_BuffAuto", any_told);
	enable("BOTW_BuffNever", pick && !(any_told && !told->second));
	enable("BOTW_Delete", group);
}

void BotsWindow::ShowGroups(const std::string &select)
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	SidlWindow::Control *list = wnd ? wnd->Find(GroupList) : nullptr;
	if (!list || !m_groups)
		return;
	const std::string selected = select.empty() ? Selected(GroupList) : select;
	list->rows.clear();
	list->selected_row = -1;
	for (const BotGroup &group : m_groups->All()) {
		std::string bots;
		for (const std::string &bot : group.bots)
			bots += (bots.empty() ? "" : ", ") + bot;
		if (group.name == selected)
			list->selected_row = static_cast<int>(list->rows.size());
		list->rows.push_back({group.name, bots});
	}
	wnd->UpdateListScroll(*list);
	EnableButtons();
}

void BotsWindow::ShowRaces()
{
	SidlWindow *wnd = m_windows->Find(Screen);
	SidlWindow::Control *class_box = wnd ? wnd->Find("BOTW_Class") : nullptr, *race = wnd ? wnd->Find("BOTW_Race") : nullptr;
	if (!class_box || !race || class_box->choice < 0 || class_box->choice >= CreationRules::ClassCount)
		return;
	race->choices = {"Any"};
	for (uint16_t id : CreationRules::RaceButtons)
		if (m_rules->CanBeClass(id, CreationRules::ClassButtons[class_box->choice]))
			race->choices.push_back(RaceName(id));
	race->choice = 0;
	race->list_scroll = 0;
}

void BotsWindow::ShowLog(bool again)
{
	SidlWindow *wnd = m_windows->Find(Screen);
	SidlWindow::Control *log = wnd ? wnd->Find(Log) : nullptr;
	if (!log)
		return;
	std::vector<BotHooks::Note> news = m_host.notes ? m_host.notes(m_note) : std::vector<BotHooks::Note>();
	for (BotHooks::Note &note : news) {
		m_note = note.serial;
		m_notes.push_back(std::move(note));
	}
	while (m_notes.size() > 500)
		m_notes.pop_front();
	if (news.empty() && !again)
		return;
	std::vector<const BotHooks::Note *> lines;
	for (auto note = m_notes.rbegin(); note != m_notes.rend() && lines.size() < LogLines; ++note)
		if (!m_filtered || note->who == m_log_who)
			lines.push_back(&*note);
	std::string stml;
	for (auto line = lines.rbegin(); line != lines.rend(); ++line) {
		const BotHooks::Note &note = **line;
		stml += (stml.empty() ? "" : "<BR>") + ("<C \"#909090\">" + Clock(note.ms) + "</C> ");
		stml += note.who.empty() ? "<C \"#80E0FF\">" + Escaped(note.what) + "</C>"
		                         : "<C \"#FFFF80\">" + Escaped(note.who) + "</C> " + Escaped(note.what);
		if (!note.why.empty())
			stml += " <C \"#A0C0A0\">" + Escaped(note.why) + "</C>";
	}
	if (stml.empty())
		stml = "Nothing yet.";
	log->text = stml;
}

void BotsWindow::Frame(uint64_t now_ms)
{
	SidlWindow *wnd = Shown() ? m_windows->Find(Screen) : nullptr;
	if (!wnd)
		return;
	if (SidlWindow::Control *log = wnd->Find(Log)) {
		// At its end it stays at its end. The range is the last drawing's, so new lines show a frame later.
		if (m_log_follows && log->scroll_pos < log->scroll_max && !log->pressed) {
			if (log->scroll_pos >= m_log_pos)
				log->scroll_pos = log->scroll_max;
			else
				m_log_follows = false; // scrolled up
		}
		else if (log->scroll_pos >= log->scroll_max)
			m_log_follows = true;
		m_log_pos = log->scroll_pos;
	}
	if (now_ms - m_log_ms >= 250) {
		ShowLog(m_log_ms == 0);
		m_log_ms = now_ms;
	}
	if (const SidlWindow::Control *slider = wnd->Find("BOTW_Background"); slider && slider->slider_value != m_background) {
		m_background = slider->slider_value;
		m_background_ms = now_ms;
		wnd->SetBackgroundAlpha(m_background * 255 / 100);
	}
	if (m_background != m_saved_background && now_ms - m_background_ms > 1000) {
		m_saved_background = m_background;
		Keep("Background", std::to_string(m_background));
	}
}

void BotsWindow::SaveGroup()
{
	SidlWindow *wnd = m_windows->Find(Screen);
	if (SidlWindow::Control *box = wnd ? wnd->Find("BOTW_GroupName") : nullptr)
		m_host.command("group save " + box->text);
}

void BotsWindow::MakeBot()
{
	SidlWindow *wnd = m_windows->Find(Screen);
	SidlWindow::Control *name = wnd ? wnd->Find("BOTW_NewName") : nullptr, *class_box = wnd ? wnd->Find("BOTW_Class") : nullptr,
	                    *race = wnd ? wnd->Find("BOTW_Race") : nullptr;
	if (!name || !class_box || !race || class_box->choice < 0 || race->choice < 0)
		return;
	if (name->text.empty()) {
		wnd->Focus("BOTW_NewName");
		return;
	}
	m_host.command("add " + name->text + " " + class_box->choices[class_box->choice] +
		(race->choice > 0 ? " " + race->choices[race->choice] : ""));
	name->text.clear();
}

bool BotsWindow::Enter()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd || !Shown())
		return false;
	if (wnd->Focused("BOTW_GroupName"))
		SaveGroup();
	else if (wnd->Focused("BOTW_NewName"))
		MakeBot();
	else
		return false;
	return true;
}

bool BotsWindow::Click(const std::string &window, const std::string &control)
{
	if (window != Screen || !m_windows)
		return false;
	SidlWindow *wnd = m_windows->Find(Screen);
	if (SidlWindow::Control *list = control == BotList && wnd ? wnd->Find(BotList) : nullptr; list && list->header_clicked >= 0) {
		SortBy(std::exchange(list->header_clicked, -1));
		return true;
	}
	const std::string bot = Selected(BotList), group = Selected(GroupList);
	struct Command
	{
		const char *button, *command;
	};
	for (const Command &c : {Command{"BOTW_Login", "add"}, {"BOTW_Invite", "invite"}, {"BOTW_Come", "come"}, {"BOTW_Sync", "sync"},
		     {"BOTW_Switch", "switch"}, {"BOTW_Camp", "camp"}, {"BOTW_DeleteBot", "delete"}, {"BOTW_Stay", "stay"}, {"BOTW_Follow", "follow"},
		     {"BOTW_Active", "active"}, {"BOTW_Permissive", "permissive"}, {"BOTW_Passive", "passive"}})
		if (control == c.button && !bot.empty())
			m_host.command(std::string(c.command) + " " + bot);
	for (const Command &c : {Command{"BOTW_InviteAll", "invite all"}, {"BOTW_ComeAll", "come all"}, {"BOTW_SyncAll", "sync all"}, {"BOTW_BuffAll", "buff all"},
		     {"BOTW_CampAll", "camp all"}, {"BOTW_StayAll", "stay all"}, {"BOTW_FollowAll", "follow all"},
		     {"BOTW_ActiveAll", "active all"}, {"BOTW_PermissiveAll", "permissive all"}, {"BOTW_PassiveAll", "passive all"}})
		if (control == c.button)
			m_host.command(c.command);
	if (const BotHooks::Info *of = BuffsBot(); of && !BuffPicked().empty())
		for (const Command &c : {Command{"BOTW_BuffAlways", "always"}, {"BOTW_BuffAuto", "auto"}, {"BOTW_BuffNever", "never"}})
			if (control == c.button)
				m_host.command("buffs " + of->name + " " + BuffPicked() + " " + c.command);
	if (control == BotList && !bot.empty()) { // the Buffs page goes with it
		m_buff_next = bot;
		ShowBuffBots();
		ShowBuffs();
	}
	else if (const SidlWindow::Control *who = control == "BOTW_BuffBot" && wnd ? wnd->Find(control) : nullptr;
		who && who->choice >= 0 && who->choice < static_cast<int>(m_buff_bots.size())) {
		m_buff_bot = m_buff_bots[who->choice];
		m_buff_next.clear();
		ShowBuffs();
	}
	if (control == "BOTW_Recall" && !group.empty())
		m_host.command("group recall " + group);
	else if (control == "BOTW_Delete" && !group.empty())
		m_host.command("group delete " + group);
	else if (control == "BOTW_Offline") {
		ShowOffline(!m_offline);
		Keep("Offline", m_offline ? "1" : "0");
		ShowBots();
	}
	else if (control == "BOTW_Save")
		SaveGroup();
	else if (control == "BOTW_Make")
		MakeBot();
	else if (control == "BOTW_Class")
		ShowRaces();
	else if (control == GroupList && !group.empty()) {
		if (SidlWindow::Control *box = wnd->Find("BOTW_GroupName"))
			box->text = group; // to save over it
	}
	else if (control == "BOTW_Who") {
		if (const SidlWindow::Control *who = wnd->Find(control); who && who->choice >= 0) {
			m_filtered = who->choice > 0;
			m_log_who = who->choice > 1 ? who->choices[who->choice] : "";
			m_log_follows = true;
			ShowLog(true);
		}
	}
	EnableButtons();
	return true;
}
