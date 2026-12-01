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
