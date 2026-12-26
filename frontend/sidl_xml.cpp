#include "sidl_xml.h"

namespace
{
	const char *const WhiteText = "<TextColor><R>255</R><G>255</G><B>255</B></TextColor>";
}

std::string SidlXml::Anchors(const Spot &s)
{
	auto tag = [](const char *name, const std::string &value) { return std::string("<") + name + ">" + value + "</" + name + ">"; };
	std::string out = tag("RelativePosition", "true") + tag("AutoStretch", "true") + tag("LeftAnchorOffset", std::to_string(s.x));
	out += s.w > 0 ? tag("RightAnchorOffset", std::to_string(s.x + s.w)) + tag("RightAnchorToLeft", "true")
	               : tag("RightAnchorOffset", std::to_string(-s.w)) + tag("RightAnchorToLeft", "false");
	const char *to_top = s.top ? "true" : "false";
	out += tag("LeftAnchorToLeft", "true") + tag("TopAnchorToTop", to_top) + tag("BottomAnchorToTop", to_top);
	out += tag("TopAnchorOffset", std::to_string(s.y)) + tag("BottomAnchorOffset", std::to_string(s.top ? s.y + s.h : s.y - s.h));
	return out;
}

std::string SidlXml::Fill(int bottom, int top)
{
	return "<RelativePosition>true</RelativePosition><AutoStretch>true</AutoStretch><LeftAnchorOffset>2</LeftAnchorOffset>"
		"<TopAnchorOffset>" + std::to_string(top) + "</TopAnchorOffset><RightAnchorOffset>2</RightAnchorOffset><RightAnchorToLeft>false</RightAnchorToLeft>"
		"<BottomAnchorOffset>" + std::to_string(bottom) + "</BottomAnchorOffset><BottomAnchorToTop>false</BottomAnchorToTop>";
}

std::string SidlXml::Head(const char *type, const std::string &id)
{
	return std::string("<") + type + " item=\"" + id + "\"><ScreenID>" + id + "</ScreenID>";
}

std::string SidlXml::Button(const std::string &id, const char *text, const char *tip, const Spot &spot)
{
	return Head("Button", id) + Anchors(spot) + "<TooltipReference>" + tip + "</TooltipReference><Style_Checkbox>false</Style_Checkbox><Text>" +
		text + "</Text>" + WhiteText + "<ButtonDrawTemplate><Normal>A_SmallBtnNormal</Normal><Pressed>A_SmallBtnPressed</Pressed>"
		"<Flyby>A_SmallBtnFlyby</Flyby><Disabled>A_SmallBtnDisabled</Disabled><PressedFlyby>A_SmallBtnPressedFlyby</PressedFlyby>"
		"</ButtonDrawTemplate></Button>\n";
}

std::string SidlXml::Checkbox(const std::string &id, const char *text, const char *tip, const Spot &spot)
{
	return Head("Button", id) + Anchors(spot) + "<TooltipReference>" + tip + "</TooltipReference><Style_Checkbox>true</Style_Checkbox><Text>" +
		text + "</Text>" + WhiteText + "<ButtonDrawTemplate><NormalDecal>A_CheckBoxNormal</NormalDecal></ButtonDrawTemplate>"
		"<DecalOffset><X>0</X><Y>4</Y></DecalOffset><DecalSize><CX>12</CX><CY>12</CY></DecalSize></Button>\n";
}

std::string SidlXml::Label(const std::string &id, const char *text, const Spot &spot)
{
	return Head("Label", id) + Anchors(spot) + "<Text>" + text + "</Text>" + WhiteText + "<NoWrap>true</NoWrap></Label>\n";
}

std::string SidlXml::Box(const std::string &id, const Spot &spot)
{
	return Head("Editbox", id) + "<DrawTemplate>WDT_Inner</DrawTemplate>" + Anchors(spot) + "<Style_Border>true</Style_Border>" + WhiteText +
		"</Editbox>\n";
}

std::string SidlXml::Combo(const std::string &id, const char *tip, const Spot &spot)
{
	return Head("Combobox", id) + "<DrawTemplate>WDT_Inner</DrawTemplate>" + Anchors(spot) + "<TooltipReference>" + tip + "</TooltipReference>" +
		WhiteText + "<ListHeight>150</ListHeight><Button>BDT_Combo</Button><Style_Border>true</Style_Border></Combobox>\n";
}

std::string SidlXml::List(const std::string &id, int bottom, std::initializer_list<std::pair<const char *, int>> columns)
{
	std::string out = Head("Listbox", id) + "<DrawTemplate>WDT_Inner</DrawTemplate>" + Fill(bottom) + WhiteText +
		"<Style_Border>true</Style_Border><Style_VScroll>true</Style_VScroll>";
	for (const auto &[heading, width] : columns)
		out += "<Columns><Width>" + std::to_string(width) + "</Width><Heading>" + heading + "</Heading></Columns>";
	return out + "</Listbox>\n";
}

std::string SidlXml::Page(const std::string &id, const char *tab, std::initializer_list<const char *> pieces)
{
	std::string out = Head("Page", id) + "<RelativePosition>false</RelativePosition><DrawTemplate>WDT_Def</DrawTemplate><TabText>" + tab +
		"</TabText><TabTextColor><R>255</R><G>255</G><B>255</B></TabTextColor>"
		"<TabTextActiveColor><R>255</R><G>255</G><B>0</B></TabTextActiveColor><Style_Sizable>true</Style_Sizable>";
	for (const char *piece : pieces)
		out += std::string("<Pieces>") + piece + "</Pieces>";
	return out + "</Page>\n";
}
