#pragma once

// Our own panels (not eqmain's art): the start screen's setup panel and SINGLE PLAYER's messages.
// Plain fills, frames and the TrueType text, in larger type than eqmain's 14 px labels.

#include "canvas.h"
#include "text.h"

#include <cstdint>
#include <string>
#include <vector>

namespace PanelStyle
{
	constexpr int Title = 26;
	constexpr int Body = 20;
	constexpr int Small = 17;
	constexpr int Pad = 18;
	constexpr int BoxH = 34;       // a field or a button
	constexpr int ButtonW = 132;

	constexpr uint32_t Background = 0x15130f;
	constexpr uint32_t Border = 0x6b5a32;
	constexpr uint32_t Gold = 0xd8b860;
	constexpr uint32_t Light = 0xe6e2d8;
	constexpr uint32_t Dim = 0xa8a397;
	constexpr uint32_t Bad = 0xe86a5a;
	constexpr uint32_t Good = 0x7cc870;
	constexpr uint32_t BoxFill = 0x050505;
	constexpr uint32_t BoxBorder = 0x4a4438;
	constexpr uint32_t BoxFocus = 0xb09048;
	constexpr uint32_t ButtonFill = 0x3a3220;
	constexpr uint32_t ButtonHover = 0x564828;
	constexpr uint32_t ButtonDown = 0x2a2418;

	// One line of wrapped text: what it says, and how far in it starts (a "- " item's later lines
	// line up under its text).
	struct Line
	{
		std::string text;
		int indent = 0;
		bool heading = false; // a "# " paragraph: drawn in gold, without the "# "
	};
	// `text` broken into lines that fit `width` at `height`: at '\n', between words, and inside a
	// word too long for a line (a path). A paragraph's leading spaces and "- " indent its later
	// lines under its text; "# " makes it a heading.
	std::vector<Line> Wrap(TextRenderer &renderer, const std::string &text, int height, int width);
	int LineHeight(TextRenderer &renderer, int height);
	// The lines drawn from (x, y) down; returns the y under the last.
	int DrawLines(Canvas &canvas, TextRenderer &renderer, const std::vector<Line> &lines, int x, int y, int height, uint32_t color);

	// A flat button: its fill by hover and press, a frame, the label centered.
	void DrawButton(Canvas &canvas, TextRenderer &renderer, const Rect &rect, const std::string &label, bool hover, bool pressed);
}
