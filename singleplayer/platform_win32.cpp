// The launcher's OS layer on Windows.
//
// The server programs are console programs. Each starts with a console of its own that has no
// window (CREATE_NO_WINDOW), so nothing pops up, and the zones eqlaunch starts share eqlaunch's.
// That console is how they're stopped nicely: attach to it, send Ctrl+C (the servers' SIGINT
// handlers shut down cleanly), detach. Every one of them goes in a job object that kills whatever's
// left when Gnomebrew closes, crash or not, so no server is ever left running behind it.

#include "platform.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <chrono>
#include <filesystem>
#include <mutex>
#include <thread>

namespace
{
	std::wstring Wide(const std::string &utf8)
	{
		if (utf8.empty())
			return {};
		int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
		std::wstring out(static_cast<size_t>(n), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
		return out;
	}

	std::string Utf8(const std::wstring &wide)
	{
		if (wide.empty())
			return {};
		int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
		std::string out(static_cast<size_t>(n), '\0');
		WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
		return out;
	}

	std::string LastError(const std::string &what)
	{
		DWORD code = GetLastError();
		wchar_t *text = nullptr;
		FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
			reinterpret_cast<wchar_t *>(&text), 0, nullptr);
		std::string message = text ? Utf8(text) : "";
		if (text)
			LocalFree(text);
		while (!message.empty() && (message.back() == '\n' || message.back() == '\r' || message.back() == '.'))
			message.pop_back();
		return what + ": " + (message.empty() ? "error " + std::to_string(code) : message);
	}

	// One job for every server program: closed (by Windows, as Gnomebrew exits) it kills them all.
	HANDLE Job()
	{
		static HANDLE job = [] {
			HANDLE handle = CreateJobObjectW(nullptr, nullptr);
			if (handle) {
				JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
				limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
				SetInformationJobObject(handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
			}
			return handle;
		}();
		return job;
	}

	// Attaching to a console is for the whole process, so one Ctrl+C at a time.
	std::mutex g_console_mutex;

	// Our own handler for the Ctrl+C we send: attached to a server's console for a moment, we get
	// it too. (A handler, not SetConsoleCtrlHandler(nullptr, TRUE), which the programs we start
	// afterwards would inherit, ignoring Ctrl+C for good.)
	BOOL WINAPI IgnoreCtrlC(DWORD type)
	{
		return type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT;
	}

	// CommandLineToArgvW's rules, backwards.
	std::wstring Quote(const std::wstring &arg)
	{
		if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos)
			return arg;
		std::wstring out = L"\"";
		size_t slashes = 0;
		for (wchar_t c : arg) {
			if (c == L'\\') {
				++slashes;
				continue;
			}
			if (c == L'"')
				out.append(slashes * 2 + 1, L'\\');
			else
				out.append(slashes, L'\\');
			slashes = 0;
			out += c;
		}
		out.append(slashes * 2, L'\\');
		out += L'"';
		return out;
	}

	class WinProcess : public sp::Process
	{
	public:
		WinProcess(HANDLE process, DWORD pid) : m_process(process), m_pid(pid) {}
		~WinProcess() override
		{
			if (m_process)
				CloseHandle(m_process);
		}
		bool Running() override
		{
			return WaitForSingleObject(m_process, 0) == WAIT_TIMEOUT;
		}
		int ExitCode() override
		{
			DWORD code = 0;
			GetExitCodeProcess(m_process, &code);
			return static_cast<int>(code);
		}
		bool Wait(int timeout_ms) override
		{
			return WaitForSingleObject(m_process, static_cast<DWORD>(timeout_ms)) == WAIT_OBJECT_0;
		}
		void Interrupt() override
		{
			if (!Running())
				return;
			std::lock_guard<std::mutex> lock(g_console_mutex);
			static bool handler = SetConsoleCtrlHandler(IgnoreCtrlC, TRUE) != FALSE;
			(void)handler;
			FreeConsole(); // a GUI program has none, but just in case
			if (AttachConsole(m_pid)) {
				GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
				FreeConsole();
			}
		}
		void Kill() override
		{
			if (Running())
				TerminateProcess(m_process, 1);
		}

	private:
		HANDLE m_process;
		DWORD m_pid;
	};

	// The environment block, PATH with `dirs` first.
	std::wstring Environment(const std::vector<std::string> &dirs)
	{
		std::wstring block;
		std::wstring path_value;
		wchar_t *env = GetEnvironmentStringsW();
		for (const wchar_t *e = env; e && *e; e += wcslen(e) + 1) {
			std::wstring entry = e;
			if (_wcsnicmp(entry.c_str(), L"PATH=", 5) == 0) {
				path_value = entry.substr(5);
				continue;
			}
			block += entry;
			block += L'\0';
		}
		if (env)
			FreeEnvironmentStringsW(env);
		std::wstring path = L"PATH=";
		for (const auto &dir : dirs)
			path += Wide(dir) + L";";
		path += path_value;
		block += path;
		block += L'\0';
		block += L'\0';
		return block;
	}

	struct WinsockInit
	{
		WinsockInit()
		{
			WSADATA data;
			WSAStartup(MAKEWORD(2, 2), &data);
		}
	};
}

std::unique_ptr<sp::Process> sp::Spawn(const ProcessSpec &spec, std::string &error)
{
	SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
	HANDLE out = INVALID_HANDLE_VALUE, in = INVALID_HANDLE_VALUE;
	if (!spec.log.empty()) {
		out = CreateFileW(Wide(spec.log).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			&inherit, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (out == INVALID_HANDLE_VALUE) {
			error = LastError("can't open " + spec.log);
			return nullptr;
		}
	}
	else
		out = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
	in = CreateFileW(spec.stdin_file.empty() ? L"NUL" : Wide(spec.stdin_file).c_str(), GENERIC_READ, FILE_SHARE_READ, &inherit,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (in == INVALID_HANDLE_VALUE) {
		error = LastError("can't open " + spec.stdin_file);
		CloseHandle(out);
		return nullptr;
	}

	std::wstring command = Quote(Wide(spec.exe));
	for (const auto &arg : spec.args)
		command += L" " + Quote(Wide(arg));
	std::wstring environment = Environment(spec.path_dirs);
	std::wstring cwd = Wide(spec.cwd);

	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	startup.dwFlags = STARTF_USESTDHANDLES;
	startup.hStdInput = in;
	startup.hStdOutput = out;
	startup.hStdError = out;
	PROCESS_INFORMATION info{};
	BOOL made = CreateProcessW(Wide(spec.exe).c_str(), command.data(), nullptr, nullptr, TRUE,
		CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED, environment.data(), cwd.empty() ? nullptr : cwd.c_str(),
		&startup, &info);
	if (!made)
		error = LastError("can't start " + spec.exe);
	CloseHandle(in);
	CloseHandle(out);
	if (!made)
		return nullptr;
	if (HANDLE job = Job())
		AssignProcessToJobObject(job, info.hProcess);
	ResumeThread(info.hThread);
	CloseHandle(info.hThread);
	return std::make_unique<WinProcess>(info.hProcess, info.dwProcessId);
}

int sp::Run(const ProcessSpec &spec, int timeout_ms, std::string &error)
{
	auto process = Spawn(spec, error);
	if (!process)
		return -1;
	if (!process->Wait(timeout_ms)) {
		process->Kill();
		process->Wait(2000);
		error = spec.exe + " took too long";
		return -1;
	}
	return process->ExitCode();
}

namespace
{
	// An https GET: what comes back goes to `sink` a piece at a time (false stops it), with
	// progress(done, total; total 0 when not said). GitHub's release downloads redirect (https to
	// https), which WinHTTP follows by itself; its API wants a User-Agent, which this is.
	// `resume` (may be null): the bytes there already; asks for the rest, and sets it to 0 (before any
	// sink) when the server sends the whole file anyway. 416, no such range, leaves `bad_range` true.
	bool Fetch(const std::string &url, const std::function<bool(const char *, size_t)> &sink,
		const std::function<bool(uint64_t, uint64_t)> &progress, std::string &error, uint64_t *resume = nullptr,
		bool *bad_range = nullptr)
	{
		std::wstring wide_url = Wide(url);
		URL_COMPONENTS parts{};
		parts.dwStructSize = sizeof(parts);
		wchar_t host[256] = {}, url_path[2048] = {};
		parts.lpszHostName = host;
		parts.dwHostNameLength = 256;
		parts.lpszUrlPath = url_path;
		parts.dwUrlPathLength = 2048;
		wchar_t extra[2048] = {};
		parts.lpszExtraInfo = extra; // the ?query
		parts.dwExtraInfoLength = 2048;
		if (!WinHttpCrackUrl(wide_url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
			error = "not an https address: " + url;
			return false;
		}
		std::wstring object = std::wstring(url_path) + extra;

		HINTERNET session = WinHttpOpen(L"Gnomebrew", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!session) // older Windows 10 without the automatic proxy type
			session = WinHttpOpen(L"Gnomebrew", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		HINTERNET connection = session ? WinHttpConnect(session, host, parts.nPort, 0) : nullptr;
		HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
		                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
		                               : nullptr;
		auto close = [&] {
			if (request)
				WinHttpCloseHandle(request);
			if (connection)
				WinHttpCloseHandle(connection);
			if (session)
				WinHttpCloseHandle(session);
		};
		std::wstring headers = L"Accept: application/vnd.github+json, */*\r\n";
		if (resume && *resume)
			headers += L"Range: bytes=" + std::to_wstring(*resume) + L"-\r\n";
		if (!request || !WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
		    !WinHttpReceiveResponse(request, nullptr)) {
			error = LastError(url);
			close();
			return false;
		}
		DWORD status = 0, size = sizeof(status);
		WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status,
			&size, WINHTTP_NO_HEADER_INDEX);
		const bool partial = status == 206 && resume && *resume;
		if (status != 200 && !partial) {
			if (bad_range)
				*bad_range = status == 416;
			error = url + ": the server said " + std::to_string(status) + (status == 403 ? " (GitHub's limit on requests? try in an hour)" : "");
			close();
			return false;
		}
		uint64_t total = 0;
		wchar_t length[32] = {};
		size = sizeof(length);
		if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length, &size, WINHTTP_NO_HEADER_INDEX))
			total = _wcstoui64(length, nullptr, 10);
		if (resume && !partial)
			*resume = 0;
		const uint64_t before = resume ? *resume : 0;
		if (total)
			total += before; // the length is only the rest's

		std::vector<char> buffer(1 << 20);
		uint64_t done = before;
		bool ok = true;
		for (;;) {
			DWORD got = 0;
			if (!WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &got)) {
				error = LastError(url);
				ok = false;
				break;
			}
			if (got == 0)
				break;
			if (!sink(buffer.data(), got)) {
				ok = false;
				break;
			}
			done += got;
			if (progress && !progress(done, total)) {
				error = "cancelled";
				ok = false;
				break;
			}
		}
		close();
		if (ok && total && done != total) {
			error = url + " ended early (" + std::to_string(done) + " of " + std::to_string(total) + " bytes)";
			ok = false;
		}
		return ok;
	}
}

bool sp::Download(const std::string &url, const std::string &path, const std::function<bool(uint64_t, uint64_t)> &progress,
	std::string &error)
{
	std::wstring part = Wide(path + ".part");
	bool ok = false;
	for (int attempt = 0; attempt < 2; ++attempt) {
		HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		LARGE_INTEGER size{};
		if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size)) {
			error = LastError("can't write " + path + ".part");
			if (file != INVALID_HANDLE_VALUE)
				CloseHandle(file);
			return false;
		}
		// Goes on from what an earlier try left, unless the server won't.
		uint64_t resume = static_cast<uint64_t>(size.QuadPart);
		bool bad_range = false, placed = false;
		error.clear();
		ok = Fetch(url,
			[&](const char *data, size_t bytes) {
				if (!placed) {
					LARGE_INTEGER at{};
					at.QuadPart = static_cast<LONGLONG>(resume);
					if (!SetFilePointerEx(file, at, nullptr, FILE_BEGIN) || !SetEndOfFile(file)) {
						error = LastError("can't write " + path + ".part");
						return false;
					}
					placed = true;
				}
				DWORD wrote = 0;
				if (WriteFile(file, data, static_cast<DWORD>(bytes), &wrote, nullptr) && wrote == bytes)
					return true;
				error = LastError("can't write " + path + ".part");
				return false;
			},
			progress, error, &resume, &bad_range);
		CloseHandle(file);
		if (ok || !bad_range)
			break;
		DeleteFileW(part.c_str()); // nothing past what's there: not this file's start, so from the top
	}
	if (ok && !MoveFileExW(part.c_str(), Wide(path).c_str(), MOVEFILE_REPLACE_EXISTING)) {
		error = LastError("can't rename " + path + ".part");
		ok = false;
	}
	return ok;
}

bool sp::HttpGet(const std::string &url, std::string &body, std::string &error)
{
	body.clear();
	return Fetch(url,
		[&](const char *data, size_t size) {
			if (body.size() + size > (16u << 20)) {
				error = url + " is bigger than expected";
				return false;
			}
			body.append(data, size);
			return true;
		},
		{}, error);
}

bool sp::TcpListening(uint16_t port)
{
	static WinsockInit winsock;
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET)
		return false;
	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_port = htons(port);
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	bool ok = connect(s, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0;
	closesocket(s);
	return ok;
}

const char *sp::ExeSuffix()
{
	return ".exe";
}

std::string sp::RandomToken(size_t length)
{
	static const char chars[] = "abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789";
	std::string out;
	while (out.size() < length) {
		unsigned char bytes[64];
		if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
			for (auto &b : bytes)
				b = static_cast<unsigned char>(GetTickCount64() * 2654435761u >> 13);
		for (unsigned char c : bytes)
			if (out.size() < length && c < 256 - 256 % (sizeof(chars) - 1))
				out += chars[c % (sizeof(chars) - 1)];
	}
	return out;
}

uint64_t sp::FreeSpace(const std::string &path)
{
	std::filesystem::path p = std::filesystem::u8path(path);
	std::error_code ec;
	while (!p.empty() && p != p.parent_path() && !std::filesystem::exists(p, ec))
		p = p.parent_path();
	ULARGE_INTEGER free{};
	if (!GetDiskFreeSpaceExW(p.wstring().c_str(), &free, nullptr, nullptr))
		return 0;
	return free.QuadPart;
}

std::string sp::ServerSafePath(const std::string &dir, std::string &error)
{
	std::wstring wide = Wide(dir);
	std::error_code ec;
	std::filesystem::create_directories(std::filesystem::path(wide), ec);
	if (ec) {
		error = "can't make " + dir + ": " + ec.message();
		return "";
	}
	auto ascii = [](const std::wstring &path) {
		for (wchar_t c : path)
			if (c < 32 || c > 126)
				return false;
		return true;
	};
	if (ascii(wide))
		return dir;
	DWORD n = GetShortPathNameW(wide.c_str(), nullptr, 0);
	std::wstring short_path(n, L'\0');
	if (n && GetShortPathNameW(wide.c_str(), short_path.data(), n)) {
		short_path.resize(wcslen(short_path.c_str()));
		if (ascii(short_path))
			return Utf8(short_path);
	}
	error = dir + " has characters the server can't open (and no short name without them): set [SinglePlayer] Folder in "
	              "Gnomebrew.ini to a folder whose path is plain letters and digits";
	return "";
}

void sp::KillAll()
{
	if (HANDLE job = Job())
		TerminateJobObject(job, 1);
}
