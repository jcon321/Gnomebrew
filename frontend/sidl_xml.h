#pragma once

// The pieces our own windows' screens are written with (the bots' window, the quest journal): SIDL XML text, from
// the skin's own art, that SidlDefinitions::LoadText reads.

#include <initializer_list>
#include <string>
#include <utility>

namespace SidlXml
{
	// Where a piece goes: from the left and from the bottom of its page (or the top, `top`), so that the lists
	// take the room as the window's stretched. `right` instead of a width: to there from the right.
	struct Spot
	{
		int x, y, w, h;
		bool top = false;
	};
	std::string Anchors(const Spot &spot);
	std::string Fill(int bottom, int top = 2); // a list's or a text's: all of the page but these
	std::string Head(const char *type, const std::string &id); // the start of a piece: its item and ScreenID

	std::string Button(const std::string &id, const char *text, const char *tip, const Spot &spot);
	// Its box is a decal of its own for each state (BotsWindow::ShowOffline): the renderer has the one.
	std::string Checkbox(const std::string &id, const char *text, const char *tip, const Spot &spot);
	std::string Label(const std::string &id, const char *text, const Spot &spot);
	std::string Box(const std::string &id, const Spot &spot);
	std::string Combo(const std::string &id, const char *tip, const Spot &spot);
	std::string List(const std::string &id, int bottom, std::initializer_list<std::pair<const char *, int>> columns);
	std::string Page(const std::string &id, const char *tab, std::initializer_list<const char *> pieces);
}
