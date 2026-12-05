#pragma once

// eqgame's file picker, CFileSelectionWnd (EQUI_FileSelectionWnd.xml's "FileSelectionWnd"), which
// only the music player's Add and Save open:
//   - InitializeFileSelectionWindow (@0041af9a): FileList (+0x13c, SetColors white and yellow),
//     Entry (+0x140), DirHistory (+0x144), UpButton (+0x148), OK (+0x14c) and Cancel (+0x150); the
//     folders it's been into (+0x1cc, their names +0x3cc), the first My Computer (CSIDL_DRIVES,
//     0x11), and how deep it is (+0x7cc), kept from one showing to the next.
//   - showFileSelectionDialog (@0041b276): one already up answers its owner "none" first; the owner
//     kept (+0x138), the list filled, Entry emptied with the keys, the buttons, shown (+0x134).
//   - populateFileDialogContents (@0041bd2d): DirHistory the folders down to this one, picked;
//     FileList the folder's contents (IShellFolder::EnumObjects, at most 0x2800), a folder as
//     "[name]" (only one FindFirstFileA can look into: isDirectoryExists @0041bb6b), a file as its
//     name; sorted folders first, then by name, any case (compareFileEntries), except in My
//     Computer.
//   - handleFileDialogEvents (@0041b578): Entry changed (0xd) clears the list's selection; Enter in
//     it (6) is OK while OK's enabled; UpButton up a folder; DirHistory back to the folder picked;
//     a file's row (1) into Entry; a row double clicked (4) into its folder, or a file's picked;
//     OK picks Entry's; Cancel and closing it (9) pick none.
//   - getFilePathString (@0041b3ae): a name with ':' as it is, else the folder's path, '\', and
//     the name (in My Computer, '\' and the name).
//   - updateFileDialogButtonStates (@0041ba6a): OK enabled unless Entry says "My Computer", Up
//     while there's a folder above.
//   - HandleFileDialogResult (@0041b382): the owner's WndNotification 0x20 with 1 or 0, its pick
//     in +0x158 (getFileSelectionWindowReference), then hideWindowAndClearFileList (@0041b342).
// Ours walks the folders with std::filesystem rather than the shell's namespace: My Computer holds
// the drives by letter ("/" alone on Linux), names beginning '.' are left out, and on Linux a name
// typed from the root ('/') is a whole path, as one with a drive is.

#include <functional>
#include <string>
#include <vector>

class WindowManager;

class FileSelection
{
public:
	static constexpr const char *Screen = "FileSelectionWnd";

	void Attach(WindowManager &windows);
	// showFileSelectionDialog: `done` hears of the pick (true, with Chosen()) or none.
	void Show(std::function<void(bool)> done);
	void Deactivate(); // vtable 0x88: hideWindowAndClearFileList, the owner not told
	void Result(bool ok); // HandleFileDialogResult
	bool Active() const { return m_active; }
	const std::string &Chosen() const { return m_chosen; } // +0x158

	bool Click(const std::string &window, const std::string &control, bool double_click);
	bool Enter(); // Entry's Enter (6); false when it isn't ours
	void Update(); // each frame: Entry changed (0xd), and a close (9)

private:
	struct Folder
	{
		std::string name; // as DirHistory shows it
		std::string path; // "" for My Computer
	};
	struct Item
	{
		std::string text; // as the list shows it
		std::string name, path;
		bool folder = false;
	};

	void Populate();
	void UpdateButtons();
	std::string PathOf(const std::string &name) const; // getFilePathString
	std::string EntryText() const;
	void SetEntryText(const std::string &text);

	WindowManager *m_windows = nullptr;
	std::function<void(bool)> m_done;
	bool m_active = false;
	std::string m_chosen;
	std::vector<Folder> m_history; // [0] My Computer; the last the folder shown
	std::vector<Item> m_items;     // the list's rows' (SetItemData)
	std::string m_entry_seen;      // Entry's text as last seen, for 0xd
};
