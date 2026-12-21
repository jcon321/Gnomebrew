#pragma once

// Widgets modeled on eqmain.dll's UI elements. Everything is in the 640x480
// front-end coordinate space and redrawn every frame.

#include "canvas.h"
#include "text.h"

#include <cstdint>
#include <string>
#include <vector>

struct InputEvent
{
	// Key comes with each press (and auto-repeat), KeyUp when it's let go. FocusLost: the window
	// lost the keyboard, so every held key counts as released.
	enum class Type { MouseMove, MouseDown, MouseUp, DoubleClick, RightDown, RightUp, Wheel, Char, Key, KeyUp, FocusLost };
	enum class Key { None, Enter, Escape, Tab, Backspace, Up, Down, Left, Right, PageUp, PageDown, F1, F9, F11, W, A, S, D, R, Space, Delete, Alt };

	Type type = Type::MouseMove;
	int x = 0, y = 0;     // mouse position, front-end pixels
	int wheel = 0;        // notches, positive = away from the user
	uint32_t ch = 0;      // Char: the character (Latin-1 range is all the login fields accept)
	Key key = Key::None;  // Key
	// Key and KeyUp: the DirectInput key code (DIK_*: the scan code, 0x80 more for an extended
	// key), as eqgame's keymap has it; 0 when the host doesn't know it.
	int scan = 0;
	bool repeat = false; // Key and Char: the host's auto-repeat, not the press
	bool shift = false;
	bool ctrl = false;
	bool alt = false;
	bool IsMouse() const { return type != Type::Char && type != Type::Key && type != Type::KeyUp && type != Type::FocusLost; }
};

// eqmain colors, from the COLORREFs in the decompile.
namespace Colors
{
	constexpr uint32_t ButtonText = FromColorRef(0x000000);
	constexpr uint32_t Label = FromColorRef(0x021a3c);      // dark brown labels on parchment
	constexpr uint32_t Entry = FromColorRef(0x022d69);      // input and list text
	constexpr uint32_t Preferred = FromColorRef(0x006410);  // green
	constexpr uint32_t Red = FromColorRef(0x1818f0);
	constexpr uint32_t Blue = FromColorRef(0xc81000);
	constexpr uint32_t Light = FromColorRef(0xf3f2f2);
	constexpr uint32_t Overlay = FromColorRef(0xe8c9cc);
}

// Font heights from setFontForTextRendering / initializeGraphicsAndFonts.
namespace FontSize
{
	constexpr int Small = 12;
	constexpr int Normal = 14; // list and label font
	constexpr int Large = 25;  // buttons and input fields
}

struct ButtonArt
{
	const Image *normal = nullptr;
	const Image *over = nullptr;
	const Image *down = nullptr;
};

class Button
{
public:
	Rect rect;
	ButtonArt art;
	std::string label;
	int text_height = FontSize::Large;
	bool visible = true;
	// Ours (eqmain's buttons are never off): drawn dimmed, no hover or press, clicks ignored.
	bool enabled = true;

	void Place(int x, int y, const ButtonArt &button_art); // size comes from the art
	void Draw(Canvas &canvas, TextRenderer &text) const;
	// Feeds a mouse event; returns true when this completes a click.
	bool OnMouse(const InputEvent &event);
	void Reset() { m_hover = m_pressed = false; }

private:
	bool m_hover = false;
	bool m_pressed = false;
};

class InputField
{
public:
	Rect rect;
	std::string text;
	size_t max_chars = 19;
	bool password = false;
	bool focused = false;
	bool centered = false; // createInputField's flag 1: the text centered in the field
	int text_height = FontSize::Large;
	uint32_t color = Colors::Entry;

	void Draw(Canvas &canvas, TextRenderer &text_renderer, uint64_t now_ms) const;
	void OnChar(uint32_t ch);
	void OnBackspace();
};

struct ListItem
{
	std::string text;
	uint32_t color = Colors::Entry;
};

class ScrollList
{
public:
	Rect rect;
	int row_height = 13; // renderScrollableList: 0xd per row
	int text_height = FontSize::Normal;
	std::vector<ListItem> items;
	int top = 0;
	int selected = -1;
	const Image *highlight = nullptr; // tiled behind the selected row; null = no selection drawn

	void Draw(Canvas &canvas, TextRenderer &text) const;
	int RowAt(int x, int y) const; // item index or -1
	int VisibleRows() const { return rect.h / row_height; }
	void ClampTop();
	void EnsureVisible(int index);
};

class Scrollbar
{
public:
	Rect rect;
	const Image *up = nullptr, *up_pressed = nullptr;
	const Image *down = nullptr, *down_pressed = nullptr;
	const Image *thumb = nullptr;

	void Draw(Canvas &canvas, int top, int max_top) const;
	// Returns the scroll delta for a click (-1/+1 arrows, +-page on the track), 0 if not on the bar.
	int OnMouseDown(int x, int y, int top, int max_top, int page);
	void OnMouseUp() { m_up_held = m_down_held = false; }

private:
	bool m_up_held = false;
	bool m_down_held = false;
};

class CheckBox
{
public:
	Rect rect;
	const Image *unchecked = nullptr;
	const Image *checked = nullptr;
	bool value = false;

	void Draw(Canvas &canvas) const;
};

// The login server's banner (OP_LoginBanner) over the top of server select: sbanner.bmp with the
// text running right to left through its slot, over and over (displayUIBanner @100012d0,
// initializeBannerAnimation @10001240, updateUIBannerAnimation @10001300).
class BannerTicker
{
public:
	static constexpr int Left = 0x16, Right = 0x198, Top = 0x14; // the slot
	static constexpr size_t MaxChars = 0x80;                     // loadBannerStrings' buffer
	// A pixel each pass of displayServerSelectionScreen's loop, which waits 10 ms for a packet.
	static constexpr uint64_t StepMs = 10;

	const Image *image = nullptr;
	const Image *overlay = nullptr;

	void Show(const std::string &text, TextRenderer &renderer); // empty: no banner
	bool Shown() const { return !m_text.empty(); }
	// Moves the text on to now_ms. Paused (a dialog up, whose own loop runs in eqmain), it stays.
	void Advance(uint64_t now_ms, bool paused, TextRenderer &renderer);
	void Step(TextRenderer &renderer);
	void Draw(Canvas &canvas, TextRenderer &renderer) const;

	int X() const { return m_x; }
	std::string Rest() const { return m_text.substr(m_first); } // what hasn't run off the left yet

private:
	void Restart(TextRenderer &renderer);
	size_t NextChar(size_t at) const; // past the UTF-8 character at `at`

	std::string m_text;
	size_t m_first = 0;  // the first character still in the slot (DAT_1005e020)
	int m_x = Right;     // where it's drawn (DAT_1005e014)
	int m_width = 0;     // how much of the text shows (DAT_1005e010)
	int m_extent = 0;    // the text's width from m_first (DAT_1005e018)
	uint64_t m_last_ms = 0;
};

// The largest font height <= start at which every label fits w x h
// (drawTextWithVerticalAdjustment run over a group of buttons).
int FitTextHeight(TextRenderer &text, const std::vector<std::string> &labels, int w, int h, int start = FontSize::Large);
