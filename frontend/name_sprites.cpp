#include "name_sprites.h"
#include "character_model.h"
#include "eqstr.h"
#include "text.h"
#include "textures.h"

#include <algorithm>
#include <cctype>

namespace
{
	constexpr uint8_t Player = 0, Npc = 1;

	// eqstr_en.txt
	constexpr uint32_t LinkdeadString = 2240;  // " LD"
	constexpr uint32_t AfkString = 12311;      // " AFK "
	constexpr uint32_t LfgString = 12314;      // " LFG"

	std::string String(const EqStr *strings, uint32_t id, const char *fallback)
	{
		return strings && strings->Has(id) ? strings->Format(id, {}) : fallback;
	}

	// What each /shownames level shows: eqgame's 1..4, and Zeal's 5..7 (title and first name;
	// title, first and last; first and guild).
	bool ShowsTitle(int level) { return level == 4 || level == 5 || level == 6; }
	bool ShowsSurname(int level) { return level == 2 || level == 3 || level == 4 || level == 6; }
	bool ShowsGuild(int level) { return level == 3 || level == 4 || level == 7; }

	// CEverQuest_GetTitleDesc (@0052eb69): the AA title for a class, title rank (1..3) and
	// gender (0 male, 1 female); 0 for none.
	uint32_t TitleString(uint8_t class_id, uint8_t rank, uint8_t gender)
	{
		if (gender > 1)
			return 0;
		bool female = gender == 1;
		switch (rank) {
		case 1:
			return female ? 2415 : 2414; // Baron, Baroness
		case 2:
			switch (class_id) {
			case 1: case 4: case 8: case 9: return 2418;      // Veteran
			case 2: case 6: case 10: case 15: return 2417;    // Venerable
			case 3: case 5: return female ? 2422 : 2416;      // Sir, Lady
			case 7: return female ? 2424 : 2421;              // Brother, Sister
			case 11: return 2420;                             // Sage
			case 12: case 13: case 14: return female ? 2423 : 2419; // Master, Mistress
			default: return 0;
			}
		case 3:
			switch (class_id) {
			case 1: return 2429;                              // Marshall
			case 2: return 2436;                              // Exarch
			case 3: case 5: return female ? 2426 : 2425;      // Duke, Duchess
			case 4: return female ? 2431 : 2430;              // Hunter, Huntress
			case 6: case 10: case 15: return 2427;            // Elder
			case 7: return 2435;                              // Sensei
			case 8: return female ? 2433 : 2432;              // Impresario, Muse
			case 9: return 2428;                              // Marauder
			case 11: return 2434;                             // Lich
			case 12: case 13: case 14: return 2420;           // Sage
			default: return 0;
			}
		default:
			return 0;
		}
	}

	// CEverQuest::trimName: underscores become spaces; digits and '#' go.
	std::string Trim(const std::string &name)
	{
		ZoneSpawn trimmed;
		trimmed.name = name;
		return trimmed.DisplayName();
	}

	uint32_t Channel(uint32_t color, int shift) { return (color >> shift) & 0xff; }
}

std::string NameSpriteText(const ZoneSpawn &spawn, int show_names, const GuildNames &guilds, const EqStr *strings,
	bool targeted, bool bazaar)
{
	// Ents (race 244) never show a name, as in eqgame; as Zeal has it, corpses and the target
	// always do. (eqgame also hides skeletons', gargoyles' and mimics' names in some animations.)
	if (spawn.npc == Npc && spawn.race == 244 && !targeted)
		return "";
	if (show_names < 1 && spawn.npc != Npc)
		return "";
	if (spawn.npc != Player)
		return spawn.DisplayName();

	// Anonymous players keep their guild to themselves; roleplaying ones don't.
	bool guild_shown = spawn.anon == 0 || spawn.anon > 1;
	std::string text;
	if (spawn.trader == 1) {
		if (bazaar)
			text += String(strings, 5503, "Trader ");
	}
	else if (spawn.aa_title > 0 && spawn.gender != 2 && ShowsTitle(show_names)) {
		uint32_t title = TitleString(spawn.class_id, spawn.aa_title, spawn.gender);
		if (title != 0)
			text += String(strings, title, "");
		text += " ";
	}
	text += spawn.invis == 1 ? "(" + Trim(spawn.name) + ")" : Trim(spawn.name);
	// As Zeal has it: no space for a surname they haven't got, nor after AFK (eqstr's " AFK ").
	if (ShowsSurname(show_names) && !spawn.surname.empty())
		text += " " + Trim(spawn.surname);
	if (spawn.lfg)
		text += String(strings, LfgString, " LFG");
	if (!spawn.pvp) {
		if (spawn.afk) {
			text += String(strings, AfkString, " AFK");
			while (!text.empty() && text.back() == ' ')
				text.pop_back();
		}
		if (spawn.linkdead)
			text += String(strings, LinkdeadString, " LD");
	}
	while (!text.empty() && text.back() == ' ')
		text.pop_back();
	if (ShowsGuild(show_names) && guild_shown && spawn.guild_id != -1) {
		auto it = guilds.find(spawn.guild_id);
		text += "\n<" + (it != guilds.end() && !it->second.empty() ? it->second : std::string("Unknown Guild")) + ">";
	}
	return text;
}

uint32_t NameSpriteColor(const ZoneSpawn &spawn, uint32_t ruleset)
{
	bool roleplaying = spawn.anon > 1;
	if ((spawn.gm & 1) && spawn.npc != Npc && spawn.anon == 0)
		return 0x1da64b; // a GM
	if (spawn.npc != Player)
		return 0x17b8ad; // NPCs and corpses
	if (spawn.pvp)
		return roleplaying ? 0xef5d5d : 0xa61414;
	if (spawn.trader)
		return 0x40ffff; // a trader
	if (roleplaying && (ruleset == 0 || ruleset == 4)) // roleplayers keep their team's color on the team servers
		return 0x85489c;
	if (ruleset == 2) {
		// The race teams.
		switch (spawn.race) {
		case 4: case 5: case 7: return 0xffff00;                          // elves
		case 8: case 11: case 12: return 0x85489c;                        // the short races
		case 6: case 9: case 10: case 128: return 0xff8000;               // the evil races
		default: return 0x3d6bdc;                                         // humans, barbarians, erudites...
		}
	}
	return 0x3d6bdc;
}

uint32_t NameSpritePulse(uint32_t color, int step)
{
	auto pulse = [step](uint32_t c) {
		return static_cast<uint32_t>(std::max(0, 0xff - static_cast<int>(0xff - c) / 10 * step));
	};
	return pulse(Channel(color, 16)) << 16 | pulse(Channel(color, 8)) << 8 | pulse(Channel(color, 0));
}

uint32_t NameSpriteLit(uint32_t color, float red, float green, float blue)
{
	// Each channel's light as a byte, anything out of 0..255 full; the tint's byte times it, >> 8.
	auto lit = [](uint32_t c, float light) {
		int level = static_cast<int>((light + NameSprite::LightLift) * 255);
		if (level < 0 || level > 0xff)
			level = 0xff;
		return c * static_cast<uint32_t>(level) >> 8;
	};
	return lit(Channel(color, 16), red) << 16 | lit(Channel(color, 8), green) << 8 | lit(Channel(color, 0), blue);
}

int NameSpriteHeadPoint(const render::CharacterModel &model, float &factor)
{
	const std::string &tag = model.Code();
	std::string name = tag + "HEHEAD_DAG"; // a Luclin model's (its model's +0x3b0)
	int bone = model.FindBone(name);
	if (bone < 0) {
		name = tag + "HEAD_POINT_DAG";
		bone = model.FindBone(name);
	}
	if (bone < 0) {
		name = tag + "HE_DAG";
		bone = model.FindBone(name);
	}
	factor = 0.55f;
	if (name.size() > 5 && std::toupper(static_cast<unsigned char>(name[5])) == 'H')
		factor = name[0] == 'O' && name[1] == 'G' ? 1.2f : 1.1f;
	return bone;
}

void BeginNameSprites(render::Renderer &renderer)
{
	renderer.SetVertexLight({1, 1, 1}, {0, 0, 0});
	renderer.SetDynamicLights(false, 0);
}

void DrawNameLines(render::Renderer &renderer, const render::Vec3 &anchor, float depth, const NameLine lines[2],
	uint32_t color, std::vector<render::Vertex> &scratch)
{
	const render::Vec3 &right = renderer.Right(), &up = renderer.Up(), &forward = renderer.Forward();
	render::Material material;
	material.blend = render::Blend::Translucent;
	material.texel_alpha = true;
	material.two_sided = true;
	material.fog = false;
	static const uint32_t Quad[6] = {0, 1, 2, 0, 2, 3};
	// A unit a line (20 texels of 0.05) from 20 units out; closer, the size it had at 20.
	float near_scale = depth < NameSprite::NearestDepth ? depth / NameSprite::NearestDepth : 1.0f;
	float bottom = 0;
	for (int line = 0; line < 2; ++line) {
		const NameLine &text = lines[line];
		if (!text.texture || text.width <= 0 || text.height <= 0)
			continue;
		float texel = NameSprite::UnitsPerTexel * near_scale * (line == 0 ? 1.0f : NameSprite::LineScale);
		float height = text.height * texel;
		float top;
		if (line == 0) {
			bottom = -0.5f * text.height * NameSprite::UnitsPerTexel;
			top = bottom + height;
		}
		else {
			top = bottom;
			bottom = top - height;
		}
		float x0 = -(text.text_width * 0.5f + text.left) * texel, x1 = x0 + text.width * texel;
		float u1 = static_cast<float>(text.width) / text.texture->width;
		float v1 = static_cast<float>(text.height) / text.texture->height;
		scratch.assign(4, render::Vertex{});
		scratch[0].position = anchor + right * x0 + up * top;
		scratch[1].position = anchor + right * x1 + up * top;
		scratch[2].position = anchor + right * x1 + up * bottom;
		scratch[3].position = anchor + right * x0 + up * bottom;
		scratch[0].u = 0, scratch[0].v = 0;
		scratch[1].u = u1, scratch[1].v = 0;
		scratch[2].u = u1, scratch[2].v = v1;
		scratch[3].u = 0, scratch[3].v = v1;
		for (render::Vertex &v : scratch) {
			v.color = color & 0xffffff;
			v.normal = forward * -1.0f;
		}
		material.texture = text.texture;
		renderer.Draw(scratch.data(), 4, Quad, 6, material);
	}
}

std::unique_ptr<render::Texture> MakeNameLine(TextRenderer &text, const std::string &utf8, NameLine &line)
{
	line = NameLine{};
	std::vector<uint8_t> alpha;
	int w = 0, h = 0, left = 0;
	if (utf8.empty() || !text.Coverage(utf8, NameSprite::FontHeight, NameSprite::FontWeight, alpha, w, h, left))
		return nullptr;
	Image image;
	image.width = 1;
	while (image.width < w)
		image.width *= 2;
	image.height = 1;
	while (image.height < h)
		image.height *= 2;
	image.pixels.assign(static_cast<size_t>(image.width) * image.height, 0x00ffffff);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
			image.pixels[static_cast<size_t>(y) * image.width + x] =
				static_cast<uint32_t>(alpha[static_cast<size_t>(y) * w + x]) << 24 | 0xffffff;
	image.has_alpha = true;
	std::unique_ptr<render::Texture> texture = render::MakeTexture(image);
	line.texture = texture.get();
	line.width = w;
	line.height = h;
	line.left = left;
	line.text_width = text.Measure(utf8, NameSprite::FontHeight, NameSprite::FontWeight).w;
	return texture;
}
