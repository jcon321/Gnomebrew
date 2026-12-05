#pragma once

// The music player's play-list and its stream: the object at EqSoundManager+0
// (SoundDevice_initializeSoundDevice @00550090 makes it; eqgame's names for its functions are
// MusicManager::, SoundManager:: and StreamManager_ alike) and SoundManager's one Miles stream
// (+0xa8, its file at +0xac, its volume at +0xa4).
//
//   +0x00 repeat the song (0) and +0x01 go round the list (1), as made; nothing changes them.
//   +0x04 the song: StreamManager_GetCurrentSoundIndex.
//   +0x08 songs ever added: each new one's number (ComparePlaylistItemsByTrackNumber sorts by it).
//   +0x0c the SoundManager whose stream plays them; +0x10 the MusicManager the zone's music is
//         on, switched off while a song plays (MusicPlayer_SetMusicPlayerState: its +0xc).
//   +0x14 a song's been started (the stream may have run out since).
//   +0x18 the shuffle mode: 0 in order, 1 shuffled.
//   +0x1c the songs, and +0x20 on, each {name, file, seconds, random, number}.
//
// The stream (SoundManager's) is AIL_open_stream of the song's file: an .mp3 or a .wav. Its status
// (SoundManager::StreamingMp3Status, AIL_stream_status's 4 and 8) is 1 playing, 2 paused, and
// 0 for none or one that's run out.

#include "mixer.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace audio
{
	class Mp3Player
	{
	public:
		struct Song
		{
			std::string name; // +0: the #EXTINF title, else the file's name less its folder and extension
			std::string file; // +4
			int seconds = 0;  // +8: #EXTINF's, else (the stream's length + 999) / 1000 once it's played
			int random = 0;   // +0xc: SetPlaylistShuffleMode's rand()
			int number = 0;   // +0x10
		};

		// `music_on`: MusicPlayer_SetMusicPlayerState, the zone music's MusicManager on or off.
		Mp3Player(Mixer &mixer, std::function<void(bool)> music_on);
		~Mp3Player();

		// loadMusicPlaylist (@005504da): FindFirstFileA's matches of `pattern` (a file, or wildcards
		// in its name), each by its full path through loadAudioFile (@005505b3): an .mp3 or .wav
		// added, an .m3u's lines added in turn. The songs added.
		int Load(const std::string &pattern);
		// MusicManager::ClearMusicPlaylist (@0055035c): stopped, and none left.
		void Clear();
		// MusicManager::RemovePlaylistItem (@0055039b).
		void Remove(int index);
		// MusicManager::SetPlaylistShuffleMode (@005500f5): 1 shuffles (each song a new rand()), 0
		// sorts back by number; the song playing stays the one (playing), else the first starts.
		void SetShuffle(int mode);
		int Shuffle() const { return m_shuffle; } // SoundManager::GetSoundManagerPlaybackState
		// MusicManager::ExportPlaylistToM3U (@0055041f): "#EXTM3U", then #EXTINF and the file of each,
		// in number order.
		void Export(const std::string &path);

		int Count() const { return static_cast<int>(m_songs.size()); }
		const Song *At(int index) const; // GetMusicPlaylistItemName's song, or null
		int Current() const { return m_current; }

		// AIL_stream_status? (@0055030d): stopped, then song `index` (held to the list) started.
		void PlayIndex(int index);
		// StreamManager_CloseStreamIfNotActive_AIL_close_stream (@005501b8): unless one's playing,
		// the zone's music off and the song started (a paused one goes on).
		void PlayCurrent();
		// MusicManager::StopMusicAndUpdatePlayerState (@00550199): the zone's music on, the stream
		// closed.
		void Stop();
		// SoundManager::ToggleStreamPause (@0054ed8f): playing pauses, paused goes on.
		void TogglePause();
		void Next();     // SoundManager::SkipToNextTrack (@0055027d)
		void Previous(); // SoundManager::SkipToPreviousTrack (@00550294): 3 s in, the start again
		int Status() const; // SoundManager::StreamingMp3Status
		int64_t DurationMs() const; // StreamManager_GetStreamDuration; 0 without a stream
		int64_t ElapsedMs() const;  // StreamManager_GetStreamElapsedTime
		void SetPositionMs(int64_t ms); // AudioManager_setStreamPosition
		// AudioManager_SetAudioVolume: the stream's level (1 to start), 0..1.
		void SetVolume(float volume);
		float Volume() const { return m_volume; }

		// Mp3Manager_GiveTime (@00550234), from EqSoundManager::GiveTime: a song that's run out
		// gives way to the next, round to the first after the last.
		void GiveTime();

		// Where a relative name is from: eqgame's working folder, the EQ folder.
		void SetFolder(const std::string &folder) { m_folder = folder; }
		// What reads the files; the folder's by default (for tests).
		void SetReader(std::function<bool(const std::string &, std::vector<uint8_t> &)> read) { m_read = std::move(read); }

	private:
		int LoadFile(const std::string &path, const std::string &name, int seconds);
		void OpenStream(const std::string &path); // SoundManager::PlayAudioStream
		void CloseStream();                       // SoundManager::~SoundManager2
		void SortSongs();

		Mixer &m_mixer;
		std::function<void(bool)> m_music_on;
		std::function<bool(const std::string &, std::vector<uint8_t> &)> m_read;
		std::string m_folder;

		bool m_repeat = false, m_loop = true; // +0, +1
		int m_current = 0;                    // +4
		int m_added = 0;                      // +8
		bool m_started = false;               // +0x14
		int m_shuffle = 0;                    // +0x18
		std::vector<Song> m_songs;

		// The stream.
		bool m_open = false;
		std::string m_stream_file;
		Mixer::Voice m_voice = 0;
		int64_t m_stream_ms = 0;
		float m_volume = 1;
	};
}
