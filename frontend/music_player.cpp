#include "music_player.h"

#include "file_selection.h"
#include "ini_file.h"
#include "mp3_player.h"

#include <cctype>

namespace
{
	const char *const PlayButton = "PlayButton";
	const char *const PauseButton = "PauseButton";
	const char *const StopButton = "StopButton";
	const char *const BackButton = "BackButton";
	const char *const NextButton = "NextButton";
	const char *const RandomButton = "RandomButton";
	const char *const DeleteButton = "DeleteButton";
	const char *const AddButton = "AddButton";
	const char *const ClearButton = "ClearButton";
	const char *const SaveButton = "SaveButton";
	const char *const SongTimer = "SongTimer";
	const char *const SongSelector = "SongSelector";
	const char *const Volume = "Volume";
	const char *const NoFile = "***";
	constexpr int VolumeTicks = 0x15; // SetNumTicks

	SidlWindow::Control *Child(WindowManager *windows, const char *id)
	{
		SidlWindow *wnd = windows ? windows->Find(MusicPlayerWindow::Screen) : nullptr;
		return wnd ? wnd->Find(id) : nullptr;
	}

	bool IniTrue(const std::string &value)
	{
		return !value.empty() && (value[0] == '1' || value[0] == 't' || value[0] == 'T');
	}
}

void MusicPlayerWindow::Attach(WindowManager &windows, FileSelection &files, Host host)
{
	m_windows = &windows;
	m_files = &files;
	m_host = std::move(host);
	m_active = false;
	m_dialog = false;
	m_last_ms = 0;
	m_volume_seen = -1;
	SidlWindow *wnd = windows.Find(Screen);
	if (!wnd)
		return;
	if (SidlWindow::Control *volume = wnd->Find(Volume)) {
		volume->slider_ticks = VolumeTicks;
		wnd->SetSlider(*volume, volume->slider_value);
	}
}

void MusicPlayerWindow::CheckAndReset()
{
	// LoadIniInfo: LoadUISettingsFromIniFile.
	if (m_host.load) {
		m_last_m3u = m_host.load("LastM3U", NoFile);
		m_playing = IniTrue(m_host.load("Playing", "0"));
		m_random = IniTrue(m_host.load("Random", "0"));
	}
	if (m_last_m3u == NoFile || !m_host.player)
		return;
	m_host.player->Clear();
	m_host.player->Load(m_last_m3u);
	if (m_random)
		m_host.player->SetShuffle(1);
	if (m_playing)
		m_host.player->PlayCurrent();
}

void MusicPlayerWindow::Store(IniFile &ini) const
{
	// SaveSoundSettingsToUIIni: Playing, and Random with Playing's value.
	int playing = m_host.player && m_host.player->Status() != 0 ? 1 : 0;
	ini.Set(Screen, "LastM3U", m_last_m3u);
	ini.Set(Screen, "Playing", std::to_string(playing));
	ini.Set(Screen, "Random", std::to_string(playing));
}

void MusicPlayerWindow::StoreIni()
{
	if (m_host.store)
		m_host.store();
}

void MusicPlayerWindow::Activate()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd || !m_host.player)
		return;
	if (SidlWindow::Control *volume = wnd->Find(Volume)) {
		wnd->SetSlider(*volume, static_cast<int>(m_host.player->Volume() * 20)); // __ftol
		m_volume_seen = volume->slider_value;
	}
	UpdateSongs();
	m_windows->Show(Screen, true);
	m_windows->Raise(Screen);
	m_active = true;
}

void MusicPlayerWindow::Deactivate()
{
	if (m_dialog) {
		if (m_files)
			m_files->Deactivate();
		m_dialog = false;
	}
	m_active = false;
	if (m_windows)
		m_windows->Show(Screen, false);
}

void MusicPlayerWindow::UpdateSongs()
{
	audio::Mp3Player *player = m_host.player;
	SidlWindow::Control *songs = Child(m_windows, SongSelector);
	if (!player || !songs)
		return;
	songs->choices.clear(); // DeleteAll
	for (int i = 0; i < player->Count(); ++i)
		songs->choices.push_back(player->At(i)->name); // InsertChoice
	int current = player->Current();
	songs->choice = current < player->Count() ? current : -1; // SetChoice
	songs->tooltip = songs->choice >= 0 ? songs->choices[static_cast<size_t>(songs->choice)] : std::string();
	m_shown = current;
}

void MusicPlayerWindow::UpdateControls()
{
	audio::Mp3Player *player = m_host.player;
	if (!player)
		return;
	int count = player->Count();
	int status = player->Status();
	auto enable = [this](const char *id, bool on) {
		if (SidlWindow::Control *control = Child(m_windows, id))
			control->enabled = on;
	};
	enable(PlayButton, count >= 1 && status != 1);
	enable(PauseButton, status == 1 || status == 2);
	enable(StopButton, status != 0);
	enable(BackButton, count > 0);
	enable(NextButton, count > 0);
	for (const char *id : {DeleteButton, ClearButton, RandomButton, SaveButton, SongSelector})
		enable(id, count >= 1 && !m_dialog);
	enable(AddButton, !m_dialog);
	if (SidlWindow::Control *random = Child(m_windows, RandomButton))
		random->checked = count != 0 && player->Shuffle() == 1; // CButtonWnd::SetCheck
}

bool MusicPlayerWindow::Click(const WindowManager::Click &click)
{
	if (click.window != Screen)
		return false;
	audio::Mp3Player *player = m_host.player;
	const std::string &control = click.control;
	if (control == AddButton || control == SaveButton) {
		if (m_files) {
			m_picking = control == AddButton ? 0 : 1;
			m_dialog = true;
			m_files->Show([this](bool ok) { FilePicked(ok); });
			UpdateControls();
		}
		return true;
	}
	if (!player)
		return true;
	if (control == SongSelector) {
		const SidlWindow::Control *songs = Child(m_windows, SongSelector);
		player->PlayIndex(songs ? songs->choice : 0);
		UpdateSongs();
	}
	else if (control == RandomButton) {
		const SidlWindow::Control *random = Child(m_windows, RandomButton);
		player->SetShuffle(random && random->checked ? 1 : 0);
		player->PlayCurrent();
		StoreIni();
		UpdateSongs();
	}
	else if (control == PlayButton) {
		player->PlayCurrent();
		StoreIni();
	}
	else if (control == StopButton) {
		player->Stop();
		StoreIni();
	}
	else if (control == PauseButton)
		player->TogglePause();
	else if (control == BackButton)
		player->Previous();
	else if (control == NextButton)
		player->Next();
	else if (control == DeleteButton) {
		player->Remove(m_shown);
		UpdateSongs();
	}
	else if (control == ClearButton) {
		player->Stop();
		player->Clear();
		m_last_m3u = NoFile;
		StoreIni();
		UpdateSongs();
	}
	else if (control == SongTimer) {
		// Where along the gauge it was clicked, of the song's length.
		const SidlWindow::Control *timer = Child(m_windows, SongTimer);
		if (timer && timer->rect.w != 0) {
			float fraction = static_cast<float>(click.x - timer->rect.x) / static_cast<float>(timer->rect.w);
			if (player->Status() == 0) {
				player->SetPositionMs(static_cast<int64_t>(fraction * static_cast<float>(player->DurationMs())));
				player->PlayCurrent();
				player->TogglePause();
			}
			else
				player->SetPositionMs(static_cast<int64_t>(fraction * static_cast<float>(player->DurationMs())));
		}
	}
	return true;
}

void MusicPlayerWindow::FilePicked(bool ok)
{
	m_dialog = false;
	UpdateControls();
	audio::Mp3Player *player = m_host.player;
	if (!ok || !m_files || !player)
		return;
	std::string path = m_files->Chosen();
	auto text = [this](uint32_t id, const std::vector<std::string> &args, const std::string &fallback) {
		return m_host.text ? m_host.text(id, args, fallback) : fallback;
	};
	if (m_picking == 0) {
		if (path.find('.') == std::string::npos)
			path += ".*";
		int added = player->Load(path);
		if (added < 1) {
			if (m_host.chat)
				m_host.chat(text(7541, {}, "Could not find the specified file to add to the play-list"));
		}
		else {
			if (m_host.chat)
				m_host.chat(text(7540, {std::to_string(added)}, "%1 song(s) have been added to the play-list"));
			// The last four characters a '.' and "M3U", any case: the list kept.
			if (path.size() >= 4 && path[path.size() - 4] == '.') {
				std::string ext = path.substr(path.size() - 3);
				for (char &c : ext)
					c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
				if (ext == "M3U") {
					m_last_m3u = path;
					StoreIni();
				}
			}
		}
		UpdateSongs();
		return;
	}
	// Save: the name to its last '.', and ".m3u".
	size_t dot = path.rfind('.');
	if (dot != std::string::npos)
		path.erase(dot);
	path += ".m3u";
	player->Export(path);
	m_last_m3u = path;
	StoreIni();
	UpdateSongs();
}

void MusicPlayerWindow::Frame()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd)
		return;
	// Volume moved (0xd): the stream's volume.
	if (const SidlWindow::Control *volume = wnd->Find(Volume); volume && volume->slider_value != m_volume_seen) {
		m_volume_seen = volume->slider_value;
		if (m_host.player && m_active)
			m_host.player->SetVolume(static_cast<float>(volume->slider_value) * 0.05f);
	}
	if (!m_active)
		return;
	// Closed (CXWndManager::HideWindow: notification 9, StoreIniVis, then its Deactivate).
	if (!m_windows->Shown(Screen)) {
		Deactivate();
		return;
	}
	uint64_t now = m_host.now_ms ? m_host.now_ms() : 0;
	if (now - m_last_ms <= 250)
		return;
	m_last_ms = now;
	if (m_host.player && m_host.player->Current() != m_shown)
		UpdateSongs();
	UpdateControls();
}
