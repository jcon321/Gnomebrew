// eqclient_gui: Win32 host for the front end. Owns the window, a 32-bit DIB the
// size of its client area (the game resolution) that FrontEnd draws into, GDI
// text, and input translation. Frames go out through Direct3D 11, which also
// draws the 3D views (win32_d3d11.cpp), or with GDI and the software rasterizer
// when Direct3D isn't available or Renderer=software.
//
// All settings live in Gnomebrew.ini next to the exe (the EQ folder is only read for assets;
// its eqclient.ini is never used): settings_file.cpp lists them, and writes the file with a
// comment on each when it's new, or adds any key missing from it.
// The characters' own inis go in character-ini next to the exe: the in-game windows' layouts in
// UI_<character>_<server>.ini, the hot buttons, friends and the rest in <character>_<server>.ini.
// The command line overrides the ini:
//   Gnomebrew.exe --eqdir C:\TAKP --login 192.168.0.18:6000 --size 1920x1080
//   Gnomebrew.exe --replay replays\Name-20261022-124815.eqr   (straight into the recorded zone, no server)

#include "default_ui.h"
#include "held_cursor.h"
#include "eqstr.h"
#include "spell_file.h"
#include "bot_runner.h"
#include "frontend.h"
#include "ini_file.h"
#include "settings_file.h"
#include "win32_audio.h"
#include "win32_d3d11.h"
#include "win32_strings.h"
#include "textures.h"
#include "win32_crash.h"
#include "font_text.h"
#include "setup_panel.h"
#ifdef GNOMEBREW_SINGLE_PLAYER
#include "frontend_hooks.h"
#endif

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <vector>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>

namespace
{
	struct Surface
	{
		HDC dc = nullptr;
		HBITMAP dib = nullptr;
		HGDIOBJ old_bitmap = nullptr;
		uint32_t *pixels = nullptr;
		int width = 0, height = 0;
	};

	struct App
	{
		HWND window = nullptr;
		Surface surface; // the window's client area
		int mouse_x = 0, mouse_y = 0;
		bool tracking_mouse = false;
		bool grabbed = false; // FrontEnd::MouseGrab: the cursor is held at grab_x, grab_y
		int grab_x = 0, grab_y = 0;
		HeldCursor held; // the moves meanwhile
		FrontEnd *frontend = nullptr;
		SetupPanel *setup = nullptr; // the setup screen's panel, before there's a front end
		bool restart = false;        // a new TAKP folder: start again once everything's closed
		D3d11Device *gpu = nullptr; // null: GDI presents the DIB
		FILE *log = nullptr;
		// eqw's window: the client area the game resolution (the surface's size), or the whole
		// monitor without a frame when the resolution is the monitor's or full screen mode stretches
		// it there (eqw's FullScreenMode, Alt+Enter in the game: eqgame.dll's ProcessKeyDown detour).
		bool stretch = false;
		bool alt_enter = false; // the Alt+Enter down was ours: its up too
		int client_w = 0, client_h = 0; // the window's client area (WM_SIZE)
		// Gnomebrew.ini, for eqw's [EqwOffsets] (the window's place for each resolution); kept only
		// once PlaceWindow has put the window somewhere (not CreateWindowEx's default).
		std::wstring ini;
		bool placed = false;
	};

	App g_app;

	std::wstring ExeDirectory()
	{
		wchar_t path[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, path, MAX_PATH);
		std::wstring dir = path;
		size_t slash = dir.find_last_of(L"\\/");
		return slash == std::wstring::npos ? L"." : dir.substr(0, slash);
	}

	std::wstring IniString(const std::wstring &ini, const wchar_t *section, const wchar_t *key)
	{
		wchar_t buffer[MAX_PATH] = {};
		GetPrivateProfileStringW(section, key, L"", buffer, MAX_PATH, ini.c_str());
		return buffer;
	}

	void Log(const std::string &line)
	{
		OutputDebugStringW((Widen(line) + L"\n").c_str());
		if (g_app.log) {
			fprintf(g_app.log, "%s\n", line.c_str());
			fflush(g_app.log);
		}
	}

	uint64_t NowMs()
	{
		// Not GetTickCount64: its 16 ms steps leave frames at vsync rates with no time passed.
		return static_cast<uint64_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	// The client area's pixels to the game's, and back: one to one, unless the window stretches the
	// game resolution over the monitor.
	void ClientToGame(int &x, int &y)
	{
		const Surface &s = g_app.surface;
		if (g_app.client_w > 0 && g_app.client_h > 0 && (g_app.client_w != s.width || g_app.client_h != s.height)) {
			x = static_cast<int>(static_cast<long long>(x) * s.width / g_app.client_w);
			y = static_cast<int>(static_cast<long long>(y) * s.height / g_app.client_h);
		}
	}

	void GameToClient(int &x, int &y)
	{
		const Surface &s = g_app.surface;
		if (s.width > 0 && s.height > 0 && g_app.client_w > 0 && (g_app.client_w != s.width || g_app.client_h != s.height)) {
			x = static_cast<int>((static_cast<long long>(x) * g_app.client_w + g_app.client_w / 2) / s.width);
			y = static_cast<int>((static_cast<long long>(y) * g_app.client_h + g_app.client_h / 2) / s.height);
		}
	}

	// Moves the real cursor to (x, y) in the game's pixels.
	void PlaceCursor(int x, int y)
	{
		g_app.mouse_x = x;
		g_app.mouse_y = y;
		GameToClient(x, y);
		POINT point{x, y};
		ClientToScreen(g_app.window, &point);
		POINT now{};
		if (GetCursorPos(&now) && now.x == point.x && now.y == point.y)
			return;
		SetCursorPos(point.x, point.y);
	}

	void Send(InputEvent event)
	{
		if (!g_app.frontend) {
			if (g_app.setup)
				g_app.setup->OnEvent(event);
			return;
		}
		g_app.frontend->OnEvent(event);
		// While a drag holds the mouse, keep the cursor where it started (so it can turn as far
		// as it likes, and the next move measures from there), and leave it there afterwards.
		int x, y;
		bool grabbed = g_app.frontend->MouseGrab(x, y);
		if (grabbed) {
			g_app.grab_x = x;
			g_app.grab_y = y;
		}
		if (grabbed || g_app.grabbed)
			PlaceCursor(g_app.grab_x, g_app.grab_y);
		if (!grabbed)
			g_app.held.LetGo();
		g_app.grabbed = grabbed;
	}

	InputEvent MouseEvent(InputEvent::Type type, LPARAM lparam)
	{
		InputEvent event;
		event.type = type;
		event.x = static_cast<short>(LOWORD(lparam));
		event.y = static_cast<short>(HIWORD(lparam));
		if (g_app.grabbed) {
			// From where PlaceCursor put it.
			int x = g_app.grab_x, y = g_app.grab_y;
			GameToClient(x, y);
			event.x = g_app.grab_x + g_app.held.X(event.x - x, g_app.surface.width, g_app.client_w);
			event.y = g_app.grab_y + g_app.held.Y(event.y - y, g_app.surface.height, g_app.client_h);
		}
		else
			ClientToGame(event.x, event.y);
		event.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
		event.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
		event.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
		g_app.mouse_x = event.x;
		g_app.mouse_y = event.y;
		return event;
	}

	InputEvent::Key TranslateKey(WPARAM vk)
	{
		switch (vk) {
		case VK_RETURN: return InputEvent::Key::Enter;
		case VK_ESCAPE: return InputEvent::Key::Escape;
		case VK_TAB: return InputEvent::Key::Tab;
		case VK_BACK: return InputEvent::Key::Backspace;
		case VK_UP: return InputEvent::Key::Up;
		case VK_DOWN: return InputEvent::Key::Down;
		case VK_LEFT: return InputEvent::Key::Left;
		case VK_RIGHT: return InputEvent::Key::Right;
		case VK_F1: return InputEvent::Key::F1;
		case VK_F9: return InputEvent::Key::F9;
		case VK_F11: return InputEvent::Key::F11;
		case VK_PRIOR: return InputEvent::Key::PageUp;
		case VK_NEXT: return InputEvent::Key::PageDown;
		case VK_SPACE: return InputEvent::Key::Space;
		case VK_DELETE: return InputEvent::Key::Delete;
		case 'W': return InputEvent::Key::W;
		case 'A': return InputEvent::Key::A;
		case 'S': return InputEvent::Key::S;
		case 'D': return InputEvent::Key::D;
		case 'R': return InputEvent::Key::R;
		// Alt let go after Alt+key comes as WM_KEYUP, not WM_SYSKEYUP.
		case VK_MENU: return InputEvent::Key::Alt;
		default: return InputEvent::Key::None;
		}
	}

	// lparam: the key message's, for its scan code (bits 16..23, extended bit 24: DirectInput's
	// DIK_ codes are the scan code with 0x80 for an extended key) and whether it's a repeat (bit 30).
	InputEvent KeyEvent(InputEvent::Key key, LPARAM lparam)
	{
		InputEvent event;
		event.type = InputEvent::Type::Key;
		event.key = key;
		event.scan = static_cast<int>((lparam >> 16) & 0xff) | ((lparam & (1 << 24)) ? 0x80 : 0);
		event.repeat = (lparam & (1 << 30)) != 0;
		event.x = g_app.mouse_x;
		event.y = g_app.mouse_y;
		event.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
		event.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
		event.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
		return event;
	}

	void Present(HDC window_dc)
	{
		const Surface &surface = g_app.surface;
		if (g_app.client_w > 0 && g_app.client_h > 0 && (g_app.client_w != surface.width || g_app.client_h != surface.height)) {
			SetStretchBltMode(window_dc, HALFTONE);
			StretchBlt(window_dc, 0, 0, g_app.client_w, g_app.client_h, surface.dc, 0, 0, surface.width, surface.height, SRCCOPY);
			return;
		}
		BitBlt(window_dc, 0, 0, surface.width, surface.height, surface.dc, 0, 0, SRCCOPY);
	}

	// The window's monitor (MONITORINFOEXW: its rectangle and its device, for its modes).
	bool WindowMonitor(MONITORINFOEXW &info)
	{
		HMONITOR monitor = MonitorFromWindow(g_app.window, MONITOR_DEFAULTTONEAREST);
		info = {};
		info.cbSize = sizeof(info);
		return GetMonitorInfoW(monitor, &info) != FALSE;
	}

	const DWORD WindowedStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE;
	const DWORD FullScreenStyle = WS_POPUP | WS_VISIBLE;

	// eqw's [EqwOffsets] keys for a resolution: "<width>by<height>X" and "...Y".
	std::wstring OffsetKey(int width, int height, const wchar_t *axis)
	{
		return std::to_wstring(width) + L"by" + std::to_wstring(height) + axis;
	}

	// eqw's SetClientSize: the client area width x height in a frame, where [EqwOffsets] kept it for
	// this resolution (on the monitor under its middle), else centered on the window's monitor, and
	// kept on it; or with the size the monitor's (or full screen mode on) the monitor without one.
	void PlaceWindow(int width, int height)
	{
		int x = -32768, y = -32768;
		if (!g_app.ini.empty()) {
			x = static_cast<int>(GetPrivateProfileIntW(L"EqwOffsets", OffsetKey(width, height, L"X").c_str(), -32768, g_app.ini.c_str()));
			y = static_cast<int>(GetPrivateProfileIntW(L"EqwOffsets", OffsetKey(width, height, L"Y").c_str(), -32768, g_app.ini.c_str()));
		}
		bool valid_offset = x > -width / 2 && y > -20; // the sanity check that keeps it on a screen
		MONITORINFOEXW monitor;
		RECT full{0, 0, width + 100, height + 100};
		if (valid_offset) {
			monitor = {};
			monitor.cbSize = sizeof(monitor);
			if (GetMonitorInfoW(MonitorFromPoint(POINT{x + width / 2, y + height / 2}, MONITOR_DEFAULTTONEAREST), &monitor))
				full = monitor.rcMonitor;
		}
		else if (WindowMonitor(monitor))
			full = monitor.rcMonitor;
		int full_w = full.right - full.left, full_h = full.bottom - full.top;
		bool full_screen = g_app.stretch || (width == full_w && height == full_h);
		DWORD style = full_screen ? FullScreenStyle : WindowedStyle;
		RECT rect = full_screen ? full : RECT{0, 0, width, height};
		AdjustWindowRect(&rect, style, FALSE);
		int w = rect.right - rect.left, h = rect.bottom - rect.top;
		if (full_screen)
			x = rect.left, y = rect.top;
		else if (!valid_offset)
			x = full.left + (full_w - w) / 2, y = full.top + (full_h - h) / 2;
		if (!full_screen) {
			x = std::clamp(x, static_cast<int>(full.left) - w + 256, static_cast<int>(full.right) - 256);
			y = std::clamp(y, static_cast<int>(full.top) - 20, static_cast<int>(full.bottom) - 256);
		}
		SetWindowLongW(g_app.window, GWL_STYLE, static_cast<LONG>(style));
		g_app.placed = true;
		SetWindowPos(g_app.window, HWND_TOP, x, y, w, h, SWP_FRAMECHANGED | SWP_NOZORDER | SWP_SHOWWINDOW);
		RECT client{};
		GetClientRect(g_app.window, &client);
		g_app.client_w = client.right - client.left;
		g_app.client_h = client.bottom - client.top;
	}

	// eqw's StoreWindowOffsets, on WM_WINDOWPOSCHANGED: where the window is now, for this resolution,
	// unless it's full screen mode, minimized or somewhere suspicious.
	void StoreWindowOffsets()
	{
		if (!g_app.placed || g_app.stretch || g_app.ini.empty() || IsIconic(g_app.window))
			return;
		RECT rect{};
		if (!GetWindowRect(g_app.window, &rect))
			return;
		int width = g_app.surface.width, height = g_app.surface.height;
		if (width <= 0 || height <= 0 || rect.left < -width / 2 || rect.top < -20)
			return;
		std::wstring kx = OffsetKey(width, height, L"X"), ky = OffsetKey(width, height, L"Y");
		if (static_cast<int>(GetPrivateProfileIntW(L"EqwOffsets", kx.c_str(), 0, g_app.ini.c_str())) != rect.left)
			WritePrivateProfileStringW(L"EqwOffsets", kx.c_str(), std::to_wstring(rect.left).c_str(), g_app.ini.c_str());
		if (static_cast<int>(GetPrivateProfileIntW(L"EqwOffsets", ky.c_str(), 0, g_app.ini.c_str())) != rect.top)
			WritePrivateProfileStringW(L"EqwOffsets", ky.c_str(), std::to_wstring(rect.top).c_str(), g_app.ini.c_str());
	}

	// eqgfx's mode list (what the Video Modes window lists): the monitor's display modes, 32-bit
	// as X8R8G8B8 and 16-bit as R5G6B5, a frequency of 0 or 1 the default.
	std::vector<VideoMode> DisplayModes()
	{
		std::vector<VideoMode> modes;
		MONITORINFOEXW monitor;
		const wchar_t *device = WindowMonitor(monitor) ? monitor.szDevice : nullptr;
		DEVMODEW dm{};
		dm.dmSize = sizeof(dm);
		for (DWORD i = 0; EnumDisplaySettingsW(device, i, &dm); ++i) {
			if (dm.dmBitsPerPel != 32 && dm.dmBitsPerPel != 16)
				continue;
			VideoMode mode;
			mode.width = static_cast<int>(dm.dmPelsWidth);
			mode.height = static_cast<int>(dm.dmPelsHeight);
			mode.refresh = dm.dmDisplayFrequency > 1 ? static_cast<int>(dm.dmDisplayFrequency) : 0;
			mode.format = dm.dmBitsPerPel == 32 ? 0x16 : 0x17;
			modes.push_back(mode);
		}
		return modes;
	}

	VideoMode CurrentDisplayMode()
	{
		VideoMode mode;
		MONITORINFOEXW monitor;
		DEVMODEW dm{};
		dm.dmSize = sizeof(dm);
		if (WindowMonitor(monitor) && EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &dm)) {
			mode.refresh = dm.dmDisplayFrequency > 1 ? static_cast<int>(dm.dmDisplayFrequency) : 0;
			mode.format = dm.dmBitsPerPel == 16 ? 0x17 : 0x16;
		}
		return mode;
	}

	LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
	{
		switch (message) {
		case WM_SETCURSOR:
			if (LOWORD(lparam) == HTCLIENT) {
				// The front end draws cursor.bmp itself; the setup screen (no art yet) has Windows'.
				SetCursor(g_app.frontend ? nullptr : LoadCursorW(nullptr, IDC_ARROW));
				return TRUE;
			}
			break;
		case WM_SYSCOMMAND:
			// Alt let go on its own would open the window menu and take the next keys; it's a
			// modifier here (alt+click shows an item). Alt+Space and Alt+F4 still work.
			if ((wparam & 0xfff0) == SC_KEYMENU && lparam == 0)
				return 0;
			break;
		case WM_SIZE:
			g_app.client_w = LOWORD(lparam);
			g_app.client_h = HIWORD(lparam);
			break;
		case WM_WINDOWPOSCHANGED:
			StoreWindowOffsets(); // and on to DefWindowProc, for WM_SIZE and WM_MOVE
			break;
		case WM_MOUSEMOVE:
			// /mousespeed: the cursor goes on as far again, inside the window (GetMouseInputData's
			// __Mouse, held to the screen). Where it lands comes as a move of its own from there.
			if (int speed = g_app.frontend ? g_app.frontend->CursorSpeed() : 1;
				speed > 1 && g_app.tracking_mouse && !g_app.grabbed && GetForegroundWindow() == window) {
				int x = static_cast<short>(LOWORD(lparam)), y = static_cast<short>(HIWORD(lparam));
				ClientToGame(x, y);
				int to_x = std::clamp(g_app.mouse_x + (x - g_app.mouse_x) * speed, 0, std::max(g_app.surface.width - 1, 0));
				int to_y = std::clamp(g_app.mouse_y + (y - g_app.mouse_y) * speed, 0, std::max(g_app.surface.height - 1, 0));
				if (to_x != x || to_y != y) {
					PlaceCursor(to_x, to_y);
					GameToClient(to_x, to_y);
					lparam = MAKELPARAM(to_x, to_y);
				}
			}
			if (!g_app.tracking_mouse) {
				TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
				g_app.tracking_mouse = TrackMouseEvent(&track) != FALSE;
			}
			if (g_app.frontend)
				g_app.frontend->SetCursorVisible(true);
			Send(MouseEvent(InputEvent::Type::MouseMove, lparam));
			return 0;
		case WM_MOUSELEAVE:
			g_app.tracking_mouse = false;
			if (g_app.frontend)
				g_app.frontend->SetCursorVisible(false);
			return 0;
		case WM_LBUTTONDOWN:
			SetCapture(window);
			Send(MouseEvent(InputEvent::Type::MouseDown, lparam));
			return 0;
		case WM_LBUTTONDBLCLK:
			SetCapture(window);
			Send(MouseEvent(InputEvent::Type::DoubleClick, lparam));
			return 0;
		case WM_LBUTTONUP:
			if (!(wparam & MK_RBUTTON))
				ReleaseCapture();
			Send(MouseEvent(InputEvent::Type::MouseUp, lparam));
			return 0;
		case WM_RBUTTONDOWN:
		case WM_RBUTTONDBLCLK:
			SetCapture(window);
			Send(MouseEvent(InputEvent::Type::RightDown, lparam));
			return 0;
		case WM_RBUTTONUP:
			if (!(wparam & MK_LBUTTON))
				ReleaseCapture();
			Send(MouseEvent(InputEvent::Type::RightUp, lparam));
			return 0;
		case WM_MOUSEWHEEL: {
			InputEvent event;
			event.type = InputEvent::Type::Wheel;
			event.wheel = GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA;
			event.x = g_app.mouse_x;
			event.y = g_app.mouse_y;
			Send(event);
			return 0;
		}
		case WM_CHAR: {
			InputEvent event;
			event.type = InputEvent::Type::Char;
			event.ch = static_cast<uint32_t>(wparam);
			event.repeat = (lparam & (1 << 30)) != 0;
			event.x = g_app.mouse_x;
			event.y = g_app.mouse_y;
			Send(event);
			return 0;
		}
		case WM_SYSCHAR:
			// Alt+letter's character: the keymap had the key, so no menu (and no beep) for it.
			if (wparam != ' ')
				return 0;
			break;
		case WM_SYSKEYDOWN:
		case WM_SYSKEYUP:
			// Alt alone comes as a system key: ours (the spell gems' tooltips, the keymap's Alt), and
			// it doesn't open the system menu. Alt+F4 and Alt+Space go on to Windows; the other Alt
			// keys and F10 are the keymap's.
			if (wparam == VK_MENU) {
				InputEvent event = KeyEvent(InputEvent::Key::Alt, lparam);
				if (message == WM_SYSKEYUP)
					event.type = InputEvent::Type::KeyUp;
				Send(event);
				return 0;
			}
			if (wparam == VK_F4 || wparam == VK_SPACE)
				break;
			// eqgame.dll's ProcessKeyDown detour: Alt+Enter (no Shift or Ctrl) in the game toggles eqw's
			// full screen mode, and the key goes no further.
			if (message == WM_SYSKEYDOWN && wparam == VK_RETURN && !(lparam & (1 << 30)) &&
			    !(GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_CONTROL) & 0x8000) && g_app.frontend &&
			    g_app.frontend->CurrentScreen() == FrontEnd::Screen::Zone) {
				g_app.stretch = !g_app.stretch;
				g_app.alt_enter = true;
				Log(std::string("full screen mode ") + (g_app.stretch ? "on" : "off"));
				PlaceWindow(g_app.surface.width, g_app.surface.height);
				return 0;
			}
			if ((message == WM_SYSKEYUP || message == WM_KEYUP) && wparam == VK_RETURN && g_app.alt_enter) {
				g_app.alt_enter = false;
				return 0;
			}
			[[fallthrough]];
		case WM_KEYDOWN:
		case WM_KEYUP: {
			InputEvent event = KeyEvent(TranslateKey(wparam), lparam);
			if (wparam == VK_NUMLOCK)
				event.scan = 0x45; // its scan code comes extended, but DirectInput's is 0x45
			else if (wparam == VK_PAUSE)
				event.scan = 0xc5;
			if (message == WM_KEYUP || message == WM_SYSKEYUP)
				event.type = InputEvent::Type::KeyUp;
			if (event.key != InputEvent::Key::None || event.scan != 0)
				Send(event);
			return 0;
		}
		case WM_KILLFOCUS: {
			InputEvent event;
			event.type = InputEvent::Type::FocusLost;
			event.x = g_app.mouse_x;
			event.y = g_app.mouse_y;
			Send(event);
			break;
		}
		case WM_PAINT: {
			PAINTSTRUCT paint;
			HDC dc = BeginPaint(window, &paint);
			if (!g_app.gpu)
				Present(dc); // with Direct3D the next frame repaints
			EndPaint(window, &paint);
			return 0;
		}
		case WM_ERASEBKGND:
			return 1;
		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		default:
			break;
		}
		return DefWindowProcW(window, message, wparam, lparam);
	}

	// The game resolution: the requested size, shrunk to fit the work area with the frame; the
	// monitor's own size stays (the window is then the monitor, without a frame).
	void PickResolution(int &width, int &height, DWORD style)
	{
		if (width == GetSystemMetrics(SM_CXSCREEN) && height == GetSystemMetrics(SM_CYSCREEN))
			return;
		RECT work{};
		SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
		RECT frame{0, 0, 0, 0};
		AdjustWindowRect(&frame, style, FALSE);
		int max_w = (work.right - work.left) - (frame.right - frame.left);
		int max_h = (work.bottom - work.top) - (frame.bottom - frame.top);
		width = std::max(static_cast<int>(FrontEnd::Width), std::min(width, max_w));
		height = std::max(static_cast<int>(FrontEnd::Height), std::min(height, max_h));
	}

	bool CreateSurface(Surface &surface, int width, int height)
	{
		BITMAPINFO info{};
		info.bmiHeader.biSize = sizeof(info.bmiHeader);
		info.bmiHeader.biWidth = width;
		info.bmiHeader.biHeight = -height; // top-down
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;

		HDC screen = GetDC(nullptr);
		surface.dc = CreateCompatibleDC(screen);
		ReleaseDC(nullptr, screen);
		void *bits = nullptr;
		surface.dib = CreateDIBSection(surface.dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
		if (!surface.dib || !bits)
			return false;
		surface.pixels = static_cast<uint32_t *>(bits);
		surface.width = width;
		surface.height = height;
		surface.old_bitmap = SelectObject(surface.dc, surface.dib);
		return true;
	}

	void DestroySurface(Surface &surface)
	{
		if (surface.dc) {
			SelectObject(surface.dc, surface.old_bitmap);
			DeleteDC(surface.dc);
		}
		if (surface.dib)
			DeleteObject(surface.dib);
		surface = {};
	}

	void Fatal(const std::wstring &text)
	{
		Log(Narrow(text));
		MessageBoxW(nullptr, text.c_str(), L"Gnomebrew", MB_OK | MB_ICONERROR);
	}
}

namespace
{
	// Windows' picker (IFileOpenDialog): a folder (FOS_PICKFOLDERS) or a file, starting where
	// `current` is (a file's folder); empty when cancelled.
	std::string PickPath(const std::string &current, bool folder, const wchar_t *title)
	{
		std::string result;
		HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
		IFileOpenDialog *dialog = nullptr;
		if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
			DWORD options = 0;
			dialog->GetOptions(&options);
			options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
			if (folder)
				options |= FOS_PICKFOLDERS;
			else
				options |= FOS_FILEMUSTEXIST;
			dialog->SetOptions(options);
			dialog->SetTitle(title);
			std::wstring start_at = Widen(current);
			if (!folder) {
				size_t slash = start_at.find_last_of(L"\\/");
				start_at = slash == std::wstring::npos ? std::wstring() : start_at.substr(0, slash);
			}
			if (!start_at.empty()) {
				IShellItem *start = nullptr;
				if (SUCCEEDED(SHCreateItemFromParsingName(start_at.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
					dialog->SetFolder(start);
					start->Release();
				}
			}
			if (SUCCEEDED(dialog->Show(g_app.window))) {
				IShellItem *item = nullptr;
				if (SUCCEEDED(dialog->GetResult(&item))) {
					PWSTR path = nullptr;
					if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
						result = Narrow(path);
						CoTaskMemFree(path);
					}
					item->Release();
				}
			}
			dialog->Release();
		}
		if (SUCCEEDED(com))
			CoUninitialize();
		return result;
	}

	// The setup panel's Browse.
	std::string PickFolder(const std::string &current)
	{
		return PickPath(current, true, L"The TAKP install folder (the one with eqgame.exe and eqfeart1.pak)");
	}

	// The window with only the setup panel, until a folder that holds the TAKP client is picked
	// (true, `chosen` set) or the window's closed (false).
	bool RunSetupScreen(const SetupPanel::Hooks &hooks, const std::string &eq_dir, bool fixed, const std::string &login,
		TextRenderer &text, Canvas &canvas, D3d11Device *gpu, std::string &chosen)
	{
		SetupPanel panel;
		panel.Configure(hooks, eq_dir, fixed, login);
		bool done = false;
		panel.on_eq_dir = [&](const std::string &dir) {
			chosen = dir;
			done = true;
		};
		g_app.setup = &panel;
		MSG message{};
		bool open = true;
		while (open && !done) {
			while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
				if (message.message == WM_QUIT) {
					open = false;
					break;
				}
				TranslateMessage(&message);
				DispatchMessageW(&message);
			}
			if (!open || done)
				break;
			uint64_t now = NowMs();
			if (gpu)
				gpu->BeginFrame();
			canvas.Fill({0, 0, canvas.Width(), canvas.Height()}, 0x000000);
			panel.Layout(canvas.Width(), canvas.Height(), nullptr, text);
			panel.Draw(canvas, text, now);
			if (gpu)
				gpu->Present({});
			else {
				HDC dc = GetDC(g_app.window);
				Present(dc);
				ReleaseDC(g_app.window, dc);
			}
			MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT);
		}
		g_app.setup = nullptr;
		return done;
	}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show)
{
	SetProcessDPIAware(); // the window is sized in real pixels; don't let Windows blur-scale it

	std::wstring exe_dir = ExeDirectory();
	std::wstring ini = exe_dir + L"\\Gnomebrew.ini";
	g_app.ini = ini;
	g_app.log = _wfopen((exe_dir + L"\\Gnomebrew.log").c_str(), L"w");
	InstallCrashHandler(exe_dir + L"\\crashes", Log);

	// Settings: ini first, then command line.
	std::string settings_error;
	if (!WriteDefaultSettings(Narrow(ini), settings_error))
		Log("settings: " + settings_error);
	std::wstring eq_dir = IniString(ini, L"Paths", L"EQDir");
	std::wstring login = IniString(ini, L"Login", L"Server");
	std::wstring user = IniString(ini, L"Login", L"User");
	int width = GetPrivateProfileIntW(L"Display", L"Width", 1920, ini.c_str());
	int height = GetPrivateProfileIntW(L"Display", L"Height", 1080, ini.c_str());
	std::wstring renderer = IniString(ini, L"Display", L"Renderer");
	bool vsync = GetPrivateProfileIntW(L"Display", L"VSync", 1, ini.c_str()) != 0;
	int anisotropy = GetPrivateProfileIntW(L"Display", L"Anisotropy", 16, ini.c_str());
	int anti_aliasing = GetPrivateProfileIntW(L"Display", L"AntiAliasing", 4, ini.c_str());
	g_app.stretch = GetPrivateProfileIntW(L"Display", L"FullScreenMode", 0, ini.c_str()) != 0;
	int last_character = GetPrivateProfileIntW(L"Defaults", L"LastCharSel", 0, ini.c_str());
	bool record_packets = GetPrivateProfileIntW(L"Debug", L"RecordPackets", 0, ini.c_str()) != 0;
	std::wstring replay;
	bool sound_on = GetPrivateProfileIntW(L"Sound", L"Sound", 1, ini.c_str()) != 0;
	int music_volume = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Sound", L"MusicVolume", 10, ini.c_str())), 0, 20);
	int sound_volume = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Sound", L"SoundVolume", 10, ini.c_str())), 0, 20);
	std::wstring music_synth = IniString(ini, L"Sound", L"Music");
	std::wstring soundfont = IniString(ini, L"Sound", L"SoundFont");

	int argc = 0;
	bool eq_dir_fixed = false; // --eqdir: the setup panel shows it, but doesn't change it
	wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	for (int i = 1; argv && i + 1 < argc; ++i) {
		std::wstring arg = argv[i];
		if (arg == L"--eqdir") {
			eq_dir = argv[++i];
			eq_dir_fixed = true;
		}
		else if (arg == L"--login")
			login = argv[++i];
		else if (arg == L"--size")
			swscanf(argv[++i], L"%dx%d", &width, &height);
		else if (arg == L"--renderer")
			renderer = argv[++i];
		else if (arg == L"--replay")
			replay = argv[++i];
	}
	if (argv)
		LocalFree(argv);

	// No EQDir: the setup panel asks for it (no guessing at the current folder or the exe's).

	if (width <= 0 || height <= 0) {
		width = 1920;
		height = 1080;
	}

	FrontEndConfig config;
	config.username = Narrow(user);
	config.last_character = last_character;
	{
		// ShowNamesLevel, the models, /log and the rest the front end keeps ([Defaults]).
		IniFile settings;
		settings.Load(Narrow(ini));
		FrontEnd::ReadConfigSettings(settings, config);
	}
	if (record_packets)
		config.record_dir = Narrow(exe_dir) + "\\replays";
	config.default_ui = DefaultUiLayout();
	config.ui_dir = Narrow(exe_dir); // eqlog_*.txt and the rest, as eqgame keeps them in its folder; character-ini in it
	config.settings_ini = Narrow(ini);
	if (!login.empty()) {
		std::string value = Narrow(login);
		size_t colon = value.rfind(':');
		config.login_host = value.substr(0, colon);
		if (colon != std::string::npos)
			config.login_port = static_cast<uint16_t>(atoi(value.c_str() + colon + 1));
	}
	Log("EQDir: " + Narrow(eq_dir) + ", login server " + config.login_host + ":" + std::to_string(config.login_port));

	GameData ui;
	DWORD style = WindowedStyle & ~WS_VISIBLE;
	PickResolution(width, height, style);
	Log("resolution " + std::to_string(width) + "x" + std::to_string(height) + ", 640x480 screens at native size");
	if (!CreateSurface(g_app.surface, width, height)) {
		Fatal(L"Couldn't create the drawing surface.");
		return 1;
	}

	WNDCLASSW window_class{};
	window_class.style = CS_DBLCLKS;
	window_class.lpfnWndProc = WindowProc;
	window_class.hInstance = instance;
	window_class.hCursor = nullptr;
	window_class.lpszClassName = L"MyClientFrontEnd";
	RegisterClassW(&window_class);

	RECT rect{0, 0, width, height};
	AdjustWindowRect(&rect, style, FALSE);
	g_app.window = CreateWindowExW(0, window_class.lpszClassName, L"EverQuest (Gnomebrew)", style, CW_USEDEFAULT,
		CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, instance, nullptr);
	if (!g_app.window) {
		Fatal(L"Couldn't create the window.");
		return 1;
	}

	std::unique_ptr<D3d11Device> gpu;
	if (renderer != L"software") {
		gpu = std::make_unique<D3d11Device>();
		std::string gpu_error;
		gpu->SetAnisotropy(anisotropy);
		gpu->SetAntiAliasing(anti_aliasing);
		if (gpu->Create(g_app.window, width, height, vsync, gpu_error)) {
			Log("Direct3D 11 on " + gpu->AdapterName() +
				(vsync ? ", vsync" : gpu->Tearing() ? ", no vsync" : ", no vsync (but tearing unsupported: refresh rate)"));
			Log("anisotropic filtering " + (anisotropy > 1 ? std::to_string(anisotropy) + "x" : std::string("off")) +
				", anti-aliasing " + (gpu->AntiAliasing() > 1 ? std::to_string(gpu->AntiAliasing()) + "x" : std::string("off")) +
				(anti_aliasing > 1 && gpu->AntiAliasing() != anti_aliasing ? " (" + std::to_string(anti_aliasing) + "x asked for)" : "") +
				(gpu->AntiAliasingError().empty() ? "" : "; anti-aliasing unavailable: " + gpu->AntiAliasingError()));
			gpu->SetCanvas(g_app.surface.pixels, g_app.surface.width, g_app.surface.height, g_app.surface.width);
			D3d11Device *device = gpu.get();
			ui.make_renderer = [device] { return device->MakeRenderer(); };
			ui.vsync = vsync;
			ui.set_quality = [device](int filtering, int samples) {
				device->SetAnisotropy(filtering);
				device->SetAntiAliasing(samples);
			};
			ui.set_vsync = [device](bool on) { device->SetVSync(on); };
			g_app.gpu = device;
			render::SetGpuTextures(true); // textures that came as DXT stay so, for the GPU
		}
		else {
			Log("Direct3D 11 unavailable (" + gpu_error + "); using the software renderer");
			gpu.reset();
		}
	}
	else
		Log("software renderer (Renderer=software)");

	FontTextRenderer text;
	{
		std::string regular, bold, font_error;
		if (!FontTextRenderer::FindArial(regular, bold)) {
			Fatal(L"Couldn't find Arial (arial.ttf) in the Windows Fonts folder.");
			return 1;
		}
		if (!text.Open(regular, bold, font_error)) {
			Fatal(Widen(font_error));
			return 1;
		}
		Log("text: " + regular + (bold.empty() ? std::string() : ", " + bold));
	}
	PlaceWindow(width, height);
	ShowWindow(g_app.window, show);

	Canvas canvas(g_app.surface.pixels, g_app.surface.width, g_app.surface.height, g_app.surface.width);
	if (gpu)
		canvas.Track(gpu->CanvasDrawn());
	// The TAKP folder: everything from here on is loaded from it, so until it's set (and holds the
	// client) the window shows only the setup panel.
	SetupPanel::Hooks setup_hooks;
	setup_hooks.pick_folder = PickFolder;
	setup_hooks.save_eq_dir = [&ini](const std::string &dir) {
		WritePrivateProfileStringW(L"Paths", L"EQDir", Widen(dir).c_str(), ini.c_str());
	};
	setup_hooks.save_login_server = [&ini](const std::string &value) {
		WritePrivateProfileStringW(L"Login", L"Server", Widen(value).c_str(), ini.c_str());
	};
	ui.setup = setup_hooks;
	ui.pick_folder = [](const std::string &current) { return PickPath(current, true, L"Pick a folder"); };
	ui.pick_file = [](const std::string &current) { return PickPath(current, false, L"Pick a file"); };
	ui.eq_dir_fixed = eq_dir_fixed;
	ui.restart = [] { g_app.restart = true; };
	ui.fatal = [](const std::string &title, const std::string &what) {
		MessageBoxW(g_app.window, Widen(what).c_str(), Widen(title).c_str(), MB_OK | MB_ICONERROR);
	};
	if (!SetupPanel::CheckEqDir(Narrow(eq_dir)).empty()) {
		Log("EQDir not set (or not the TAKP client): the setup panel first");
		std::string chosen;
		if (!RunSetupScreen(setup_hooks, Narrow(eq_dir), eq_dir_fixed, Narrow(login), text, canvas, gpu.get(), chosen)) {
			Log("exit: closed at the setup panel");
			DestroySurface(g_app.surface);
			if (g_app.log)
				fclose(g_app.log);
			return 0;
		}
		eq_dir = Widen(chosen);
		login = IniString(ini, L"Login", L"Server"); // the panel may have set it too
		if (!login.empty()) {
			std::string value = Narrow(login);
			size_t colon = value.rfind(':');
			config.login_host = value.substr(0, colon);
			if (colon != std::string::npos)
				config.login_port = static_cast<uint16_t>(atoi(value.c_str() + colon + 1));
		}
		Log("EQDir: " + Narrow(eq_dir));
	}

	FrontEndArt art;
	std::string error;
	if (!art.Open(Narrow(eq_dir), error)) {
		Fatal(Widen(error) + L"\n\nSet EQDir in " + ini + L" or pass --eqdir.");
		return 1;
	}
	EqText strings;
	if (!strings.Load(Narrow(eq_dir) + "/eqtext.txt")) {
		Fatal(L"Couldn't read eqtext.txt in " + eq_dir);
		return 1;
	}

	// Character select is built from the SIDL UI files, like eqgame: CDisplay::InitNewUI's skin,
	// [Defaults] UISkin (Default unless it says; in Gnomebrew.ini, where eqgame has eqclient.ini),
	// written back.
	wchar_t skin_name[512];
	GetPrivateProfileStringW(L"Defaults", L"UISkin", L"Default", skin_name, 512, ini.c_str());
	WritePrivateProfileStringW(L"Defaults", L"UISkin", skin_name, ini.c_str());
	SidlSkin skin;
	ui.eq_dir = Narrow(eq_dir);
	std::string sidl_error;
	if (LoadSidlSkin(Narrow(eq_dir), Narrow(skin_name), skin, ui.skin_message, sidl_error)) {
		ui.definitions = skin.definitions.get();
		ui.textures = skin.textures.get();
		ui.skin = skin.name;
		if (skin.fell_back)
			Log("SIDL: skin " + skin.name + ": " + sidl_error + "; the default skin instead");
	}
	else {
		ui.error = sidl_error;
		Log("SIDL: " + sidl_error);
	}
	if (skin.definitions)
		for (const auto &warning : skin.definitions->Warnings())
			Log("SIDL: " + warning);
	EqStr eqstr;
	if (eqstr.Load(Narrow(eq_dir) + "/eqstr_en.txt"))
		ui.eqstr = &eqstr;
	else
		Log("eqstr_en.txt not found; server messages will show string ids");
	SpellFile spells;
	if (spells.Load(Narrow(eq_dir) + "/spells_en.txt"))
		ui.spells = &spells;
	else
		Log("spells_en.txt not found; the item display won't name spells");

	// The sound: the mix, its synth for the XMI music, and waveOut. Both outlive the front end.
	audio::Mixer mixer;
	WaveOutDevice sound_device;
	if (sound_on) {
		std::shared_ptr<audio::MidiSynth> synth;
		std::string synth_error;
		if (music_synth != L"sf2") {
			synth = MakeWindowsMidiSynth(synth_error);
			if (synth)
				Log("music: Windows MIDI (the MIDI mapper)");
			else
				Log("music: " + synth_error + "; trying the SoundFont");
		}
		if (!synth) {
			std::string base = Narrow(eq_dir) + "\\";
			std::string font = Narrow(soundfont);
			std::vector<std::string> fonts;
			if (!font.empty())
				fonts.push_back(font.find(':') != std::string::npos || font[0] == '\\' ? font : base + font);
			fonts.push_back(base + "synthusr.sf2");
			for (const auto &path : fonts) {
				if ((synth = audio::MakeSoundFontSynth(path, audio::Mixer::Rate, synth_error))) {
					Log("music: SoundFont " + path);
					break;
				}
			}
			if (!synth)
				Log("music: " + synth_error + "; no XMI music");
		}
		mixer.SetSynth(synth);
		std::string device_error;
		if (sound_device.Start(mixer, device_error)) {
			ui.mixer = &mixer;
			ui.sound.music_volume = music_volume / 20.0f;
			ui.sound.sound_volume = sound_volume / 20.0f;
			Log("sound: waveOut " + std::to_string(audio::Mixer::Rate) + " Hz, music " + std::to_string(music_volume) +
				"/20, sounds " + std::to_string(sound_volume) + "/20");
		}
		else
			Log("sound: " + device_error);
	}
	else
		Log("sound off (Sound=0)");

	ui.video_modes = DisplayModes;
	ui.video_mode = CurrentDisplayMode;

#ifdef GNOMEBREW_SINGLE_PLAYER
	// SINGLE PLAYER's launcher: singleplayer.ini next to the exe if there's one, else the built-in
	// pins; its folders and account from [SinglePlayer].
	std::unique_ptr<sp::Launcher> launcher;
	{
		sp::Pins pins;
		std::string source, pins_error;
		if (sp::LoadPins(Narrow(exe_dir + L"\\singleplayer.ini"), pins, source, pins_error)) {
			sp::Settings settings;
			// singleplayer-data next to the exe, unless [SinglePlayer] Folder says (relative: to the exe).
			std::wstring folder = IniString(ini, L"SinglePlayer", L"Folder");
			if (folder.empty())
				folder = L"singleplayer-data";
			if (!(folder.size() > 1 && (folder[1] == L':' || (folder[0] == L'\\' && folder[1] == L'\\'))))
				folder = exe_dir + L"\\" + folder;
			settings.root = Narrow(folder);
			settings.release = Narrow(IniString(ini, L"SinglePlayer", L"Release"));
			settings.bundle_file = Narrow(IniString(ini, L"SinglePlayer", L"BundleFile"));
			settings.bundle_dir = Narrow(IniString(ini, L"SinglePlayer", L"BundleDir"));
			settings.account = Narrow(IniString(ini, L"SinglePlayer", L"Account"));
			settings.password = Narrow(IniString(ini, L"SinglePlayer", L"Password"));
			settings.db_password = Narrow(IniString(ini, L"SinglePlayer", L"DbPassword"));
			settings.gm = IniString(ini, L"SinglePlayer", L"GM") == L"1";
			settings.keep_items = IniString(ini, L"SinglePlayer", L"KeepItemsOnDeath") != L"0";
			launcher = std::make_unique<sp::Launcher>(pins, settings);
			launcher->log = Log;
			launcher->save_settings = [ini](const sp::Settings &saved) {
				WritePrivateProfileStringW(L"SinglePlayer", L"Release", Widen(saved.release).c_str(), ini.c_str());
				WritePrivateProfileStringW(L"SinglePlayer", L"Account", Widen(saved.account).c_str(), ini.c_str());
				WritePrivateProfileStringW(L"SinglePlayer", L"Password", Widen(saved.password).c_str(), ini.c_str());
				WritePrivateProfileStringW(L"SinglePlayer", L"DbPassword", Widen(saved.db_password).c_str(), ini.c_str());
			};
			ui.single_player = sp::MakeHooks(*launcher);
			Log("single player: releases from " + pins.ReleasesUrl() + " (" + source + "), release " +
				(settings.release.empty() ? std::string("not picked yet") : settings.release) + ", folder " + launcher->Root());
		}
		else
			Log("single player: " + pins_error);
	}
#endif

	// The bots, behind SINGLE PLAYER's login (/bot); idle until the first one's brought in.
	auto bots = std::make_unique<BotRunner>(&spells, Log);
	bots->SetStringTable(ui.eqstr);
	if (ui.spells)
		ui.bots = bots->Hooks();

	FrontEnd frontend(art, strings, text, config, ui);
	frontend.log = Log;
	frontend.SetGameResolution(width, height);
	g_app.frontend = &frontend;
	if (!replay.empty()) {
		std::string replay_error;
		if (!frontend.StartReplay(Narrow(replay), replay_error)) {
			Fatal(Widen(replay_error));
			return 1;
		}
	}
	// A video mode the front end asked for, between frames (eqw's 0x4644): the surface, the swap
	// chain and the window that size, then the front end told what it got.
	auto change_mode = [&](VideoMode mode) {
		Surface surface;
		std::string mode_error;
		bool made = CreateSurface(surface, mode.width, mode.height);
		if (made && gpu && !gpu->Resize(mode.width, mode.height, mode_error)) {
			Log("video mode " + std::to_string(mode.width) + "x" + std::to_string(mode.height) + ": " + mode_error);
			DestroySurface(surface);
			made = false;
		}
		if (made) {
			DestroySurface(g_app.surface);
			g_app.surface = surface;
			Log("video mode " + std::to_string(mode.width) + "x" + std::to_string(mode.height) + " " +
				std::to_string(mode.BitsPerPixel()) + " bit " + std::to_string(mode.refresh) + " Hz");
		}
		else {
			mode.width = g_app.surface.width;
			mode.height = g_app.surface.height;
		}
		if (gpu)
			gpu->SetCanvas(g_app.surface.pixels, g_app.surface.width, g_app.surface.height, g_app.surface.width);
		canvas = Canvas(g_app.surface.pixels, g_app.surface.width, g_app.surface.height, g_app.surface.width);
		if (gpu)
			canvas.Track(gpu->CanvasDrawn());
		PlaceWindow(g_app.surface.width, g_app.surface.height);
		frontend.VideoModeChanged(mode);
	};
	MSG message{};
	bool running = true;
	bool gpu_lost_logged = false;
	while (running) {
		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
			if (message.message == WM_QUIT) {
				running = false;
				break;
			}
			TranslateMessage(&message);
			DispatchMessageW(&message);
		}
		if (!running)
			break;
		if (frontend.QuitRequested() || g_app.restart) {
			DestroyWindow(g_app.window); // WM_DESTROY posts WM_QUIT, which ends the loop
			g_app.window = nullptr;
			running = false;
			continue;
		}

		uint64_t now = NowMs();
		if (gpu)
			gpu->BeginFrame();
		auto update_start = std::chrono::steady_clock::now();
		frontend.Update(now);
		frontend.SetUpdateMs(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - update_start).count());
		frontend.Render(canvas, now);
		auto present_start = std::chrono::steady_clock::now();
		auto present_ms = [&] {
			return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - present_start).count();
		};
		if (gpu) {
			// Present waits for the vertical blank with vsync; without it, frames run flat out.
			std::function<void(const uint32_t *, int, int, int)> capture;
			if (frontend.TakeScreenshotRequest())
				capture = [&](const uint32_t *pixels, int w, int h, int stride) { frontend.SaveScreenshot(pixels, w, h, stride); };
			if (!gpu->Present(capture) && !gpu_lost_logged) {
				Log("Direct3D device lost");
				gpu_lost_logged = true;
			}
			frontend.SetPresentMs(present_ms(), gpu->UploadMs());
			if (VideoMode mode; frontend.TakeVideoModeRequest(mode))
				change_mode(mode);
			continue;
		}
		if (frontend.TakeScreenshotRequest())
			frontend.SaveScreenshot(g_app.surface.pixels, g_app.surface.width, g_app.surface.height, g_app.surface.width);
		HDC dc = GetDC(g_app.window);
		Present(dc);
		ReleaseDC(g_app.window, dc);
		frontend.SetPresentMs(present_ms());
		if (VideoMode mode; frontend.TakeVideoModeRequest(mode))
			change_mode(mode);

		// About 60 frames a second; input wakes the loop early.
		uint64_t spent = NowMs() - now;
		MsgWaitForMultipleObjects(0, nullptr, FALSE, spent < 16 ? static_cast<DWORD>(16 - spent) : 0, QS_ALLINPUT);
	}

	for (const auto &name : art.Missing())
		Log("missing art: " + name);
	if (const SidlTextures *textures = frontend.UiTextures())
		for (const auto &name : textures->Missing())
			Log("missing UI texture: " + name);
	WritePrivateProfileStringW(L"Login", L"User", Widen(frontend.Username()).c_str(), ini.c_str());
	WritePrivateProfileStringW(L"Defaults", L"LastCharSel", std::to_wstring(frontend.LastCharacter()).c_str(), ini.c_str());
	WritePrivateProfileStringW(L"Defaults", L"ShowNamesLevel", std::to_wstring(frontend.ShowNames()).c_str(), ini.c_str());
	WritePrivateProfileStringW(L"Defaults", L"CharSelectEmotes", frontend.CharSelectEmotes() ? L"1" : L"0", ini.c_str());
	WritePrivateProfileStringW(L"Defaults", L"AttackOnAssist", frontend.AttackOnAssist() ? L"1" : L"0", ini.c_str());
	WritePrivateProfileStringW(L"Defaults", L"CombatMusic", frontend.CombatMusic() ? L"1" : L"0", ini.c_str());
	WritePrivateProfileStringW(L"Defaults", L"LootNoDrop", std::to_wstring(frontend.LootNoDrop()).c_str(), ini.c_str());
	WritePrivateProfileStringW(L"Defaults", L"FastDrop", std::to_wstring(frontend.FastDrop()).c_str(), ini.c_str());
	if (gpu)
		WritePrivateProfileStringW(L"Display", L"VSync", gpu->VSync() ? L"1" : L"0", ini.c_str()); // the debug menu's toggle

	// The sound goes first, step by step in the log: the waveOut and MIDI timer threads, then the
	// MIDI synth (midiOutReset and midiOutClose). The front end's sound only talks to the mixer.
	Log("exit: stopping the sound device");
	sound_device.Stop();
	Log("exit: closing the MIDI synth");
	mixer.SetSynth(nullptr);
	Log("exit: sound closed");

	Log("exit: stopping the bots");
	bots.reset(); // the front end has had its last frame
#ifdef GNOMEBREW_SINGLE_PLAYER
	if (launcher) {
		Log("exit: stopping the single player server");
		launcher->Stop();
	}
#endif

	g_app.frontend = nullptr;
	g_app.gpu = nullptr;
	DestroySurface(g_app.surface);
	if (g_app.restart) {
		// A new TAKP folder (saved): the same exe, with the same arguments, loads it.
		wchar_t exe[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, exe, MAX_PATH);
		std::wstring command = GetCommandLineW();
		STARTUPINFOW startup{};
		startup.cb = sizeof(startup);
		PROCESS_INFORMATION info{};
		if (CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &info)) {
			CloseHandle(info.hThread);
			CloseHandle(info.hProcess);
			Log("exit: started again for the new TAKP folder");
		}
		else
			Log("exit: couldn't start again");
	}
	Log("exit: done");
	if (g_app.log)
		fclose(g_app.log);
	return 0;
}
