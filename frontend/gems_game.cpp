#include "gems_game.h"

#include "window_manager.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
	const char *const GameView = "GGW_GameView";
	const char *const GemArt = "GGW_SpellGem";
	const char *const NextLabel = "GGW_Next";
	const char *const SpecialLabel = "GGW_Special";
	const char *const TitleLabel = "GGW_HighScores";

	// The constructor's tables: a gem's background (0xd60: a good gem's, then a bad one's) and the
	// icon's alpha (0xd8c: 0xff, then 0xea down by 0x15), which the new high score's row blinks
	// through too.
	constexpr uint32_t Background[2] = {0x5242de, 0xde2121};
	constexpr int Alpha[11] = {0xff, 0xea, 0xd5, 0xc0, 0xab, 0x96, 0x81, 0x6c, 0x57, 0x42, 0x2d};
	// InitializeGemsGameWindow's gems: the six bad ones, then the six good ones.
	constexpr int Table[12] = {0x2a, 4, 0x55, 0x99, 0x28, 0x1c, 0x96, 0x26, 0x15, 0x33, 5, 0x67};

	static_assert(sizeof(GemsGame::HighScore) == 0x48, "chs.dat's record");
}

void GemsGame::Attach(WindowManager &windows, Host host)
{
	m_windows = &windows;
	m_host = std::move(host);
	m_active = false;
	m_paused = false;
	SidlWindow *wnd = windows.Find(Screen);
	if (!wnd)
		return;
	windows.Show(Screen, false);
	if (SidlWindow::Control *view = wnd->Find(GameView))
		view->clickable = true; // HandleMouseClickInGameArea
	wnd->SetParent(TitleLabel, GameView);
	if (const SidlWindow::Control *gem = wnd->Find(GemArt)) {
		m_cell_w = gem->rect.w;
		m_cell_h = gem->rect.h;
	}
	wnd->Root().draw_over = [this](Canvas &canvas, SidlTextures &textures, uint64_t now_ms) { Render(canvas, textures, now_ms); };
	// InitializeGemsGameWindow.
	LoadHighScores();
	m_state = 0;
	std::copy(std::begin(Table), std::end(Table), m_table);
	Restart();
	m_state = 0;
}

uint64_t GemsGame::Now() const
{
	return m_host.now_ms ? m_host.now_ms() : 0;
}

int GemsGame::Rand()
{
	int r = m_host.rand ? m_host.rand() : std::rand();
	return r < 0 ? -r : r;
}

int GemsGame::Percent()
{
	return Rand() % 100 + 1;
}

void GemsGame::Reset(Cell &cell)
{
	cell = Cell{};
}

void GemsGame::Toggle()
{
	// /gems (@004fa556): its Deactivate while it's up, else InitializeAndShowGemsGameWindow.
	if (m_active)
		Deactivate();
	else
		Activate();
}

void GemsGame::Activate()
{
	if (!m_windows || !m_windows->Find(Screen))
		return;
	UpdateUI();
	m_windows->Show(Screen, true);
	m_windows->Raise(Screen);
	m_active = true;
}

void GemsGame::Deactivate()
{
	if (!m_windows || !m_windows->Find(Screen))
		return;
	SetPaused(true);
	m_active = false;
	m_windows->Show(Screen, false);
}

bool GemsGame::Click(const std::string &window, const std::string &control)
{
	if (window != Screen)
		return false;
	if (control == "GGW_DoneButton")
		Deactivate();
	else if (control == "GGW_StartButton") {
		Restart();
		UpdateUI();
	}
	else if (control == GameView)
		SetPaused(!m_paused); // ToggleGamePauseState
	return true;
}

void GemsGame::Input(int value)
{
	if (value == 1000)
		m_fast = true;
	else {
		m_fast = false;
		m_way = value;
	}
}

void GemsGame::Restart()
{
	m_new_rank = -1;
	m_blink = 0;
	m_special = -1;
	m_falling = -1;
	m_previous = m_state;
	m_title_x = -120;
	m_special_ms = 0;
	m_score = 0;
	m_wave = 0;
	m_dropping = 0;
	m_x = m_y = 0;
	m_next = RandomGem();
	for (Cell &cell : m_cells)
		Reset(cell);
	StartNewRound();
	SetPaused(false);
	if (m_previous == 1 || m_previous == 4 || m_previous == 5)
		m_state = 0;
}

void GemsGame::StartNewRound()
{
	if (m_wave > 0)
		UpdateScore(2);
	++m_wave;
	m_way = 0;
	m_dropped = 0;
	m_wave_size = std::min(m_wave * 2 + 50, 400);
	m_state = 2;
	m_after = 3;
	NextUpdate();
	uint64_t now = Now();
	m_timer_ms = now + 2000;
	if (m_special == 0x67 && m_special_ms < 4) {
		++m_special_ms;
		m_timer_ms = now + 250;
		return;
	}
	m_special = -1;
}

void GemsGame::UpdateScore(int n)
{
	int points = n * n * 225 + 225;
	if (m_special == 0x99)
		points = -points;
	else if (m_special == 0x96)
		points *= 2;
	m_score += points;
}

void GemsGame::SetPaused(bool paused)
{
	m_paused = paused;
	uint64_t now = Now();
	bool timed = m_special != -1 && m_special != 0x67;
	if (!paused) {
		NextUpdate();
		m_timer_ms = now + 2000;
		if (timed)
			m_special_ms = m_special_left + now;
	}
	else if (timed) {
		// What was left of it (an unsigned difference: one past is "over 24 s").
		int64_t left = static_cast<int64_t>(m_special_ms) - static_cast<int64_t>(now);
		m_special_left = left < 0 || left > 24000 ? 12000 : static_cast<uint64_t>(left);
	}
	m_way = 0;
	m_fast = false;
	UpdateUI();
}

void GemsGame::NextUpdate()
{
	int wait = 40 - static_cast<int>(static_cast<float>(m_wave) * 1.5f);
	m_next_ms = Now() + static_cast<uint64_t>(wait < 2 ? 2 : wait);
}

int GemsGame::RandomGem()
{
	if (m_special == 0x26 || m_special == 0x33) {
		m_falling = m_special;
		return m_special;
	}
	if (Percent() < 0x24)
		return m_table[Rand() % 6];
	int gem = m_table[6 + Rand() % 6];
	if (gem != 0x33)
		return gem;
	if (Percent() > 0x28)
		return 0x33;
	return m_table[6 + Rand() % 6];
}

bool GemsGame::Bad(int gem)
{
	return gem == 4 || gem == 0x1c || gem == 0x28 || gem == 0x2a || gem == 0x55 || gem == 0x99;
}

void GemsGame::StartSpecial(int gem)
{
	if (gem == 0x26 && m_special == 0x26)
		return;
	if (m_host.sound)
		m_host.sound(0x70);
	m_special = gem;
	uint64_t now = Now();
	if (gem == 4)
		m_special_ms = now + 6000;
	else if (gem == 0x15) {
		m_timer_ms = now + 2000;
		m_special_ms = now + 6000;
	}
	else if (gem == 0x67)
		m_special_ms = 0; // the waves it's skipped
	else if (gem == 0x96 || gem == 0x99)
		m_special_ms = now + 24000;
	else
		m_special_ms = now + 12000;
}

void GemsGame::NextBlock()
{
	++m_dropped;
	m_y = 0;
	m_x = Rand() % Columns;
	if (m_cells[m_x].gem != -1) {
		m_x = Rand() % Columns;
		if (m_cells[m_x].gem != -1) { // the top's full: game over
			m_state = 2;
			m_after = 4;
			CheckForNewHighScore();
			return;
		}
	}
	m_falling = m_next;
	m_next = RandomGem();
	Cell &cell = m_cells[m_x];
	cell.gem = m_falling;
	cell.falling = 1;
	cell.dropping = 0;
	cell.offset = -10;
	if (m_special == 0x33 && m_falling == 0x33 && m_host.sound)
		m_host.sound(0x6b);
}

void GemsGame::MoveSideways(int way)
{
	if (m_special == 0x33 || (way == 0 && m_special != 0x55))
		return;
	if (m_special == 0x28)
		way = -way;
	else if (m_special == 0x55) {
		int r = Rand() % 5;
		way = r >= 0 && r <= 1 ? -1 : 1;
	}
	int to = m_x + way;
	if (CanMove(m_x, m_y, to, m_y, true))
		m_x = to;
	m_way = 0;
}

bool GemsGame::CanMove(int column, int row, int to_column, int to_row, bool move)
{
	if (to_column < 0 || to_row < 0 || to_column >= Columns || to_row >= Rows)
		return false;
	Cell &to = m_cells[to_column + to_row * Columns];
	if (to.gem >= 0 && to.dropping == 0)
		return false;
	if (move) {
		Cell *from = At(column + row * Columns);
		if (from) {
			to = *from;
			Reset(*from);
		}
	}
	return true;
}

void GemsGame::MarkAbove(int column, int row)
{
	for (int r = row - 1; r >= 0; --r)
		if (Cell *cell = At(column + r * Columns); cell && cell->gem != -1) {
			cell->falling = 1;
			++m_dropping;
		}
}

void GemsGame::LoadHighScores()
{
	for (HighScore &high : m_high)
		high = HighScore{};
	FILE *file = m_host.scores_path.empty() ? nullptr : std::fopen(m_host.scores_path.c_str(), "rb");
	if (!file)
		return;
	for (HighScore &high : m_high)
		if (std::fread(&high, sizeof high, 1, file) == 0 || high.wave < 0)
			high = HighScore{};
	std::fclose(file);
}

void GemsGame::SaveHighScores()
{
	FILE *file = m_host.scores_path.empty() ? nullptr : std::fopen(m_host.scores_path.c_str(), "wb");
	if (!file)
		return;
	for (const HighScore &high : m_high)
		std::fwrite(&high, sizeof high, 1, file);
	std::fclose(file);
}

void GemsGame::CheckForNewHighScore()
{
	for (int rank = 0; rank < 10; ++rank) {
		if (static_cast<uint32_t>(m_high[rank].score) >= static_cast<uint32_t>(m_score))
			continue;
		for (int i = 9; i > rank; --i) {
			m_high[i].score = m_high[i - 1].score;
			m_high[i].wave = m_high[i - 1].wave;
			std::strcpy(m_high[i].name, m_high[i - 1].name);
		}
		HighScore &high = m_high[rank];
		high = HighScore{};
		high.score = m_score;
		high.wave = m_wave;
		std::string name = m_host.name ? m_host.name() : std::string();
		std::strncpy(high.name, name.c_str(), sizeof high.name - 1);
		m_new_rank = rank;
		SaveHighScores();
		return;
	}
}

void GemsGame::ProcessMatches(const std::vector<Match> &line)
{
	int count = static_cast<int>(line.size());
	if (count <= 2)
		return;
	int gem = line[0].cell->gem;
	if (m_host.sound)
		m_host.sound(0x89);
	// Three of a bad gem, or four of a good one, start its special.
	if ((Bad(gem) ? count - 2 : count - 3) > 0)
		StartSpecial(gem);
	for (int i = 0; i < count; ++i) {
		MarkAbove(line[static_cast<size_t>(i)].column, line[static_cast<size_t>(i)].row);
		UpdateScore(i);
		if (i > 0)
			Reset(*line[static_cast<size_t>(i)].cell);
	}
}

void GemsGame::CheckForMatches(int column, int row)
{
	Cell *center = At(column + row * Columns);
	if (!center || center->gem <= 0)
		return;
	const int gem = center->gem;
	std::vector<Match> line;
	bool matched = false;
	// A cell of the line by its index; off the field (eqgame reads what's before it) is no match.
	auto same = [&](int c, int r) {
		Cell *cell = At(c + r * Columns);
		if (!cell || cell->gem != gem)
			return false;
		line.push_back({cell, c, r});
		return true;
	};
	auto start = [&] {
		line.clear();
		line.push_back({center, column, row});
	};
	auto finish = [&] {
		ProcessMatches(line);
		matched = matched || line.size() > 2;
	};
	// Down, then up.
	start();
	for (int r = row + 1; r < Rows && same(column, r); ++r) {
	}
	for (int r = row - 1; r >= 0 && same(column, r); --r) {
	}
	finish();
	// Right, then left.
	start();
	for (int c = column + 1; c < Columns && same(c, row); ++c) {
	}
	for (int c = column - 1; c >= 0 && same(c, row); --c) {
	}
	finish();
	// Up and right, then down and left.
	start();
	if (row - 1 >= 0)
		for (int c = column + 1, r = row - 1; same(c, r);) {
			if (++c > 9 || --r < 0)
				break;
		}
	if (row + 1 < Rows)
		for (int c = column - 1, r = row + 1; same(c, r);) {
			if (--c < 0 || ++r >= Rows)
				break;
		}
	finish();
	// Up and left, then down and right.
	start();
	if (row - 1 >= 0)
		for (int c = column - 1, r = row - 1; same(c, r);) {
			if (--c < 0 || --r < 0)
				break;
		}
	if (row + 1 < Rows)
		for (int c = column + 1, r = row + 1; same(c, r);) {
			if (++c > 9 || ++r >= Rows)
				break;
		}
	finish();
	if (matched)
		Reset(*center);
}

void GemsGame::Drop(int column, int row, bool falling_gem)
{
	int index = column + row * Columns;
	Cell *cell = At(index);
	if (!cell)
		return;
	cell->offset += m_special == 5 ? 1 : 2;
	if (!m_fast && falling_gem && m_special != 0x33) {
		if (m_special == 4)
			cell->offset += 12;
	}
	else
		cell->offset += 18;
	if (cell->offset <= 0)
		return;
	if (CanMove(column, row, column, row + 1, true)) {
		m_cells[index + Columns].offset = 1 - m_cell_h;
		if (falling_gem)
			m_y = row + 1;
		return;
	}
	// The drill (0x33) breaks what it lands on, or itself on the bottom row.
	if (m_special == 0x33 && falling_gem && m_falling == 0x33) {
		if (row < Rows - 1) {
			Reset(m_cells[index + Columns]);
			if (m_host.sound)
				m_host.sound(0x6e);
			return;
		}
		Reset(*cell);
		if (m_host.sound)
			m_host.sound(0x6e);
	}
	cell->offset = 0;
	cell->falling = 0;
	if (!falling_gem) {
		if (--m_dropping < 0)
			m_dropping = 0;
	}
	else {
		m_falling = -1;
		m_x = m_y = 0;
	}
	CheckForMatches(column, row);
}

void GemsGame::Update()
{
	if (m_paused)
		return;
	uint64_t now = Now();
	if (m_special != -1) {
		if (m_special == 0x67) {
			if (m_timer_ms < now)
				StartNewRound();
		}
		else {
			if (m_special == 0x15 && m_timer_ms < now) { // the bottom row goes
				bool any = false;
				for (int c = 0; c < Columns; ++c) {
					Cell &cell = m_cells[c + (Rows - 1) * Columns];
					if (cell.gem != -1)
						any = true;
					MarkAbove(c, Rows - 1);
					Reset(cell);
				}
				if (any && m_host.sound)
					m_host.sound(99);
			}
			if (m_special_ms < now) {
				if (m_next == m_special) {
					m_special = -1;
					m_next = RandomGem();
				}
				else
					m_special = -1;
			}
		}
	}
	if (now < m_next_ms) {
		if (m_next_ms - now < 0x141)
			return;
	}
	else {
		if (m_special == 0x2a)
			--m_score;
		if (m_state == 3) {
			if (m_timer_ms < now || m_timer_ms - now > 8000) {
				m_state = 2;
				m_timer_ms = now + 2000;
				m_after = 1;
			}
		}
		else if (m_falling == -1)
			NextBlock();
		else if (m_dropped < m_wave_size) {
			MoveSideways(m_way);
			Drop(m_x, m_y, true);
			if (m_dropping > 0)
				for (int c = 0; c < Columns; ++c)
					for (int r = Rows - 1; r >= 0; --r)
						if (m_cells[c + r * Columns].falling != 0 && (r != m_y || c != m_x))
							Drop(c, r, false);
		}
		else
			StartNewRound();
	}
	NextUpdate();
}

void GemsGame::Frame()
{
	if (!m_active || !m_windows)
		return;
	// Closed (CXWndManager::HideWindow: its Deactivate).
	if (!m_windows->Shown(Screen)) {
		Deactivate();
		return;
	}
	UpdateUI();
	if (m_state == 1 || m_state == 3)
		Update();
	else if (m_state == 2) {
		m_state = m_after;
		if (m_after == -1)
			m_state = 1;
		else if (m_after == 3)
			m_next_ms = Now() + 2000;
	}
	else if (m_state == 4 && m_new_rank != -1) {
		m_state = 2;
		m_after = 5;
		m_timer_ms = Now() + 2000;
	}
}

void GemsGame::UpdateUI()
{
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	if (!wnd)
		return;
	auto show = [&](const char *id, bool shown) {
		if (SidlWindow::Control *control = wnd->Find(id))
			control->visible = shown;
	};
	auto set = [&](const char *id, const std::string &text, bool shown) {
		if (SidlWindow::Control *control = wnd->Find(id)) {
			control->text = text;
			control->visible = shown;
		}
	};
	set("GGW_ScoreNbr", std::to_string(m_score), m_state != 0);
	set("GGW_WaveNbr", std::to_string(m_wave), m_state != 0);
	if (m_state == 1) {
		show("GGW_Paused", m_paused);
		show(NextLabel, m_special != 0x1c);
		show(SpecialLabel, m_special != -1);
	}
	else {
		show("GGW_Paused", m_state != 0 && m_paused);
		show(NextLabel, false);
		show(SpecialLabel, false);
	}
	show("GGW_LargeWave", m_state == 3);
	set("GGW_LargeWaveNbr", std::to_string(m_wave), m_state == 3);
	show("GGW_GameOver", m_state == 4);
	show("GGW_Instructions", m_state == 0);
	show("GGW_Instructions2", m_state == 0);
	show("GGW_Instructions3", m_state == 0);
	bool scores = m_state == 5;
	if (SidlWindow::Control *title = wnd->Find(TitleLabel)) {
		if (scores) {
			// It slides across the field 3 a frame, from 120 left of it to past its right.
			// (GetRelativeRect of the field, then CXWnd::Move.)
			const SidlWindow::Control *view = wnd->Find(GameView);
			int left = 0, top = 0, right = 0;
			if (view) {
				left = view->rect.x - wnd->Root().client.x;
				top = view->rect.y - wnd->Root().client.y;
				right = left + view->rect.w;
			}
			int x = left + m_title_x;
			if (x < right)
				m_title_x += 3;
			else
				m_title_x = -120;
			wnd->Reposition(TitleLabel, x, top + 5);
		}
		title->visible = scores;
	}
	show("GGW_ScoreHeader", scores);
	show("GGW_WaveHeader", scores);
	for (int rank = 0; rank < 10; ++rank) {
		int alpha = 255;
		if (rank == m_new_rank) {
			alpha = Alpha[std::clamp(static_cast<int>(m_blink), 0, 10)];
			m_blink += 0.2f;
			if (m_blink >= 11.0f)
				m_blink = 0;
		}
		const HighScore &high = m_high[rank];
		std::string ids[3] = {"GGW_HighName" + std::to_string(rank), "GGW_HighScore" + std::to_string(rank),
			"GGW_HighWave" + std::to_string(rank)};
		std::string texts[3] = {std::string(high.name, std::find(high.name, high.name + sizeof high.name, '\0')), std::to_string(high.score),
			std::to_string(high.wave)};
		for (int i = 0; i < 3; ++i)
			if (SidlWindow::Control *label = wnd->Find(ids[i])) {
				label->text = texts[i];
				label->text_color = 0xffffff;
				label->alpha = alpha;
				label->visible = scores;
			}
	}
}

void GemsGame::Render(Canvas &canvas, SidlTextures &textures, uint64_t now_ms)
{
	// RenderGameGems, the window's PostDraw, while playing: each gem where it's fallen to, the next
	// one under GGW_Next (unless 0x1c hides it), the special under GGW_Special.
	if (m_state != 1)
		return;
	SidlWindow *wnd = m_windows ? m_windows->Find(Screen) : nullptr;
	const SidlWindow::Control *art = wnd ? wnd->Find(GemArt) : nullptr;
	const SidlWindow::Control *view = wnd ? wnd->Find(GameView) : nullptr;
	if (!art || !view)
		return;
	auto draw = [&](int gem, int x, int y) {
		bool bad = Bad(gem);
		wnd->DrawGemSprite(canvas, textures, *art, gem, {x, y, m_cell_w, m_cell_h}, Background[bad ? 1 : 0],
			Alpha[bad ? 1 : 0], now_ms);
	};
	for (int c = 0; c < Columns; ++c)
		for (int r = 0; r < Rows; ++r) {
			const Cell &cell = m_cells[c + r * Columns];
			if (cell.gem > -1)
				draw(cell.gem, m_cell_w * c + 6 + view->rect.x, m_cell_h * r + cell.offset + 21 + view->rect.y);
		}
	if (m_special != 0x1c)
		if (const SidlWindow::Control *next = wnd->Find(NextLabel))
			draw(m_next, next->rect.x - 3, next->rect.y + 20);
	if (m_special != -1)
		if (const SidlWindow::Control *special = wnd->Find(SpecialLabel))
			draw(m_special, special->rect.x + 7, special->rect.y + 20);
}
