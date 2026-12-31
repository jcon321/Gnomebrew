#pragma once

// Everyone else in the zone, moved and animated the way the client does between the server's updates:
//   unpack_physics (@004f2405): an update puts the spawn where the server says, with its speed
//     (MovementSpeed, the update's animation byte / 10), its turn per tick and its velocity.
//     NPCs walk with a velocity of 0: the speed alone moves them, along the heading.
//   process_physics (@0054d964): every frame (in 50 ms ticks) the turn, then the velocity damped
//     (0.625 a frame on the ground, half that while an NPC moves) plus 0.8 x the speed along the
//     heading, the water's damping in water, and gravity unless the spawn flies or levitates
//     (LevitationState 1 and 2; 3 floats only in water). CDisplay::MovePlayer and CheckForUnderFloor
//     keep the feet on the floor. A moving NPC settles at 0.8 / (1 - 0.3125) = 1.16 x its speed a
//     tick: 23.3 x speed units a second, which is how far the server moves it (speed / 0.025 x 0.4 x 1.45).
//   CDisplay::ProcessAnimation (@004dad79) picks the animation from that each frame: idle (with
//     a fidget 1 time in 4, each second), shuffling on the spot while turning, walking or running
//     (faster with the velocity), swimming or treading water, jumping and falling. The stance
//     plays its transition (EQPlayer::ChangeStance: sitting down, standing back up, ducking,
//     lying down), corpses lie dead, and the server's OP_Animation plays attacks, casting and
//     emotes once. PlayAnimationTrack2 (@004d938f) makes do with what the model has, lets an
//     attack, a cast or a jump play out before what comes after it (render::TakesOverTrack: a
//     swing refused waits for the next idle, render::DeferAnimation), and fades each new track in
//     over 100 ms from the pose the last one was in (Layers).
//
// World space is the WLD frame (x = the server's y, y = the server's x).

#include "animations.h"
#include "character_model.h"
#include "math3d.h"
#include "vehicle.h"
#include "zone_regions.h"
#include "zone_session.h"

#include <cstdint>
#include <vector>

namespace render
{
	class ZoneScene;
}

// CDisplay_SetPlayerPitchType (@004a2cdd), from CreatePlayerActor and EQPlayer::ChangeStance: how
// eqgfx tilts an actor to the floor under it (t3dSetActorSurfacePitchType): 1 upright, 2 pitched
// along the slope, 3 pitched and rolled with it. Lying (115) and dead (120) are 3; else by race.
int SurfacePitchType(int race, uint8_t stance);
// eqgfx's updateActorOrientationAfterCollision (@10001b60), after an actor's floor drop: the tilt
// of a `type` actor heading `heading` on a floor whose unit normal (facing up) is `normal`, to
// apply after its heading (t3dSetActorLocation's pitch about y, then roll about x).
render::Quat SurfaceTilt(int type, float heading, const render::Vec3 &normal);

class SpawnActor
{
public:
	bool auto_attack = false; // __Attack, ours: ProcessAnimation picks no fidget while it's on
	// The next action (ZoneSpawn's) plays whatever plays now, not as PlayAnimationTrack2 would have
	// it: character select's animation list (ours).
	bool force_next_action = false;
	// Every frame, with the spawn as the server last sent it, before Step. `height` is its size,
	// `gravity` the zone's (per tick, squared).
	void Update(const ZoneSpawn &spawn, float height, float gravity, uint64_t now_ms);
	// Advances to `now_ms`, `ms` since the last step. With `physics`, the floor and the water as
	// process_physics has them; without (far away), the spawn just carries on along its heading.
	// RealRender_World's: a spawn not heard from in 12 s stays where it is, unless it isn't a player
	// and stands still, or is race 72. The server updates a moving NPC at least every 2 s and a
	// player every 9 s, but only for clients in its update range; one that walked out of range stops
	// there, and UpdatePlayerVisibility hides it (FrontEnd's frame).
	void Step(const render::ZoneScene &scene, float ms, bool physics, uint64_t now_ms);
	// Picks and advances the animation for the model (after Step). The model may change.
	void Animate(const ZoneSpawn &spawn, const render::CharacterModel &model, float ms, uint64_t now_ms);
	// A rider on its horse, every frame in place of Step (process_physics): its feet where the
	// horse's RIDER_DAG puts it, the horse's heading, no motion of its own, and the riding animation
	// in place of standing about (PlayAnimationTrack2: P09, or L10 while the horse goes as fast as it
	// runs). Getting off, Step takes over from there (it falls to the floor).
	void Ride(const render::Vec3 &feet, float heading, int animation);
	void StopRiding() { m_riding = 0; }
	// Its fidget roll's stream (ProcessAnimation's RandNbr), for one Update never places (Drive's).
	void Seed(uint32_t seed) { m_random = seed; }
	// The horse we ride (pinstCharSpawn), every frame in place of Update and Step: where our movement
	// has it.
	void Drive(const render::Vec3 &feet, float heading, float speed, float heading_speed, const render::Vec3 &velocity,
		bool on_ground, render::Environment body, render::Environment feet_environment);

	// Its AttachedEntity: the boat its last floor check came down on (0 none); a boat never has one.
	uint16_t Vehicle() const { return m_vehicle; }
	// vehicle_premove and vehicle_postmove: its boat moved, and it goes along (before its own Step).
	// RealRender_World on pinstCharSpawn's AttachedEntity, the boat we're on: moved every frame
	// (not only within 12 s of an update) and before us, and but for race 141 its z held where the
	// frame found it (MovementSpeedZ 0) through process_physics and MovePlayer.
	void HoldAsOurBoat(bool on) { m_attached_to_us = on; }
	void Carry(const VehicleMove &move);
	// Put somewhere else as it is (MountEQPlayer's horse, under a rider on a boat).
	void PutAt(const render::Vec3 &feet)
	{
		m_feet = feet;
		m_settled = false;
	}
	bool Placed() const { return m_placed; }

	const render::Vec3 &Feet() const { return m_feet; }
	float Heading() const { return m_heading; }
	// The floor the actor stands on, for its tilt (updateActorOrientationAfterCollision); false
	// off the ground (upright).
	bool FloorNormal(render::Vec3 &normal) const
	{
		normal = m_floor_normal;
		return m_on_ground && m_has_floor;
	}
	int Animation() const { return m_animation; } // the animation number (render::Anim)
	float AnimationRate() const { return m_rate; }
	// Where the track is, for CharacterModel::Draw: backwards for a reversed one, held at the end.
	uint64_t AnimationTime(const render::CharacterModel &model) const;
	bool AnimationLoops() const { return m_end == End::Loop; }
	// The legs' own animation, walking or running under a cast or a swing (0: the whole body plays one).
	int Legs() const { return m_legs; }
	uint64_t LegsTime(const render::CharacterModel &model) const;
	// The legs, and the track it's fading from, for CharacterModel::Draw with AnimationTime's.
	render::PoseLayers Layers(const render::CharacterModel &model) const;
	render::Environment BodyEnvironment() const { return m_body_environment; }
	render::Environment FeetEnvironment() const { return m_feet_environment; }
	bool InArena() const { return m_arena; } // SwimmingUnknown2: the feet's region is an arena's
	void UpdateArena(const render::ZoneScene &scene); // a rider's, which Step doesn't move
	const render::Vec3 &Velocity() const { return m_velocity; } // per tick
	float Speed() const { return m_speed; }                     // MovementSpeed
	// For the sounds: the animations PlayAnimationTrack2 played in the last Animate, in order (it
	// plays the moving and idling ones every frame), and the hardest the feet met the floor going
	// down since the last call (per tick, negative; 0 for none), with whether the body was in water.
	const std::vector<int> &Played() const { return m_played; }
	float TakeLanding(bool &in_water);

private:
	enum class Kind
	{
		Base,       // ProcessAnimation's: idle, moving, swimming... replaced by its next pick
		Fidget,     // once, until standing still picks again; moving cuts it short
		Transition, // the stance's: plays out before an idle replaces it
		Action,     // the server's OP_Animation: plays out
		Dead,       // lying there
	};
	enum class End
	{
		Loop,
		Once, // then done: the next pick replaces it
		Hold, // stays on its last frame
	};

	void Physics(float ticks, const render::ZoneScene &scene, bool floor);
	void UpdateEnvironment(const render::ZoneScene &scene);
	void ProcessAnimation(const ZoneSpawn &spawn, const render::CharacterModel &model, uint64_t now_ms);
	void MoveLegs(const ZoneSpawn &spawn, const render::CharacterModel &model);
	// PlayAnimationTrack2: false when the spawn's state or the model doesn't allow it, or (`priority` 0
	// or more, ProcessAnimation's picks) render::TakesOverTrack refuses it. `Forced` starts it over
	// whatever plays (the stances, an action already let through); `Ungated` keeps it going if it plays.
	static constexpr int Forced = -1, Ungated = -2;
	bool Play(const ZoneSpawn &spawn, const render::CharacterModel &model, int id, Kind kind, End end, bool reversed,
		float rate, int priority);
	// An action (OP_Animation's, at priority 1): played, or left waiting (m_deferred) when what plays
	// mustn't be cut short.
	void Act(const ZoneSpawn &spawn, const render::CharacterModel &model, int id, float rate);
	bool Finished(const render::CharacterModel &model) const;
	// t3dGetDagNumCycles: the track has gone round once since it started.
	bool PlayedThrough(const render::CharacterModel &model) const;

	// Motion.
	uint64_t m_updated_ms = 0; // the update we last took (ZoneSpawn::updated_ms)
	uint64_t m_taken_ms = 0;   // when we took it, on our clock
	bool m_always_moves = false; // moved however long since an update (Step)
	bool m_placed = false;
	bool m_npc = false;
	render::Vec3 m_feet;
	float m_heading = 0;
	float m_height = 6;
	float m_speed = 0, m_heading_speed = 0;
	render::Vec3 m_velocity; // per tick
	float m_gravity = 0.4f;
	bool m_gravity_on = true;
	uint8_t m_fly_mode = 0;
	bool m_has_floor = true; // anything below at all: without, the server's height stands
	bool m_on_ground = false;
	render::Vec3 m_floor_normal{0, 0, 1}; // the floor's under the feet (FloorBelow)
	bool m_settled = false; // on the floor and not moving: nothing to do until the next update
	int m_body_region = -2, m_feet_region = -2;
	render::Environment m_body_environment = render::Environment::Dry;
	render::Environment m_feet_environment = render::Environment::Dry;
	bool m_arena = false;
	int m_arena_region = -2;
	// MovePlayer's flags for ProcessAnimation, from the last Step.
	bool m_stationary = true, m_turning = false;
	int m_riding = 0; // Ride's animation; 0 not riding
	bool m_boat = false;     // a vehicle itself (IsBoatRace): no boat floors under it
	// Race 141's levitation (SetHeights' SetNoGrav(2)): it sinks to 0.4 over the water's top and bobs.
	bool m_levitates = false;
	bool m_attached_to_us = false; // pinstCharSpawn's AttachedEntity (HoldAsOurBoat)
	BoatLevitation m_levitation;
	float m_center = 0;           // ModelHeightOffset: Position.z over the feet
	float m_floor_z = -1e27f;     // ActorInfo's Z, the floor its last check found
	uint16_t m_vehicle = 0;

	// Animation.
	bool m_animated = false;
	int m_animation = 32;
	Kind m_kind = Kind::Base;
	End m_end = End::Loop;
	bool m_reversed = false;
	float m_rate = 1;
	double m_ms = 0; // into the track, before reversing
	int m_legs = 0; // Legs, how far in and how it plays
	double m_legs_ms = 0;
	float m_legs_rate = 1;
	bool m_legs_reversed = false;
	uint64_t m_fidget_ms = 0; // the last fidget roll (0: moving)
	uint32_t m_random = 0;
	uint8_t m_stance = 100;
	bool m_dead = false;
	uint32_t m_action_serial = 0;
	int m_deferred = render::Anim::Idle; // ActorInfo+0x19c+8: what the next idle asked for plays
	// The track it's fading from (t3dDagFadeToNewTrack), as it was when this one started, and how
	// long ago that was (TrackFadeMs or more: over). None for its first.
	render::TrackFade m_fade;
	float m_fade_ms = render::TrackFadeMs;
	bool m_has_track = false;
	std::vector<int> m_played;
	float m_landing = 0;
	bool m_landing_wet = false;
};
