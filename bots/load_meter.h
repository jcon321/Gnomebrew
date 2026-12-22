#pragma once

// What running a party costs, for gnomebrew-bots' `measure` steps (HeadlessClientBots.md, 1b): this program's
// CPU, the servers', the loop's time, how long the zone takes to answer a cast, and the traffic.

#include "party.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

class LoadMeter
{
public:
	void Begin(const std::string &label, uint64_t now_ms, Party &party);
	void Loop(double step_ms, double since_last_ms); // each turn of the loop: its work, and since the one before
	void End(uint64_t now_ms, Party &party);         // prints it
	bool Running() const { return m_running; }

private:
	struct Traffic
	{
		uint64_t packets = 0, bytes = 0, resent = 0; // from the zone and to it; ours sent again
	};
	struct Process
	{
		std::string name;
		double cpu_s = 0;
	};
	static Traffic Count(Party &party, uint64_t &rtt_ms, int &connections);
	static double OurCpu();                         // seconds, every thread; under 0: not on this system
	static std::map<int, Process> ServerProcesses(); // world and zones, by pid

	bool m_running = false;
	std::string m_label;
	uint64_t m_begun_ms = 0;
	double m_cpu_s = 0;
	Traffic m_traffic;
	std::map<int, Process> m_servers;
	std::vector<double> m_steps, m_turns;
};
