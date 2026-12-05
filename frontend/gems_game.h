#pragma once

// eqgame's gems game, CGemsGameWnd (@0041cd06 on, EQUI_GemsGameWnd.xml's "GemsGameWnd"): gems
// (A_SpellGems' cells, drawn as spell gems) fall one at a time into a field 10 wide and 12 high, and
// three or more of one in a line, any way, go. /gems opens it.
//
//   - The constructor: its pieces (GGW_StartButton, GGW_DoneButton, the instructions, GGW_Paused,
//     the wave banner, the score and wave, GGW_GameOver, the high score table GGW_HighName0..9,
//     GGW_HighScore0..9 and GGW_HighWave0..9 with its headings, GGW_Next and GGW_Special, and
//     GGW_GameView, the field, which GGW_HighScores is moved into). GGW_SpellGem's art and size
//     (38 by 30) are each gem's. A gem's background is tinted 0x5242de (blue), or 0xde2121 (red)
//     for the six bad ones; their icon is 0xea opaque. InitializeGemsGameWindow: the high scores,
//     the gems table, Restart, and the instructions up (state 0).
//   - State (+0x138): 0 the instructions, 1 playing, 2 going to the next state (+0x5a0), 3 the wave
//     banner (2 s), 4 game over, 5 the high scores, the title sliding across.
//   - Restart (@0041d2ac, Start): score 0, the field empty, wave 1, unpaused; from playing, game
//     over or the high scores, back to the instructions. StartNewRound (@0041d37f): the wave's
//     bonus (UpdateScore(2)), the next wave of 50 + 2 a wave gems (400 at most), its banner.
//   - Update (@0041e4dd), each frame while playing and not paused, every 40 - wave * 1.5 ms (2 at
//     least): a new gem at the top of a random column (GetNextBlock: two tries; a full top is game
//     over and CheckForNewHighScore), else the falling gem moved by the keys and dropped 2 pixels
//     (+12 sped up, +18 for Back held, a cleared gem's fall and the drill's), the others falling;
//     a gem that lands looks for lines through it (CheckForMatches): each line of three or more
//     scores 225 + 225 * n * n for its n'th gem (doubled or taken off under two specials) and
//     goes, those above falling; four or more of a good gem, or three of a bad one, start its
//     special (ProcessSpecialGemEffect).
//   - The specials, by gem: 4 faster (6 s), 0x15 the bottom row cleared every update from 2 s to
//     6 s, 0x1c the next gem hidden, 0x26 every gem 0x26, 0x28 left and right swapped, 0x2a a
//     point off each update, 0x33 every gem 0x33 and drilling through what it lands on, 5 slower,
//     0x55 moving at random, 0x67 five waves on, a quarter second apart (each with its bonus),
//     0x96 points doubled (24 s), 0x99 points taken off (24 s); 12 s otherwise.
//   - The keys while it's up and not paused (ExecuteCmd 3..6, HandleGemsGameInput @0041dbec):
//     Forward 0, Back held fast (1000), Right +1, Left -1; they don't move us then. A click on the
//     field pauses or goes on (HandleMouseClickInGameArea); Done and /gems again take it down
//     paused (HideGemsGameWindow, its Deactivate). Escape closes nothing while it's up.
//   - The high scores are chs.dat in eqgame's folder (ours: the UI ini's): ten records of 0x48
//     bytes, {score, wave, name[64]}, the best first; a score over one (compared unsigned) takes its
//     place, its row blinking.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class WindowManager;

class GemsGame
{
public:
	static constexpr const char *Screen = "GemsGameWnd";
	static constexpr int Columns = 10, Rows = 12;

	struct Host
	{
		std::function<int()> rand;          // RandNbr
		std::function<void(int)> sound;     // EQPlayer::PlaySoundA on us
		std::function<uint64_t()> now_ms;   // pinstCDisplay->GameTimeMs
		std::function<std::string()> name;  // pinstPCData->Name
		std::string scores_path;            // chs.dat
	};

	void Attach(WindowManager &windows, Host host); // the constructor and InitializeGemsGameWindow
	void Toggle();                                   // /gems
	void Activate();                                 // InitializeAndShowGemsGameWindow
	void Deactivate();                               // HideGemsGameWindow
	bool Active() const { return m_active; }         // +0x134
	bool Paused() const { return m_paused; }         // +0x135
	bool Click(const std::string &window, const std::string &control);
	void Input(int value);                           // HandleGemsGameInput
	void Frame();                                    // ProcessGameState, its OnProcessFrame

	// For tests.
	int State() const { return m_state; }
	int Score() const { return m_score; }
	int Wave() const { return m_wave; }
	int Special() const { return m_special; }
	int Gem(int column, int row) const { return m_cells[column + row * Columns].gem; }
	void SetGem(int column, int row, int gem) { m_cells[column + row * Columns].gem = gem; }
	int FallingColumn() const { return m_x; }
	int Falling() const { return m_falling; }
	// A gem landing at (column, row): MakeBlockDrop's CheckForMatches.
	void LandForTests(int column, int row, int gem)
	{
		m_cells[column + row * Columns].gem = gem;
		CheckForMatches(column, row);
	}

	struct HighScore
	{
		int32_t score = 0, wave = 0;
		char name[64] = {};
	};
	const HighScore &High(int rank) const { return m_high[rank]; }

private:
	struct Cell
	{
		int gem = -1;     // +0: A_SpellGems' cell; -1 none
		int offset = 0;   // +4: pixels below its row
		int falling = 0;  // +8
		int dropping = 0; // +0xc (nothing sets it but a copy)
	};
	struct Match
	{
		Cell *cell;
		int column, row;
	};

	void Restart();
	void StartNewRound();
	void UpdateScore(int n);
	void Render(class Canvas &canvas, class SidlTextures &textures, uint64_t now_ms); // RenderGameGems
	void SetPaused(bool paused); // SetGamePauseState
	void NextUpdate();            // CalculateNextUpdateTime
	int RandomGem();              // GetRndBlockImage
	static bool Bad(int gem);     // CGemsGameWnd_IsSpecialGemType
	void StartSpecial(int gem);   // ProcessSpecialGemEffect
	void NextBlock();             // GetNextBlock
	void MoveSideways(int way);   // MoveBlockHorizontally
	bool CanMove(int column, int row, int to_column, int to_row, bool move); // CanMoveBlock
	void MarkAbove(int column, int row);  // MarkCellsAboveAsDropping
	void LoadHighScores();
	void SaveHighScores();
	void CheckForNewHighScore();
	void ProcessMatches(const std::vector<Match> &line); // ProcessMatchedGems
	void CheckForMatches(int column, int row);
	void Drop(int column, int row, bool falling_gem);    // MakeBlockDrop
	void Update();
	void UpdateUI(); // UpdateGemsGameWindowUI
	static void Reset(Cell &cell); // EQ_Columns_ResetColumnCell
	int Percent();                 // number_percent
	int Rand();
	uint64_t Now() const;

	WindowManager *m_windows = nullptr;
	Host m_host;
	bool m_active = false;   // +0x134
	bool m_paused = false;   // +0x135
	int m_state = 0;         // +0x138
	int m_previous = 0;      // +0x13c
	HighScore m_high[10];    // +0x140
	int m_score = 0;         // +0x410
	int m_wave = 0;          // +0x414
	uint64_t m_next_ms = 0;  // +0x458: the next update
	uint64_t m_timer_ms = 0; // +0x45c: the banner's, the wave skip's, the bottom row's
	uint64_t m_special_ms = 0; // +0x460: when the special ends (a count of waves skipped for 0x67)
	uint64_t m_special_left = 0; // +0x464: what was left of it as it paused
	int m_table[12] = {};    // +0x570
	int m_after = 0;         // +0x5a0: the state after 2
	int m_special = -1;      // +0x5a4
	int m_way = 0;           // +0x5a8
	bool m_fast = false;     // +0x5ac
	int m_dropping = 0;      // +0x5b0: cells falling
	int m_new_rank = -1;     // +0x5b4
	int m_title_x = -120;    // +0x5b8
	float m_blink = 0;       // +0x5bc
	int m_cell_w = 38, m_cell_h = 30; // +0x5c0, +0x5c4 (GGW_SpellGem's size)
	int m_x = 0, m_y = 0;    // +0x5c8, +0x5cc: the falling gem's cell
	int m_falling = -1;      // +0x5d0: its gem; -1 none
	int m_next = -1;         // +0x5d4
	int m_dropped = 0;       // +0x5d8: gems this wave
	int m_wave_size = 0;     // +0x5dc
	// +0x5e0: the field, a row of ten after another (a column's index + 10 * its row). The diagonal
	// checks go by that index, so one that runs off a side carries on at the other side a row over.
	Cell m_cells[Columns * Rows];
	Cell *At(int index) { return index >= 0 && index < Columns * Rows ? &m_cells[index] : nullptr; }
};
