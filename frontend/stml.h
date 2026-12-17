#pragma once

// STML, the HTML of eqgame's CStmlWnd (an STMLbox's text: the help pages, the notes, the item
// display), parsed and laid out as CStmlWnd::ParseSTML does (@005826a0):
//   <BR>, <P>         a new line (the box's font's height at the least)
//   <C "color">       colors what follows, <F "1".."7"> sets one of the seven fonts, <FONT COLOR=""
//                     FACE=""> either (without a style round it, black); </C>, </F> and </FONT>
//                     each end the last of them
//   <A HREF="" TARGET="_SELF|_BLANK">   a link (FILE:/// and its page), or SOVREPORT="" or
//                     WNDNOTIFY="id,text"; to </A>
//   <HEAD>            passed over but for its <TITLE>
//   <BODY TEXT= LINK= VLINK= ALINK= MLINK= BGCOLOR= BACKGROUND=>   clears what came before and sets
//                     the colors
//   <TABLE> <TR> <TD ROWSPAN= COLSPAN=> <TH>   see Table
//   <B>, <U> and any closing tag are dropped; any other tag is shown as it's written.
//   &LT; &GT; &AMP; &NBSP; (a space that isn't run together with its neighbors) &QUOT; &PCT;
// Names are in either case, values in double quotes. A color is "#RRGGBB" or one of HTML's sixteen
// names (ParseTagColor @00581650; FUCHSIA, not MAGENTA), an unknown one the style's own.
// A run of whitespace is one space, and none starts a line. A line breaks once a character would
// reach the width, back at its last whitespace or tag, or else there. Lines are 2 pixels apart.

#include <cstdint>
#include <string>
#include <vector>

class TextRenderer;

namespace Stml
{
	struct Run
	{
		std::string text;
		uint32_t color = 0xffffff;
		int font = 0;   // SidlFontHeight's
		int link = -1;  // Document::links' it's part of
		int table = -1; // Document::tables': the table drawn here instead
		int x = 0;      // from the block's left
	};
	struct Line
	{
		std::vector<Run> runs;
		int top = 0, bottom = 0; // a run's text sits on the bottom (DrawInRect)
	};
	struct Block
	{
		std::vector<Line> lines;
		int width = 0, height = 0;
	};
	// ParseSTMLTable (@00584540): a cell is its text's own block, never wrapped; a column is as wide
	// as its widest cell and 8, a row as tall as its tallest and 2. WIDTH, HEIGHT, ALIGN, BORDER,
	// CELLSPACING, CELLPADDING and the BGCOLORs are read and never used, and THEAD, TBODY, TFOOT,
	// COL, COLGROUP and CAPTION are dropped.
	struct Cell
	{
		int x = 0, y = 0;
		Block block;
	};
	struct Table
	{
		std::vector<Cell> cells;
		int width = 0, height = 0;
	};
	// HandleStmlAction (@00588410): what a click does.
	struct Link
	{
		enum class Action { None, Page, SovReport, Notify };
		Action action = Action::None;
		std::string value; // the page's file, or WNDNOTIFY's "id,text"
		bool blank = false; // TARGET="_BLANK": in a window of its own
	};
	struct Document
	{
		Block body;
		std::vector<Table> tables;
		std::vector<Link> links;
		// ResetStmlWindowState's (@00582450) until <BODY> sets them. VLINK's is read and never used.
		uint32_t link_color = 0x00ffff, mlink_color = 0x0000ff, alink_color = 0x000080;
		std::string background; // <BODY>'s BACKGROUND: a texture of the skin's (a TextureInfo), or ""
	};

	// `color` and `font` the box's own, `width` what it wraps to.
	Document Layout(const std::string &stml, uint32_t color, int font, int width, TextRenderer &text);
	// ParseHtmlTitle (@00584220): the <TITLE> in its <HEAD>, the box's window text; "" without one.
	std::string Title(const std::string &stml);
	bool ParseColor(const std::string &value, uint32_t &color);
}
