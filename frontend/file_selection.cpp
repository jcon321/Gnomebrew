#include "file_selection.h"

#include "edit_box.h"
#include "window_manager.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace
{
	const char *const FileList = "FileList";
	const char *const EntryId = "Entry";
	const char *const DirHistory = "DirHistory";
	const char *const UpButton = "UpButton";
	const char *const OkButton = "OK";
	const char *const CancelButton = "Cancel";
	const char *const MyComputer = "My Computer";
	constexpr size_t MaxItems = 0x2800;

	const char Separator = std::filesystem::path::preferred_separator == '\\' ? '\\' : '/';

	SidlWindow::Control *Child(WindowManager *windows, const char *id)
	{
		SidlWindow *wnd = windows ? windows->Find(FileSelection::Screen) : nullptr;
		return wnd ? wnd->Find(id) : nullptr;
	}

	std::string Lower(std::string s)
	{
		for (char &c : s)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}

	// isDirectoryExists: a folder FindFirstFileA("<folder>\*.*") can look into.
	bool Listable(const std::filesystem::path &path)
	{
		std::error_code error;
		std::filesystem::directory_iterator it(path, error);
		return !error;
	}
}

void FileSelection::Attach(WindowManager &windows)
{
	m_windows = &windows;
	m_active = false;
	m_done = nullptr;
	if (m_history.empty())
		m_history.push_back({MyComputer, ""});
	if (!windows.Find(Screen))
		return;
	windows.Show(Screen, false);
	if (SidlWindow::Control *list = Child(m_windows, FileList)) {
		list->row_color = 0xffffff; // SetColors(white, yellow)
		list->hover_color = 0xffff00;
	}
}

void FileSelection::Show(std::function<void(bool)> done)
{
	if (m_active)
		Result(false);
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd || !done)
		return;
	m_done = std::move(done);
	Populate();
	if (SidlWindow::Control *entry = wnd->Find(EntryId)) {
		SetEntryText("");
		EditBox::SetSel(*entry, 0, -1);
		wnd->Focus(EntryId);
	}
	UpdateButtons();
	m_windows->Show(Screen, true);
	m_windows->Raise(Screen);
	m_active = true;
}

void FileSelection::Deactivate()
{
	m_active = false;
	if (!m_windows)
		return;
	if (SidlWindow *wnd = m_windows->Find(Screen))
		wnd->Focus("");
	m_windows->Show(Screen, false);
	// clearFileListAndReleaseResources: the rows and their selection gone.
	if (SidlWindow::Control *list = Child(m_windows, FileList)) {
		list->selected_row = list->selected_column = -1;
		list->rows.clear();
		list->scroll_pos = 0;
	}
	m_items.clear();
}

void FileSelection::Result(bool ok)
{
	std::function<void(bool)> done = std::move(m_done);
	m_done = nullptr;
	if (done)
		done(ok);
	Deactivate();
}

std::string FileSelection::EntryText() const
{
	const SidlWindow::Control *entry = Child(m_windows, EntryId);
	return entry ? entry->text : std::string();
}

void FileSelection::SetEntryText(const std::string &text)
{
	if (SidlWindow::Control *entry = Child(m_windows, EntryId))
		entry->text = text;
	m_entry_seen = text;
}

void FileSelection::Populate()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd)
		return;
	if (wnd->Find(EntryId)) {
		SetEntryText("");
		wnd->Focus(EntryId);
	}
	if (SidlWindow::Control *history = wnd->Find(DirHistory)) {
		history->choices.clear();
		for (const Folder &folder : m_history)
			history->choices.push_back(folder.name);
		history->choice = static_cast<int>(m_history.size()) - 1;
	}
	SidlWindow::Control *list = wnd->Find(FileList);
	if (!list)
		return;
	list->selected_row = list->selected_column = -1;
	list->rows.clear();
	list->scroll_pos = 0;
	m_items.clear();
	const Folder &here = m_history.back();
	if (here.path.empty()) {
		// My Computer's drives (ours: the letters there are; "/" where there are none).
		if (Separator == '\\') {
			for (char letter = 'A'; letter <= 'Z'; ++letter) {
				std::string root = std::string(1, letter) + ":\\";
				std::error_code error;
				if (std::filesystem::exists(root, error) && Listable(root))
					m_items.push_back({"[" + root.substr(0, 2) + "]", root.substr(0, 2), root, true});
			}
		}
		else
			m_items.push_back({"[/]", "/", "/", true});
	}
	else {
		std::error_code error;
		for (std::filesystem::directory_iterator it(here.path, error), end; !error && it != end && m_items.size() < MaxItems;
		     it.increment(error)) {
			std::string name = it->path().filename().string();
			if (name.empty() || name[0] == '.')
				continue;
			std::error_code kind;
			bool folder = it->is_directory(kind);
			if (folder && !Listable(it->path()))
				continue;
			m_items.push_back({folder ? "[" + name + "]" : name, name, it->path().string(), folder});
		}
		// compareFileEntries: the folders ('[') first, then by name, any case.
		std::sort(m_items.begin(), m_items.end(), [](const Item &a, const Item &b) {
			if (a.folder != b.folder)
				return a.folder;
			return Lower(a.text) < Lower(b.text);
		});
	}
	for (const Item &item : m_items)
		list->rows.push_back({item.text}); // AddString, SetItemData
	wnd->UpdateListScroll(*list);
}

void FileSelection::UpdateButtons()
{
	if (SidlWindow::Control *ok = Child(m_windows, OkButton))
		ok->enabled = EntryText() != MyComputer;
	if (SidlWindow::Control *up = Child(m_windows, UpButton))
		up->enabled = m_history.size() > 1;
}

std::string FileSelection::PathOf(const std::string &name) const
{
	// A name with a drive (':') as it is; on ours a name from the root ('/') too.
	if (name.find(':') != std::string::npos || (Separator == '/' && !name.empty() && name[0] == '/'))
		return name;
	const Folder &here = m_history.back();
	if (here.path.empty()) // SHGetSpecialFolderPathA(CSIDL_DRIVES) has no path: "\" and the name
		return std::string(1, Separator) + name;
	std::string path = here.path;
	if (path.empty() || (path.back() != '\\' && path.back() != '/'))
		path += Separator;
	return path + name;
}

bool FileSelection::Click(const std::string &window, const std::string &control, bool double_click)
{
	if (window != Screen)
		return false;
	if (!m_active)
		return true;
	if (control == UpButton) {
		if (m_history.size() > 1) {
			m_history.pop_back();
			Populate();
			UpdateButtons();
		}
		return true;
	}
	if (control == DirHistory) {
		const SidlWindow::Control *history = Child(m_windows, DirHistory);
		int depth = static_cast<int>(m_history.size()) - 1;
		int choice = history ? history->choice : depth;
		if (choice != depth && choice >= 0) {
			if (choice < depth)
				m_history.resize(static_cast<size_t>(choice) + 1);
			Populate();
			UpdateButtons();
		}
		return true;
	}
	if (control == OkButton) {
		m_chosen = PathOf(EntryText());
		Result(true);
		return true;
	}
	if (control == CancelButton) {
		Result(false);
		return true;
	}
	if (control == FileList) {
		const SidlWindow::Control *list = Child(m_windows, FileList);
		int row = list ? list->selected_row : -1;
		if (row < 0 || row >= static_cast<int>(m_items.size()))
			return true;
		const Item item = m_items[static_cast<size_t>(row)];
		if (!double_click) {
			if (!item.text.empty() && item.text[0] != '[')
				SetEntryText(item.text);
			UpdateButtons();
			return true;
		}
		if (item.folder) { // AddFolderToHistory
			m_history.push_back({item.name, item.path});
			Populate();
			UpdateButtons();
			return true;
		}
		m_chosen = PathOf(item.text);
		Result(true);
		return true;
	}
	return false;
}

bool FileSelection::Enter()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!m_active || !wnd || !wnd->Typing())
		return false;
	const SidlWindow::Control *ok = wnd->Find(OkButton);
	if (ok && ok->enabled) {
		m_chosen = PathOf(EntryText());
		Result(true);
	}
	return true;
}

void FileSelection::Update()
{
	if (!m_active || !m_windows)
		return;
	if (!m_windows->Shown(Screen)) { // closed (9)
		Result(false);
		return;
	}
	std::string text = EntryText();
	if (text != m_entry_seen) { // 0xd
		m_entry_seen = text;
		if (SidlWindow::Control *list = Child(m_windows, FileList))
			list->selected_row = list->selected_column = -1; // ClearAllSel
		UpdateButtons();
	}
}
