#pragma once

// What /bot add takes after the name (ours): a class, needed for a character that's to be made, and a race,
// one that can be it picked at random when none's given.

#include <cstdint>
#include <random>
#include <string>

class CreationRules;

struct NewBot
{
	std::string name;
	uint8_t class_id = 0; // 0: one that's there already; none is made
	uint16_t race = 0;
	uint8_t gender = 0;
	uint8_t face = 0; // 0..7, as character creation's RandomizeFacialFeatures rolls it
};

// "cleric", "shadow knight halfling", "war dwarf": names by their first letters, if only one has them.
// "" or what's wrong with it.
std::string ParseNewBot(const std::string &words, const CreationRules &rules, std::mt19937 &random, NewBot &out);
