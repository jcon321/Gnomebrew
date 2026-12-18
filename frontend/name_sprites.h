#pragma once

// The names over heads, as eqgame's CDisplay keeps them (name sprites) and eqgfx draws them.
//   - NameSpriteText is CDisplay::SetNameSpriteState (@004b0bd9) with the SIDL UI: the first
//     name (with an AA title before it at level 4), the surname at 2 and up, then LFG, AFK and
//     LD, and the guild on a second line at 3 and up. NPCs and corpses show their name only.
//     /shownames (ShowNamesLevel) 0 turns the players' and corpses' names off. With Zeal's
//     changes, which TAKP players have: levels 5 to 7 (NameplateExtendedShownames), no stray
//     spaces, and corpses' and the target's names never hidden.
//   - NameSpriteColor is CDisplay_SetNameSpriteTint (@004b114d): one color per kind of spawn.
//     The target's name runs from white back to its color over 11 frames, again and again
//     (RealRender_World tints it every frame, about 300 ms a cycle); NameSpritePulse is that.
//   - eqgfx's renderNameTag draws the text 0.05 units a texel of a 20 pixel bold Arial (the
//     cached font 5, antialiased), on the actor's head point, depth tested and not written
//     (ZoneView::DrawNameSprites has the placement), the glyphs stretched to size: a line is one unit tall from
//     20 units out, and closer than that keeps the size it had at 20. Lines after the first are
//     0.85 of the first (renderFormattedText). It lights the tint with the world's ambient
//     light (the sky's, before any floor's exposure) plus 0.4, each channel at most full.
//     eqgame's s3dSetStringSpriteYonClip hides it more than 70 units in front of the camera; TAKP's
//     eqgame.dll (akplus: [Defaults] EnableExtendedNameplateDistance, on unless set FALSE) and
//     Zeal (NameplateExtended) turn that off, so names show as far out as the zone is drawn.

#include "renderer.h"
#include "zone_session.h"

#include <cstdint>
#include <memory>
#include <string>

class EqStr;
class TextRenderer;

namespace NameSprite
{
	constexpr int ShowNamesDefault = 4;   // [Defaults] ShowNamesLevel, 0..7
	constexpr int ShowNamesMax = 7;       // Zeal's extended levels; eqgame's stop at 4
	// eqgame's distance: CDisplay::ChangeDagStringSprite's s3dSetStringSpriteYonClip(sprite, 1, 70).
	// Without extended nameplate distance, names further in front of the camera than this hide.
	constexpr float YonClip = 70;
	constexpr float UnitsPerTexel = 0.05f; // s3dCreateStringSprite's scale (eqgfx 0x100db1a8)
	constexpr float NearestDepth = 20;    // 1 / s3dSetStringSpriteMaxScaleFactor's 0.05
	constexpr int FontHeight = 20;        // font 5: Arial, lfHeight 20,
	constexpr int FontWeight = 700;       // bold (the LOGFONT eqgfx's font manager makes it from)
	constexpr float LineScale = 0.85f;    // each line after the first
	constexpr int PulseSteps = 11;        // the target's tint: 0 white .. 10 its own color
	constexpr int PulseMs = 300;          // a step a frame; the cycle is about 300 ms (Zeal's measure)
	constexpr float LightLift = 0.4f;     // renderNameTag: added to the ambient light
}

// The text over a spawn's head; empty draws nothing. '\n' starts the guild line.
// `targeted`: it's our target, whose name always shows. `bazaar`: we're in the Bazaar (zone 151),
// where a trader's name starts "Trader " (5503) in place of an AA title.
std::string NameSpriteText(const ZoneSpawn &spawn, int show_names, const GuildNames &guilds, const EqStr *strings,
	bool targeted = false, bool bazaar = false);
// Its color (0xRRGGBB). `ruleset` is the server's (OP_LogServer): 2 colors players by race team.
uint32_t NameSpriteColor(const ZoneSpawn &spawn, uint32_t ruleset);
// The target's color at pulse `step` (0..10).
uint32_t NameSpritePulse(uint32_t color, int step);
// renderNameTag (eqgfx @10054820): `color` lit by the world's ambient light (0..1 a channel).
uint32_t NameSpriteLit(uint32_t color, float red, float green, float blue);

namespace render
{
	class CharacterModel;
}

// A line of a name sprite (s3dCreateStringSprite): a texture of its text's coverage.
struct NameLine
{
	const render::Texture *texture = nullptr; // white, its alpha the coverage; null: no line
	int width = 0, height = 0; // the coverage's texels (the texture may be bigger)
	int text_width = 0;        // the text's (Measure's), from `left` on
	int left = 0;
};
// renderNameTag in the 3D pass, after the renderer's Begin: the lines facing the camera at
// `anchor` (the head point, lifted), `depth` in front of it, colored `color` (lit already), tested
// against the depth buffer and not written to it. The first line is centered on the anchor, its
// bottom kept where it'd be unscaled; the next under it. `scratch` holds the quads.
void DrawNameLines(render::Renderer &renderer, const render::Vec3 &anchor, float depth, const NameLine lines[2],
	uint32_t color, std::vector<render::Vertex> &scratch);
// s3dCreateStringSprite with font 5: `text`'s coverage in the 20 pixel bold Arial, white, its alpha
// the coverage, in a power-of-two texture from its top left; `line` describes it. Null when the
// text renderer has no coverage (boxes).
std::unique_ptr<render::Texture> MakeNameLine(TextRenderer &text, const std::string &utf8, NameLine &line);
// What renderNameTag draws with: no vertex light, ambient add or sun (it lights the tint itself).
void BeginNameSprites(render::Renderer &renderer);
// The bone a name sits on (CDisplay's DagHeadPoint: <tag>HEHEAD_DAG, else <tag>HEAD_POINT_DAG, else
// <tag>HE_DAG; -1 none, and so no name) and `factor`, renderSceneHierarchy's lift over it: the
// name goes factor x the model's scale + 1 up the screen from the bone (0.55; 1.1 for a HEHEAD
// or HEAD_POINT bone, 1.2 an ogre's).
int NameSpriteHeadPoint(const render::CharacterModel &model, float &factor);
