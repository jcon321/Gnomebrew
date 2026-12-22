// The launcher's OS layer on Linux: only for testing the launcher against the native server build
// (sp_check, frontend_preview --singleplayer). Downloads are curl's.

#include "platform.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

extern char **environ;

namespace
{
	class PosixProcess : public sp::Process
	{
	public:
		explicit PosixProcess(pid_t pid) : m_pid(pid) {}
		~PosixProcess() override
		{
			if (Running()) {
				Kill();
				Wait(2000);
			}
		}
		bool Running() override
		{
			Reap(0);
			return !m_exited;
		}
		int ExitCode() override
		{
			Reap(0);
			return m_code;
		}
		bool Wait(int timeout_ms) override
		{
			auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
			while (Running()) {
				if (std::chrono::steady_clock::now() >= until)
					return false;
				std::this_thread::sleep_for(std::chrono::milliseconds(20));
			}
			return true;
		}
		void Interrupt() override
		{
			if (!m_exited)
				kill(m_pid, SIGINT);
		}
		void Kill() override
		{
			if (!m_exited)
				kill(m_pid, SIGKILL);
		}

	private:
		void Reap(int flags)
		{
			if (m_exited)
				return;
			int status = 0;
			if (waitpid(m_pid, &status, flags | WNOHANG) == m_pid) {
				m_exited = true;
				m_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
			}
		}
		pid_t m_pid;
		bool m_exited = false;
		int m_code = -1;
	};
}

std::unique_ptr<sp::Process> sp::Spawn(const ProcessSpec &spec, std::string &error)
{
	std::vector<std::string> argv_strings{spec.exe};
	argv_strings.insert(argv_strings.end(), spec.args.begin(), spec.args.end());
	std::vector<char *> argv;
	for (auto &arg : argv_strings)
		argv.push_back(arg.data());
	argv.push_back(nullptr);

	std::string path_env = "PATH=";
	for (const auto &dir : spec.path_dirs)
		path_env += dir + ":";
	const char *old_path = std::getenv("PATH");
	path_env += old_path ? old_path : "/usr/bin:/bin";
	std::vector<std::string> env_strings;
	for (char **e = environ; *e; ++e)
		if (std::strncmp(*e, "PATH=", 5) != 0)
			env_strings.push_back(*e);
	env_strings.push_back(path_env);
	std::vector<char *> envp;
	for (auto &e : env_strings)
		envp.push_back(e.data());
	envp.push_back(nullptr);

	pid_t pid = fork();
	if (pid < 0) {
		error = std::string("fork: ") + std::strerror(errno);
		return nullptr;
	}
	if (pid == 0) {
		// Its own process group, so a Ctrl+C in sp_check's terminal doesn't reach it first.
		setpgid(0, 0);
		int in = spec.stdin_file.empty() ? open("/dev/null", O_RDONLY) : open(spec.stdin_file.c_str(), O_RDONLY);
		int out = spec.log.empty() ? open("/dev/null", O_WRONLY) : open(spec.log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
		if (in >= 0)
			dup2(in, 0);
		if (out >= 0) {
			dup2(out, 1);
			dup2(out, 2);
		}
		if (!spec.cwd.empty() && chdir(spec.cwd.c_str()) != 0)
			_exit(127);
		execve(spec.exe.c_str(), argv.data(), envp.data());
		_exit(127);
	}
	return std::make_unique<PosixProcess>(pid);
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
	// curl, for the Linux test builds (Gnomebrew's real downloads are WinHTTP's).
	bool Curl(const std::string &url, const std::string &out, std::string &error, bool resume = false)
	{
		std::string log = out + ".curl.log";
		sp::ProcessSpec spec;
		spec.exe = "/usr/bin/curl";
		spec.args = {"-fsSL", "--retry", "2", "-A", "Gnomebrew", "-H", "Accept: application/vnd.github+json", "-o", out, url};
		if (resume)
			spec.args.insert(spec.args.begin(), {"-C", "-"});
		spec.log = log;
		int code = sp::Run(spec, 60 * 60 * 1000, error);
		std::ifstream text(log);
		std::string said((std::istreambuf_iterator<char>(text)), std::istreambuf_iterator<char>());
		std::remove(log.c_str());
		if (code != 0) {
			if (error.empty())
				error = url + ": curl " + std::to_string(code) + (said.empty() ? "" : ": " + said);
			return false;
		}
		return true;
	}
}

bool sp::Download(const std::string &url, const std::string &path, const std::function<bool(uint64_t, uint64_t)> &progress,
	std::string &error)
{
	std::string part = path + ".part";
	std::error_code ec;
	bool resume = std::filesystem::file_size(part, ec) > 0 && !ec;
	if (!Curl(url, part, error, resume)) {
		// What came stays, for the next try. If it's the resuming that failed, that starts over.
		if (resume && (error.find("curl 33") != std::string::npos || error.find("416") != std::string::npos))
			std::remove(part.c_str());
		return false;
	}
	uint64_t size = std::filesystem::file_size(part, ec);
	if (progress)
		progress(size, size);
	std::filesystem::rename(part, path, ec);
	if (ec) {
		error = "can't rename " + part + ": " + ec.message();
		return false;
	}
	return true;
}

bool sp::HttpGet(const std::string &url, std::string &body, std::string &error)
{
	char name[] = "/tmp/gnomebrew-get-XXXXXX";
	int fd = mkstemp(name);
	if (fd < 0) {
		error = "can't make a temporary file";
		return false;
	}
	close(fd);
	bool ok = Curl(url, name, error);
	if (ok) {
		std::ifstream file(name, std::ios::binary);
		body.assign((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	}
	std::remove(name);
	return ok;
}

bool sp::TcpListening(uint16_t port)
{
	int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0)
		return false;
	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_port = htons(port);
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	bool ok = connect(s, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0;
	close(s);
	return ok;
}

const char *sp::ExeSuffix()
{
	return "";
}

std::string sp::RandomToken(size_t length)
{
	static const char chars[] = "abcdefghijkmnopqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789";
	std::ifstream random("/dev/urandom", std::ios::binary);
	std::string out;
	while (out.size() < length) {
		unsigned char c = 0;
		random.read(reinterpret_cast<char *>(&c), 1);
		if (!random)
			c = static_cast<unsigned char>(std::rand());
		if (c < 256 - 256 % (sizeof(chars) - 1))
			out += chars[c % (sizeof(chars) - 1)];
	}
	return out;
}

uint64_t sp::FreeSpace(const std::string &path)
{
	std::filesystem::path p = path;
	std::error_code ec;
	while (!p.empty() && !std::filesystem::exists(p, ec))
		p = p.parent_path();
	struct statvfs info {};
	if (p.empty() || statvfs(p.c_str(), &info) != 0)
		return 0;
	return static_cast<uint64_t>(info.f_bavail) * info.f_frsize;
}

std::string sp::ServerSafePath(const std::string &dir, std::string &error)
{
	std::error_code ec;
	std::filesystem::create_directories(dir, ec);
	if (ec) {
		error = "can't make " + dir + ": " + ec.message();
		return "";
	}
	return dir;
}

void sp::KillAll()
{
	// The launcher kills what it started; eqlaunch takes its zones with it (SIGTERM).
}
