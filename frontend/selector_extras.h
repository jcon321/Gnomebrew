#pragma once

// The Window Selector's two buttons of our own (SINGLE PLAYER only: README's Single player only): the bots' window
// and the quest journal, after the skin's nine. eqgame's selector has neither, and no skin art for them: their
// pictures are drawn here, in the look of the default skin's.

#include <string>

class SidlDefinitions;
class SidlTextures;

namespace SelectorExtras
{
	constexpr const char *Bots = "SELW_BotsToggleButton";
	constexpr const char *Journal = "SELW_QuestJournalToggleButton";

	struct Selector
	{
		std::string screen = "SelectorWindow"; // what to build it from
		int wider = 0, taller = 0;             // than the skin's
	};
	// The skin's selector with the buttons asked for: a screen of its own, the skin's left as it is. They go on
	// from its last column (or row, when they're all in one column), at its buttons' size and spacing. The skin's own
	// screen for neither button, or when it hides the selector (QQ's has no size).
	Selector Make(SidlDefinitions &defs, SidlTextures &textures, bool bots, bool journal);
}
