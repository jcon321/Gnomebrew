// The launcher's OS layer on Linux: only for testing the launcher against the native server build
// (sp_check). No download: point [SinglePlayer] BundleDir or BundleFile at a bundle instead.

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

bool sp::Download(const std::string &, const std::string &, const std::function<bool(uint64_t, uint64_t)> &, std::string &error)
{
	error = "downloading is only built for Windows; set [SinglePlayer] BundleDir or BundleFile in my-client.ini";
	return false;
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
