#pragma once

// eqgame's music player window, MusicPlayerWnd (EQUI_MusicPlayerWnd.xml's "MusicPlayerWnd"), over
// the sound manager's play-list (audio::Mp3Player):
//   - The constructor (@004285e3): PlayButton (+0x138), PauseButton (+0x13c), StopButton (+0x140),
//     BackButton (+0x144), NextButton (+0x148), RandomButton (+0x14c, a checkbox), DeleteButton
//     (+0x150), AddButton (+0x154), ClearButton (+0x158), SaveButton (+0x15c), SongTimer (+0x160, a
//     gauge), SongSelector (+0x164, a combo box) and Volume (+0x168, a slider of 21 ticks).
//   - CheckAndResetMusicPlayer (@004288c8), as InitGameUI makes it: LoadIniInfo
//     (LoadUISettingsFromIniFile @00429132: the UI ini's [MusicPlayerWnd] LastM3U, "***" for none,
//     into +0x178; Playing and Random, each on for 1, t or T, into +0x378 and +0x37a); then unless
//     it's "***", the play-list emptied and that file loaded, shuffled if Random, started if
//     Playing.
//   - StoreIniInfo (SaveSoundSettingsToUIIni @0042927d): LastM3U, and Playing as 1 while a song's
//     playing or paused, else 0; Random is written with Playing's value (the shuffle mode it reads
//     is thrown away).
//   - Activate (@00428834), from /mp3, ExecuteCmd 110 and CDisplay_ActivateMainUI (when it was up):
//     with a sound manager, Volume at the stream's volume * 20, the songs into SongSelector, shown
//     (+0x134).
//   - HideMusicPlayerWindow (@0042888b), its Deactivate (vtable 0x88): the file picker down if it
//     opened it (+0x379), hidden.
//   - UpdateMusicPlayerState (@00428933), each frame while +0x134: every 250 ms (+0x174) the songs
//     again if another's playing (+0x170, the one SongSelector shows), and the buttons
//     (UpdateMusicPlayerControlsState @00428f69).
//   - HandleMusicPlayerWndNotification (@0042898d): a click (1) on Add or Save opens the file picker
//     (+0x16c 0 or 1); SongSelector plays its pick; Random shuffles (or sorts back) and plays; Play
//     plays and Stop stops (both then StoreIniInfo); Pause, Back and Next; Delete takes the song
//     SongSelector shows; Clear stops, empties, LastM3U "***" and StoreIniInfo; SongTimer moves the
//     song to where it's clicked (stopped, the song starts paused). Volume moved (0xd): the
//     stream's volume, its value * 0.05. The file picker's answer (0x20): Add's file (".*" added
//     when there's no '.' in it) loaded, eqstr 7540 or 7541, an .m3u kept as LastM3U; Save's
//     written as <name>.m3u and kept as LastM3U. Closed (9): StoreIniVis; then the close box's
//     CXWndManager::HideWindow runs its Deactivate.
// Its labels and gauge are GetLabelFromEQ's 75..79 (the song, its length and how far in, in
// minutes and seconds) and fn_GetGaugeLabelFromEQ's 22 (GameValues).

#include "window_manager.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace audio
{
	class Mp3Player;
}
class FileSelection;
class IniFile;

class MusicPlayerWindow
{
public:
	static constexpr const char *Screen = "MusicPlayerWnd";

	struct Host
	{
		audio::Mp3Player *player = nullptr; // *DAT_0063dea8; null without sound
		std::function<void(const std::string &)> chat; // CEverQuest_dsp_chat
		// eqstr_en.txt's string `id` with its %1.. filled in, or `fallback`.
		std::function<std::string(uint32_t, const std::vector<std::string> &, const std::string &)> text;
		std::function<std::string(const std::string &key, const std::string &fallback)> load; // the UI ini's [MusicPlayerWnd]
		std::function<void()> store; // StoreIniInfo: the UI ini written (Store's keys with it)
		std::function<uint64_t()> now_ms;
	};

	void Attach(WindowManager &windows, FileSelection &files, Host host); // the constructor's
	void CheckAndReset(); // CheckAndResetMusicPlayer
	void Store(IniFile &ini) const; // SaveSoundSettingsToUIIni's keys
	void Activate();
	void Deactivate(); // HideMusicPlayerWindow
	bool Active() const { return m_active; } // +0x134
	bool Click(const WindowManager::Click &click);
	void Frame(); // UpdateMusicPlayerState, and Volume's 0xd

private:
	void UpdateSongs();    // UpdateMusicPlayerComboBox
	void UpdateControls(); // UpdateMusicPlayerControlsState
	void FilePicked(bool ok); // the file picker's 0x20
	void StoreIni();

	WindowManager *m_windows = nullptr;
	FileSelection *m_files = nullptr;
	Host m_host;
	bool m_active = false;            // +0x134
	int m_picking = 0;                // +0x16c: 0 Add, 1 Save
	int m_shown = 0;                  // +0x170
	uint64_t m_last_ms = 0;           // +0x174
	std::string m_last_m3u = "***";  // +0x178
	bool m_playing = false;           // +0x378
	bool m_dialog = false;            // +0x379
	bool m_random = false;            // +0x37a
	int m_volume_seen = -1;           // Volume's value as last seen, for 0xd
};
