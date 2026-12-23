#pragma once

// The model a race and gender use, as EQPlayer::GetActorTag (@0050845d) names it:
// "<tag>_ACTORDEF" in the loaded _chr.s3d files, e.g. HUM (human male), RAT, SPI.

#include <cstdint>
#include <string>

namespace render
{
	std::string ActorTag(uint16_t race, uint8_t gender);
	// The races a player can be (their models are scaled to the race's height).
	bool IsPlayerRace(uint16_t race);
	// Minor Illusion (142) and Tree (143): CreatePlayerActor gives them the nearest zone object's
	// actor (GetNearestActorTag), not a model of their own.
	inline bool IsObjectRace(uint16_t race) { return race == 142 || race == 143; }
	// EQPlayer::SetHeights (@0051f79b): the actor's scale (ActorInfo+0xb8) and ModelHeightOffset,
	// how far its origin (the server's z) is over its feet. size / 5 and 3.125 of that for most, but
	// fixed for the dragons, wurms, ships, the Eye of Zomm and what stands in for an object,
	// whatever size the server gives them. `player`: the spawn is one (Type 0).
	struct SpawnHeights
	{
		float scale;
		float offset;
	};
	SpawnHeights SetHeights(uint16_t race, uint8_t gender, float size, bool player);
}
