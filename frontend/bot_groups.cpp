#include "bot_groups.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace
{
	constexpr uint64_t GiveUpMs = 120000; // logging in, zoning and all
	constexpr uint64_t ComeMs = 40000;    // a zone may have to start first
	constexpr uint64_t AnswerMs = 5000;   // an invitation's
	constexpr int Invitations = 3;

	bool Same(const std::string &a, const std::string &b)
	{
		return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) {
			return std::tolower(x) == std::tolower(y);
		});
	}
}

void BotGroups::Read(const std::string &text)
{
	m_groups.clear();
	std::istringstream groups(text);
	for (std::string entry; std::getline(groups, entry, '|');) {
		size_t colon = entry.find(':');
		if (colon == std::string::npos)
			continue;
		std::vector<std::string> bots;
		std::istringstream names(entry.substr(colon + 1));
		for (std::string name; std::getline(names, name, ',');)
			if (!name.empty())
				bots.push_back(name);
		Save(entry.substr(0, colon), bots);
	}
}

std::string BotGroups::Write() const
{
	std::string text;
	for (const BotGroup &group : m_groups) {
		text += (text.empty() ? "" : "|") + group.name + ":";
		for (size_t i = 0; i < group.bots.size(); ++i)
			text += (i ? "," : "") + group.bots[i];
	}
	return text;
}

const BotGroup *BotGroups::Find(const std::string &name) const
{
	for (const BotGroup &group : m_groups)
		if (Same(group.name, name))
			return &group;
	return nullptr;
}

std::string BotGroups::Save(const std::string &typed, const std::vector<std::string> &bots)
{
	std::string name = typed;
	while (!name.empty() && name.back() == ' ')
		name.pop_back();
	name.erase(0, std::min(name.find_first_not_of(' '), name.size()));
	if (name.empty())
		return "Give the group a name first.";
	if (name.size() > MaxName)
		return "That name's too long: " + std::to_string(MaxName) + " characters at most.";
	for (unsigned char c : name)
		if (!std::isalnum(c) && c != ' ' && c != '-' && c != '_' && c != '\'')
			return "A group's name is letters, digits and spaces.";
	if (bots.empty())
		return "There are no bots to save: invite some to your group first.";
	auto had = std::find_if(m_groups.begin(), m_groups.end(), [&](const BotGroup &g) { return Same(g.name, name); });
	if (had != m_groups.end())
		*had = {name, bots};
	else
		m_groups.push_back({name, bots});
	return {};
}

bool BotGroups::Delete(const std::string &name)
{
	auto had = std::find_if(m_groups.begin(), m_groups.end(), [&](const BotGroup &g) { return Same(g.name, name); });
	if (had == m_groups.end())
		return false;
	m_groups.erase(had);
	return true;
}

bool BotGroups::Forget(const std::string &bot)
{
	bool any = false;
	for (BotGroup &group : m_groups) {
		auto gone = std::remove_if(group.bots.begin(), group.bots.end(), [&](const std::string &b) { return Same(b, bot); });
		any |= gone != group.bots.end();
		group.bots.erase(gone, group.bots.end());
	}
	m_groups.erase(std::remove_if(m_groups.begin(), m_groups.end(), [](const BotGroup &g) { return g.bots.empty(); }), m_groups.end());
	return any;
}

void BotGather::Forget(const std::string &bot)
{
	m_waiting.erase(std::remove_if(m_waiting.begin(), m_waiting.end(), [&](const Waiting &w) { return Same(w.name, bot); }),
		m_waiting.end());
}

void BotGather::Start(const std::vector<std::string> &bots, bool bring, uint64_t now_ms)
{
	for (const std::string &name : bots) {
		m_waiting.erase(std::remove_if(m_waiting.begin(), m_waiting.end(), [&](const Waiting &w) { return Same(w.name, name); }),
			m_waiting.end());
		Waiting w;
		w.name = name;
		w.bring = bring;
		w.since_ms = now_ms;
		m_waiting.push_back(w);
	}
}

void BotGather::Added(const std::string &bot, uint64_t now_ms)
{
	Start({bot}, false, now_ms);
	m_waiting.back().quiet = true;
}

void BotGather::Frame(const std::vector<BotHooks::Info> &bots, uint32_t our_zone, uint64_t now_ms)
{
	if (our_zone == 0)
		return; // we're between zones
	// Whoever has joined first: there's room for the next to be asked.
	m_waiting.erase(std::remove_if(m_waiting.begin(), m_waiting.end(), [&](const Waiting &w) { return m_host.member(w.name); }),
		m_waiting.end());
	for (auto w = m_waiting.begin(); w != m_waiting.end();) {
		auto drop = [&](const std::string &why) {
			if (!why.empty() && !w->quiet)
				m_host.say(why);
			w = m_waiting.erase(w);
		};
		auto info = std::find_if(bots.begin(), bots.end(), [&](const BotHooks::Info &i) { return Same(i.name, w->name); });
		if (info != bots.end())
			w->name = info->name; // not as it was typed
		if (info != bots.end() && info->you) {
			drop("");
			continue;
		}
		if (now_ms - w->since_ms > GiveUpMs) {
			drop(w->name + " didn't get here.");
			continue;
		}
		if (info == bots.end() || !info->online) {
			if (w->quiet)
				++w; // logging in
			else if (!w->bring)
				drop(w->name + " isn't in the game.");
			else if (!w->added) {
				w->added = true;
				if (std::string why = m_host.add(w->name); !why.empty())
					drop(why);
				else
					++w;
			}
			else
				++w;
			continue;
		}
		if (info->zone == 0) { // logging in, or between zones
			++w;
			continue;
		}
		if (w->quiet && w->come_ms == 0)
			w->come_ms = now_ms; // a new one comes by itself
		if (w->bring && w->come_ms == 0) {
			w->come_ms = now_ms;
			if (std::string why = m_host.come(w->name); !why.empty())
				drop(why);
			else
				++w;
			continue;
		}
		if (info->zone != our_zone) {
			if (!w->bring && !w->quiet)
				drop(w->name + " isn't in your zone.  /bot come " + w->name + " brings them.");
			else if (now_ms - w->come_ms > ComeMs)
				drop(w->name + " couldn't come to you.");
			else
				++w;
			continue;
		}
		// One at a time: how much room's left is only known once they've joined.
		bool asked = std::any_of(m_waiting.begin(), m_waiting.end(), [&](const Waiting &o) {
			return o.invited > 0 && now_ms - o.invited_ms < AnswerMs;
		});
		if (asked) {
			++w;
			continue;
		}
		if (w->invited >= Invitations) {
			drop(w->name + " didn't join: they may be in another group.");
			continue;
		}
		if (std::string why = m_host.cant_invite(); !why.empty()) {
			if (w->quiet) {
				drop("");
				continue;
			}
			m_host.say(why);
			m_waiting.clear();
			return;
		}
		m_host.invite(w->name);
		++w->invited;
		w->invited_ms = now_ms;
		++w;
	}
}
