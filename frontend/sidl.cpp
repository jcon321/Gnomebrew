#include "sidl.h"
#include "edit_box.h"
#include "item_tags.h"
#include "tga.h"
#include "xml.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <filesystem>
#include <initializer_list>
#include <fstream>
#include <iterator>

namespace
{
	const char *const BorderNames[BorderPieceCount] = {"TopLeft", "Top", "TopRight", "RightTop", "Right", "RightBottom",
		"BottomRight", "Bottom", "BottomLeft", "LeftTop", "Left", "LeftBottom"};

	bool ReadFile(const std::string &path, std::string &out)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
			return false;
		out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
		return true;
	}

	Rect ReadRect(const XmlNode &node)
	{
		Rect r;
		if (const XmlNode *location = node.Child("Location")) {
			r.x = location->ChildInt("X", 0);
			r.y = location->ChildInt("Y", 0);
		}
		if (const XmlNode *size = node.Child("Size")) {
			r.w = size->ChildInt("CX", 0);
			r.h = size->ChildInt("CY", 0);
		}
		return r;
	}

	uint32_t ReadColor(const XmlNode &node)
	{
		return (static_cast<uint32_t>(node.ChildInt("R", 0) & 0xff) << 16) | (static_cast<uint32_t>(node.ChildInt("G", 0) & 0xff) << 8) |
		       static_cast<uint32_t>(node.ChildInt("B", 0) & 0xff);
	}

	SidlButtonTemplate ReadButtonTemplate(const XmlNode &node)
	{
		SidlButtonTemplate t;
		t.normal = node.ChildText("Normal");
		t.pressed = node.ChildText("Pressed");
		t.flyby = node.ChildText("Flyby");
		t.disabled = node.ChildText("Disabled");
		t.pressed_flyby = node.ChildText("PressedFlyby");
		t.normal_decal = node.ChildText("NormalDecal");
		return t;
	}

	Rect Intersect(const Rect &a, const Rect &b)
	{
		int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
		int x1 = std::min(a.Right(), b.Right()), y1 = std::min(a.Bottom(), b.Bottom());
		return {x0, y0, std::max(x1 - x0, 0), std::max(y1 - y0, 0)};
	}

	std::string ToLowerCopy(std::string s)
	{
		for (auto &c : s)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}
}

// ---------------------------------------------------------------- animations

const SidlFrame *SidlAnimation::FrameAt(uint64_t now_ms) const
{
	if (frames.empty())
		return nullptr;
	if (frames.size() == 1)
		return &frames[0];
	uint64_t total = 0;
	for (const auto &f : frames)
		total += static_cast<uint64_t>(std::max(f.duration, 1));
	uint64_t t = cycle ? now_ms % total : std::min<uint64_t>(now_ms, total - 1);
	for (const auto &f : frames) {
		uint64_t d = static_cast<uint64_t>(std::max(f.duration, 1));
		if (t < d)
			return &f;
		t -= d;
	}
	return &frames.back();
}

bool SidlAnimation::Cell(int cell, SidlFrame &out) const
{
	if (!grid || cell < 0 || frames.empty() || cell_width <= 0 || cell_height <= 0)
		return false;
	const SidlFrame &first = frames.front();
	int columns = first.source.w / cell_width, rows = first.source.h / cell_height;
	int per_frame = columns * rows;
	if (per_frame <= 0)
		return false;
	if (cell >= static_cast<int>(frames.size()) * per_frame)
		cell = 0;
	out = frames[cell / per_frame];
	int index = cell % per_frame;
	int column = vertical ? index / rows : index % columns;
	int row = vertical ? index % rows : index / columns;
	out.source = {out.source.x + column * cell_width, out.source.y + row * cell_height, cell_width, cell_height};
	return true;
}

int SidlFontHeight(int font)
{
	static const int heights[] = {10, 12, 14, 15, 16, 20, 24};
	return font >= 0 && font < 7 ? heights[font] : 15;
}

int SidlFontWeight(int font)
{
	return font == 5 || font == 6 ? 700 : 100;
}

// ---------------------------------------------------------------- textures

const Image *SidlTextures::Get(const std::string &name)
{
	std::string key = ToLowerCopy(name);
	auto cached = m_cache.find(key);
	if (cached != m_cache.end())
		return cached->second.get();

	// The skin files are mixed case and Linux is case sensitive, so index the folders once: the
	// default's first, then the skin's over them.
	if (!m_scanned) {
		m_scanned = true;
		for (const std::string *dir : {&m_default_dir, &m_dir}) {
			if (dir->empty())
				continue;
			std::error_code ec;
			for (const auto &entry : std::filesystem::directory_iterator(*dir, ec))
				m_files[ToLowerCopy(entry.path().filename().string())] = entry.path().string();
		}
	}

	std::unique_ptr<Image> image;
	auto file = m_files.find(key);
	std::string data;
	if (file != m_files.end() && ReadFile(file->second, data)) {
		std::vector<uint8_t> bytes(data.begin(), data.end());
		auto decoded = std::make_unique<Image>();
		bool ok = key.size() > 4 && key.compare(key.size() - 4, 4, ".bmp") == 0 ? DecodeBmp(bytes, *decoded) : DecodeTga(bytes, *decoded);
		if (ok)
			image = std::move(decoded);
	}
	if (!image)
		m_missing.push_back(name);
	const Image *result = image.get();
	m_cache[key] = std::move(image);
	return result;
}

// ---------------------------------------------------------------- definitions

namespace
{
	// A folder's files by their lowercase names (the skins are mixed case; Linux isn't forgiving).
	std::map<std::string, std::string> IndexFolder(const std::string &dir)
	{
		std::map<std::string, std::string> files;
		std::error_code ec;
		if (!dir.empty())
			for (const auto &entry : std::filesystem::directory_iterator(dir, ec))
				files[ToLowerCopy(entry.path().filename().string())] = entry.path().string();
		return files;
	}
}

bool SidlDefinitions::Load(const std::string &ui_dir, std::string &error)
{
	// One folder: a file missing is a warning, not a failure (the default skin is the last resort).
	m_dir = ui_dir;
	m_default_dir.clear();
	m_files = IndexFolder(ui_dir);
	m_default_files.clear();
	m_animations.clear();
	m_window_templates.clear();
	m_frame_templates.clear();
	m_slider_templates.clear();
	m_button_templates.clear();
	m_pieces.clear();
	m_warnings.clear();

	std::string text;
	std::string equi = FilePath("EQUI.xml");
	if (equi.empty() || !ReadFile(equi, text)) {
		error = "Can't read " + ui_dir + "/EQUI.xml";
		return false;
	}
	auto root = ParseXml(text, error);
	if (!root) {
		error = "EQUI.xml: " + error;
		return false;
	}
	// EQUI.xml is a list of <Composite><Include>file</Include>...</Composite>, in load order.
	std::vector<std::string> includes;
	std::function<void(const XmlNode &)> collect = [&](const XmlNode &node) {
		for (const auto &child : node.children) {
			if (child->name == "Include")
				includes.push_back(child->text);
			else
				collect(*child);
		}
	};
	collect(*root);

	for (const auto &file : includes)
		if (ToLowerCopy(file) != "sidl.xml") {
			std::string file_error;
			if (!LoadFile(file, file_error))
				m_warnings.push_back(file_error);
		}
	return true;
}

bool SidlDefinitions::Load(const std::string &skin_dir, const std::string &default_dir, std::string &error)
{
	if (ToLowerCopy(skin_dir) == ToLowerCopy(default_dir))
		return Load(default_dir, error);
	m_dir = skin_dir;
	m_default_dir = default_dir;
	m_files = IndexFolder(skin_dir);
	m_default_files = IndexFolder(default_dir);
	m_animations.clear();
	m_window_templates.clear();
	m_frame_templates.clear();
	m_slider_templates.clear();
	m_button_templates.clear();
	m_pieces.clear();
	m_warnings.clear();

	// processXmlIncludes: each <Include> read as EQUI.xml was, from the skin's folder or the default's.
	std::string text;
	std::string equi = FilePath("EQUI.xml");
	if (equi.empty() || !ReadFile(equi, text)) {
		error = "Can't read EQUI.xml in " + skin_dir + " or " + default_dir;
		return false;
	}
	auto root = ParseXml(text, error);
	if (!root) {
		error = "EQUI.xml: " + error;
		return false;
	}
	std::vector<std::string> includes;
	std::function<void(const XmlNode &)> collect = [&](const XmlNode &node) {
		for (const auto &child : node.children) {
			if (child->name == "Include")
				includes.push_back(child->text);
			else
				collect(*child);
		}
	};
	collect(*root);
	for (const auto &file : includes)
		if (ToLowerCopy(file) != "sidl.xml" && !LoadFile(file, error))
			return false;
	return true;
}

std::string SidlDefinitions::FilePath(const std::string &file) const
{
	std::string key = ToLowerCopy(file);
	if (auto it = m_files.find(key); it != m_files.end())
		return it->second;
	if (auto it = m_default_files.find(key); it != m_default_files.end())
		return it->second;
	return {};
}

bool SidlDefinitions::LoadFile(const std::string &file, std::string &error)
{
	std::string text;
	std::string path = FilePath(file);
	if (path.empty() || !ReadFile(path, text)) {
		error = "missing " + file;
		return false;
	}
	return LoadText(text, file, error);
}

void SidlDefinitions::LoadText(const std::string &xml, const std::string &name)
{
	std::string error;
	if (!LoadText(xml, name, error))
		m_warnings.push_back(error);
}

bool SidlDefinitions::LoadText(const std::string &xml, const std::string &name, std::string &error)
{
	auto root = ParseXml(xml, error);
	if (!root) {
		error = name + ": " + error;
		return false;
	}
	for (const auto &child : root->children)
		ReadElement(*child);
	return true;
}

// ---------------------------------------------------------------- skins

std::string SidlSkinDirectory(const std::string &eq_dir, const std::string &name)
{
	auto find = [](const std::string &dir, const std::string &entry) {
		std::error_code ec;
		std::string want = ToLowerCopy(entry);
		for (const auto &e : std::filesystem::directory_iterator(dir, ec))
			if (ToLowerCopy(e.path().filename().string()) == want)
				return e.path().string();
		return dir + "/" + entry;
	};
	return find(find(eq_dir, "uifiles"), name);
}

bool LoadSidlSkin(const std::string &eq_dir, const std::string &name, SidlSkin &skin, std::string &message, std::string &error)
{
	std::string default_dir = SidlSkinDirectory(eq_dir, "default");
	skin.name = name;
	skin.fell_back = false;
	skin.definitions = std::make_unique<SidlDefinitions>();
	std::string skin_dir = SidlSkinDirectory(eq_dir, name);
	bool is_default = ToLowerCopy(name) == "default";
	if (skin.definitions->Load(skin_dir, default_dir, error)) {
		skin.textures = std::make_unique<SidlTextures>(skin_dir, default_dir);
		return true;
	}
	if (is_default)
		return false;
	// InitNewUI: "Error loading skin "%s", attempting to load default." into the line
	// CDisplay_ActivateMainUI puts in the chat, and the default skin's files instead.
	message = "Error loading skin \"" + name + "\", attempting to load default.";
	std::string skin_error = error;
	skin.fell_back = true;
	skin.definitions = std::make_unique<SidlDefinitions>();
	if (!skin.definitions->Load(default_dir, error)) {
		error = skin_error + "; " + error;
		return false;
	}
	error = skin_error;
	skin.textures = std::make_unique<SidlTextures>(default_dir);
	return true;
}

std::vector<std::string> SidlSkinNames(const std::string &eq_dir)
{
	std::vector<std::string> names;
	std::error_code ec;
	for (const auto &entry : std::filesystem::directory_iterator(SidlSkinDirectory(eq_dir, ""), ec)) {
		std::string name = entry.path().filename().string();
		if (entry.is_directory(ec) && !name.empty() && name[0] != '.')
			names.push_back(name);
	}
	std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) { return ToLowerCopy(a) < ToLowerCopy(b); });
	return names;
}

void SidlDefinitions::ReadElement(const XmlNode &node)
{
	std::string item = node.Attribute("item");
	if (item.empty())
		return;

	if (node.name == "Ui2DAnimation") {
		SidlAnimation animation;
		animation.cycle = node.ChildBool("Cycle", true);
		animation.grid = node.ChildBool("Grid", false);
		animation.vertical = node.ChildBool("Vertical", false);
		animation.cell_width = node.ChildInt("CellWidth", 0);
		animation.cell_height = node.ChildInt("CellHeight", 0);
		for (const XmlNode *f : node.Children("Frames")) {
			SidlFrame frame;
			frame.texture = f->ChildText("Texture");
			frame.source = ReadRect(*f);
			if (const XmlNode *hotspot = f->Child("Hotspot")) {
				frame.hotspot_x = hotspot->ChildInt("X", 0);
				frame.hotspot_y = hotspot->ChildInt("Y", 0);
			}
			frame.duration = f->ChildInt("Duration", 1000);
			animation.frames.push_back(frame);
		}
		m_animations[item] = std::move(animation);
		return;
	}

	if (node.name == "WindowDrawTemplate") {
		SidlWindowTemplate t;
		t.background = node.ChildText("Background");
		if (const XmlNode *border = node.Child("Border"))
			for (int i = 0; i < BorderPieceCount; ++i)
				t.border[i] = border->ChildText(BorderNames[i]);
		if (const XmlNode *title = node.Child("Titlebar")) {
			t.title_left = title->ChildText("Left");
			t.title_middle = title->ChildText("Middle");
			t.title_right = title->ChildText("Right");
		}
		if (const XmlNode *vsb = node.Child("VSBTemplate")) {
			if (const XmlNode *up = vsb->Child("UpButton"))
				t.vscroll.up = ReadButtonTemplate(*up);
			if (const XmlNode *down = vsb->Child("DownButton"))
				t.vscroll.down = ReadButtonTemplate(*down);
			if (const XmlNode *thumb = vsb->Child("Thumb")) {
				t.vscroll.thumb_top = thumb->ChildText("Top");
				t.vscroll.thumb_middle = thumb->ChildText("Middle");
				t.vscroll.thumb_bottom = thumb->ChildText("Bottom");
			}
			t.vscroll.gutter = vsb->ChildText("MiddleTextureInfo");
			if (const XmlNode *tint = vsb->Child("MiddleTint"))
				t.vscroll.gutter_tint = ReadColor(*tint);
		}
		if (const XmlNode *box = node.Child("CloseBox"))
			t.close_box = ReadButtonTemplate(*box);
		if (const XmlNode *box = node.Child("MinimizeBox"))
			t.minimize_box = ReadButtonTemplate(*box);
		m_window_templates[item] = std::move(t);
		return;
	}

	if (node.name == "FrameTemplate") {
		SidlFrameTemplate t;
		for (int i = 0; i < BorderPieceCount; ++i)
			t.border[i] = node.ChildText(BorderNames[i]);
		t.overlap_left = node.ChildInt("OverlapLeft", 0);
		t.overlap_top = node.ChildInt("OverlapTop", 0);
		t.overlap_right = node.ChildInt("OverlapRight", 0);
		t.overlap_bottom = node.ChildInt("OverlapBottom", 0);
		t.middle = node.ChildText("Middle");
		m_frame_templates[item] = std::move(t);
		return;
	}

	if (node.name == "ButtonDrawTemplate") {
		m_button_templates[item] = ReadButtonTemplate(node);
		return;
	}

	if (node.name == "SliderDrawTemplate") {
		SidlSliderTemplate t;
		if (const XmlNode *thumb = node.Child("Thumb"))
			t.thumb = ReadButtonTemplate(*thumb);
		t.background = node.ChildText("Background");
		t.cap_left = node.ChildText("EndCapLeft");
		t.cap_right = node.ChildText("EndCapRight");
		m_slider_templates[item] = std::move(t);
		return;
	}

	static const char *const PieceTypes[] = {"Screen", "Button", "Label", "StaticAnimation", "StaticText", "StaticFrame",
		"Editbox", "Listbox", "Gauge", "Slider", "Combobox", "Page", "TabBox", "LayoutBox", "StaticHeader", "STMLbox",
		"SpellGem", "InvSlot"};
	if (std::find(std::begin(PieceTypes), std::end(PieceTypes), node.name) == std::end(PieceTypes))
		return;

	SidlPiece p;
	p.type = node.name;
	p.item = item;
	p.screen_id = node.ChildText("ScreenID", item);
	p.eq_type = node.ChildInt("EQType", 0);
	p.font = node.ChildInt("Font", 3);
	p.relative = node.ChildBool("RelativePosition", true);
	p.rect = ReadRect(node);
	p.has_size = node.Child("Size") != nullptr;
	p.text = node.ChildText("Text");
	p.tooltip = node.ChildText("TooltipReference");
	if (const XmlNode *color = node.Child("TextColor")) {
		p.text_color = ReadColor(*color);
		p.has_text_color = true;
	}
	p.auto_stretch = node.ChildBool("AutoStretch", false);
	p.left_to_left = node.ChildBool("LeftAnchorToLeft", true);
	p.top_to_top = node.ChildBool("TopAnchorToTop", true);
	p.right_to_left = node.ChildBool("RightAnchorToLeft", true);
	p.bottom_to_top = node.ChildBool("BottomAnchorToTop", true);
	p.left_offset = node.ChildInt("LeftAnchorOffset", 0);
	p.top_offset = node.ChildInt("TopAnchorOffset", 0);
	p.right_offset = node.ChildInt("RightAnchorOffset", 0);
	p.bottom_offset = node.ChildInt("BottomAnchorOffset", 0);
	p.transparent = node.ChildBool("Style_Transparent", false);
	p.multiline = node.ChildBool("Style_Multiline", false);
	p.titlebar = node.ChildBool("Style_Titlebar", false);
	p.closebox = node.ChildBool("Style_Closebox", false);
	p.minimizebox = node.ChildBool("Style_Minimizebox", false);
	p.sizable = node.ChildBool("Style_Sizable", false);
	p.align_center = node.ChildBool("AlignCenter", false);
	p.no_wrap = node.ChildBool("NoWrap", false);
	p.align_right = node.ChildBool("AlignRight", false);
	p.checkbox = node.ChildBool("Style_Checkbox", false);
	p.radio_group = node.ChildText("RadioGroup");
	if (const XmlNode *t = node.Child("ButtonDrawTemplate"))
		p.button = ReadButtonTemplate(*t);
	if (const XmlNode *offset = node.Child("DecalOffset")) {
		p.decal.x = offset->ChildInt("X", 0);
		p.decal.y = offset->ChildInt("Y", 0);
	}
	if (const XmlNode *size = node.Child("DecalSize")) {
		p.decal.w = size->ChildInt("CX", 0);
		p.decal.h = size->ChildInt("CY", 0);
	}
	for (const XmlNode *column : node.Children("Columns"))
		p.columns.push_back({column->ChildText("Heading"), column->ChildInt("Width", 0), column->ChildText("Header")});
	if (p.type == "Combobox") {
		for (const XmlNode *choice : node.Children("Choices"))
			p.choices.push_back(choice->text);
		p.list_height = node.ChildInt("ListHeight", 0);
		p.combo_button = node.ChildText("Button");
	}
	p.animation = node.ChildText("Animation");
	p.slider_art = node.ChildText("SliderArt");
	if (p.type == "InvSlot")
		p.slot_background = node.ChildText("Background");
	if (const XmlNode *t = node.Child("SpellGemDrawTemplate")) {
		p.gem_holder = t->ChildText("Holder");
		p.gem_background = t->ChildText("Background");
		p.gem_highlight = t->ChildText("Highlight");
		p.gem_icon_x = node.ChildInt("SpellIconOffsetX", 0);
		p.gem_icon_y = node.ChildInt("SpellIconOffsetY", 0);
	}
	p.text_offset_x = node.ChildInt("TextOffsetX", 0);
	p.text_offset_y = node.ChildInt("TextOffsetY", 0);
	p.gauge_offset_x = node.ChildInt("GaugeOffsetX", 0);
	p.gauge_offset_y = node.ChildInt("GaugeOffsetY", 16);
	if (const XmlNode *tint = node.Child("FillTint"))
		p.fill_tint = ReadColor(*tint);
	if (const XmlNode *tint = node.Child("LinesFillTint"))
		p.lines_fill_tint = ReadColor(*tint);
	p.draw_lines_fill = node.ChildBool("DrawLinesFill", false);
	if (const XmlNode *t = node.Child("GaugeDrawTemplate")) {
		p.gauge.background = t->ChildText("Background");
		p.gauge.fill = t->ChildText("Fill");
		p.gauge.lines = t->ChildText("Lines");
		p.gauge.lines_fill = t->ChildText("LinesFill");
		p.gauge.cap_left = t->ChildText("EndCapLeft");
		p.gauge.cap_right = t->ChildText("EndCapRight");
	}
	p.tab_text = node.ChildText("TabText");
	if (const XmlNode *color = node.Child("TabTextColor"))
		p.tab_text_color = ReadColor(*color);
	if (const XmlNode *color = node.Child("TabTextActiveColor"))
		p.tab_text_active_color = ReadColor(*color);
	p.tab_icon = node.ChildText("TabIcon");
	p.tab_icon_active = node.ChildText("TabIconActive");
	p.tab_border = node.ChildText("TabBorderTemplate");
	p.page_border = node.ChildText("PageBorderTemplate");
	for (const XmlNode *page : node.Children("Pages"))
		p.pages.push_back(page->text);
	p.vscroll = node.ChildBool("Style_VScroll", false);
	p.draw_template = node.ChildText("DrawTemplate");
	p.style_border = node.ChildBool("Style_Border", false);
	for (const XmlNode *piece : node.Children("Pieces"))
		p.pieces.push_back(piece->text);
	m_pieces[item] = std::move(p);
}

const SidlAnimation *SidlDefinitions::Animation(const std::string &name) const
{
	auto it = m_animations.find(name);
	return it != m_animations.end() ? &it->second : nullptr;
}

const SidlButtonTemplate *SidlDefinitions::ButtonTemplate(const std::string &name) const
{
	auto it = m_button_templates.find(name);
	return it != m_button_templates.end() ? &it->second : nullptr;
}

const SidlWindowTemplate *SidlDefinitions::WindowTemplate(const std::string &name) const
{
	auto it = m_window_templates.find(name);
	return it != m_window_templates.end() ? &it->second : nullptr;
}

const SidlFrameTemplate *SidlDefinitions::FrameTemplate(const std::string &name) const
{
	auto it = m_frame_templates.find(name);
	return it != m_frame_templates.end() ? &it->second : nullptr;
}

const SidlSliderTemplate *SidlDefinitions::SliderTemplate(const std::string &name) const
{
	auto it = m_slider_templates.find(name);
	return it != m_slider_templates.end() ? &it->second : nullptr;
}

const SidlPiece *SidlDefinitions::Piece(const std::string &item) const
{
	auto it = m_pieces.find(item);
	return it != m_pieces.end() ? &it->second : nullptr;
}

// ---------------------------------------------------------------- windows

namespace
{
	// A tag's attribute value: `name=` then a quoted or bare word, from the tag as written.
	std::string StmlAttribute(const std::string &tag, const std::string &lower, const char *name)
	{
		std::string key = std::string(name) + "=";
		size_t at = 0;
		while ((at = lower.find(key, at)) != std::string::npos) {
			if (at == 0 || lower[at - 1] == ' ' || lower[at - 1] == '\t')
				break;
			at += key.size();
		}
		if (at == std::string::npos)
			return "";
		at += key.size();
		if (at < tag.size() && tag[at] == '"') {
			size_t end = tag.find('"', at + 1);
			return tag.substr(at + 1, end == std::string::npos ? std::string::npos : end - at - 1);
		}
		size_t end = tag.find_first_of(" \t", at);
		return tag.substr(at, end == std::string::npos ? std::string::npos : end - at);
	}

	struct StmlLinks
	{
		std::vector<std::string> pages;
		uint32_t link = 0x00ffff, mlink = 0x0000ff, alink = 0x000080;
	};

	// STML's lines (<BR> and <P> break them), each as runs of text in one color: <c "#RRGGBB">
	// colors what follows until its </c>, <a href="..."> makes what follows until its </a> a
	// link (ParseSTML's HREF: a FILE:/// one's page is the rest of it), and <body>'s TEXT, LINK,
	// MLINK and ALINK set the colors ("#RRGGBB" only). Other tags are dropped. As
	// CStmlWnd::ParseSTML (@005826a0), a run of whitespace is one space, and none starts a line.
	std::vector<std::vector<SidlWindow::StmlRun>> ParseStml(const std::string &stml, uint32_t color, StmlLinks *links = nullptr)
	{
		std::vector<std::vector<SidlWindow::StmlRun>> lines(1);
		std::vector<uint32_t> colors{color};
		int link = -1;
		bool after_space = false;
		auto hex = [](const std::string &value, uint32_t fallback) {
			return !value.empty() && value[0] == '#' ? static_cast<uint32_t>(strtoul(value.c_str() + 1, nullptr, 16) & 0xffffff) : fallback;
		};
		auto add = [&](const std::string &text) {
			auto &line = lines.back();
			if (!line.empty() && line.back().color == colors.back() && line.back().link == link)
				line.back().text += text;
			else
				line.push_back({text, colors.back(), link});
			after_space = false;
		};
		for (size_t i = 0; i < stml.size(); ++i) {
			if (stml[i] == ' ' || stml[i] == '\t' || stml[i] == '\n' || stml[i] == '\r') {
				if (!after_space && !lines.back().empty())
					add(" ");
				after_space = true;
			}
			else if (stml[i] == '<') {
				size_t end = stml.find('>', i);
				if (end == std::string::npos)
					break;
				std::string written = stml.substr(i + 1, end - i - 1);
				std::string tag = ToLowerCopy(written);
				if (tag == "br" || tag == "br/" || tag == "p")
					lines.emplace_back();
				else if (links && tag.size() > 2 && tag[0] == 'a' && (tag[1] == ' ' || tag[1] == '\t')) {
					std::string href = StmlAttribute(written, tag, "href");
					links->pages.push_back(ToLowerCopy(href.substr(0, 8)) == "file:///" ? href.substr(8) : std::string());
					link = static_cast<int>(links->pages.size()) - 1;
				}
				else if (tag == "/a")
					link = -1;
				else if (tag.rfind("body", 0) == 0 && (tag.size() == 4 || tag[4] == ' ' || tag[4] == '\t')) {
					if (std::string text = StmlAttribute(written, tag, "text"); !text.empty())
						colors.front() = hex(text, colors.front());
					if (links) {
						links->link = hex(StmlAttribute(written, tag, "link"), links->link);
						links->mlink = hex(StmlAttribute(written, tag, "mlink"), links->mlink);
						links->alink = hex(StmlAttribute(written, tag, "alink"), links->alink);
					}
				}
				else if (tag == "/c" && colors.size() > 1)
					colors.pop_back();
				else if (tag.size() > 2 && tag[0] == 'c' && tag[1] == ' ') {
					size_t hash = tag.find('#');
					colors.push_back(hash != std::string::npos ? strtoul(tag.c_str() + hash + 1, nullptr, 16) & 0xffffff
					                                           : colors.back());
				}
				i = end;
			}
			else if (stml.compare(i, 4, "&lt;") == 0) {
				add("<");
				i += 3;
			}
			else if (stml.compare(i, 4, "&gt;") == 0) {
				add(">");
				i += 3;
			}
			else if (stml.compare(i, 5, "&amp;") == 0) {
				add("&");
				i += 4;
			}
			else
				add(std::string(1, stml[i]));
		}
		return lines;
	}

	// A line wrapped into rows at spaces, as the chat window wraps; a word wider than a row has
	// one to itself.
	void WrapStml(TextRenderer &text, const std::vector<SidlWindow::StmlRun> &line, int width, int height, int weight,
		std::vector<std::vector<SidlWindow::StmlRun>> &rows)
	{
		std::vector<SidlWindow::StmlRun> row, word;
		int row_w = 0, word_w = 0;
		auto flush = [&]() {
			if (!row.empty() && row_w + word_w > width) {
				rows.push_back(std::move(row));
				row.clear();
				row_w = 0;
			}
			for (auto &piece : word) {
				if (!row.empty() && row.back().color == piece.color && row.back().link == piece.link)
					row.back().text += piece.text;
				else
					row.push_back(std::move(piece));
			}
			row_w += word_w;
			word.clear();
			word_w = 0;
		};
		for (const auto &run : line)
			for (size_t pos = 0; pos < run.text.size();) {
				size_t space = run.text.find(' ', pos);
				size_t end = space == std::string::npos ? run.text.size() : space + 1;
				std::string piece = run.text.substr(pos, end - pos);
				word_w += text.Measure(piece, height, weight).w;
				word.push_back({piece, run.color, run.link});
				pos = end;
				if (space != std::string::npos)
					flush();
			}
		flush();
		rows.push_back(std::move(row));
	}
}

bool SidlWindow::Build(const SidlDefinitions &defs, const std::string &screen_item, std::string &error)
{
	m_defs = &defs;
	m_controls.clear();
	m_valid = true;
	m_missing_children.clear();
	m_focus = -1;
	m_scroll_control = m_scroll_hover = -1;
	m_scroll_part = m_scroll_hover_part = ScrollPart::None;
	m_minimized = false;
	m_box_hover = m_box_pressed = TitleBox::None;
	const SidlPiece *screen = defs.Piece(screen_item);
	if (!screen || screen->type != "Screen") {
		error = "SIDL screen '" + screen_item + "' not found";
		return false;
	}
	Add(*screen, -1);
	Place(0, screen->rect);
	return true;
}

int SidlWindow::Add(const SidlPiece &piece, int parent)
{
	int index = static_cast<int>(m_controls.size());
	Control control;
	control.def = &piece;
	control.parent = parent;
	control.text = piece.text;
	control.tooltip = piece.tooltip;
	control.text_color = piece.text_color;
	control.columns = piece.columns;
	control.choices = piece.choices;
	if (!piece.draw_template.empty())
		control.frame = m_defs->WindowTemplate(piece.draw_template);
	m_controls.push_back(control);
	if (parent >= 0)
		m_controls[parent].children.push_back(index);
	if (piece.type == "Screen" || piece.type == "Page") {
		for (const auto &item : piece.pieces)
			if (const SidlPiece *child = m_defs->Piece(item))
				if (child != &piece)
					Add(*child, index);
	}
	else if (piece.type == "TabBox") {
		// CTabWnd::CTabWnd: each of its Pages, the first one showing.
		for (const auto &item : piece.pages)
			if (const SidlPiece *page = m_defs->Piece(item))
				if (page->type == "Page")
					Add(*page, index);
		SelectTab(m_controls[index], 0);
	}
	return index;
}

void SidlWindow::Place(int index, const Rect &rect)
{
	Control &control = m_controls[index];
	control.rect = rect;

	// The client area sits inside the border pieces.
	int left = 0, top = 0, right = 0, bottom = 0;
	if (control.frame && control.def->style_border) {
		auto size_of = [&](int piece, bool width) {
			const SidlAnimation *a = m_defs->Animation(control.frame->border[piece]);
			const SidlFrame *f = a ? a->FrameAt(0) : nullptr;
			return f ? (width ? f->source.w : f->source.h) : 0;
		};
		left = size_of(Left, true);
		right = size_of(Right, true);
		top = size_of(Top, false);
		bottom = size_of(Bottom, false);
	}
	control.title = {};
	if (control.frame && control.def->titlebar) {
		const SidlAnimation *a = m_defs->Animation(control.frame->title_middle);
		const SidlFrame *f = a ? a->FrameAt(0) : nullptr;
		int height = f ? f->source.h : 0;
		control.title = {rect.x + left, rect.y + top, rect.w - left - right, height};
		top += height;
	}
	control.client = {rect.x + left, rect.y + top, rect.w - left - right, rect.h - top - bottom};

	const Rect parent = control.client;
	if (control.def->type == "TabBox") {
		// CTabWnd::UpdatePage: every page fills the inside of the page border, under the tabs.
		Rect inside = PageRect(control);
		if (const SidlFrameTemplate *border = m_defs->FrameTemplate(control.def->page_border))
			inside = FrameInside(*border, inside);
		for (int child : control.children)
			Place(child, inside);
		return;
	}
	// A screen inside the window that scrolls (Style_VScroll: the merchant's slots), or a tab's page
	// that does (the options' Colors), moves its pieces up by its scroll position, in pixels, as
	// far as they reach below it.
	int scrolled = 0;
	if (index != 0 && (control.def->type == "Screen" || control.def->type == "Page") && control.def->vscroll &&
	    !control.children.empty()) {
		int bottom = 0;
		for (int child : control.children)
			bottom = std::max(bottom, m_controls[child].def->rect.Bottom());
		control.scroll_page = std::max(parent.h, 1);
		control.scroll_max = std::max(bottom - parent.h, 0);
		control.scroll_pos = std::clamp(control.scroll_pos, 0, control.scroll_max);
		scrolled = control.scroll_pos;
	}
	for (int child : control.children) {
		const SidlPiece &piece = *m_controls[child].def;
		Rect r = piece.rect;
		r.y -= scrolled;
		if (m_controls[child].placed) {
			const Rect &at = m_controls[child].place;
			r = {parent.x + at.x, parent.y + at.y, at.w, at.h};
		}
		else if (piece.auto_stretch) {
			int l = piece.left_to_left ? parent.x + piece.left_offset : parent.Right() - piece.left_offset;
			int t = piece.top_to_top ? parent.y + piece.top_offset : parent.Bottom() - piece.top_offset;
			int rr = piece.right_to_left ? parent.x + piece.right_offset : parent.Right() - piece.right_offset;
			int b = piece.bottom_to_top ? parent.y + piece.bottom_offset : parent.Bottom() - piece.bottom_offset;
			r = {l, t, rr - l, b - t};
		}
		else {
			if (!piece.has_size) {
				if (const SidlAnimation *a = m_defs->Animation(piece.animation))
					if (const SidlFrame *f = a->FrameAt(0)) {
						r.w = f->source.w;
						r.h = f->source.h;
					}
			}
			// RelativePosition false places it in screen coordinates.
			if (piece.relative) {
				r.x += parent.x;
				r.y += parent.y;
			}
		}
		Place(child, r);
	}
}

SidlWindow::Control *SidlWindow::Find(const std::string &screen_id)
{
	for (auto &control : m_controls)
		if (control.def->screen_id == screen_id)
			return &control;
	Missing(screen_id);
	return nullptr;
}

const SidlWindow::Control *SidlWindow::Find(const std::string &screen_id) const
{
	for (const auto &control : m_controls)
		if (control.def->screen_id == screen_id)
			return &control;
	Missing(screen_id);
	return nullptr;
}

void SidlWindow::Missing(const std::string &screen_id) const
{
	if (!m_checking)
		return;
	m_valid = false;
	if (std::find(m_missing_children.begin(), m_missing_children.end(), screen_id) == m_missing_children.end())
		m_missing_children.push_back(screen_id);
}

void SidlWindow::Move(const std::string &screen_id, const Rect &rect)
{
	if (Control *control = Find(screen_id))
		Place(static_cast<int>(control - m_controls.data()), rect);
}

void SidlWindow::Reposition(const std::string &screen_id, int x, int y)
{
	Control *control = Find(screen_id);
	if (!control || control->parent < 0)
		return;
	const Control &parent = m_controls[control->parent];
	control->place = {x, y, control->rect.w, control->rect.h};
	control->placed = true;
	Place(control->parent, parent.rect);
}

void SidlWindow::Focus(const std::string &screen_id)
{
	// "" is no focus, even in a window with controls that have no ScreenID (the bug report's labels).
	Control *control = screen_id.empty() ? nullptr : Find(screen_id);
	m_focus = control ? static_cast<int>(control - m_controls.data()) : -1;
}

bool SidlWindow::Focused(const std::string &screen_id) const
{
	const Control *control = Find(screen_id);
	return control && m_focus == static_cast<int>(control - m_controls.data());
}

bool SidlWindow::Typing() const
{
	return m_focus >= 0 && Shown(m_controls[m_focus]) && m_controls[m_focus].enabled && m_controls[m_focus].editable;
}

Rect SidlWindow::ContentRect(const Control &control) const
{
	Rect r = control.client;
	if (HasScrollbar(control))
		r.w -= LayoutScrollbar(control).bar.w;
	return r;
}

bool SidlWindow::Shown(const Control &control) const
{
	for (const Control *c = &control; c; c = c->parent >= 0 ? &m_controls[c->parent] : nullptr)
		if (!c->visible)
			return false;
	return true;
}

Rect SidlWindow::AnimationSize(const std::string &name) const
{
	const SidlAnimation *a = m_defs ? m_defs->Animation(name) : nullptr;
	const SidlFrame *f = a ? a->FrameAt(0) : nullptr;
	return f ? Rect{0, 0, f->source.w, f->source.h} : Rect{};
}

void SidlWindow::BorderInsets(int &left, int &top, int &right, int &bottom) const
{
	left = top = right = bottom = 0;
	if (m_controls.empty())
		return;
	const Control &root = m_controls.front();
	if (!root.frame || !root.def->style_border)
		return;
	left = AnimationSize(root.frame->border[Left]).w;
	right = AnimationSize(root.frame->border[Right]).w;
	top = AnimationSize(root.frame->border[Top]).h;
	bottom = AnimationSize(root.frame->border[Bottom]).h;
}

Rect SidlWindow::TitleBoxRect(TitleBox box) const
{
	if (m_controls.empty() || box == TitleBox::None)
		return {};
	const Control &root = m_controls.front();
	if (!root.frame || root.title.h <= 0)
		return {};
	// CXWnd's hit test rects (@00571540, pieces 3 and 5), from the rect inside the border: the
	// minimize box 8 in from its left and 2 down, the close box ending 7 short of its right and
	// 1 down; each its Normal frame's size.
	const Rect &t = root.title;
	if (box == TitleBox::Close) {
		if (!HasCloseBox())
			return {};
		Rect size = AnimationSize(root.frame->close_box.normal);
		return {t.Right() - 7 - size.w, t.y + 1, size.w, size.h};
	}
	if (!HasMinimizeBox())
		return {};
	Rect size = AnimationSize(root.frame->minimize_box.normal);
	return {t.x + 8, t.y + 2, size.w, size.h};
}

SidlWindow::TitleBox SidlWindow::TitleBoxAt(int x, int y) const
{
	for (TitleBox box : {TitleBox::Close, TitleBox::Minimize}) {
		Rect r = TitleBoxRect(box);
		if (r.w > 0 && r.Contains(x, y))
			return box;
	}
	return TitleBox::None;
}

bool SidlWindow::HitTest(const Control &control, int x, int y) const
{
	if (!control.rect.Contains(x, y) || !Shown(control))
		return false;
	for (int p = control.parent; p >= 0; p = m_controls[p].parent)
		if (!m_controls[p].client.Contains(x, y))
			return false;
	return true;
}

bool SidlWindow::SelectListRow(Control &control, int x, int y)
{
	Rect content = ContentRect(control);
	int top = content.y + ListHeaderHeight(control);
	if (x < content.x || x >= content.Right() || y < top || y >= content.Bottom())
		return false;
	// GetItemAtPoint: the rows from the top less VScrollPos, in pixels.
	int row = (y - top + std::max(control.scroll_pos, 0)) / ListRowHeight(control);
	if (row >= static_cast<int>(control.rows.size()))
		return false;
	control.selected_row = row;
	// CListWnd::GetCurCol: the column under the click, by the columns' widths.
	control.selected_column = -1;
	int left = content.x;
	for (size_t c = 0; c < control.columns.size(); ++c) {
		if (x >= left && x < left + control.columns[c].width) {
			control.selected_column = static_cast<int>(c);
			break;
		}
		left += control.columns[c].width;
	}
	return true;
}

std::string SidlWindow::RightPressList(int x, int y)
{
	if (m_minimized)
		return "";
	for (int i = static_cast<int>(m_controls.size()) - 1; i >= 0; --i) {
		Control &control = m_controls[i];
		if (control.def->type == "Listbox" && control.enabled && Shown(control) && HitTest(control, x, y))
			return SelectListRow(control, x, y) ? control.def->screen_id : "";
	}
	return "";
}

bool SidlWindow::InteractiveAt(int x, int y) const
{
	if (m_minimized)
		return false;
	for (const auto &control : m_controls) {
		const std::string &type = control.def->type;
		if ((type == "Button" || type == "Editbox" || type == "InvSlot" || type == "SpellGem" || type == "Slider" ||
		     type == "Combobox" || type == "Listbox" || type == "Gauge" || control.clickable) &&
		    control.enabled && HitTest(control, x, y))
			return true;
		if (type == "Combobox" && control.list_open && ComboListRect(control).Contains(x, y))
			return true;
		if (HasScrollbar(control) && LayoutScrollbar(control).bar.Contains(x, y) && HitTest(control, x, y))
			return true;
		if (type == "TabBox" && HitTest(control, x, y) && TabAt(control, x, y) >= 0)
			return true;
		if (type == "STMLbox" && Shown(control))
			for (const StmlHit &hit : control.stml_hits)
				if (hit.rect.Contains(x, y))
					return true;
	}
	return false;
}

void SidlDrawButtonText(TextRenderer &text, Canvas &canvas, const Rect &rect, const std::string &str, int height,
	uint32_t rgb, int weight)
{
	// As many words on each line as fit (at least one).
	std::vector<std::string> lines;
	TextSize whole = text.Measure(str, height, weight);
	if (whole.w <= rect.w)
		lines.push_back(str);
	else {
		std::string line;
		size_t start = 0;
		while (start < str.size()) {
			size_t end = str.find(' ', start);
			std::string word = str.substr(start, end == std::string::npos ? std::string::npos : end - start);
			start = end == std::string::npos ? str.size() : end + 1;
			if (word.empty())
				continue;
			std::string longer = line.empty() ? word : line + " " + word;
			if (!line.empty() && text.Measure(longer, height, weight).w > rect.w) {
				lines.push_back(line);
				line = word;
			}
			else
				line = longer;
		}
		if (!line.empty())
			lines.push_back(line);
	}
	int y = rect.y + (rect.h - whole.h * static_cast<int>(lines.size())) / 2;
	for (const auto &line : lines) {
		TextSize size = text.Measure(line, height, weight);
		text.Draw(canvas, rect.x + (rect.w - size.w) / 2, y, line, height, rgb, weight);
		y += whole.h;
	}
}

const SidlWindow::Control *SidlWindow::ControlAt(int x, int y) const
{
	// Children come after their parents, and later pieces are drawn over earlier ones, but static
	// animations go under the rest (DrawControl).
	if (m_minimized)
		return nullptr;
	for (int pass = 0; pass < 2; ++pass)
		for (size_t i = m_controls.size(); i-- > 1;) {
			const Control &control = m_controls[i];
			if ((control.def->type == "StaticAnimation") == (pass == 1) && Shown(control) && HitTest(control, x, y))
				return &control;
		}
	return nullptr;
}

std::string SidlWindow::ButtonAt(int x, int y) const
{
	if (m_minimized)
		return "";
	for (auto it = m_controls.rbegin(); it != m_controls.rend(); ++it)
		if ((it->def->type == "Button" || it->def->type == "InvSlot" || it->def->type == "SpellGem") && it->enabled &&
		    HitTest(*it, x, y))
			return it->def->screen_id;
	return "";
}

void SidlWindow::CancelPress()
{
	for (auto &control : m_controls)
		control.pressed = false;
}

void SidlWindow::Check(const std::string &screen_id)
{
	Control *target = Find(screen_id);
	if (!target)
		return;
	if (!target->def->radio_group.empty())
		for (auto &control : m_controls)
			if (control.def->radio_group == target->def->radio_group)
				control.checked = false;
	target->checked = true;
}

void SidlWindow::SelectTab(Control &tab_box, int index)
{
	if (index < 0 || index >= static_cast<int>(tab_box.children.size()))
		return;
	tab_box.tab = index;
	for (int i = 0; i < static_cast<int>(tab_box.children.size()); ++i)
		m_controls[tab_box.children[i]].visible = i == index;
}

int SidlWindow::TabHeight(const Control &tab_box) const
{
	// CTabWnd::CTabWnd: its font's height and 8.
	return SidlFontHeight(tab_box.def->font) + 8;
}

Rect SidlWindow::PageRect(const Control &tab_box) const
{
	// CTabWnd::UpdatePage: the client area below the tabs, reaching up under their bottom
	// corners (the tab border's LeftBottom piece).
	const SidlFrameTemplate *border = m_defs->FrameTemplate(tab_box.def->tab_border);
	int top = TabHeight(tab_box) - (border ? AnimationSize(border->border[LeftBottom]).h : 0);
	const Rect &c = tab_box.client;
	return {c.x, c.y + top, c.w, c.h - top};
}

Rect SidlWindow::TabRect(const Control &tab_box, int index) const
{
	// CTabWnd::CalculateTabRectangle: the tabs share the page's width less the tab border's top
	// corners evenly, starting in from the page border's top left corner.
	int count = static_cast<int>(tab_box.children.size());
	if (index < 0 || index >= count)
		return {};
	const SidlFrameTemplate *tab_border = m_defs->FrameTemplate(tab_box.def->tab_border);
	const SidlFrameTemplate *page_border = m_defs->FrameTemplate(tab_box.def->page_border);
	Rect page = PageRect(tab_box);
	int width = page.w;
	if (tab_border)
		width -= AnimationSize(tab_border->border[TopLeft]).w + AnimationSize(tab_border->border[TopRight]).w;
	int left = page.x + (page_border ? AnimationSize(page_border->border[TopLeft]).w : 0);
	int x0 = left + width * index / count, x1 = left + width * (index + 1) / count;
	return {x0, tab_box.client.y, x1 - x0, TabHeight(tab_box)};
}

int SidlWindow::TabAt(const Control &tab_box, int x, int y) const
{
	for (int i = 0; i < static_cast<int>(tab_box.children.size()); ++i)
		if (TabRect(tab_box, i).Contains(x, y))
			return i;
	return -1;
}

void SidlWindow::DrawTabBox(const Control &tab_box, Canvas &canvas, TextRenderer &text, SidlTextures &textures,
	uint64_t now_ms, const Rect &clip) const
{
	// CTabWnd::Draw: the tabs behind, then the page, then the current tab over it.
	int count = static_cast<int>(tab_box.children.size());
	for (int i = 0; i < count; ++i)
		if (i != tab_box.tab)
			DrawTab(tab_box, i, canvas, text, textures, now_ms, clip);
	// CTabWnd::DrawCurrentPage: the page border, its top edge only under the tabs behind (the
	// current tab opens onto the page).
	canvas.SetClip(clip);
	if (const SidlFrameTemplate *border = m_defs->FrameTemplate(tab_box.def->page_border)) {
		Rect pieces[BorderPieceCount];
		LayoutFrame(border->border, PageRect(tab_box), now_ms, pieces);
		for (int i = 0; i < BorderPieceCount; ++i)
			if (i != Top && pieces[i].w > 0 && pieces[i].h > 0)
				DrawAnimation(canvas, textures, border->border[i], pieces[i], now_ms);
		for (int i = 0; i < count; ++i)
			if (i != tab_box.tab) {
				Rect tab = TabRect(tab_box, i);
				DrawAnimation(canvas, textures, border->border[Top], {tab.x, pieces[Top].y, tab.w, pieces[Top].h}, now_ms);
			}
	}
	DrawTab(tab_box, tab_box.tab, canvas, text, textures, now_ms, clip);
	canvas.SetClip(clip);
}

void SidlWindow::DrawTab(const Control &tab_box, int index, Canvas &canvas, TextRenderer &text, SidlTextures &textures,
	uint64_t now_ms, const Rect &clip) const
{
	// CTabWnd::DrawTab: the tab border, the page's TabIcon (TabIconActive on the current tab) in
	// its top left corner inside the border, and its TabText centered across the rest at its top
	// (DrawWrappedText's flags 0x15 don't have 0x20, renderTextWithWordWrap's vertical centering).
	if (index < 0 || index >= static_cast<int>(tab_box.children.size()))
		return;
	const SidlPiece &page = *m_controls[tab_box.children[index]].def;
	bool current = index == tab_box.tab;
	Rect tab = TabRect(tab_box, index);
	Rect tab_clip = Intersect(tab, clip);
	if (!current) {
		// A tab behind sits 2 pixels lower, cut off the page border's bottom edge short of its own
		// bottom, so the page's top edge runs under it.
		tab.y += 2;
		if (const SidlFrameTemplate *page_border = m_defs->FrameTemplate(tab_box.def->page_border))
			tab_clip.h = std::max(tab_clip.h - AnimationSize(page_border->border[Bottom]).h, 0);
	}
	canvas.SetClip(tab_clip);
	Rect inside = tab;
	if (const SidlFrameTemplate *border = m_defs->FrameTemplate(tab_box.def->tab_border)) {
		Rect pieces[BorderPieceCount];
		LayoutFrame(border->border, tab, now_ms, pieces);
		for (int i = 0; i < BorderPieceCount; ++i)
			if (pieces[i].w > 0 && pieces[i].h > 0)
				DrawAnimation(canvas, textures, border->border[i], pieces[i], now_ms);
		// CTabWnd::CalculateTabContentRect: in by the Left, Top and Right pieces.
		int left = AnimationSize(border->border[Left]).w, top = AnimationSize(border->border[Top]).h;
		int right = AnimationSize(border->border[Right]).w;
		inside = {tab.x + left, tab.y + top, tab.w - left - right, tab.h - top};
	}
	const std::string &icon = current ? page.tab_icon_active : page.tab_icon;
	Rect icon_size = AnimationSize(icon);
	if (icon_size.w > 0) {
		DrawAnimation(canvas, textures, icon, {inside.x, inside.y, icon_size.w, icon_size.h}, now_ms);
		inside.x += icon_size.w;
		inside.w -= icon_size.w;
	}
	if (!page.tab_text.empty()) {
		int height = SidlFontHeight(tab_box.def->font), weight = SidlFontWeight(tab_box.def->font);
		TextSize size = text.Measure(page.tab_text, height, weight);
		text.Draw(canvas, inside.x + (inside.w - size.w) / 2, inside.y, page.tab_text, height,
			current ? page.tab_text_active_color : page.tab_text_color, weight);
	}
}

void SidlWindow::DrawCell(Canvas &canvas, SidlTextures &textures, const std::string &name, int cell, const Rect &dest) const
{
	const SidlAnimation *animation = m_defs->Animation(name);
	SidlFrame frame;
	if (!animation || !animation->Cell(cell, frame))
		return;
	if (const Image *image = textures.Get(frame.texture))
		canvas.Stretch(*image, frame.source, dest);
}

void SidlWindow::DrawAnimation(Canvas &canvas, SidlTextures &textures, const std::string &name, const Rect &dest,
	uint64_t now_ms, uint32_t tint) const
{
	const SidlAnimation *animation = m_defs->Animation(name);
	const SidlFrame *frame = animation ? animation->FrameAt(now_ms) : nullptr;
	const Image *image = frame ? textures.Get(frame->texture) : nullptr;
	if (image)
		canvas.Stretch(*image, frame->source, dest, tint, canvas.Clip());
}

void SidlWindow::DrawSpellGem(const Control &control, Canvas &canvas, SidlTextures &textures, uint64_t now_ms) const
{
	// CSpellGemWnd::Draw (DrawButtonTextures @005a6050): an empty gem is the Holder alone (the
	// dark, empty socket). One with a spell is the Background ring in the spell's color, a shade
	// darker for each step of its fade and lighter by 0x20 under the mouse; then the icon at
	// SpellIconOffset at its own size, as opaque as setGaugeColor's alphas say (0xff ready, then
	// 0xea down by 0x15 a step); then the Highlight over them.
	const SidlPiece &def = *control.def;
	if (control.cell < 0) {
		DrawAnimation(canvas, textures, def.gem_holder, control.rect, now_ms);
		return;
	}
	int fade = std::clamp(control.gem_fade, 0, 10);
	uint32_t color = 0;
	for (int shift = 0; shift <= 16; shift += 8) {
		int channel = (control.gem_color >> shift) & 0xff;
		channel -= fade * (channel / 11);
		if (control.hover)
			channel = std::min(channel + 0x20, 0xff);
		color |= static_cast<uint32_t>(channel) << shift;
	}
	DrawAnimation(canvas, textures, def.gem_background, control.rect, now_ms, color);
	if (const SidlAnimation *icons = m_defs->Animation("A_SpellGems")) {
		Rect icon{control.rect.x + def.gem_icon_x, control.rect.y + def.gem_icon_y, icons->cell_width, icons->cell_height};
		if (fade == 0)
			DrawCell(canvas, textures, "A_SpellGems", control.cell, icon);
		else {
			// The quad's alpha, scaled by the window's.
			const int window_alpha = canvas.Alpha();
			canvas.SetAlpha(window_alpha * (0xea - 0x15 * (fade - 1)) / 255);
			DrawCell(canvas, textures, "A_SpellGems", control.cell, icon);
			canvas.SetAlpha(window_alpha);
		}
	}
	DrawAnimation(canvas, textures, def.gem_highlight, control.rect, now_ms);
}

void SidlWindow::DrawGemSprite(Canvas &canvas, SidlTextures &textures, const Control &gem, int cell, const Rect &rect,
	uint32_t background, int icon_alpha, uint64_t now_ms) const
{
	const SidlPiece &def = *gem.def;
	DrawAnimation(canvas, textures, def.gem_background, rect, now_ms, background);
	if (const SidlAnimation *icons = m_defs->Animation("A_SpellGems")) {
		Rect icon{rect.x + def.gem_icon_x, rect.y + def.gem_icon_y, icons->cell_width, icons->cell_height};
		const int window_alpha = canvas.Alpha();
		canvas.SetAlpha(window_alpha * std::clamp(icon_alpha, 0, 255) / 255);
		DrawCell(canvas, textures, "A_SpellGems", cell, icon);
		canvas.SetAlpha(window_alpha);
	}
	DrawAnimation(canvas, textures, def.gem_highlight, rect, now_ms);
}

void SidlWindow::SetParent(const std::string &screen_id, const std::string &parent_id)
{
	Control *control = Find(screen_id);
	Control *parent = Find(parent_id);
	if (!control || !parent || control == parent)
		return;
	int index = static_cast<int>(control - m_controls.data());
	int to = static_cast<int>(parent - m_controls.data());
	if (control->parent >= 0) {
		std::vector<int> &siblings = m_controls[control->parent].children;
		siblings.erase(std::remove(siblings.begin(), siblings.end(), index), siblings.end());
	}
	control->parent = to;
	m_controls[to].children.push_back(index);
	Place(0, m_controls.front().rect);
}

void SidlWindow::DrawAnimation(Canvas &canvas, SidlTextures &textures, const std::string &name, const Rect &dest,
	uint64_t now_ms) const
{
	const SidlAnimation *animation = m_defs->Animation(name);
	const SidlFrame *frame = animation ? animation->FrameAt(now_ms) : nullptr;
	const Image *image = frame ? textures.Get(frame->texture) : nullptr;
	if (image)
		canvas.Stretch(*image, frame->source, dest);
}

void SidlWindow::LayoutBorder(const Control &control, uint64_t now_ms, Rect (&pieces)[BorderPieceCount]) const
{
	LayoutFrame(control.frame->border, control.rect, now_ms, pieces);
}

void SidlWindow::LayoutFrame(const std::string (&border)[BorderPieceCount], const Rect &r, uint64_t now_ms,
	Rect (&pieces)[BorderPieceCount]) const
{
	auto frame_of = [&](int piece) -> const SidlFrame * {
		const SidlAnimation *a = m_defs->Animation(border[piece]);
		return a ? a->FrameAt(now_ms) : nullptr;
	};
	auto w = [&](int piece) { const SidlFrame *f = frame_of(piece); return f ? f->source.w : 0; };
	auto h = [&](int piece) { const SidlFrame *f = frame_of(piece); return f ? f->source.h : 0; };
	// Corners at natural size; edges stretched between them.
	pieces[TopLeft] = {r.x, r.y, w(TopLeft), h(TopLeft)};
	pieces[TopRight] = {r.Right() - w(TopRight), r.y, w(TopRight), h(TopRight)};
	pieces[Top] = {r.x + w(TopLeft), r.y, r.w - w(TopLeft) - w(TopRight), h(Top)};
	pieces[BottomLeft] = {r.x, r.Bottom() - h(BottomLeft), w(BottomLeft), h(BottomLeft)};
	pieces[BottomRight] = {r.Right() - w(BottomRight), r.Bottom() - h(BottomRight), w(BottomRight), h(BottomRight)};
	pieces[Bottom] = {r.x + w(BottomLeft), r.Bottom() - h(Bottom), r.w - w(BottomLeft) - w(BottomRight), h(Bottom)};
	int left_top = r.y + h(TopLeft), left_bottom = r.Bottom() - h(BottomLeft);
	pieces[LeftTop] = {r.x, left_top, w(LeftTop), h(LeftTop)};
	pieces[LeftBottom] = {r.x, left_bottom - h(LeftBottom), w(LeftBottom), h(LeftBottom)};
	pieces[Left] = {r.x, left_top + h(LeftTop), w(Left), left_bottom - h(LeftBottom) - left_top - h(LeftTop)};
	int right_top = r.y + h(TopRight), right_bottom = r.Bottom() - h(BottomRight);
	pieces[RightTop] = {r.Right() - w(RightTop), right_top, w(RightTop), h(RightTop)};
	pieces[RightBottom] = {r.Right() - w(RightBottom), right_bottom - h(RightBottom), w(RightBottom), h(RightBottom)};
	pieces[Right] = {r.Right() - w(Right), right_top + h(RightTop), w(Right), right_bottom - h(RightBottom) - right_top - h(RightTop)};
}

Rect SidlWindow::FrameInside(const SidlFrameTemplate &frame, const Rect &r) const
{
	// CTAFrameDraw::GetInnerRect: in by the widest piece down each side, less the overlap.
	auto widest = [&](std::initializer_list<int> list, bool width) {
		int most = 0;
		for (int piece : list) {
			Rect size = AnimationSize(frame.border[piece]);
			most = std::max(most, width ? size.w : size.h);
		}
		return most;
	};
	int left = widest({LeftTop, Left, LeftBottom}, true) - frame.overlap_left;
	int top = widest({TopLeft, Top, TopRight}, false) - frame.overlap_top;
	int right = widest({RightTop, Right, RightBottom}, true) - frame.overlap_right;
	int bottom = widest({BottomLeft, Bottom, BottomRight}, false) - frame.overlap_bottom;
	return {r.x + left, r.y + top, r.w - left - right, r.h - top - bottom};
}

int SidlWindow::BorderPieceAt(int x, int y) const
{
	if (m_controls.empty())
		return -1;
	const Control &root = m_controls.front();
	if (!root.frame || !root.def->style_border)
		return -1;
	Rect pieces[BorderPieceCount];
	LayoutBorder(root, 0, pieces);
	for (int i = 0; i < BorderPieceCount; ++i)
		if (pieces[i].w > 0 && pieces[i].h > 0 && pieces[i].Contains(x, y))
			return i;
	return -1;
}

void SidlWindow::DrawFrame(const Control &control, Canvas &canvas, SidlTextures &textures, uint64_t now_ms) const
{
	const SidlWindowTemplate *frame = control.frame;
	if (!frame)
		return;
	// Client background: the template texture tiled at its natural size, tinted by the window's
	// BGTint (white leaves it as it is); a window's own (control 0) set to BGType 2, the tint alone.
	if (!control.def->transparent) {
		uint32_t tint = &control == &m_controls.front() ? m_bg_tint : 0xffffff;
		if (&control == &m_controls.front() && !m_bg_texture)
			canvas.FillFaded(control.client, tint); // DoAllDrawing's colored rect, at the UI alpha
		else if (const Image *background = textures.Get(frame->background)) {
			const Rect &dest = control.client;
			for (int y = dest.y; y < dest.Bottom(); y += background->height)
				for (int x = dest.x; x < dest.Right(); x += background->width) {
					Rect part{0, 0, std::min(background->width, dest.Right() - x), std::min(background->height, dest.Bottom() - y)};
					canvas.Stretch(*background, part, {x, y, part.w, part.h}, tint, canvas.Clip());
				}
		}
	}
	if (!control.def->style_border)
		return;
	Rect pieces[BorderPieceCount];
	LayoutBorder(control, now_ms, pieces);
	for (int i = 0; i < BorderPieceCount; ++i)
		if (pieces[i].w > 0 && pieces[i].h > 0)
			DrawAnimation(canvas, textures, frame->border[i], pieces[i], now_ms);
}

void SidlWindow::DrawTitleBox(Canvas &canvas, SidlTextures &textures, TitleBox box, const SidlButtonTemplate &look,
	uint64_t now_ms) const
{
	Rect r = TitleBoxRect(box);
	if (r.w <= 0)
		return;
	// CXWnd::DrawCloseButton: PressedFlyby (or Pressed) while held over it, Flyby under the mouse.
	bool hover = m_box_hover == box, pressed = m_box_pressed == box;
	std::string name = pressed && hover && !look.pressed_flyby.empty() ? look.pressed_flyby
	                   : pressed                                       ? look.pressed
	                   : hover                                         ? look.flyby
	                                                                   : look.normal;
	DrawAnimation(canvas, textures, name.empty() ? look.normal : name, r, now_ms);
}

Rect SidlWindow::ListRowRect(const Control &control, int row) const
{
	Rect content = ContentRect(control);
	int height = ListRowHeight(control);
	// CListWnd::GetItemRect: below the header, up by VScrollPos pixels.
	int top = content.y + ListHeaderHeight(control) - std::max(control.scroll_pos, 0) + row * height;
	return {content.x, top, content.w, height};
}

void SidlWindow::Draw(Canvas &canvas, TextRenderer &text, SidlTextures &textures, uint64_t now_ms) const
{
	if (m_controls.empty())
		return;
	Rect clip = canvas.Clip();
	DrawControl(0, canvas, text, textures, now_ms, clip);
	const Control &root = m_controls.front();
	if (root.lasso != 0 && root.visible && !m_minimized) {
		canvas.SetClip(Intersect(root.client, clip));
		canvas.Frame(root.client, root.lasso);
	}
	// A combo box's list is a window of its own over everything (HandleComboWindowClick's
	// BringWndToTop).
	int open = OpenCombo();
	if (open >= 0 && !m_minimized && Shown(m_controls[open])) {
		canvas.SetClip(clip);
		DrawComboList(m_controls[open], canvas, text, textures, now_ms);
	}
	canvas.SetClip(clip);
}

void SidlWindow::DrawControl(int index, Canvas &canvas, TextRenderer &text, SidlTextures &textures, uint64_t now_ms,
	const Rect &parent_clip) const
{
	const Control &control = m_controls[index];
	if (!control.visible)
		return;
	const SidlPiece &def = *control.def;
	int height = SidlFontHeight(def.font), weight = SidlFontWeight(def.font);
	bool minimized = index == 0 && m_minimized;
	// CXWnd::DoAllDrawing: the frame and title bar inside the control's rect, the rest inside its
	// client area, both cut to the parent's client area (GetScreenClipRect, GetClientClipRect).
	// Its children are cut to the same client area, so nothing spills out of its parent.
	Rect client_clip = Intersect(control.client, parent_clip);
	canvas.SetClip(Intersect(control.rect, parent_clip));
	DrawFrame(control, canvas, textures, now_ms);
	if (control.title.h > 0) {
		const Rect &t = control.title;
		auto width = [&](const std::string &name) {
			const SidlAnimation *a = m_defs->Animation(name);
			const SidlFrame *f = a ? a->FrameAt(now_ms) : nullptr;
			return f ? f->source.w : 0;
		};
		int lw = width(control.frame->title_left), rw = width(control.frame->title_right);
		DrawAnimation(canvas, textures, control.frame->title_middle, {t.x + lw, t.y, t.w - lw - rw, t.h}, now_ms);
		DrawAnimation(canvas, textures, control.frame->title_left, {t.x, t.y, lw, t.h}, now_ms);
		DrawAnimation(canvas, textures, control.frame->title_right, {t.Right() - rw, t.y, rw, t.h}, now_ms);
		if (!control.text.empty()) {
			// DrawWindowAndContents (@005729b0): the window's own font, centered, a pixel above middle.
			TextSize size = text.Measure(control.text, height, weight);
			text.Draw(canvas, t.x + (t.w - size.w) / 2, t.y + (t.h - size.h) / 2 - 1, control.text, height,
				control.text_color, weight);
		}
		if (index == 0) {
			DrawTitleBox(canvas, textures, TitleBox::Minimize, control.frame->minimize_box, now_ms);
			DrawTitleBox(canvas, textures, TitleBox::Close, control.frame->close_box, now_ms);
		}
	}
	if (minimized)
		return;

	canvas.SetClip(client_clip);
	if (def.type == "StaticAnimation") {
		DrawAnimation(canvas, textures, control.animation.empty() ? def.animation : control.animation, control.rect, now_ms);
	}
	else if (def.type == "Button") {
		const SidlButtonTemplate &t = def.button;
		bool down = control.checked || (control.pressed && control.hover);
		std::string name = !control.enabled ? t.disabled
		                   : down            ? (control.hover && !t.pressed_flyby.empty() ? t.pressed_flyby : t.pressed)
		                   : control.hover   ? t.flyby
		                                     : t.normal;
		if (name.empty())
			name = t.normal;
		// A cell_animation takes the place of the template and its decal, filling the button (the item
		// display's icon: CItemDisplayWnd::SetItem makes A_DragItem the Normal and clears the decal, so
		// the window's RedIconBackground doesn't show).
		bool cell_background = !control.cell_animation.empty();
		// Its own alpha scales the window's for its pictures (DoAllDrawing), not its text.
		const int window_alpha = canvas.Alpha();
		if (control.alpha < 255)
			canvas.SetAlpha(window_alpha * std::max(control.alpha, 0) / 255);
		if (cell_background && control.cell >= 0)
			DrawCell(canvas, textures, control.cell_animation, control.cell, control.rect);
		else if (!control.blank && !cell_background && !control.no_background)
			DrawAnimation(canvas, textures, control.background.empty() ? name : control.background, control.rect, now_ms);
		// The decal at its offset (its own size without DecalSize); the text goes in what's right of it.
		// A grid decal (a buff's BuffIcons) shows the control's cell, and nothing without one
		// (CBuffWindow::SetBuffIcon's SetCurCell(-1)).
		Rect text_rect = control.rect;
		const std::string &decal_name = control.decal.empty() ? t.normal_decal : control.decal;
		const SidlAnimation *decal_animation = cell_background ? nullptr : m_defs->Animation(decal_name);
		bool grid_decal = decal_animation && decal_animation->grid;
		if (decal_animation && !control.blank && (!grid_decal || control.cell >= 0)) {
			Rect decal = def.decal.w > 0 && def.decal.h > 0 ? def.decal : AnimationSize(decal_name);
			decal.x += control.rect.x;
			decal.y += control.rect.y;
			if (grid_decal)
				DrawCell(canvas, textures, decal_name, control.cell, decal);
			else
				DrawAnimation(canvas, textures, decal_name, decal, now_ms, control.decal_tint);
			text_rect.w -= decal.Right() - text_rect.x;
			text_rect.x = decal.Right();
		}
		if (!control.text.empty()) {
			// CButtonWnd::Draw: grey when disabled, yellow when checked or under the mouse.
			uint32_t color = !control.enabled                  ? 0x808080
			                 : control.checked || control.hover ? 0xffff00
			                                                    : control.text_color;
			SidlDrawButtonText(text, canvas, text_rect, control.text, height, color, weight);
		}
		canvas.SetAlpha(window_alpha);
	}
	else if (def.type == "InvSlot") {
		// CInvSlotWnd: the slot's own picture (tinted by 0x128, or 0x124 under the mouse), and what's
		// in it over that, untinted.
		uint32_t tint = control.hover ? control.slot_hover_tint : control.slot_tint;
		if (tint != 0xffffff)
			DrawAnimation(canvas, textures, def.slot_background, control.rect, now_ms, tint);
		else
			DrawAnimation(canvas, textures, def.slot_background, control.rect, now_ms);
		if (control.cell >= 0)
			DrawCell(canvas, textures, control.cell_animation, control.cell, control.rect);
		// A stack's count in its bottom right corner: a dark box 12 by 10, a pixel in from the
		// edges, and the number padded to two places over it in font 1 (the CTextureFont the
		// slot makes for itself, @005a75e0), whatever the slot's own font.
		if (control.cell >= 0 && control.count > 0) {
			int r = control.rect.Right(), b = control.rect.Bottom();
			canvas.Fill({r - 13, b - 11, 12, 10}, 0x404040);
			std::string count = std::to_string(control.count);
			if (count.size() < 2)
				count = " " + count;
			text.Draw(canvas, r - 13, b - 11, count, SidlFontHeight(1), 0xffffff, SidlFontWeight(1));
		}
		// The slot CInvSlotMgr_SelectSlot picked (a merchant's selection): a yellow outline around it.
		if (control.checked)
			canvas.Frame(control.rect, 0xffff00);
	}
	else if (def.type == "Slider") {
		DrawSlider(control, canvas, textures, now_ms);
	}
	else if (def.type == "SpellGem") {
		DrawSpellGem(control, canvas, textures, now_ms);
	}
	else if (def.type == "Label" || def.type == "StaticText") {
		if (control.alpha < 255)
			canvas.SetTextAlpha(control.alpha);
		std::string shown = control.text;
		uint32_t color = control.text_color;
		if (def.eq_type != 0 && m_values)
			m_values->Label(def.eq_type, shown, color);
		if (!shown.empty()) {
			// Without NoWrap, broken at the spaces into lines as wide as the label, each one aligned
			// on its own ("Item Being" over "Considered", centered).
			std::vector<std::string> lines;
			if (def.no_wrap)
				lines.push_back(shown);
			else {
				std::string line;
				size_t i = 0;
				while (i < shown.size()) {
					size_t end = shown.find(' ', i);
					std::string word = shown.substr(i, end == std::string::npos ? std::string::npos : end - i);
					std::string longer = line.empty() ? word : line + " " + word;
					if (!line.empty() && text.Measure(longer, height, weight).w > control.rect.w) {
						lines.push_back(line);
						line = word;
					}
					else
						line = longer;
					if (end == std::string::npos)
						break;
					i = end + 1;
				}
				lines.push_back(line);
			}
			int y = control.rect.y;
			for (const std::string &line : lines) {
				TextSize size = text.Measure(line, height, weight);
				int x = control.rect.x;
				if (def.align_center)
					x += (control.rect.w - size.w) / 2;
				else if (def.align_right)
					x += control.rect.w - size.w;
				text.Draw(canvas, x, y, line, height, color, weight);
				y += size.h > 0 ? size.h : height;
			}
		}
		canvas.SetTextAlpha(255);
	}
	else if (def.type == "TabBox") {
		DrawTabBox(control, canvas, text, textures, now_ms, client_clip);
	}
	else if (def.type == "Gauge") {
		DrawGauge(control, canvas, text, textures, now_ms);
	}
	else if (def.type == "Listbox") {
		DrawListbox(control, canvas, text, textures, now_ms);
	}
	else if (def.type == "Combobox") {
		DrawCombo(control, canvas, text, textures, now_ms);
	}
	else if (def.type == "Editbox") {
		// RenderEditWindowText and DrawCaret (edit_box.h).
		EditBox::Draw(control, canvas, text, height, weight, index == m_focus, now_ms);
	}
	else if (def.type == "STMLbox" && control.draw_content) {
		control.draw_content(canvas, text, ContentRect(control));
	}
	else if (def.type == "STMLbox") {
		DrawStml(control, canvas, text);
	}

	if (HasScrollbar(control))
		DrawScrollbar(control, canvas, textures, now_ms);

	// Static animations go under the other pieces (the creation screen lists its city buttons
	// before the maps they sit on; the spellbook its page art before the spells); otherwise
	// pieces stack in the order they're listed.
	for (int pass = 0; pass < 2; ++pass)
		for (int child : control.children)
			if ((m_controls[child].def->type == "StaticAnimation") == (pass == 0))
				DrawControl(child, canvas, text, textures, now_ms, client_clip);
	if (control.draw_over) {
		canvas.SetClip(client_clip);
		control.draw_over(canvas, textures, now_ms);
	}
}

std::string SidlWindow::OnMouse(const InputEvent &event)
{
	// A list's row and a combo box's choice are picked as the button goes down; their window hears
	// of it as the button comes up, as it does of a button's click.
	std::string clicked = Press(event);
	bool down = event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick;
	if (down) {
		m_pressed_pick = clicked;
		m_pressed_double = event.type == InputEvent::Type::DoubleClick && !clicked.empty();
		return clicked;
	}
	if (event.type == InputEvent::Type::MouseUp) {
		m_pick_doubled = false;
		if (clicked.empty()) {
			clicked = m_pressed_pick;
			m_pick_doubled = m_pressed_double && !clicked.empty();
		}
		m_pressed_pick.clear();
		m_pressed_double = false;
	}
	return clicked;
}

Rect SidlWindow::SeparatorRect(const Control &control, int n) const
{
	if (n < 0 || n + 1 >= static_cast<int>(control.columns.size()))
		return {};
	Rect content = ContentRect(control);
	int x = content.x;
	for (int i = 0; i <= n; ++i)
		x += control.columns[i].width;
	return {x - 3, content.y, 6, ListHeaderHeight(control)};
}

bool SidlWindow::OverColumnSeparator() const
{
	for (const Control &control : m_controls)
		if (control.column_sizing && (control.separator_hover >= 0 || control.separator_drag >= 0) && Shown(control))
			return true;
	return false;
}

std::string SidlWindow::Press(const InputEvent &event)
{
	// An STML box's links (HandleMouseClickOnText): the one under the mouse lit, a press on one
	// held, and the button coming up on that same one clicks it.
	for (Control &control : m_controls) {
		if (control.def->type != "STMLbox" || control.stml_links.empty())
			continue;
		int under = -1;
		if (Shown(control) && !m_minimized)
			for (const StmlHit &hit : control.stml_hits)
				if (hit.rect.Contains(event.x, event.y)) {
					under = hit.link;
					break;
				}
		if (event.type == InputEvent::Type::MouseMove)
			control.link_hover = under;
		else if ((event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick) && under >= 0) {
			control.link_pressed = under;
			return "";
		}
		else if (event.type == InputEvent::Type::MouseUp && control.link_pressed >= 0) {
			int pressed = control.link_pressed;
			control.link_pressed = -1;
			if (under == pressed && pressed < static_cast<int>(control.stml_links.size())) {
				control.link_clicked = control.stml_links[pressed];
				return control.def->screen_id;
			}
			return "";
		}
	}
	// A sizable list's column separators (CListWnd+0x13c): the mouse over one (HandleMouseMove), a
	// press on it starts dragging it and is no click on the list (HandleLButtonDown), the mouse
	// moving within the list while dragged moves it by how far it is from its middle
	// (ShiftColumnSeparator: the column no narrower than its 10, the next keeping its width), and
	// the button coming up ends it (HandleLButtonUp).
	for (Control &control : m_controls) {
		if (!control.column_sizing || !Shown(control))
			continue;
		if (event.type == InputEvent::Type::MouseUp && control.separator_drag >= 0) {
			control.separator_drag = -1;
			return "";
		}
		if (event.type == InputEvent::Type::MouseMove) {
			control.separator_hover = -1;
			for (int n = 0; n + 1 < static_cast<int>(control.columns.size()); ++n)
				if (SeparatorRect(control, n).Contains(event.x, event.y)) {
					control.separator_hover = n;
					break;
				}
			if (control.separator_drag >= 0 && ContentRect(control).Contains(event.x, event.y)) {
				Rect sep = SeparatorRect(control, control.separator_drag);
				int delta = event.x - (sep.x + sep.Right()) / 2;
				SidlPiece::Column &column = control.columns[control.separator_drag];
				constexpr int MinWidth = 10; // AddColumn1's from the XML
				if (delta != 0 && column.width + delta >= MinWidth)
					column.width += delta;
			}
		}
		if ((event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick) &&
		    control.separator_hover >= 0 && control.separator_drag < 0) {
			control.separator_drag = control.separator_hover;
			return "";
		}
	}

	// A combo box's list while it's down: a press on a choice picks it, one anywhere else puts the
	// list away (CListWnd's notification to CComboWnd, HandleComboWindowClick).
	if (int open = OpenCombo(); open >= 0) {
		Control &combo = m_controls[open];
		bool press = event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick;
		// Its scrollbar is the list's own (CXWnd's): pressed, held and dragged as any other's, the
		// list staying down.
		if (ComboScrolls(combo)) {
			const int id = ComboScrollId(open);
			Control view = ComboListView(combo);
			ScrollPart part = ScrollPartAt(view, event.x, event.y);
			m_scroll_hover = part != ScrollPart::None ? id : -1;
			m_scroll_hover_part = part;
			if (m_scroll_control == id) {
				if (event.type == InputEvent::Type::MouseMove && m_scroll_part == ScrollPart::Thumb) {
					ScrollLayout layout = LayoutScrollbar(view);
					int travel = layout.track.h - layout.thumb.h;
					if (travel > 0)
						combo.list_scroll = std::clamp(m_scroll_grab_pos + (event.y - m_scroll_grab_y) * view.scroll_max / travel,
							0, view.scroll_max);
				}
				if (event.type == InputEvent::Type::MouseUp) {
					m_scroll_control = -1;
					m_scroll_part = ScrollPart::None;
				}
				return "";
			}
			if (press && part != ScrollPart::None) {
				m_scroll_control = id;
				m_scroll_part = part;
				int page = std::max(view.scroll_page, 1);
				switch (part) {
				case ScrollPart::Up: ScrollComboList(combo, -ScrollStep); break;
				case ScrollPart::Down: ScrollComboList(combo, ScrollStep); break;
				case ScrollPart::PageUp: ScrollComboList(combo, -page); break;
				case ScrollPart::PageDown: ScrollComboList(combo, page); break;
				default:
					m_scroll_grab_y = event.y;
					m_scroll_grab_pos = view.scroll_pos;
					break;
				}
				return "";
			}
		}
		if (!press)
			return "";
		combo.list_open = false;
		Control view = ComboListView(combo);
		if (!view.rect.Contains(event.x, event.y))
			return "";
		const Rect &inside = view.client;
		int row = (event.y - inside.y + view.scroll_pos) / std::max(SidlFontHeight(combo.def->font), 1);
		if (event.y < inside.y || event.y >= inside.Bottom() || row < 0 || row >= static_cast<int>(combo.choices.size()))
			return "";
		combo.choice = row;
		return combo.def->screen_id;
	}
	// A press on a combo box drops its list down (HandleComboWindowClick).
	if (event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick)
		for (int i = static_cast<int>(m_controls.size()) - 1; i >= 0; --i) {
			Control &control = m_controls[i];
			if (control.def->type == "Combobox" && control.enabled && Shown(control) && HitTest(control, event.x, event.y)) {
				control.list_open = !control.choices.empty();
				return "";
			}
		}

	// Scrollbars (adjustScrollPosition @005744d0, in pixels): a press on an arrow steps 2 (OnVScroll 0
	// and 2), on the gutter a page of the client area's height (5 and 6), and the thumb drags (4);
	// held, the arrows and gutter go on every frame (ScrollHeld).
	m_scroll_hover = -1;
	m_scroll_hover_part = ScrollPart::None;
	for (int i = 0; i < static_cast<int>(m_controls.size()); ++i) {
		Control &control = m_controls[i];
		if (!HasScrollbar(control) || !Shown(control))
			continue;
		ScrollPart part = ScrollPartAt(control, event.x, event.y);
		if (part != ScrollPart::None) {
			m_scroll_hover = i;
			m_scroll_hover_part = part;
		}
		if ((event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick) && part != ScrollPart::None) {
			m_scroll_control = i;
			m_scroll_part = part;
			int page = std::max(control.scroll_page, 1);
			switch (part) {
			case ScrollPart::Up: ScrollBy(control, -ScrollStep); break;
			case ScrollPart::Down: ScrollBy(control, ScrollStep); break;
			case ScrollPart::PageUp: ScrollBy(control, -page); break;
			case ScrollPart::PageDown: ScrollBy(control, page); break;
			default:
				m_scroll_grab_y = event.y;
				m_scroll_grab_pos = control.scroll_pos;
				break;
			}
			return "";
		}
	}
	if (m_scroll_control >= 0) {
		Control &control = m_controls[m_scroll_control];
		if (event.type == InputEvent::Type::MouseMove && m_scroll_part == ScrollPart::Thumb) {
			ScrollLayout layout = LayoutScrollbar(control);
			int travel = layout.track.h - layout.thumb.h;
			if (travel > 0) {
				control.scroll_pos = std::clamp(m_scroll_grab_pos + (event.y - m_scroll_grab_y) * control.scroll_max / travel, 0,
					control.scroll_max);
				Scrolled(control);
			}
		}
		if (event.type == InputEvent::Type::MouseUp) {
			m_scroll_control = -1;
			m_scroll_part = ScrollPart::None;
		}
		return "";
	}

	// CTabWnd's left button down: a press on a tab shows its page, and a new page is told its
	// window (WndNotification 0x16, the page) as the button comes up: the TabBox's ScreenID, as a
	// button's click.
	if (event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick)
		for (int i = 0; i < static_cast<int>(m_controls.size()); ++i) {
			Control &control = m_controls[i];
			if (control.def->type == "TabBox" && HitTest(control, event.x, event.y)) {
				int tab = TabAt(control, event.x, event.y);
				if (tab >= 0) {
					if (tab != control.tab)
						m_tab_changed = i;
					SelectTab(control, tab);
					return "";
				}
			}
		}
	if (event.type == InputEvent::Type::MouseUp && m_tab_changed >= 0) {
		const Control &tab_box = m_controls[m_tab_changed];
		m_tab_changed = -1;
		return tab_box.def->screen_id;
	}

	// A slider moves with the mouse while the button's down on it.
	if (m_slider >= 0) {
		if (event.type == InputEvent::Type::MouseUp) {
			m_controls[m_slider].pressed = false;
			m_slider = -1;
		}
		else if (event.type == InputEvent::Type::MouseMove)
			SlideTo(m_controls[m_slider], event.x);
		return "";
	}
	if (event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick)
		for (int i = static_cast<int>(m_controls.size()) - 1; i >= 0; --i) {
			Control &control = m_controls[i];
			if (control.def->type == "Slider" && control.enabled && HitTest(control, event.x, event.y)) {
				m_slider = i;
				control.pressed = true;
				SlideTo(control, event.x);
				return "";
			}
		}

	// A press on a list's row selects it.
	if (event.type == InputEvent::Type::MouseDown || event.type == InputEvent::Type::DoubleClick)
		for (int i = static_cast<int>(m_controls.size()) - 1; i >= 0; --i) {
			Control &control = m_controls[i];
			if (control.def->type != "Listbox" || !control.enabled || !HitTest(control, event.x, event.y))
				continue;
			Rect content = ContentRect(control);
			int top = content.y + ListHeaderHeight(control);
			if (control.column_clicks && event.type == InputEvent::Type::MouseDown && event.y >= content.y && event.y < top) {
				int x = content.x;
				for (size_t c = 0; c < control.columns.size(); ++c) {
					if (event.x >= x && event.x < x + control.columns[c].width) {
						control.header_clicked = static_cast<int>(c);
						return control.def->screen_id;
					}
					x += control.columns[c].width;
				}
				return "";
			}
			return SelectListRow(control, event.x, event.y) ? control.def->screen_id : "";
		}

	std::string clicked;
	for (int i = 0; i < static_cast<int>(m_controls.size()); ++i) {
		Control &control = m_controls[i];
		const std::string &type = control.def->type;
		if (type == "Slider" && Shown(control)) {
			control.hover = HitTest(control, event.x, event.y);
			continue;
		}
		// A gauge's click targets by its EQType (CGaugeWnd's mouse handler, setTargetBasedOnIndex).
		if ((type != "Button" && type != "Editbox" && type != "InvSlot" && type != "SpellGem" && type != "Gauge" &&
		     !control.clickable) ||
		    !Shown(control))
			continue;
		bool inside = HitTest(control, event.x, event.y);
		if (type == "Editbox") {
			// CEditWnd::HandleLButtonDown (the focus and the caret), HandleMouseMove with the button
			// down (the selection).
			// A box that's only shown (SetEditable(false)) doesn't take the focus.
			if (inside && event.type == InputEvent::Type::MouseDown && control.enabled && control.editable) {
				m_focus = i;
				m_edit_drag = true;
				EditBox::Press(control, event.x, event.y, event.shift);
			}
			else if (event.type == InputEvent::Type::MouseMove && m_edit_drag && m_focus == i)
				EditBox::Drag(control, event.x, event.y);
			else if (event.type == InputEvent::Type::MouseUp)
				m_edit_drag = false;
			continue;
		}
		switch (event.type) {
		case InputEvent::Type::MouseMove:
			control.hover = inside;
			break;
		case InputEvent::Type::MouseDown:
		case InputEvent::Type::DoubleClick:
			control.hover = inside;
			control.pressed = inside && control.enabled;
			break;
		case InputEvent::Type::MouseUp:
			if (control.pressed && inside && control.enabled) {
				clicked = control.def->screen_id;
				if (control.def->checkbox) {
					if (control.def->radio_group.empty())
						control.checked = !control.checked;
					else
						Check(control.def->screen_id);
				}
			}
			control.pressed = false;
			break;
		default:
			break;
		}
	}
	return clicked;
}

void SidlWindow::SetSlider(Control &slider, int value)
{
	slider.slider_value = std::clamp(value, 0, std::max(slider.slider_ticks - 1, 0));
}

// CSliderWnd's layout (GetSliderTextureRect, CalculateSliderRect, GetSliderBounds, GetSliderRect
// @005a6e20 on): the bar's background as high as its animation, centered down the control; the
// left end cap at the control's left, the right one at its right, the bar between them; the thumb
// from the bar's top left, its value's share of the bar's width along (UpdateThumb).
SidlWindow::SliderLayout SidlWindow::LayoutSlider(const Control &slider) const
{
	SliderLayout l;
	const SidlSliderTemplate *t = m_defs->SliderTemplate(slider.def->slider_art);
	if (!t)
		return l;
	const Rect &r = slider.rect;
	Rect background = AnimationSize(t->background), left = AnimationSize(t->cap_left), right = AnimationSize(t->cap_right);
	int y = r.y + (r.h - background.h) / 2;
	l.cap_left = {r.x, y, left.w, left.h};
	l.cap_right = {r.Right() - right.w, y, right.w, right.h};
	l.bar = {l.cap_left.Right(), y, l.cap_right.x - l.cap_left.Right(), background.h};
	Rect thumb = AnimationSize(t->thumb.normal);
	int along = slider.slider_ticks > 1 ? l.bar.w * slider.slider_value / (slider.slider_ticks - 1) : 0;
	l.thumb = {l.bar.x + along, l.bar.y, thumb.w, thumb.h};
	return l;
}

void SidlWindow::DrawSlider(const Control &slider, Canvas &canvas, SidlTextures &textures, uint64_t now_ms) const
{
	const SidlSliderTemplate *t = m_defs->SliderTemplate(slider.def->slider_art);
	if (!t)
		return;
	SliderLayout l = LayoutSlider(slider);
	DrawAnimation(canvas, textures, t->background, l.bar, now_ms);
	DrawAnimation(canvas, textures, t->cap_left, l.cap_left, now_ms);
	DrawAnimation(canvas, textures, t->cap_right, l.cap_right, now_ms);
	// DrawSliderBackground's thumb: Disabled, PressedFlyby or Pressed while held, Flyby under the mouse.
	const SidlButtonTemplate &thumb = t->thumb;
	bool held = slider.pressed;
	std::string name = !slider.enabled                                         ? thumb.disabled
	                   : held && slider.hover && !thumb.pressed_flyby.empty() ? thumb.pressed_flyby
	                   : held                                                 ? thumb.pressed
	                   : slider.hover                                         ? thumb.flyby
	                                                                          : thumb.normal;
	DrawAnimation(canvas, textures, name.empty() ? thumb.normal : name, l.thumb, now_ms);
}

void SidlWindow::SlideTo(Control &slider, int x)
{
	// SetScaledSliderValue: ticks times the distance along the bar over its width. Where on the bar
	// counts as 0 is our reading (its left end); the mouse handler that calls it isn't decompiled.
	SliderLayout l = LayoutSlider(slider);
	if (l.bar.w <= 0)
		return;
	SetSlider(slider, slider.slider_ticks * (x - l.bar.x) / l.bar.w);
}

bool SidlWindow::OnKey(const InputEvent &event)
{
	if (m_focus < 0 || !Shown(m_controls[m_focus]) || !m_controls[m_focus].enabled)
		return false;
	Control &control = m_controls[m_focus];
	return EditBox::Key(control, event);
}

bool SidlWindow::OnWheel(int x, int y, int notches)
{
	// Over a combo box's list that's down and scrolls: the list's (its own CXWnd).
	if (int open = OpenCombo(); open >= 0 && ComboListRect(m_controls[open]).Contains(x, y)) {
		if (ComboScrolls(m_controls[open]))
			ScrollComboList(m_controls[open], -12 * ScrollStep * notches);
		return true;
	}
	for (int i = static_cast<int>(m_controls.size()) - 1; i >= 0; --i) {
		Control &control = m_controls[i];
		// CXWnd::HandleWheelMove (@00574ec0): a notch is OnVScroll 0 or 2 twelve times, 24 pixels.
		if (control.def->vscroll && control.rect.Contains(x, y) && Shown(control)) {
			ScrollBy(control, -12 * ScrollStep * notches);
			return true;
		}
	}
	return false;
}

void SidlWindow::ScrollHeld(int mouse_x, int mouse_y)
{
	// CXWndManager::ProcessWindowTransitions (@005a07d0): an arrow or the gutter still held goes on
	// a step every frame while the mouse is still on that part (OnVScroll 1, 3, 5, 6); the gutter
	// stops once the thumb comes under the mouse.
	if (m_scroll_control <= ComboScrollId(0) && m_scroll_part != ScrollPart::Thumb) {
		int open = ComboScrollId(0) - m_scroll_control;
		if (open >= static_cast<int>(m_controls.size()) || !m_controls[open].list_open)
			return;
		Control &combo = m_controls[open];
		Control view = ComboListView(combo);
		if (ScrollPartAt(view, mouse_x, mouse_y) != m_scroll_part)
			return;
		int page = std::max(view.scroll_page, 1);
		switch (m_scroll_part) {
		case ScrollPart::Up: ScrollComboList(combo, -ScrollStep); break;
		case ScrollPart::Down: ScrollComboList(combo, ScrollStep); break;
		case ScrollPart::PageUp: ScrollComboList(combo, -page); break;
		case ScrollPart::PageDown: ScrollComboList(combo, page); break;
		default: break;
		}
		return;
	}
	if (m_scroll_control < 0 || m_scroll_control >= static_cast<int>(m_controls.size()) || m_scroll_part == ScrollPart::Thumb)
		return;
	Control &control = m_controls[m_scroll_control];
	if (!Shown(control) || ScrollPartAt(control, mouse_x, mouse_y) != m_scroll_part)
		return;
	int page = std::max(control.scroll_page, 1);
	switch (m_scroll_part) {
	case ScrollPart::Up: ScrollBy(control, -ScrollStep); break;
	case ScrollPart::Down: ScrollBy(control, ScrollStep); break;
	case ScrollPart::PageUp: ScrollBy(control, -page); break;
	case ScrollPart::PageDown: ScrollBy(control, page); break;
	default: break;
	}
}

void SidlWindow::ScrollBy(Control &control, int amount)
{
	control.scroll_pos = std::clamp(control.scroll_pos + amount, 0, std::max(control.scroll_max, 0));
	Scrolled(control);
}

void SidlWindow::Scrolled(Control &control)
{
	// A scrolling screen's pieces move with it.
	if ((control.def->type == "Screen" || control.def->type == "Page") && control.parent >= 0 && !control.children.empty())
		Place(static_cast<int>(&control - m_controls.data()), control.rect);
}

// ---------------------------------------------------------------- gauges

void SidlWindow::DrawGauge(const Control &control, Canvas &canvas, TextRenderer &text, SidlTextures &textures,
	uint64_t now_ms) const
{
	const SidlPiece &def = *control.def;
	std::string label;
	int value = m_values ? m_values->Gauge(def.eq_type, label) : 0;

	// CGaugeWnd::Draw: while the text stays the same, the bar moves toward a new value at one
	// thousandth a millisecond; the casting, breath, memorizing and scribing bars (7..10) jump.
	float shown = static_cast<float>(value);
	bool slides = def.eq_type < 7 || def.eq_type > 10;
	if (slides && control.gauge_ms != 0 && label == control.gauge_text) {
		float elapsed = static_cast<float>(now_ms - control.gauge_ms);
		float diff = shown - control.gauge_shown;
		if (elapsed < std::fabs(diff))
			shown = control.gauge_shown + (diff > 0 ? elapsed : -elapsed);
	}
	control.gauge_shown = shown;
	control.gauge_text = label;
	control.gauge_ms = now_ms;
	if (value == -1)
		return;

	// Unfaded by its window's Alpha and fade: CGaugeWnd's constructor (@005c1d40) sets style 0x800,
	// so CXWnd::DoAllDrawing draws it at its own UnfadedAlpha (255) in place of its parent's alpha.
	const int window_alpha = canvas.Alpha();
	canvas.SetAlpha(255);

	// The left cap, the background at its size with the right cap after it, all from GaugeOffset.
	const SidlGaugeTemplate &t = def.gauge;
	const Rect &c = control.client;
	int x = c.x + def.gauge_offset_x, y = c.y + def.gauge_offset_y;
	Rect cap_left = AnimationSize(t.cap_left);
	if (cap_left.w > 0) {
		DrawAnimation(canvas, textures, t.cap_left, {x, y, cap_left.w, cap_left.h}, now_ms);
		x += cap_left.w;
	}
	Rect bar = AnimationSize(t.background);
	bar.x = x;
	bar.y = y;
	DrawAnimation(canvas, textures, t.background, bar, now_ms);
	Rect cap_right = AnimationSize(t.cap_right);
	if (cap_right.w > 0)
		DrawAnimation(canvas, textures, t.cap_right, {bar.Right(), y, cap_right.w, cap_right.h}, now_ms);

	// The fill, cut off at the value (not squeezed), then the lines over the whole bar.
	auto fill = [&](const std::string &name, float amount, uint32_t tint) {
		const SidlAnimation *a = m_defs->Animation(name);
		const SidlFrame *f = a ? a->FrameAt(now_ms) : nullptr;
		const Image *image = f ? textures.Get(f->texture) : nullptr;
		int width = static_cast<int>(static_cast<float>(bar.w) * std::min(amount, 1000.0f) / 1000.0f);
		if (image && width > 0)
			canvas.Stretch(*image, f->source, bar, tint, {bar.x, bar.y, width, bar.h});
	};
	if (value == -2)
		fill(t.fill, 1000, 0x800000);
	else if (value < -9)
		fill(t.fill, -shown, 0x800080);
	else if (value > 0)
		fill(t.fill, shown, def.fill_tint);
	if (value == -2 || value < -9 || value > 0)
		DrawAnimation(canvas, textures, t.lines, bar, now_ms);
	// DrawLinesFill (CGaugeWnd+0x108) over the lines, in LinesFillTint: how far into its fifth the
	// value is, the second calculateGaugeBarWidth (@005c1ff0): the bar's width * 0.005 * ((value -
	// 1) % 200), the shown value truncated (the experience bars' thin blue line).
	if (value > 0 && def.draw_lines_fill) {
		const SidlAnimation *a = m_defs->Animation(t.lines_fill);
		const SidlFrame *f = a ? a->FrameAt(now_ms) : nullptr;
		const Image *image = f ? textures.Get(f->texture) : nullptr;
		int into = (static_cast<int>(shown) - 1) % 200;
		int width = static_cast<int>(static_cast<double>(bar.w) * static_cast<double>(0.005f) * into);
		if (image && width > 0)
			canvas.Stretch(*image, f->source, bar, def.lines_fill_tint, {bar.x, bar.y, width, bar.h});
	}

	// The text from TextOffset (the client clip rect hides what's outside the gauge).
	if (label.empty())
		label = control.text;
	if (!label.empty())
		text.Draw(canvas, c.x + def.text_offset_x, c.y + def.text_offset_y, label, SidlFontHeight(def.font),
			def.has_text_color ? control.text_color : 0xf0f0f0, SidlFontWeight(def.font));
	canvas.SetAlpha(window_alpha);
}

// ---------------------------------------------------------------- list boxes

int SidlWindow::ListHeaderHeight(const Control &control) const
{
	// CListWnd::CListWnd: its font's height and 4, when it has columns.
	return control.columns.empty() || control.header_hidden ? 0 : SidlFontHeight(control.def->font) + 4;
}

int SidlWindow::ListRowHeight(const Control &control) const
{
	return control.row_height > 0 ? control.row_height : SidlFontHeight(control.def->font) + 2;
}

void SidlWindow::UpdateListScroll(Control &control) const
{
	// CListWnd::CalculateVerticalScrollBarRange (@0057b8f0): in pixels, the rows' heights past the
	// client area under the header (0, and the position 0, when they fit).
	Rect content = ContentRect(control);
	int rows = static_cast<int>(control.rows.size());
	int inside = content.h - ListHeaderHeight(control);
	int total = rows * ListRowHeight(control);
	control.scroll_page = std::max(inside, 1);
	control.scroll_max = total < inside ? 0 : total - inside;
	control.scroll_pos = std::clamp(control.scroll_pos, 0, control.scroll_max);
}

void SidlWindow::DrawStml(const Control &control, Canvas &canvas, TextRenderer &text) const
{
	// CStmlWnd: the text wrapped to the box, 2 pixels in, scrolled up by VScrollPos pixels and cut
	// at the box (DrawInRect); its rows are worked out again only when the text or the width
	// changes.
	const SidlPiece &def = *control.def;
	int height = SidlFontHeight(def.font), weight = SidlFontWeight(def.font);
	Rect content = ContentRect(control);
	Rect area{content.x + 2, content.y + 2, content.w - 4, content.h - 4};
	uint32_t color = def.has_text_color ? control.text_color : 0xffffff;
	if (control.stml_text != control.text || control.stml_width != area.w || control.stml_color != color) {
		control.stml_text = control.text;
		control.stml_width = area.w;
		control.stml_color = color;
		control.stml_rows.clear();
		StmlLinks links;
		if (!control.text.empty())
			for (const auto &line : ParseStml(control.text, color, &links))
				WrapStml(text, line, area.w, height, weight, control.stml_rows);
		control.stml_links = std::move(links.pages);
		control.stml_link_rgb = links.link;
		control.stml_mlink_rgb = links.mlink;
		control.stml_alink_rgb = links.alink;
	}
	int row_h = std::max(text.Measure("Wg", height, weight).h, 1);
	int rows = static_cast<int>(control.stml_rows.size());
	// UpdateVerticalScrollPosition (@005869c0): VScrollMax is the text's height past the box's.
	control.scroll_unit = row_h;
	control.scroll_page = std::max(area.h, 1);
	control.scroll_max = std::max(rows * row_h - area.h, 0);
	int pos = std::clamp(control.scroll_pos, 0, control.scroll_max);
	control.stml_hits.clear();
	const Rect saved = canvas.Clip();
	int cx = std::max(area.x, saved.x), cy = std::max(area.y, saved.y);
	Rect cut{cx, cy, std::max(std::min(area.Right(), saved.Right()) - cx, 0),
		std::max(std::min(area.Bottom(), saved.Bottom()) - cy, 0)};
	canvas.SetClip(cut);
	int y = area.y - pos % row_h;
	for (int i = pos / row_h; i < rows && y < area.Bottom(); ++i, y += row_h) {
		int x = area.x;
		for (const auto &run : control.stml_rows[i]) {
			// A link in LINK's color; under the mouse MLINK's, pressed there ALINK's (DrawInRect).
			uint32_t rgb = run.color;
			if (run.link >= 0)
				rgb = run.link == control.link_pressed && run.link == control.link_hover ? control.stml_alink_rgb
				      : run.link == control.link_hover                                    ? control.stml_mlink_rgb
				                                                                          : control.stml_link_rgb;
			text.Draw(canvas, x, y, run.text, height, rgb, weight);
			int w = text.Measure(run.text, height, weight).w;
			// A link's hit is the part of it the box shows.
			int top = std::max(y, area.y), bottom = std::min(y + row_h, area.Bottom());
			if (run.link >= 0 && bottom > top)
				control.stml_hits.push_back({{x, top, w, bottom - top}, run.link});
			x += w;
		}
	}
	canvas.SetClip(saved);
}

void SidlWindow::UpdateListHover(int mouse_x, int mouse_y)
{
	for (Control &control : m_controls) {
		if (control.def->type == "Combobox") {
			// Its list while it's down: a CListWnd of style 0x110000 (CComboWnd::CComboWnd).
			control.hover_row = -1;
			if (!control.list_open || m_minimized)
				continue;
			Control view = ComboListView(control);
			Rect inside = view.client;
			if (ComboScrolls(control))
				inside.w -= LayoutScrollbar(view).bar.w;
			if (!inside.Contains(mouse_x, mouse_y))
				continue;
			int row = (mouse_y - inside.y + view.scroll_pos) / std::max(SidlFontHeight(control.def->font), 1);
			if (row < static_cast<int>(control.choices.size()))
				control.hover_row = row;
			continue;
		}
		if (control.def->type != "Listbox")
			continue;
		control.hover_row = -1;
		if (m_minimized || !Shown(control))
			continue;
		Rect content = ContentRect(control);
		int top = content.y + ListHeaderHeight(control);
		if (mouse_x < content.x || mouse_x >= content.Right() || mouse_y < top || mouse_y >= content.Bottom())
			continue;
		int row = (mouse_y - top + std::max(control.scroll_pos, 0)) / ListRowHeight(control);
		if (row < static_cast<int>(control.rows.size()))
			control.hover_row = row;
	}
}

void SidlWindow::DrawListbox(const Control &control, Canvas &canvas, TextRenderer &text, SidlTextures &textures,
	uint64_t now_ms) const
{
	// CListWnd::DrawHeader and DrawLine: the headings across the top, then the rows from the scroll
	// position down, each column's text 2 pixels in from its edges.
	const SidlPiece &def = *control.def;
	int height = SidlFontHeight(def.font), weight = SidlFontWeight(def.font);
	Rect content = ContentRect(control);
	Rect clip = canvas.Clip();
	auto draw = [&](const std::string &str, int column, int x, int width, int y, int line_height, uint32_t color) {
		if (str.empty() || width <= 4)
			return;
		Rect cell{x + 2, y, width - 4, line_height};
		TextSize size = text.Measure(str, height, weight);
		int justification = column < static_cast<int>(control.justification.size()) ? control.justification[column] : 0;
		int tx = justification == 1 ? cell.x + (cell.w - size.w) / 2 : justification == 2 ? cell.Right() - size.w : cell.x;
		canvas.SetClip(Intersect(cell, clip));
		text.Draw(canvas, tx, y + (line_height - size.h) / 2, str, height, color, weight);
	};
	int header = ListHeaderHeight(control);
	int x = content.x;
	for (size_t i = 0; i < control.columns.size() && !control.header_hidden; ++i) {
		const SidlPiece::Column &column = control.columns[i];
		// A header animation with no heading is centered between 2 in from the column's edges, 2 down.
		// The header is a FrameTemplate; its Middle is the picture (GetColumnHeaderTexture).
		const SidlFrameTemplate *frame = column.header.empty() ? nullptr : m_defs->FrameTemplate(column.header);
		std::string picture = frame ? frame->middle : "";
		if (!picture.empty() && column.heading.empty()) {
			Rect size = AnimationSize(picture);
			int left = x + 2, right = x + column.width - 2;
			canvas.SetClip(Intersect({x, content.y, column.width, header}, clip));
			DrawAnimation(canvas, textures, picture, {left + (right - size.w - left) / 2, content.y + 2, size.w, size.h},
				now_ms);
			canvas.SetClip(clip);
		}
		draw(column.heading, static_cast<int>(i), x, column.width, content.y, header, control.header_color);
		x += column.width;
	}
	// The rows from CalculateFirstVisibleLine's (the first not wholly above VScrollPos), up by the
	// rest of it, cut at the area under the header.
	int row_height = ListRowHeight(control);
	int pos = std::max(control.scroll_pos, 0);
	int y = content.y + header - pos % row_height;
	Rect rows_area{content.x - 2, content.y + header, content.w + 4, content.h - header};
	const Rect outer = clip;
	clip = Intersect(clip, rows_area);
	for (size_t r = static_cast<size_t>(pos / row_height); r < control.rows.size() && y < content.Bottom(); ++r) {
		const std::vector<std::string> &row = control.rows[r];
		if (static_cast<int>(r) == control.selected_row) {
			// DrawLine: the row 2 pixels wider each side, within the list's client area.
			canvas.SetClip(clip);
			canvas.Fill(Intersect({content.x - 2, y, content.w + 4, row_height}, content), control.select_color);
		}
		x = content.x;
		if (r < control.separators.size() && control.separators[r]) {
			Rect size = AnimationSize("A_DividerMiddle");
			int middle = y - 2 + row_height / 2;
			canvas.SetClip(Intersect(content, clip));
			if (size.w > 0)
				DrawAnimation(canvas, textures, "A_DividerMiddle", {content.x + 2, middle, content.w - 5, 4}, now_ms);
			canvas.SetClip(clip);
			y += row_height;
			continue;
		}
		uint32_t color = r < control.row_colors.size() && control.row_colors[r] ? control.row_colors[r] : control.row_color;
		for (size_t i = 0; i < row.size(); ++i) {
			int width = i < control.columns.size() ? control.columns[i].width : content.Right() - x;
			uint32_t cell = color;
			if (r < control.cell_colors.size() && i < control.cell_colors[r].size() && control.cell_colors[r][i])
				cell = control.cell_colors[r][i];
			if (static_cast<int>(r) == control.hover_row)
				cell = control.hover_color;
			draw(row[i], static_cast<int>(i), x, width, y, row_height, cell);
			x += width;
		}
		y += row_height;
	}
	canvas.SetClip(outer);
}

// ---------------------------------------------------------------- combo boxes

int SidlWindow::OpenCombo() const
{
	for (int i = 0; i < static_cast<int>(m_controls.size()); ++i)
		if (m_controls[i].list_open)
			return i;
	return -1;
}

bool SidlWindow::ComboListAt(int x, int y) const
{
	int open = OpenCombo();
	return open >= 0 && ComboListRect(m_controls[open]).Contains(x, y);
}

void SidlWindow::CloseCombos()
{
	for (auto &control : m_controls)
		control.list_open = false;
	if (m_scroll_control <= ComboScrollId(0))
		m_scroll_control = -1, m_scroll_part = ScrollPart::None;
	if (m_scroll_hover <= ComboScrollId(0))
		m_scroll_hover = -1, m_scroll_hover_part = ScrollPart::None;
}

Rect SidlWindow::ComboButtonRect(const Control &combo) const
{
	// GetButtonRect: down the right of the client area, as wide as the button's Normal.
	const SidlButtonTemplate *button = m_defs->ButtonTemplate(combo.def->combo_button);
	int width = button ? AnimationSize(button->normal).w : 0;
	const Rect &c = combo.client;
	return {c.Right() - width, c.y, width, c.h};
}

Rect SidlWindow::ComboListRect(const Control &combo) const
{
	// GetListRect and InsertChoice: from the combo box's bottom, as wide as it is left of the
	// button, half a line and a line for each choice tall, no taller than ListHeight.
	int line = SidlFontHeight(combo.def->font);
	int height = line / 2 + line * static_cast<int>(combo.choices.size());
	if (combo.def->list_height > 0)
		height = std::min(height, combo.def->list_height);
	Rect button = ComboButtonRect(combo);
	return {combo.rect.x, combo.rect.Bottom(), button.x - combo.rect.x, height};
}

void SidlWindow::ComboListInsets(const Control &combo, int &left, int &top, int &right, int &bottom) const
{
	left = top = right = bottom = 0;
	if (!combo.frame || !combo.def->style_border)
		return;
	auto size_of = [&](int piece, bool width) {
		const SidlAnimation *a = m_defs->Animation(combo.frame->border[piece]);
		const SidlFrame *f = a ? a->FrameAt(0) : nullptr;
		return f ? (width ? f->source.w : f->source.h) : 0;
	};
	left = size_of(Left, true);
	right = size_of(Right, true);
	top = size_of(Top, false);
	bottom = size_of(Bottom, false);
}

bool SidlWindow::ComboScrolls(const Control &combo) const
{
	int line = SidlFontHeight(combo.def->font);
	return combo.def->list_height > 0 && line / 2 + line * static_cast<int>(combo.choices.size()) > combo.def->list_height &&
	       combo.frame && !combo.frame->vscroll.up.normal.empty();
}

SidlWindow::Control SidlWindow::ComboListView(const Control &combo) const
{
	Control list = combo;
	list.rect = ComboListRect(combo);
	int left, top, right, bottom;
	ComboListInsets(combo, left, top, right, bottom);
	list.client = {list.rect.x + left, list.rect.y + top, list.rect.w - left - right, list.rect.h - top - bottom};
	int line = SidlFontHeight(combo.def->font);
	list.scroll_page = std::max(list.client.h, 1);
	list.scroll_unit = std::max(line, 1);
	list.scroll_max = ComboScrolls(combo) ? std::max(line * static_cast<int>(combo.choices.size()) - list.client.h, 0) : 0;
	list.scroll_pos = std::clamp(combo.list_scroll, 0, list.scroll_max);
	return list;
}

void SidlWindow::ScrollComboList(Control &combo, int amount)
{
	Control view = ComboListView(combo);
	combo.list_scroll = std::clamp(view.scroll_pos + amount, 0, view.scroll_max);
}

void SidlWindow::DrawCombo(const Control &combo, Canvas &canvas, TextRenderer &text, SidlTextures &textures,
	uint64_t now_ms) const
{
	// CComboWnd::Draw: the choice in its text color (+0x68: white from CComboWnd::CComboWnd, and
	// SetColors gives it its list's, our row_color; grey when it's disabled), down the middle of
	// the room left of the button, then the button: Pressed while the list is down, else Normal
	// (Disabled).
	const SidlPiece &def = *combo.def;
	int height = SidlFontHeight(def.font), weight = SidlFontWeight(def.font);
	Rect button = ComboButtonRect(combo);
	if (combo.choice >= 0 && combo.choice < static_cast<int>(combo.choices.size())) {
		const std::string &shown = combo.choices[combo.choice];
		TextSize size = text.Measure(shown, height, weight);
		Rect clip = canvas.Clip();
		canvas.SetClip(Intersect({combo.client.x, combo.client.y, button.x - combo.client.x, combo.client.h}, clip));
		text.Draw(canvas, combo.client.x, combo.client.y + (combo.client.h - size.h) / 2, shown, height,
			combo.enabled ? combo.row_color : 0x808080, weight);
		canvas.SetClip(clip);
	}
	if (const SidlButtonTemplate *look = m_defs->ButtonTemplate(def.combo_button)) {
		const std::string &name = combo.list_open ? look->pressed : combo.enabled ? look->normal : look->disabled;
		DrawAnimation(canvas, textures, name.empty() ? look->normal : name, button, now_ms);
	}
}

void SidlWindow::DrawComboList(const Control &combo, Canvas &canvas, TextRenderer &text, SidlTextures &textures,
	uint64_t now_ms) const
{
	// Its CListWnd: the combo box's DrawTemplate around it, a line a choice; with its style's 0x10000
	// (CComboWnd::CComboWnd), the choice (its current selection) on the select color, 2 pixels
	// wider each side within the list (DrawLine), and the row under the mouse in the hover color
	// (DrawItem). CListWnd's white, yellow and red unless SetColors changed them.
	// With a scrollbar (ComboScrolls), the rows from its position, left of it.
	Control list = ComboListView(combo);
	Rect outer = Intersect(list.rect, canvas.Clip());
	canvas.SetClip(outer);
	DrawFrame(list, canvas, textures, now_ms);
	const SidlPiece &def = *combo.def;
	int height = std::max(SidlFontHeight(def.font), 1), weight = SidlFontWeight(def.font);
	bool scrolls = ComboScrolls(combo);
	Rect rows = list.client;
	if (scrolls)
		rows.w -= LayoutScrollbar(list).bar.w;
	canvas.SetClip(Intersect(rows, outer));
	int first = list.scroll_pos / height;
	int y = rows.y - list.scroll_pos % height;
	for (int i = first; i < static_cast<int>(combo.choices.size()) && y < rows.Bottom(); ++i, y += height) {
		if (i == combo.choice)
			canvas.Fill(Intersect({rows.x - 2, y, rows.w + 4, height}, rows), combo.select_color);
		TextSize size = text.Measure(combo.choices[i], height, weight);
		uint32_t color = i == combo.hover_row ? combo.hover_color : combo.row_color;
		text.Draw(canvas, rows.x + 2, y + (height - size.h) / 2, combo.choices[i], height, color, weight);
	}
	if (scrolls) {
		canvas.SetClip(outer);
		DrawScrollbar(list, canvas, textures, now_ms, ComboScrollId(static_cast<int>(&combo - m_controls.data())));
	}
}

// ---------------------------------------------------------------- scrollbars

bool SidlWindow::HasScrollbar(const Control &control) const
{
	return control.def->vscroll && control.frame && !control.frame->vscroll.up.normal.empty();
}

SidlWindow::ScrollLayout SidlWindow::LayoutScrollbar(const Control &control) const
{
	// Down the right of the client area: the arrows at its ends, the thumb in the track between,
	// as long as a page is of the whole (no shorter than its end pieces), filling it when there's
	// nothing to scroll.
	const SidlScrollbarTemplate &t = control.frame->vscroll;
	Rect up = AnimationSize(t.up.normal), down = AnimationSize(t.down.normal);
	const Rect &c = control.client;
	ScrollLayout l;
	l.bar = {c.Right() - up.w, c.y, up.w, c.h};
	l.up = {l.bar.x, c.y, up.w, up.h};
	l.down = {l.bar.x, c.Bottom() - down.h, down.w, down.h};
	l.track = {l.bar.x, l.up.Bottom(), l.bar.w, std::max(l.down.y - l.up.Bottom(), 0)};
	l.thumb = l.track;
	if (control.scroll_max > 0) {
		int ends = AnimationSize(t.thumb_top).h + AnimationSize(t.thumb_bottom).h;
		int page = std::max(control.scroll_page, 1);
		int h = std::max(static_cast<int>(static_cast<int64_t>(l.track.h) * page / (control.scroll_max + page)), ends + 2);
		h = std::min(h, l.track.h);
		l.thumb.h = h;
		l.thumb.y = l.track.y + static_cast<int>(static_cast<int64_t>(l.track.h - h) * control.scroll_pos / control.scroll_max);
	}
	return l;
}

SidlWindow::ScrollPart SidlWindow::ScrollPartAt(const Control &control, int x, int y) const
{
	ScrollLayout l = LayoutScrollbar(control);
	if (!l.bar.Contains(x, y))
		return ScrollPart::None;
	if (l.up.Contains(x, y))
		return ScrollPart::Up;
	if (l.down.Contains(x, y))
		return ScrollPart::Down;
	if (control.scroll_max <= 0)
		return ScrollPart::Thumb;
	if (y < l.thumb.y)
		return ScrollPart::PageUp;
	if (y >= l.thumb.Bottom())
		return ScrollPart::PageDown;
	return ScrollPart::Thumb;
}

void SidlWindow::DrawScrollbar(const Control &control, Canvas &canvas, SidlTextures &textures, uint64_t now_ms, int index) const
{
	const SidlScrollbarTemplate &t = control.frame->vscroll;
	ScrollLayout l = LayoutScrollbar(control);
	if (index == -1)
		index = static_cast<int>(&control - m_controls.data());

	// The gutter: its texture repeated down the track, tinted.
	if (const Image *gutter = textures.Get(t.gutter)) {
		Rect source{0, 0, gutter->width, gutter->height};
		for (int y = l.track.y; y < l.track.Bottom(); y += source.h) {
			Rect part{l.track.x, y, l.track.w, std::min(source.h, l.track.Bottom() - y)};
			canvas.Stretch(*gutter, {0, 0, source.w, part.h}, part, t.gutter_tint, part);
		}
	}
	auto button = [&](const SidlButtonTemplate &look, ScrollPart part, const Rect &r) {
		bool hover = m_scroll_hover == index && m_scroll_hover_part == part;
		bool pressed = m_scroll_control == index && m_scroll_part == part;
		std::string name = control.scroll_max <= 0 ? look.disabled
		                   : pressed && hover      ? (look.pressed_flyby.empty() ? look.pressed : look.pressed_flyby)
		                   : pressed               ? look.pressed
		                   : hover                 ? look.flyby
		                                           : look.normal;
		DrawAnimation(canvas, textures, name.empty() ? look.normal : name, r, now_ms);
	};
	button(t.up, ScrollPart::Up, l.up);
	button(t.down, ScrollPart::Down, l.down);
	if (control.scroll_max <= 0 || l.thumb.h <= 0)
		return;
	Rect top = AnimationSize(t.thumb_top), bottom = AnimationSize(t.thumb_bottom);
	DrawAnimation(canvas, textures, t.thumb_top, {l.thumb.x, l.thumb.y, l.thumb.w, top.h}, now_ms);
	DrawAnimation(canvas, textures, t.thumb_middle, {l.thumb.x, l.thumb.y + top.h, l.thumb.w, l.thumb.h - top.h - bottom.h}, now_ms);
	DrawAnimation(canvas, textures, t.thumb_bottom, {l.thumb.x, l.thumb.Bottom() - bottom.h, l.thumb.w, bottom.h}, now_ms);
}
