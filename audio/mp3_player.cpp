#include "mp3_player.h"

#include "wav.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace audio
{
	namespace
	{
		std::string Lower(std::string s)
		{
			for (char &c : s)
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			return s;
		}

		// The folder part of a path, with its separator ("" for none). eqgame's are '\\' (and ':' for a
		// drive alone); ours take '/' too.
		std::string Folder(const std::string &path, bool colon)
		{
			size_t at = path.find_last_of(colon ? "\\/:" : "\\/");
			return at == std::string::npos ? std::string() : path.substr(0, at + 1);
		}

		// FindFirstFileA's match of a name against a pattern's: '*' any run, '?' any one character, any
		// case; "*.*" is every name, as Windows has it.
		bool Matches(const char *pattern, const char *name)
		{
			for (; *pattern; ++pattern, ++name) {
				if (*pattern == '*') {
					while (*pattern == '*')
						++pattern;
					if (!*pattern)
						return true;
					for (; *name; ++name)
						if (Matches(pattern, name))
							return true;
					return Matches(pattern, name);
				}
				if (!*name)
					return false;
				if (*pattern != '?' &&
				    std::tolower(static_cast<unsigned char>(*pattern)) != std::tolower(static_cast<unsigned char>(*name)))
					return false;
			}
			return !*name;
		}

		bool ReadWhole(const std::string &path, std::vector<uint8_t> &out)
		{
			std::ifstream in(path, std::ios::binary);
			if (!in)
				return false;
			out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			return true;
		}
	}

	Mp3Player::Mp3Player(Mixer &mixer, std::function<void(bool)> music_on)
		: m_mixer(mixer), m_music_on(std::move(music_on)), m_read(ReadWhole)
	{
	}

	Mp3Player::~Mp3Player()
	{
		CloseStream();
	}

	int Mp3Player::Load(const std::string &pattern)
	{
		std::string folder = Folder(pattern, true);
		std::string name = pattern.substr(folder.size());
		if (name == "*.*")
			name = "*";
		int added = 0;
		std::error_code error;
		if (!m_folder.empty() && !std::filesystem::path(folder).is_absolute() && (folder.empty() || (folder[0] != '\\' && folder[0] != '/'))) {
			std::string base = m_folder;
			if (base.back() != '\\' && base.back() != '/')
				base += static_cast<char>(std::filesystem::path::preferred_separator);
			folder = base + folder;
		}
		std::filesystem::path dir = folder.empty() ? std::filesystem::path(".") : std::filesystem::path(folder);
		std::vector<std::string> found;
		for (std::filesystem::directory_iterator it(dir, error), end; !error && it != end; it.increment(error)) {
			std::string file = it->path().filename().string();
			if (Matches(name.c_str(), file.c_str()))
				found.push_back(file);
		}
		std::sort(found.begin(), found.end());
		for (const std::string &file : found) {
			// sprintf("%s%s") of the pattern's folder and the name, through GetFullPathNameA.
			std::filesystem::path full = std::filesystem::absolute(std::filesystem::path(folder + file), error);
			added += LoadFile(error ? folder + file : full.string(), "", 0);
		}
		return added;
	}

	int Mp3Player::LoadFile(const std::string &path, const std::string &name, int seconds)
	{
		size_t dot = path.rfind('.');
		std::error_code error;
		if (dot == std::string::npos || !std::filesystem::exists(path, error)) // checkFileAccessibility
			return 0;
		std::string ext = Lower(path.substr(dot));
		if (ext == ".mp3" || ext == ".wav") {
			// AudioPlayer_initializeAudioPlayer: its title, or the file's name to its last '.'.
			Song song;
			song.file = path;
			if (!name.empty())
				song.name = name;
			else {
				song.name = path.substr(Folder(path, false).size());
				size_t cut = song.name.rfind('.');
				if (cut != std::string::npos)
					song.name.erase(cut);
			}
			song.seconds = seconds;
			song.number = m_added++;
			m_songs.push_back(song);
			return 1;
		}
		if (ext != ".m3u")
			return 0;
		FILE *file = std::fopen(path.c_str(), "rt");
		if (!file)
			return 0;
		std::string folder = Folder(path, false);
		int added = 0;
		std::string title;
		int length = 0;
		char line[0x400];
		// A song's line takes the #EXTINF before it (its seconds, and its title after the comma);
		// an #EXTINF without a comma forgets the title but keeps the seconds.
		for (;;) {
			line[0] = '\0';
			if (!std::fgets(line, sizeof line, file))
				break;
			size_t n = std::strlen(line);
			while (n > 0 && static_cast<unsigned char>(line[n - 1]) < ' ')
				line[--n] = '\0';
			if (line[0] == '#') {
				if (n < 8 || Lower(std::string(line, 8)) != "#extinf:")
					continue;
				length = std::atoi(line + 8);
				const char *comma = std::strchr(line, ',');
				title = comma ? comma + 1 : "";
				continue;
			}
			if (n <= 3)
				continue;
			// A line from the root ('\\'; '/' on ours) or with a drive (':') as it is, else from the
			// list's folder.
			std::string song = line[0] == '\\' || line[0] == '/' || std::strchr(line, ':') ? std::string(line) : folder + line;
			added += LoadFile(song, title, length);
			title.clear();
			length = 0;
		}
		std::fclose(file);
		return added;
	}

	void Mp3Player::Clear()
	{
		Stop();
		m_songs.clear();
		m_current = 0;
	}

	void Mp3Player::Remove(int index)
	{
		if (index < 0 || index >= Count())
			return;
		if (index == m_current)
			Stop();
		else if (index < m_current)
			--m_current;
		m_songs.erase(m_songs.begin() + index);
		if (m_current >= Count())
			m_current = Count() - 1;
		if (m_current < 0)
			m_current = 0;
	}

	void Mp3Player::SetShuffle(int mode)
	{
		m_shuffle = mode;
		if (Count() < 1)
			return;
		int playing = m_songs[static_cast<size_t>(m_current)].number;
		if (mode == 1)
			for (Song &song : m_songs)
				song.random = std::rand();
		if (mode == 0 || mode == 1)
			SortSongs();
		if (Status() == 1) {
			for (int i = 0; i < Count(); ++i)
				if (m_songs[static_cast<size_t>(i)].number == playing) {
					m_current = i;
					return;
				}
		}
		else
			PlayIndex(0);
	}

	void Mp3Player::SortSongs()
	{
		if (m_shuffle == 1)
			std::stable_sort(m_songs.begin(), m_songs.end(), [](const Song &a, const Song &b) { return a.random < b.random; });
		else
			std::stable_sort(m_songs.begin(), m_songs.end(), [](const Song &a, const Song &b) { return a.number < b.number; });
	}

	void Mp3Player::Export(const std::string &path)
	{
		if (Count() < 1)
			return;
		int mode = m_shuffle;
		if (mode == 1) {
			m_shuffle = 0;
			SortSongs();
		}
		if (FILE *file = std::fopen(path.c_str(), "wt")) {
			std::fprintf(file, "#EXTM3U\n");
			for (const Song &song : m_songs) {
				std::fprintf(file, "#EXTINF:%d,%s\n", song.seconds, song.name.c_str());
				std::fprintf(file, "%s\n", song.file.c_str());
			}
			std::fclose(file);
		}
		if (mode == 1) {
			m_shuffle = 1;
			SortSongs();
		}
	}

	const Mp3Player::Song *Mp3Player::At(int index) const
	{
		return index >= 0 && index < Count() ? &m_songs[static_cast<size_t>(index)] : nullptr;
	}

	void Mp3Player::PlayIndex(int index)
	{
		Stop();
		m_current = index;
		if (m_current >= Count())
			m_current = Count() - 1;
		if (m_current < 0)
			m_current = 0;
		PlayCurrent();
	}

	void Mp3Player::PlayCurrent()
	{
		if (m_started && Status() == 1)
			return;
		if (m_music_on)
			m_music_on(false);
		if (m_current < Count()) {
			Song &song = m_songs[static_cast<size_t>(m_current)];
			OpenStream(song.file);
			if (song.seconds == 0)
				song.seconds = static_cast<int>((DurationMs() + 999) / 1000);
			m_started = true;
		}
	}

	void Mp3Player::Stop()
	{
		if (m_music_on)
			m_music_on(true);
		CloseStream();
		m_started = false;
	}

	void Mp3Player::TogglePause()
	{
		int status = Status();
		if (status == 1)
			m_mixer.Pause(m_voice, true);
		else if (status == 2)
			m_mixer.Pause(m_voice, false);
	}

	void Mp3Player::Next()
	{
		if (Count() > 0)
			PlayIndex((m_current + 1) % Count());
	}

	void Mp3Player::Previous()
	{
		if (Count() < 1)
			return;
		if (ElapsedMs() < 3000) {
			PlayIndex((m_current + Count() - 1) % Count());
			return;
		}
		Stop();
		PlayCurrent();
	}

	int Mp3Player::Status() const
	{
		if (!m_open)
			return 0;
		if (m_mixer.Paused(m_voice))
			return 2;
		return m_mixer.Active(m_voice) ? 1 : 0;
	}

	int64_t Mp3Player::DurationMs() const
	{
		return m_open ? m_stream_ms : 0;
	}

	int64_t Mp3Player::ElapsedMs() const
	{
		return m_open ? m_mixer.PositionMs(m_voice) : 0;
	}

	void Mp3Player::SetPositionMs(int64_t ms)
	{
		if (m_open)
			m_mixer.SeekMs(m_voice, ms);
	}

	void Mp3Player::SetVolume(float volume)
	{
		m_volume = volume;
		if (m_open)
			m_mixer.Fade(m_voice, volume, 0);
	}

	void Mp3Player::GiveTime()
	{
		if (!m_started || Status() != 0)
			return;
		if (!m_repeat) {
			if (++m_current >= Count()) {
				if (m_loop) {
					PlayIndex(0);
					return;
				}
				m_current = 0;
				return;
			}
		}
		else if (!m_loop)
			return;
		PlayCurrent();
	}

	void Mp3Player::OpenStream(const std::string &path)
	{
		if (m_open) {
			// The same file paused goes on where it was.
			if (Lower(path) == Lower(m_stream_file) && Status() == 2) {
				TogglePause();
				return;
			}
			CloseStream();
		}
		m_stream_file = path;
		auto data = std::make_shared<std::vector<uint8_t>>();
		if (!m_read || !m_read(path, *data) || data->empty())
			return;
		if (data->size() >= 4 && std::memcmp(data->data(), "RIFF", 4) == 0) {
			auto clip = std::make_shared<Clip>();
			if (!DecodeWav(data->data(), data->size(), *clip) || clip->Frames() == 0 || clip->rate <= 0)
				return;
			m_stream_ms = static_cast<int64_t>(clip->Frames()) * 1000 / clip->rate;
			m_voice = m_mixer.PlayClip(clip, 1, m_volume, 0);
		}
		else {
			m_stream_ms = Mixer::Mp3DurationMs(*data);
			if (m_stream_ms <= 0)
				return; // nothing Miles could open
			m_voice = m_mixer.PlayMp3(data, 1, m_volume, 0);
		}
		m_open = m_voice != 0;
	}

	void Mp3Player::CloseStream()
	{
		if (!m_open)
			return;
		m_mixer.Stop(m_voice);
		m_voice = 0;
		m_open = false;
		m_stream_ms = 0;
	}
}
