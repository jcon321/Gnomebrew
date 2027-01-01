#pragma once

// The client's animations by number, as CDisplay::PlayAnimationTrack takes them. The table
// of track codes is the one eqgame.exe fills at 004d7a21 (TAKP calls it initializeHotkeyLabels):
// 1..11 C01..C11 combat, 12..16 D01..D05 damage and death, 17..25 L01..L09 locomotion, 26 O01
// idle fidget, 32..38 P01..P07 postures, 39..47 T01..T09 casting and emotes, and so on. The
// server's OP_Animation ids (DoAnimation) are the same numbers.

#include <cstdint>
#include <string>

namespace render
{
	namespace Anim
	{
		constexpr int Combat1 = 1;     // C01: kick ...
		constexpr int Death = 16;      // D05: fall over (held at the end)
		constexpr int Walk = 17;       // L01
		constexpr int Run = 18;        // L02
		constexpr int RunJump = 19;    // L03
		constexpr int StandJump = 20;  // L04
		constexpr int Fall = 21;       // L05
		constexpr int CrouchWalk = 22; // L06
		constexpr int Climb = 23;      // L07
		constexpr int Crouch = 24;     // L08: duck down (and back up, reversed)
		constexpr int TreadWater = 25; // L09
		constexpr int Fidget = 26;     // O01: once in a while, standing
		constexpr int Idle = 32;       // P01
		constexpr int SitDown = 33;    // P02: sit (and stand up, reversed)
		constexpr int Shuffle = 34;    // P03: turning on the spot
		constexpr int Kneel = 36;      // P05
		constexpr int Swim = 37;       // P06
		constexpr int Sitting = 38;    // P07: sitting idle
		constexpr int Stand2 = 71;     // P08: standing idle after a stop
		constexpr int Fidget2 = 72;    // O02
		constexpr int SitFidget = 73;  // O03
		constexpr int Count = 79;
	}

	// The track code ("L01") for an animation number, or "" when there's none.
	const char *AnimationCode(int id);
	// getFallbackAnimationId (@004d9192): what to play when a model doesn't have `id`.
	int FallbackAnimation(int id, uint16_t race);
	// isStandingAnimation (@004d92c2): idles that fidgets and turns may replace.
	bool IsStandingAnimation(int id);
	// The animations CDisplay's constructor (@0049ecac) marks at +0x2d5c: weapon swings and bashes
	// (2..9) and casting (39..44), which leave a moving humanoid's legs walking or running.
	bool IsUpperBodyAnimation(int id);
	// The ones it marks at +0x2d0d, which isKeyEventValid (@004db2ba) lets walking, running or a jump
	// cut short: the emotes among them. The rest play out.
	bool IsInterruptibleAnimation(int id);
	// isMovementAnimation (@004d92ff).
	bool IsMovementAnimation(int id);
	// PlayAnimationTrack2's idle (32) or fidget (26) after animation `last`: P08 or O02, unless `last`
	// is a movement one (a walk, a swing or P01 itself; a run, a jump and a fidget aren't). Any other
	// id as it is. A model without the one it gives plays `id`.
	int StandingVariant(int id, int last);
	// isAnimationSitOrStand (@004d92e3): 26, 72 and 73, sitting down and getting up.
	bool IsSitOrStandAnimation(int id);
	// isKeyEventValid (@004db2ba) and the test PlayAnimationTrack2 (@004d938f) makes after it: whether
	// `asked` takes over from `playing` (ActorInfo's Animation; 254 for a new actor's none), which
	// `played_through` says has gone round once (t3dGetDagNumCycles). `priority` is the caller's: 0
	// ProcessAnimation's idles, fidgets, slow walks and the like, 1 its other picks and everything that
	// plays an action (OP_Animation, swings, casting, emotes, stances), 2 or more always. Before it's
	// played through, a priority 0 request never takes over, and a priority 1 one only over what
	// IsInterruptibleAnimation has (walking, running, the idles, the emotes) and not over itself: an
	// attack, a cast, a jump or kneeling plays out. Dying (16), sitting down or up (33) and 44 always
	// take over, and at priority 1 the fidgets (26, 72, 73) and riding (74, 78) do too. Ours (as the real
	// client is seen to): an idle takes over a walk or a run at once.
	bool TakesOverTrack(int playing, bool played_through, int asked, int priority);
	// ActorInfo+0x19c+8, what PlayAnimationTrack2 plays the next time ProcessAnimation asks for the idle
	// (Anim::Idle: nothing waiting): on a request it refuses (TakesOverTrack), a swing or a kick (1..11)
	// or 45..47 waits there in place of the last, and walking, running, jumping, falling (17..25),
	// sitting (33) and kneeling (36), 75 and 76 drop it. Returns what waits after `asked` is refused.
	int DeferAnimation(int asked, int waiting);

	// The animation number for a track code ("L01" -> 17), -1 for none.
	int AnimationNumber(const std::string &code);
	// PlayAnimationTrack2's speed for animation `id` asked for at `rate`. A Luclin model (`luclin`,
	// its track variant `variation`) at the normal speed plays its idles, sitting down and getting
	// up, and a woman's walk at half speed and the socials (`S..`) at three quarters; at another
	// speed a woman's walk goes at three quarters of it, and a skeleton's (race 60) walk and run at
	// half in variant A. Of the old models the horse (216) runs at 0.4 of it and plays the rest at
	// half, and races 42 and 120 of gender 2 all but their walk at half.
	float AnimationRate(int id, float rate, bool luclin, int variation, uint16_t race, uint8_t gender);

	// mapCharacterPrefixToRaceCode (@004d8065): the model whose tracks a model plays when it has
	// none of its own for a bone, e.g. the human male's are the elf male's ("HUM" -> "ELM"), a
	// minotaur's the gnoll's. With `luclin` (a Luclin model) the Human and Erudite play the Human's
	// own ("HUM", "HUF"), the Barbarian its own, and BGM, TRI, ENA and SKE the Human man's. Returns the
	// code itself when it has no source.
	std::string AnimationSource(const std::string &code, bool luclin = false);
}
