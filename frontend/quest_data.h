#pragma once

// Ours (QuestJournal, SINGLE PLAYER only): the quests, as the server's scripts have them. eqgame has none of it.
// quest_data.cpp is generated from the server's quest scripts and database: tools/generate-quest-index.py says
// how. quest_journal.h makes the journal's pages of it.
//
// In the texts {i123} is an item, {n12} an NPC (its place in Npcs), {zqeynos} a zone, {c3} a class and {l50}
// "level 50 or higher". <name>, <class> and <race> are the player's own.

#include <cstddef>
#include <cstdint>

namespace QuestData
{
	struct Item
	{
		// Wanted: handed in somewhere. Part: of a quest's own combine, for something handed in, or an ingredient
		// an NPC names for what's made with its kit or pattern. Given: a reward that nobody wants, or what's made so. Other: only taken by a recipe below.
		enum Kind : uint8_t { Other, Given, Part, Wanted };
		int id;
		Kind kind;
		const char *name;
		// Lines: D dropped by, B dropped by one that only a script brings, M sold by, O another way.
		const char *from;
	};
	struct Zone
	{
		const char *id; // "qeynos"
		const char *name;
	};
	struct Npc
	{
		const char *name;
		uint16_t zone;     // whose script it is: in Zones
		const char *where; // "{zqeynos} at 12, -40" (as /loc has them), "" when a script or an event brings it
	};
	// What an NPC does for one set of conditions. An NPC's are together, in its script's order.
	struct Step
	{
		uint16_t npc;
		const char *says;  // what the player says: a line each that has to be in it ("a or b": either)
		const char *wants; // handed in: "123 45x2 6|7 $1000": two of 45, one of 6 or 7, 1000 copper
		const char *gives; // every item it may give: "123 45"
		const char *names; // the ingredients it says to combine: "123 45"
		// Lines: C a condition, Q what it says, E what it does, T what the player's told, G an item given,
		// X coins or experience, N something else that happens, F faction changes.
		const char *text;
	};
	struct Recipe
	{
		const char *makes, *takes; // "123 45x2"
		const char *in;            // the containers
		const char *skill;         // "" when it can't fail, whatever the skill
	};

	template <typename T> struct Table
	{
		const T *first;
		size_t count;
		const T *begin() const { return first; }
		const T *end() const { return first + count; }
		size_t size() const { return count; }
		const T &operator[](size_t i) const { return first[i]; }
	};
	Table<Item> Items(); // by id
	Table<Zone> Zones(); // by name
	Table<Npc> Npcs();
	Table<Step> Steps(); // by NPC
	Table<Recipe> Recipes();
}
