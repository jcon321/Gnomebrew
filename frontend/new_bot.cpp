#include "new_bot.h"

#include "creation_rules.h"
#include "world_client.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>

namespace
{
	std::string Letters(const std::string &text)
	{
		std::string out;
		for (unsigned char c : text)
			if (c != ' ')
				out += static_cast<char>(std::tolower(c));
		return out;
	}

	// The one of `ids` whose name is `want`, or the only one that starts so; 0 none.
	template <typename Id, size_t Count>
	Id Named(const std::string &want, const Id (&ids)[Count], const char *(*name)(Id))
	{
		Id found = 0;
		int matches = 0;
		for (Id id : ids) {
			std::string full = Letters(name(id));
			if (full == want)
				return id;
			if (!want.empty() && full.compare(0, want.size(), want) == 0) {
				found = id;
				++matches;
			}
		}
		return matches == 1 ? found : Id(0);
	}

	std::string Join(const std::vector<std::string> &words, size_t from, size_t to)
	{
		std::string out;
		for (size_t i = from; i < to; ++i)
			out += (out.empty() ? "" : " ") + words[i];
		return out;
	}
}

std::string ParseNewBot(const std::string &text, const CreationRules &rules, std::mt19937 &random, NewBot &out)
{
	std::vector<std::string> words;
	std::istringstream in(text);
	for (std::string word; in >> word;)
		words.push_back(word);
	out.class_id = 0;
	out.race = 0;
	if (words.empty())
		return {};

	size_t used = std::min<size_t>(words.size(), 2); // "shadow knight" before "shadow"
	for (; used > 0 && out.class_id == 0; --used)
		out.class_id = Named(Letters(Join(words, 0, used)), CreationRules::ClassButtons, &ClassName);
	if (out.class_id == 0)
		return "There's no class called " + words[0] + ".  /bot add <name> <class> [race]";
	++used; // the loop's last step

	std::vector<uint16_t> can;
	for (uint16_t race : CreationRules::RaceButtons)
		if (rules.CanBeClass(race, out.class_id))
			can.push_back(race);
	if (used == words.size()) {
		if (can.empty())
			return std::string("No race can be a ") + ClassName(out.class_id) + ".";
		out.race = can[std::uniform_int_distribution<size_t>(0, can.size() - 1)(random)];
	}
	else {
		std::string typed = Join(words, used, words.size());
		out.race = Named(Letters(typed), CreationRules::RaceButtons, &RaceName);
		if (out.race == 0)
			return "There's no race called " + typed + ".  /bot add <name> <class> [race]";
		if (std::find(can.begin(), can.end(), out.race) == can.end()) {
			std::string races;
			for (uint16_t race : can)
				races += (races.empty() ? "" : ", ") + std::string(RaceName(race));
			return std::string("A ") + RaceName(out.race) + " can't be a " + ClassName(out.class_id) + ".  These can: " + races + ".";
		}
	}
	out.gender = static_cast<uint8_t>(random() & 1);
	out.face = static_cast<uint8_t>(std::uniform_int_distribution<int>(0, 7)(random));
	return {};
}
