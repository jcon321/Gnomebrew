#include "load_meter.h"

#include "rdp_session.h"

#include <algorithm>
#include <cstdio>
#include <numeric>

#ifdef __linux__
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace
{
	template <typename T> double Mean(const std::vector<T> &v)
	{
		return v.empty() ? 0 : static_cast<double>(std::accumulate(v.begin(), v.end(), T(0))) / static_cast<double>(v.size());
	}
	template <typename T> double Percentile(std::vector<T> v, double part)
	{
		if (v.empty())
			return 0;
		std::sort(v.begin(), v.end());
		return static_cast<double>(v[static_cast<size_t>(part * static_cast<double>(v.size() - 1))]);
	}
}

double LoadMeter::OurCpu()
{
#ifdef __linux__
	rusage use{};
	getrusage(RUSAGE_SELF, &use);
	return static_cast<double>(use.ru_utime.tv_sec + use.ru_stime.tv_sec) +
		static_cast<double>(use.ru_utime.tv_usec + use.ru_stime.tv_usec) / 1e6;
#else
	return -1;
#endif
}

std::map<int, LoadMeter::Process> LoadMeter::ServerProcesses()
{
	std::map<int, Process> found;
#ifdef __linux__
	std::error_code error;
	for (const auto &entry : std::filesystem::directory_iterator("/proc", error)) {
		int pid = atoi(entry.path().filename().c_str());
		if (pid == 0)
			continue;
		// "pid (name) state ppid ...": utime and stime are the 14th and 15th.
		std::ifstream in(entry.path() / "stat");
		std::string line;
		if (!std::getline(in, line))
			continue;
		size_t open = line.find('('), close = line.rfind(')');
		if (open == std::string::npos || close == std::string::npos)
			continue;
		std::string name = line.substr(open + 1, close - open - 1);
		if (name != "zone" && name != "world")
			continue;
		std::stringstream rest(line.substr(close + 1));
		std::string field;
		for (int i = 3; i < 14; ++i)
			rest >> field;
		double user = 0, system = 0;
		rest >> user >> system;
		found[pid] = {name, (user + system) / static_cast<double>(sysconf(_SC_CLK_TCK))};
	}
#endif
	return found;
}

LoadMeter::Traffic LoadMeter::Count(Party &party, uint64_t &rtt_ms, int &connections)
{
	Traffic all;
	rtt_ms = 0;
	connections = 0;
	for (const auto &bot : party.Bots()) {
		RdpStats stats;
		if (!bot->Connection().InZone() || !bot->Connection().Zone().NetworkStats(stats))
			continue;
		all.packets += stats.packets_in + stats.packets_out;
		all.bytes += stats.bytes_in + stats.bytes_out;
		all.resent += stats.resent;
		rtt_ms += stats.rtt_ms;
		++connections;
	}
	return all;
}

void LoadMeter::Begin(const std::string &label, uint64_t now_ms, Party &party)
{
	m_running = true;
	m_label = label;
	m_begun_ms = now_ms;
	m_steps.clear();
	m_turns.clear();
	for (auto &bot : party.Bots())
		bot->TakeCastRecord();
	uint64_t rtt;
	int connections;
	m_traffic = Count(party, rtt, connections);
	m_servers = ServerProcesses();
	m_cpu_s = OurCpu();
}

void LoadMeter::Loop(double step_ms, double since_last_ms)
{
	if (!m_running)
		return;
	m_steps.push_back(step_ms);
	m_turns.push_back(since_last_ms);
}

void LoadMeter::End(uint64_t now_ms, Party &party)
{
	if (!m_running)
		return;
	m_running = false;
	const double cpu = OurCpu();
	const double seconds = std::max(0.001, static_cast<double>(now_ms - m_begun_ms) / 1000);
	std::map<int, Process> servers = ServerProcesses();
	uint64_t rtt = 0;
	int connections = 0;
	Traffic traffic = Count(party, rtt, connections);

	std::vector<int> delays;
	int asked = 0, unanswered = 0, failed = 0, landed = 0;
	for (auto &bot : party.Bots()) {
		CastRecord casts = bot->TakeCastRecord();
		delays.insert(delays.end(), casts.answer_ms.begin(), casts.answer_ms.end());
		asked += casts.asked;
		unanswered += casts.unanswered;
		failed += casts.failed;
		landed += casts.landed;
	}
	printf("== %s: %d of %zu bots in a zone, %.1f s\n", m_label.c_str(), connections, party.Bots().size(), seconds);
	if (cpu >= 0)
		printf("   client CPU   %.1f%% of a core\n", 100 * (cpu - m_cpu_s) / seconds);
	for (const auto &[pid, process] : servers) {
		auto before = m_servers.find(pid);
		double used = 100 * (process.cpu_s - (before != m_servers.end() ? before->second.cpu_s : 0)) / seconds;
		if (used >= 0.5)
			printf("   %-5s CPU    %.1f%% of a core (pid %d)\n", process.name.c_str(), used, pid);
	}
	printf("   loop's work  %.2f ms mean, %.2f p99, %.2f max; a turn every %.1f ms, %.1f max\n", Mean(m_steps),
		Percentile(m_steps, 0.99), Percentile(m_steps, 1), Mean(m_turns), Percentile(m_turns, 1));
	printf("   casts        %d asked, %d landed, %d failed, %d never answered\n", asked, landed, failed, unanswered);
	printf("   cast answer  %.0f ms mean, %.0f median, %.0f p95, %.0f max\n", Mean(delays), Percentile(delays, 0.5),
		Percentile(delays, 0.95), Percentile(delays, 1));
	// A connection's counts start again in each zone, so there's no difference to take after a zone line.
	if (traffic.packets >= m_traffic.packets && traffic.bytes >= m_traffic.bytes && traffic.resent >= m_traffic.resent)
		printf("   traffic      %.0f packets/s, %.1f KB/s, %llu resent by us, round trip %.0f ms\n",
			static_cast<double>(traffic.packets - m_traffic.packets) / seconds,
			static_cast<double>(traffic.bytes - m_traffic.bytes) / 1024 / seconds,
			static_cast<unsigned long long>(traffic.resent - m_traffic.resent),
			connections ? static_cast<double>(rtt) / connections : 0);
	fflush(stdout);
}
