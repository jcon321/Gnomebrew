#pragma once
// The cursor held in place during mouse look (FrontEnd::MouseGrab) with the picture stretched over
// the window: how far the mouse went, in the game's pixels. The host puts the cursor back on the
// window's pixel nearest the held one, which seldom maps back to the same game pixel (one less, for a
// third of them at 1366x768 on 1920x1080): read as a position, every move turned us left or up by
// one more. So a move is measured from where the cursor was put, and the part of a game pixel left
// over goes on to the next.
class HeldCursor
{
public:
	// `moved` window pixels along one axis, `game` of the game's over the window's `client`.
	static int Moved(int moved, int game, int client, int &rest)
	{
		if (client <= 0)
			return moved;
		const long long parts = static_cast<long long>(moved) * game + rest;
		const long long whole = parts / client;
		rest = static_cast<int>(parts - whole * client);
		return static_cast<int>(whole);
	}
	int X(int moved, int game, int client) { return Moved(moved, game, client, m_rest_x); }
	int Y(int moved, int game, int client) { return Moved(moved, game, client, m_rest_y); }
	void LetGo() { m_rest_x = m_rest_y = 0; }

private:
	int m_rest_x = 0, m_rest_y = 0;
};
