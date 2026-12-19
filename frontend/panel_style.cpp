#include "panel_style.h"

#include <algorithm>

namespace
{
	// Bytes in the UTF-8 sequence starting with `lead`.
	size_t SequenceLength(unsigned char lead)
	{
		return lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 1;
	}
}

int PanelStyle::LineHeight(TextRenderer &renderer, int height)
{
	return std::max(renderer.Measure("Ag", height).h, height) + 3;
}

std::vector<PanelStyle::Line> PanelStyle::Wrap(TextRenderer &renderer, const std::string &text, int height, int width)
{
	std::vector<Line> lines;
	size_t start = 0;
	while (start <= text.size()) {
		size_t end = text.find('\n', start);
		std::string paragraph = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
		bool heading = paragraph.rfind("# ", 0) == 0;
		if (heading)
			paragraph = paragraph.substr(2);
		size_t lead = paragraph.find_first_not_of(' ');
		if (lead == std::string::npos)
			lead = 0;
		int indent = 0;
		if (paragraph.compare(lead, 2, "- ") == 0)
			indent = renderer.Measure(paragraph.substr(0, lead) + "- ", height).w;
		else if (lead)
			indent = renderer.Measure(paragraph.substr(0, lead), height).w;
		if (paragraph.empty())
			lines.push_back({});
		bool first = true;
		size_t at = 0;
		while (at < paragraph.size()) {
			int room = std::max(1, width - (first ? 0 : indent));
			// As many words as fit; at least one character.
			size_t fit = at, scan = at;
			while (scan < paragraph.size()) {
				size_t space = paragraph.find(' ', scan);
				size_t word_end = space == std::string::npos ? paragraph.size() : space;
				if (renderer.Measure(paragraph.substr(at, word_end - at), height).w > room)
					break;
				fit = word_end;
				scan = word_end + 1;
			}
			if (fit == at) {
				// One word wider than the line: as many characters as fit.
				size_t take = at;
				while (take < paragraph.size()) {
					size_t next = take + SequenceLength(static_cast<unsigned char>(paragraph[take]));
					if (take > at && renderer.Measure(paragraph.substr(at, next - at), height).w > room)
						break;
					take = next;
				}
				fit = take;
			}
			lines.push_back({paragraph.substr(at, fit - at), first ? 0 : indent, heading});
			first = false;
			at = fit;
			while (at < paragraph.size() && paragraph[at] == ' ')
				++at;
		}
		if (end == std::string::npos)
			break;
		start = end + 1;
	}
	return lines;
}

int PanelStyle::DrawLines(Canvas &canvas, TextRenderer &renderer, const std::vector<Line> &lines, int x, int y, int height,
	uint32_t color)
{
	int step = LineHeight(renderer, height);
	for (const auto &line : lines) {
		if (!line.text.empty())
			renderer.Draw(canvas, x + line.indent, y, line.text, height, line.heading ? Gold : color);
		y += step;
	}
	return y;
}

void PanelStyle::DrawButton(Canvas &canvas, TextRenderer &renderer, const Rect &rect, const std::string &label, bool hover,
	bool pressed)
{
	canvas.Fill(rect, pressed && hover ? ButtonDown : hover ? ButtonHover : ButtonFill);
	canvas.Frame(rect, Border);
	TextSize size = renderer.Measure(label, Body);
	renderer.Draw(canvas, rect.x + (rect.w - size.w) / 2, rect.y + (rect.h - size.h) / 2, label, Body, Light);
}

std::string PanelStyle::FitFromEnd(TextRenderer &renderer, const std::string &value, int height, int width)
{
	if (renderer.Measure(value, height).w <= width)
		return value;
	for (size_t cut = 1; cut < value.size(); ++cut) {
		// Don't cut a UTF-8 sequence in half.
		if ((static_cast<unsigned char>(value[cut]) & 0xc0) == 0x80)
			continue;
		std::string shown = "..." + value.substr(cut);
		if (renderer.Measure(shown, height).w <= width)
			return shown;
	}
	return "...";
}

std::string PanelStyle::FitFromStart(TextRenderer &renderer, const std::string &value, int height, int width)
{
	if (renderer.Measure(value, height).w <= width)
		return value;
	for (size_t keep = value.size(); keep > 0; --keep) {
		if (keep < value.size() && (static_cast<unsigned char>(value[keep]) & 0xc0) == 0x80)
			continue;
		std::string shown = value.substr(0, keep) + "...";
		if (renderer.Measure(shown, height).w <= width)
			return shown;
	}
	return "...";
}

void PanelStyle::DrawCheckBox(Canvas &canvas, const Rect &rect, bool on, bool hover)
{
	canvas.Fill(rect, BoxFill);
	canvas.Frame(rect, hover ? BoxFocus : BoxBorder);
	if (on)
		canvas.Fill({rect.x + 5, rect.y + 5, rect.w - 10, rect.h - 10}, Gold);
}

void PanelStyle::DrawField(Canvas &canvas, TextRenderer &renderer, const Rect &rect, const std::string &text,
	const std::string &placeholder, bool focused, bool caret, bool bad)
{
	canvas.Fill(rect, BoxFill);
	canvas.Frame(rect, bad ? Bad : focused ? BoxFocus : BoxBorder);
	int x = rect.x + 6;
	int y = rect.y + (rect.h - renderer.Measure("Ag", Small).h) / 2;
	if (text.empty() && !focused) {
		renderer.Draw(canvas, x, y, FitFromStart(renderer, placeholder, Small, rect.w - 12), Small, Dim);
		return;
	}
	std::string shown = FitFromEnd(renderer, text, Small, rect.w - 16);
	renderer.Draw(canvas, x, y, shown, Small, Light);
	if (caret) {
		int at = x + renderer.Measure(shown, Small).w + 1;
		canvas.Fill({at, rect.y + 6, 2, rect.h - 12}, Light);
	}
}

void PanelStyle::DrawDropBox(Canvas &canvas, TextRenderer &renderer, const Rect &rect, const std::string &label, bool hover,
	bool open)
{
	canvas.Fill(rect, hover && !open ? ButtonHover : BoxFill);
	canvas.Frame(rect, open ? BoxFocus : BoxBorder);
	constexpr int Arrow = 12;
	int y = rect.y + (rect.h - renderer.Measure("Ag", Small).h) / 2;
	renderer.Draw(canvas, rect.x + 8, y, FitFromStart(renderer, label, Small, rect.w - 24 - Arrow), Small, Light);
	// A small triangle pointing down, at the right.
	int ax = rect.Right() - 10 - Arrow, ay = rect.y + (rect.h - Arrow / 2) / 2;
	for (int row = 0; row < Arrow / 2; ++row)
		canvas.Fill({ax + row, ay + row, Arrow - 2 * row, 1}, Gold);
}

void PanelStyle::DrawSlider(Canvas &canvas, const Rect &rect, float fraction, bool hover)
{
	fraction = std::clamp(fraction, 0.0f, 1.0f);
	int track_y = rect.y + rect.h / 2 - 3;
	int travel = rect.w - ThumbW;
	int thumb_x = rect.x + static_cast<int>(fraction * travel + 0.5f);
	canvas.Fill({rect.x, track_y, rect.w, 6}, BoxFill);
	canvas.Frame({rect.x, track_y, rect.w, 6}, BoxBorder);
	if (thumb_x > rect.x)
		canvas.Fill({rect.x + 1, track_y + 1, thumb_x - rect.x, 4}, Border);
	Rect thumb{thumb_x, rect.y + rect.h / 2 - 11, ThumbW, 22};
	canvas.Fill(thumb, hover ? ButtonHover : ButtonFill);
	canvas.Frame(thumb, hover ? Gold : Border);
}
