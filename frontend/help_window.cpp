#include "help_window.h"

#include "stml_window.h"
#include "window_manager.h"

namespace
{
	SidlWindow::Control *Child(WindowManager *windows, const char *id)
	{
		SidlWindow *wnd = windows ? windows->Find(HelpWindow::Screen) : nullptr;
		return wnd ? wnd->Find(id) : nullptr;
	}
}

void HelpWindow::Attach(WindowManager &windows, const std::string &eq_dir)
{
	m_windows = &windows;
	m_eq_dir = eq_dir;
	m_history.clear();
	m_place = -1;
	m_checked_ms = 0;
	if (SidlWindow::Control *back = Child(m_windows, "BackButton"))
		back->enabled = false;
}

void HelpWindow::SetFile(const std::string &file)
{
	m_file = file;
	if (Child(m_windows, "Display"))
		LoadPage(file);
}

void HelpWindow::LoadPage(const std::string &file)
{
	std::string text;
	if (!ReadStmlPage(m_eq_dir, file, text))
		return;
	++m_place;
	m_history.resize(static_cast<size_t>(m_place) + 1);
	m_history[m_place] = text;
	Show(text);
}

void HelpWindow::Show(const std::string &stml)
{
	if (SidlWindow::Control *display = Child(m_windows, "Display"))
		display->SetStml(stml);
}

void HelpWindow::UpdateBack()
{
	if (SidlWindow::Control *back = Child(m_windows, "BackButton"))
		back->enabled = m_place > 0;
}

bool HelpWindow::Click(const std::string &window, const std::string &control)
{
	if (window != Screen)
		return false;
	if (control == "BackButton") {
		if (m_place > 0) {
			--m_place;
			Show(m_history[m_place]);
		}
		UpdateBack();
	}
	else if (control == "Contents")
		LoadPage(m_file);
	else if (control == "Display") {
		if (SidlWindow::Control *display = Child(m_windows, "Display"); display && display->link_clicked.action == Stml::Link::Action::Page) {
			std::string page = display->link_clicked.value;
			display->link_clicked = {};
			LoadPage(page);
		}
	}
	return true;
}

void HelpWindow::Frame(uint64_t now_ms)
{
	if (now_ms - m_checked_ms <= 250)
		return;
	UpdateBack();
	m_checked_ms = now_ms;
}
