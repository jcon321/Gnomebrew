#include "selector_extras.h"

#include "bitmap.h"
#include "sidl.h"
#include "sidl_xml.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <set>
#include <utility>
#include <vector>

namespace
{
	constexpr int Side = 26; // the default skin's buttons; a skin's of another size stretches them
	constexpr const char *States[] = {"Normal", "Flyby", "Pressed", "PressedFlyby"};

	// '#' the glyph, '+' its shade, '-' a line drawn on it, '.' nothing.
	using Glyph = std::array<const char *, 13>;
	constexpr Glyph Robot = {
		".......#.......",
		".......+.......",
		"...#########...",
		"..###########..",
		".+##--###--##+.",
		"++##--###--##++",
		"++###########++",
		".+##-------##+.",
		"..###########..",
		"...+++++++++...",
		"......+++......",
		"...#########...",
		"..###########..",
	};
	constexpr Glyph Book = {
		"...............",
		"..####...####..",
		".######.######.",
		".#----#.#----#.",
		".######.######.",
		".#----#.#----#.",
		".######.######.",
		".#----#.#----#.",
		".######.######.",
		".#+++##.##+++#.",
		"++...+###+...++",
		".+++++.+.+++++.",
		"...............",
	};

	struct Color
	{
		float r, g, b;
	};
	Color Mix(const Color &a, const Color &b, float t)
	{
		return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
	}

	// A sheet of the four states side by side: a raised square (sunk when it's down), a ring and the glyph in it;
	// gold under the mouse, a gold glow in the ring when it's down.
	Image Draw(const Glyph &glyph)
	{
		Image image;
		image.width = Side * static_cast<int>(std::size(States));
		image.height = Side;
		image.pixels.resize(static_cast<size_t>(image.width) * image.height);
		for (int state = 0; state < static_cast<int>(std::size(States)); ++state) {
			const bool hover = state & 1, down = state & 2;
			const float lit = hover ? 160.0f : 90.0f;
			const Color ring = hover ? Color{222, 176, 52} : Color{150, 150, 150};
			const Color top = hover ? Color{255, 244, 200} : Color{255, 255, 255};
			const Color bottom = hover ? Color{206, 166, 70} : Color{150, 150, 150};
			const int shift = down ? 1 : 0;
			for (int y = 0; y < Side; ++y)
				for (int x = 0; x < Side; ++x) {
					const float shade = 30.0f - 14.0f * static_cast<float>(y) / Side;
					Color c{shade, shade, shade};
					const int left_top = std::min(x, y), right_bottom = Side - 1 - std::max(x, y);
					if (std::min(left_top, right_bottom) < 2) {
						const bool lighter = (left_top <= right_bottom) != down;
						const float side = x < y ? 0.65f : 1.0f; // the left less than the top
						const float edge = lighter ? lit * side : 12.0f;
						c = {edge, edge, edge};
					}
					const float dx = static_cast<float>(x - shift) - 12.0f, dy = static_cast<float>(y - shift) - 12.0f;
					const float away = std::sqrt(dx * dx + dy * dy);
					if (down)
						c = Mix(c, {128, 106, 38}, 0.55f * std::clamp((13.0f - away) / 4.0f, 0.0f, 1.0f));
					c = Mix(c, ring, std::clamp(1.2f - std::fabs(away - 10.4f), 0.0f, 1.0f));
					const int gx = x - shift - 5, gy = y - shift - 6;
					if (gy >= 0 && gy < static_cast<int>(glyph.size()) && gx >= 0 && gx < 15) {
						const Color fill = Mix(top, bottom, static_cast<float>(gy) / static_cast<float>(glyph.size() - 1));
						const char mark = glyph[static_cast<size_t>(gy)][gx];
						if (mark != '.')
							c = Mix(Color{16, 16, 16}, fill, mark == '#' ? 1.0f : mark == '+' ? 0.55f : 0.12f);
					}
					auto byte = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 255.0f)); };
					image.pixels[static_cast<size_t>(y) * image.width + state * Side + x] =
						0xff000000u | byte(c.r) << 16 | byte(c.g) << 8 | byte(c.b);
				}
		}
		return image;
	}

	std::string Pair(const char *name, const char *a, int av, const char *b, int bv)
	{
		auto tag = [](const std::string &t, const std::string &v) { return "<" + t + ">" + v + "</" + t + ">"; };
		return tag(name, tag(a, std::to_string(av)) + tag(b, std::to_string(bv)));
	}

	// Its four animations and the button, a checkbox as the skin's are: down while its window's open.
	std::string Xml(const std::string &id, const std::string &texture, const char *tip, const Rect &rect)
	{
		std::string x, looks;
		for (int i = 0; i < static_cast<int>(std::size(States)); ++i) {
			const std::string animation = "A_" + id + States[i];
			x += "<Ui2DAnimation item=\"" + animation + "\"><Cycle>true</Cycle><Frames><Texture>" + texture + "</Texture>" +
				Pair("Location", "X", i * Side, "Y", 0) + Pair("Size", "CX", Side, "CY", Side) + "</Frames></Ui2DAnimation>\n";
			looks += std::string("<") + States[i] + ">" + animation + "</" + States[i] + ">";
		}
		return x + SidlXml::Head("Button", id) + "<RelativePosition>true</RelativePosition>" + Pair("Location", "X", rect.x, "Y", rect.y) +
			Pair("Size", "CX", rect.w, "CY", rect.h) + "<Style_Checkbox>true</Style_Checkbox><TooltipReference>" + tip +
			"</TooltipReference><ButtonDrawTemplate>" + looks + "</ButtonDrawTemplate></Button>\n";
	}

	// The smallest step from one of these to the next, or `none` for a single one.
	int Step(const std::set<int> &places, int none)
	{
		int step = 0;
		for (auto at = places.begin(); at != places.end() && std::next(at) != places.end(); ++at)
			if (const int gap = *std::next(at) - *at; step == 0 || gap < step)
				step = gap;
		return step > 0 ? step : none;
	}
}

SelectorExtras::Selector SelectorExtras::Make(SidlDefinitions &defs, SidlTextures &textures, bool bots, bool journal)
{
	Selector made;
	const SidlPiece *skin = defs.Piece(made.screen);
	if ((!bots && !journal) || !skin || skin->rect.w <= 0 || skin->rect.h <= 0)
		return made;
	// The skin's buttons, but for those it hides by making them a pixel big (duxaUI's).
	std::set<int> columns, rows;
	Rect size;
	for (const std::string &item : skin->pieces)
		if (const SidlPiece *piece = defs.Piece(item); piece && piece->type == "Button" && piece->rect.w > 4 && piece->rect.h > 4) {
			columns.insert(piece->rect.x);
			rows.insert(piece->rect.y);
			size = piece->rect;
		}
	if (columns.empty())
		return made;
	const int across = Step(columns, size.w + 4), down = Step(rows, size.h + 4);
	const bool one_column = columns.size() == 1 && rows.size() > 1;

	SidlPiece screen = *skin;
	screen.item = "GnomebrewSelectorWindow";
	std::string xml = "<?xml version=\"1.0\"?>\n<XML ID=\"EQInterfaceDefinitionLanguage\">\n";
	int count = 0;
	auto add = [&](const char *id, const char *tip, const char *texture, const Glyph &glyph) {
		Rect at{0, 0, size.w, size.h};
		if (one_column) {
			at.x = *columns.begin();
			at.y = *rows.rbegin() + down * (count + 1);
			made.taller = down * (count + 1);
		}
		else { // down a new column's rows, then the next column
			const int column = count / static_cast<int>(rows.size()) + 1;
			at.x = *columns.rbegin() + across * column;
			at.y = *std::next(rows.begin(), count % static_cast<int>(rows.size()));
			made.wider = across * column;
		}
		++count;
		textures.Add(texture, Draw(glyph));
		xml += Xml(id, texture, tip, at);
		screen.pieces.push_back(id);
	};
	if (bots)
		add(Bots, "Bots", "gnomebrew_selector_bots", Robot);
	if (journal)
		add(Journal, "Quest Journal", "gnomebrew_selector_journal", Book);
	screen.rect.w += made.wider;
	screen.rect.h += made.taller;
	made.screen = screen.item;
	defs.LoadText(xml + "</XML>\n", made.screen);
	defs.AddPiece(std::move(screen));
	return made;
}
