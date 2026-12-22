#pragma once

// What the single player launcher needs from the OS: starting the server programs (hidden, output
// to a log), stopping them nicely, downloads, and a TCP probe. platform_win32.cpp is the real one;
// platform_posix.cpp runs the same launcher on Linux against the native server build, for testing
// (tools: sp_check).

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sp
{
	struct ProcessSpec
	{
		std::string exe;  // full path
		std::vector<std::string> args;
		std::string cwd;
		std::string log;        // stdout and stderr appended here (empty: discarded)
		std::string stdin_file; // fed to its stdin (empty: none)
		std::vector<std::string> path_dirs; // put first on its PATH (Windows finds DLLs there)
	};

	class Process
	{
	public:
		virtual ~Process() = default;
		virtual bool Running() = 0;
		virtual int ExitCode() = 0;            // once it's not running
		virtual bool Wait(int timeout_ms) = 0; // true once it's exited
		// Asks it to stop: Ctrl+C on Windows (into its own hidden console, which the zones eqlaunch
		// starts share), SIGINT elsewhere. The servers' signal handlers shut down cleanly.
		virtual void Interrupt() = 0;
		virtual void Kill() = 0;
	};

	std::unique_ptr<Process> Spawn(const ProcessSpec &spec, std::string &error);

	// Runs it to the end (or timeout_ms, then kills it); its exit code, or -1 (error says why).
	int Run(const ProcessSpec &spec, int timeout_ms, std::string &error);

	// An https url to path (through path.part, which stays if it stops, and the next try goes on from
	// there: whoever asks checks the whole file's hash). progress(done, total; total 0 when unknown) every so
	// often, false cancels. On Linux it's curl's.
	bool Download(const std::string &url, const std::string &path, const std::function<bool(uint64_t, uint64_t)> &progress,
		std::string &error);
	// A small https GET (GitHub's release list, a bundle-info.ini) into body.
	bool HttpGet(const std::string &url, std::string &body, std::string &error);

	// Whether something accepts TCP connections on 127.0.0.1:port.
	bool TcpListening(uint16_t port);

	const char *ExeSuffix(); // ".exe" or ""
	std::string RandomToken(size_t length); // letters and digits, from the OS's random source

	// The OS's free space where `path` is (or its nearest existing parent); 0 if unknown.
	uint64_t FreeSpace(const std::string &path);

	// `dir`, made if it isn't there, in a form the server programs can open. They (and MariaDB) take
	// paths as ANSI strings on Windows, which can't hold every folder name (accented letters): there it's
	// the folder's short (8.3) name when the long one isn't plain ASCII, and empty when neither is
	// (error says so). Elsewhere `dir` itself.
	std::string ServerSafePath(const std::string &dir, std::string &error);

	// After the servers were asked to stop: whatever's still running of what Spawn started (and their
	// children, the zones) killed.
	void KillAll();
}
