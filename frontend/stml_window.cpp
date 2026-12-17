#include "stml_window.h"

#include "help_window.h"
#include "window_manager.h"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace
{
	const char *const Xml = R"(<?xml version = "1.0"?>
<XML ID = "EQInterfaceDefinitionLanguage">
	<STMLbox item = "STMLW_Page">
		<ScreenID>Page</ScreenID>
		<Font>3</Font>
		<DrawTemplate>WDT_Inner</DrawTemplate>
		<AutoStretch>true</AutoStretch>
		<RightAnchorToLeft>false</RightAnchorToLeft>
		<BottomAnchorToTop>false</BottomAnchorToTop>
		<Style_Border>false</Style_Border>
		<Style_VScroll>true</Style_VScroll>
	</STMLbox>
	<Screen item = "StmlWnd">
		<RelativePosition>false</RelativePosition>
		<Location><X>100</X><Y>100</Y></Location>
		<Size><CX>200</CX><CY>200</CY></Size>
		<Style_Transparent>false</Style_Transparent>
		<DrawTemplate>WDT_Def</DrawTemplate>
		<Style_Titlebar>true</Style_Titlebar>
		<Style_Closebox>true</Style_Closebox>
		<Style_Minimizebox>false</Style_Minimizebox>
		<Style_Border>true</Style_Border>
		<Style_Sizable>true</Style_Sizable>
		<Pieces>STMLW_Page</Pieces>
	</Screen>
</XML>
)";
}

bool ReadStmlPage(const std::string &eq_dir, const std::string &file, std::string &stml)
{
	std::string path = file;
	std::replace(path.begin(), path.end(), '\\', '/');
	if (!eq_dir.empty())
		path = eq_dir + "/" + path;
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return false;
	stml.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	if (stml.compare(0, 3, "\xef\xbb\xbf") == 0)
		stml.erase(0, 3);
	return true;
}

void StmlWindows::AddDefinitions(SidlDefinitions &defs)
{
	if (defs.WindowTemplate("WDT_Def") && !defs.Piece(Screen))
		defs.LoadText(Xml, Screen);
}

void StmlWindows::Attach(WindowManager &windows, const std::string &eq_dir)
{
	m_windows = &windows;
	m_eq_dir = eq_dir;
}

void StmlWindows::Open(const std::string &stml)
{
	// The first one that's been closed, else another.
	std::string name = Screen;
	for (int n = 2; m_windows->Shown(name); ++n)
		name = Screen + std::to_string(n);
	if (!m_windows->Find(name) && !m_windows->Add(Screen, false, nullptr, name))
		return;
	m_windows->SetKept(name, false);
	SidlWindow *wnd = m_windows->Find(name);
	wnd->Root().text = Stml::Title(stml);
	if (SidlWindow::Control *page = wnd->Find("Page"))
		page->SetStml(stml);
	m_windows->MoveTo(name, 100, 100); // at any resolution
	m_windows->Show(name, true);
	m_windows->Raise(name);
}

bool StmlWindows::Click(const std::string &window, const std::string &control)
{
	SidlWindow *wnd = m_windows ? m_windows->Find(window) : nullptr;
	SidlWindow::Control *box = wnd ? wnd->Find(control) : nullptr;
	if (!box || box->def->type != "STMLbox" || box->link_clicked.action == Stml::Link::Action::None)
		return false;
	using Action = Stml::Link::Action;
	Stml::Link link = box->link_clicked;
	if (link.action == Action::Page && !link.blank && window == HelpWindow::Screen)
		return false;
	box->link_clicked = {};
	std::string stml;
	if (link.action == Action::Notify || (link.action == Action::Page && !ReadStmlPage(m_eq_dir, link.value, stml)))
		return true;
	if (link.blank)
		Open(stml);
	else {
		box->SetStml(stml);
		if (Is(window))
			wnd->Root().text = Stml::Title(stml);
	}
	return true;
}
