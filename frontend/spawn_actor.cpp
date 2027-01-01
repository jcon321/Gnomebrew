#include "spawn_actor.h"

#include "actor_tags.h"

#include "animations.h"
#include "character_model.h"
#include "zone_scene.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace render;

namespace
{
	constexpr float GroundFriction = 0.625f; // MovementFriction1
	constexpr float GroundControl = 0.8f;    // MovementFriction2
	constexpr float AirFriction = 0.99f;
	constexpr float JumpHeight = 2.5f * 1.35f; // EQPlayer::SetHeights: ActorInfo+0xb4, 2.5 x JumpHeightModifier
	// As in PlayerMovement: process_physics damps once a frame, played here as at 60 frames a second.
	constexpr float FrameTicks = 1.0f / 3;

	float WrapHeading(float heading)
	{
		heading = std::fmod(heading, 512.0f);
		return heading < 0 ? heading + 512 : heading;
	}

	Vec3 Along(float heading, float amount)
	{
		float a = HeadingToRadians(heading);
		return {std::cos(a) * amount, std::sin(a) * amount, 0};
	}

	bool Thick(Environment environment)
	{
		return environment == Environment::Slime || environment == Environment::Lava || environment == Environment::VWater;
	}
}

void SpawnActor::Update(const ZoneSpawn &spawn, float height, float gravity, uint64_t now_ms)
{
	m_height = height > 0 ? height : 6;
	m_gravity = gravity;
	m_npc = spawn.npc == 1;
	// EQPlayer: gravity unless LevitationState says otherwise (3 turns it off in water, in Step);
	// a few races never fall.
	m_fly_mode = spawn.fly_mode;
	m_boat = IsBoatRace(spawn.race);
	m_levitates = spawn.race == 141;
	m_center = render::SetHeights(spawn.race, spawn.gender, m_height, spawn.npc == 0).offset;
	// RealRender_World moves anyone heard from in the last 12 s, and always a spawn not a player
	// (Type 0) standing still (MovementSpeed 0) and race 72.
	m_always_moves = (spawn.npc != 0 && spawn.speed == 0) || spawn.race == 72;
	m_gravity_on = (spawn.fly_mode == 0 || spawn.fly_mode == 3) && !m_boat;
	if (m_placed && spawn.updated_ms == m_updated_ms) {
		if (spawn.npc >= 2) // a corpse stops where it fell
			m_speed = m_heading_speed = m_velocity.x = m_velocity.y = 0;
		return;
	}
	// unpack_physics: the update's position, heading, speed, turn and velocity, as they come.
	m_updated_ms = spawn.updated_ms;
	m_taken_ms = now_ms;
	Vec3 feet{spawn.y, spawn.x, spawn.z - m_center}; // the server's z is ModelHeightOffset over the feet
	if (m_placed && spawn.fly_mode == 2 && std::fabs(feet.z - m_feet.z) <= 5)
		feet.z = m_feet.z; // levitating: small corrections in z are ignored
	if (!m_placed)
		m_random = 0x9e3779b9u ^ (spawn.id * 2654435761u);
	m_feet = feet;
	m_heading = WrapHeading(spawn.heading);
	m_speed = spawn.npc >= 2 ? 0 : spawn.speed;
	m_heading_speed = spawn.npc >= 2 ? 0 : spawn.heading_speed;
	m_velocity = {spawn.dy, spawn.dx, spawn.dz};
	m_placed = true;
	m_settled = false;
}

void SpawnActor::Step(const ZoneScene &scene, float ms, bool physics, uint64_t now_ms)
{
	// RealRender_World: process_physics and MovePlayer only for a spawn heard from in the last 12 s
	// (`< 0x2ee1` ms since ActorInfo+0x19c+0xc; ours since we took its update) or m_always_moves;
	// any other stays where it is, as it was, till its next update.
	if (now_ms >= m_taken_ms + 12001 && !m_always_moves && !m_attached_to_us)
		return;
	Vec3 before = m_feet;
	float heading = m_heading;
	if (!m_settled) {
		// process_physics takes at most 3 ticks a frame.
		float ticks = std::min(ms * 0.02f, 3.0f);
		while (ticks > 0) {
			float step = std::min(ticks, FrameTicks);
			Physics(step, scene, physics);
			ticks -= step;
		}
		if (m_attached_to_us && !m_levitates && m_feet.z != before.z) {
			m_feet.z = before.z;
			m_velocity.z = 0;
		}
		if (physics && m_on_ground && m_speed == 0 && m_heading_speed == 0 && std::fabs(m_velocity.x) < 0.01f &&
			std::fabs(m_velocity.y) < 0.01f && std::fabs(m_velocity.z) < 0.01f) {
			m_velocity = {};
			m_settled = true;
		}
	}
	// CDisplay::MovePlayer: standing still is moving under 0.2 on every axis without a speed;
	// turning is any change of heading.
	Vec3 moved = m_feet - before;
	m_stationary = m_speed == 0 && std::fabs(moved.x) < 0.2f && std::fabs(moved.y) < 0.2f && std::fabs(moved.z) < 0.2f;
	m_turning = m_heading_speed != 0 || m_heading != heading;
}

void SpawnActor::Carry(const VehicleMove &move)
{
	m_feet = move.Carry(m_feet);
	m_heading = move.CarryHeading(m_heading);
	m_velocity = move.Rotate(m_velocity);
}

void SpawnActor::Ride(const Vec3 &feet, float heading, int animation)
{
	m_feet = feet;
	m_heading = WrapHeading(heading);
	m_speed = m_heading_speed = 0;
	m_velocity = {};
	m_stationary = true;
	m_turning = false;
	m_on_ground = true;
	m_settled = false; // off the horse, it drops to the floor
	m_placed = true;
	m_riding = animation;
}

void SpawnActor::Drive(const Vec3 &feet, float heading, float speed, float heading_speed, const Vec3 &velocity,
	bool on_ground, Environment body, Environment feet_environment)
{
	Vec3 moved = feet - m_feet;
	float was = m_heading;
	m_feet = feet;
	m_heading = WrapHeading(heading);
	m_speed = speed;
	m_heading_speed = heading_speed;
	m_velocity = velocity;
	m_on_ground = on_ground;
	m_body_environment = body;
	m_feet_environment = feet_environment;
	m_stationary = !m_placed || (m_speed == 0 && std::fabs(moved.x) < 0.2f && std::fabs(moved.y) < 0.2f &&
	                                std::fabs(moved.z) < 0.2f);
	m_turning = m_heading_speed != 0 || m_heading != was;
	m_placed = true;
	m_settled = false;
}

void SpawnActor::Physics(float t, const ZoneScene &scene, bool floor)
{
	m_heading = WrapHeading(m_heading + t * m_heading_speed);

	// EQPlayer::bodyEnvironmentChange: LevitationState 3 turns gravity off in water.
	bool water = Swimming(m_body_environment);
	bool gravity = floor && m_has_floor && m_gravity_on && !(m_fly_mode == 3 && water);
	float friction = GroundFriction, control = GroundControl, rise_friction = GroundFriction;
	if (gravity) {
		m_velocity.z -= m_gravity * t;
		rise_friction = AirFriction;
		if (water) {
			bool thick = Thick(m_body_environment);
			friction = thick ? 0.94f : 0.95f;
			control = thick ? 0.02f : 0.025f;
			rise_friction = thick ? 0.15f : 0.2f;
		}
		else if (!m_on_ground) {
			friction = AirFriction;
			control = 0;
		}
	}
	// A moving NPC is damped twice as hard.
	if (m_npc && (m_velocity.x != 0 || m_velocity.y != 0))
		friction *= 0.5f;
	float frames = t / FrameTicks;
	float keep = std::pow(friction, frames);
	Vec3 push = Along(m_heading, m_speed * control * (1 - keep) / (1 - friction));
	m_velocity.x = m_velocity.x * keep + push.x;
	m_velocity.y = m_velocity.y * keep + push.y;
	// Race 141 sinks toward 0.4 over the top of the water under it (its MovementSpeedZ, before the
	// damping), and bobs after the move.
	if (m_levitates && floor && m_floor_z > -1e26f) {
		float top = FindZoneTopZ(scene.Regions(), {m_feet.x, m_feet.y, m_floor_z});
		m_velocity.z -= BoatLevitation::Sink(m_feet.z + m_center - top, m_speed != 0, t);
	}
	m_velocity.z *= std::pow(rise_friction, frames);

	Vec3 start = m_feet;
	m_feet += m_velocity * t;
	if (m_levitates)
		m_feet.z += m_levitation.Bob(t);
	if (!floor)
		return;
	// MovePlayer keeps the feet on the floor; CheckForUnderFloor brings them back up onto it.
	float step_up = std::max(1.0f, m_height * 0.4f);
	float floor_z;
	bool found = scene.FloorBelow({m_feet.x, m_feet.y, m_feet.z + step_up}, 1000, floor_z, nullptr, &m_vehicle, !m_boat,
		&m_floor_normal);
	if (!found) {
		// Nothing below at all (off the zone's mesh): the server's height stands.
		if (gravity)
			m_feet.z = start.z;
		m_velocity.z = std::max(m_velocity.z, 0.0f);
		m_has_floor = m_on_ground = false;
	}
	else if (!gravity) {
		m_has_floor = true;
		m_floor_z = floor_z;
		if (m_feet.z < floor_z)
			m_feet.z = floor_z;
		m_on_ground = m_feet.z <= floor_z + 0.001f;
	}
	else {
		// Down a slope or a step stays on the ground instead of falling off each edge.
		if (m_on_ground && !water && m_velocity.z <= 0 && floor_z >= start.z - step_up)
			m_feet.z = floor_z;
		m_on_ground = m_feet.z <= floor_z + 0.001f;
		if (m_on_ground) {
			if (m_velocity.z < m_landing) { // CheckForUnderFloor: the feet under the floor, going down
				m_landing = m_velocity.z;
				m_landing_wet = water;
			}
			m_feet.z = floor_z;
			m_velocity.z = std::max(m_velocity.z, 0.0f);
		}
	}
	UpdateEnvironment(scene);
	UpdateArena(scene);
}

void SpawnActor::UpdateEnvironment(const ZoneScene &scene)
{
	// MovePlayer looks again when the body's (or feet's) region changes.
	const ZoneRegions &regions = scene.Regions();
	if (regions.Empty())
		return;
	Vec3 body = m_feet + Vec3{0, 0, m_center};
	int region = regions.RegionAt(body);
	if (region >= 0 && region != m_body_region) {
		m_body_region = region;
		m_body_environment = regions.EnvironmentAt(body);
	}
	Vec3 feet = m_feet + Vec3{0, 0, 0.25f};
	region = regions.RegionAt(feet);
	if (region >= 0 && region != m_feet_region) {
		m_feet_region = region;
		m_feet_environment = regions.EnvironmentAt(feet);
	}
}

void SpawnActor::UpdateArena(const ZoneScene &scene)
{
	const ZoneRegions &regions = scene.Regions();
	if (regions.Empty())
		return;
	Vec3 feet = m_feet + Vec3{0, 0, 0.25f};
	int region = regions.RegionAt(feet);
	if (region >= 0 && region != m_arena_region) {
		m_arena_region = region;
		m_arena = regions.FeetAt(feet).arena;
	}
}

float SpawnActor::TakeLanding(bool &in_water)
{
	float landing = m_landing;
	in_water = m_landing_wet;
	m_landing = 0;
	return landing;
}

void SpawnActor::Animate(const ZoneSpawn &spawn, const CharacterModel &model, float ms, uint64_t now_ms)
{
	m_played.clear();
	bool dead = spawn.npc == 2 || spawn.npc == 3;
	if (!m_animated) {
		// Seen for the first time: already lying, sitting or ducking, at the end of getting there.
		m_animated = true;
		m_stance = spawn.stance;
		m_dead = dead;
		m_action_serial = spawn.action_serial;
		int id = dead || spawn.stance == 115 ? Anim::Death
		       : spawn.stance == 110        ? Anim::SitDown
		       : spawn.stance == 111        ? Anim::Crouch
		       : spawn.stance == 105        ? Anim::Kneel
		                                    : 0;
		if (id && Play(spawn, model, id, dead ? Kind::Dead : Kind::Transition, End::Hold, false, 1, Forced))
			m_ms = model.AnimationMs(AnimationCode(m_animation));
	}
	if (dead != m_dead) {
		// OP_Death: they fall over (EQPlayer::IDied); a corpse that isn't one any more gets up.
		m_dead = dead;
		if (dead)
			Play(spawn, model, Anim::Death, Kind::Dead, End::Hold, false, 1, Forced);
		else
			m_kind = Kind::Base;
	}
	if (spawn.stance != m_stance) {
		// EQPlayer::ChangeStance: standing up plays getting down backwards.
		uint8_t from = m_stance;
		m_stance = spawn.stance;
		switch (spawn.stance) {
		case 100:
			if (from == 111)
				Play(spawn, model, Anim::Crouch, Kind::Transition, End::Once, true, 1, Forced);
			else if (from == 105 || m_animation == Anim::Kneel)
				Play(spawn, model, Anim::Kneel, Kind::Transition, End::Once, true, 1, Forced);
			else if (from != 102)
				Play(spawn, model, Anim::SitDown, Kind::Transition, End::Once, true, 1, Forced);
			break;
		case 105: Play(spawn, model, Anim::Kneel, Kind::Transition, End::Hold, false, 1, Forced); break;
		case 110: Play(spawn, model, Anim::SitDown, Kind::Transition, End::Hold, false, 1, Forced); break;
		case 111:
			if (m_animation != Anim::Crouch && m_animation != Anim::CrouchWalk)
				Play(spawn, model, Anim::Crouch, Kind::Transition, End::Hold, false, 1, Forced);
			break;
		case 115:
			if (m_animation != Anim::Death)
				Play(spawn, model, Anim::Death, Kind::Transition, End::Hold, false, 1, Forced);
			break;
		}
	}
	if (spawn.action_serial != m_action_serial) {
		// OP_Animation: PlayAnimationTrack(spawn, id, 1, 0, speed, 1), each that came in turn (two
		// swings in a frame: the second waits for the first). One no longer in the history has gone.
		const uint32_t count = std::min(spawn.action_serial - m_action_serial, ZoneSpawn::ActionHistory);
		for (uint32_t serial = spawn.action_serial - count + 1; count && serial != spawn.action_serial + 1; ++serial) {
			const ZoneSpawn::Action &action = spawn.actions[serial % ZoneSpawn::ActionHistory];
			const bool kept = action.serial == serial;
			if (!kept && serial != spawn.action_serial)
				continue;
			int id = kept ? action.id : spawn.action;
			float speed = kept ? action.speed : spawn.action_speed;
			if (!m_dead)
				Act(spawn, model, id, speed > 0 ? speed : 1);
		}
		m_action_serial = spawn.action_serial;
	}

	ProcessAnimation(spawn, model, now_ms);

	m_ms += ms * m_rate;
	m_legs_ms += ms * m_legs_rate;
	m_fade_ms += ms;
	if (m_end == End::Once && m_kind != Kind::Base && Finished(model))
		m_kind = Kind::Base; // done: the next pick replaces it
}

void SpawnActor::ProcessAnimation(const ZoneSpawn &spawn, const CharacterModel &model, uint64_t now_ms)
{
	const int legs = m_kind == Kind::Action ? m_legs : 0; // what they were at, as the action ends
	m_legs = 0;
	if (m_kind == Kind::Dead)
		return;
	if (m_kind == Kind::Action && !Finished(model)) {
		// isKeyEventValid: moving off cuts an emote short; an attack or a cast plays out, over the
		// legs' walk for the ones that leave them free.
		bool moving = !m_stationary && !m_riding && !Swimming(m_body_environment) &&
		              (std::fabs(m_velocity.x) >= 0.001f || std::fabs(m_velocity.y) >= 0.001f);
		if (!moving || !IsInterruptibleAnimation(m_animation)) {
			if (moving) {
				// The walk asked for and refused: a swing waiting is dropped (DeferAnimation).
				m_deferred = DeferAnimation(Anim::Walk, m_deferred);
				m_legs = legs;
				MoveLegs(spawn, model);
			}
			return;
		}
	}
	if (m_riding) {
		Play(spawn, model, m_riding, Kind::Base, End::Loop, false, 1, Ungated);
		return;
	}
	bool body_wet = Swimming(m_body_environment);
	bool feet_wet = Swimming(m_feet_environment);
	bool crouching = spawn.stance == 111;
	float across = std::sqrt(m_velocity.x * m_velocity.x + m_velocity.y * m_velocity.y);
	// Each pick at ProcessAnimation's priority (PlayAnimationTrack's last argument): Play's
	// TakesOverTrack lets what plays go round first where it says, so a jump, a shuffle, a fidget and
	// a stance's transition play out, and a run started goes round once before the idle takes over.
	int id = -1;
	Kind kind = Kind::Base;
	End end = End::Loop;
	bool reversed = false;
	float rate = 1;
	int priority = 1;
	if (m_stationary) {
		priority = 0;
		if (body_wet && spawn.race != 24 && spawn.race != 61 && spawn.race != 74)
			id = Anim::TreadWater;
		else if (m_turning) {
			// Turning on the spot shuffles, one way or the other.
			priority = 1;
			if (spawn.race == 49) {
				id = Anim::RunJump;
				rate = 1.5f;
				kind = Kind::Transition;
				end = End::Once;
			}
			else {
				if (m_heading_speed == 0)
					return;
				reversed = m_heading_speed > 0;
				id = crouching ? Anim::CrouchWalk : Anim::Shuffle;
				// Played out once the turn's over (PlayAnimationTrack2 lets the idle wait for it).
				kind = Kind::Transition;
				end = End::Once;
			}
		}
		else if (crouching && m_animation == Anim::CrouchWalk && (m_kind == Kind::Base || Finished(model))) {
			// Done walking or turning, ducked: L08 at a rate of 10000, straight to its end.
			if (Play(spawn, model, Anim::Crouch, Kind::Base, End::Hold, false, 1, Forced))
				m_ms = model.AnimationMs(AnimationCode(m_animation));
			return;
		}
		else if (now_ms - m_fidget_ms > 1000) {
			// Once a second, standing about: a fidget one time in four (pets one in a hundred).
			if (crouching)
				return;
			m_random = m_random * 1664525u + 1013904223u;
			int roll = static_cast<int>((m_random >> 8) % 100) + 1;
			m_fidget_ms = now_ms;
			if (!IsStandingAnimation(m_animation) || auto_attack)
				return;
			if (roll <= (spawn.pet_owner != 0 ? 99 : 75))
				id = Anim::Idle;
			else {
				// Taken only on the frame a round of the idle ends (it starts over the frame after).
				id = Anim::Fidget;
				kind = Kind::Fidget;
				end = End::Once;
				if (m_npc && (spawn.race == 49 || spawn.race == 158 || spawn.race == 196))
					rate = 1.5f;
			}
		}
		else {
			if (crouching || m_animation == Anim::Swim || m_animation == Anim::TreadWater)
				return;
			id = Anim::Idle;
		}
	}
	else {
		m_fidget_ms = 0;
		if (across >= 0.001f) {
			rate = across * 0.5f + 1;
			if (!body_wet) {
				// Walking, or running when faster than the walk; jumping and falling in the air.
				float walk = spawn.race == 216 ? (spawn.walk_speed + spawn.run_speed) * 0.5f : spawn.walk_speed;
				if (!feet_wet) {
					id = crouching ? Anim::CrouchWalk : Anim::Walk;
					if (m_velocity.z >= JumpHeight) {
						id = Anim::RunJump;
						end = End::Hold;
						rate = 1;
					}
					else if (m_velocity.z < -3.2f) {
						id = Anim::Fall;
						end = End::Hold;
					}
					else if (walk < m_speed)
						id = Anim::Run;
					else if (m_velocity.z != 0)
						priority = 0; // the walk, rising or sinking
				}
				else if (m_animation != Anim::TreadWater && m_animation != Anim::Swim)
					id = walk < m_speed ? Anim::Run : Anim::Walk;
				else
					return;
				if (m_speed < 0)
					reversed = true; // backing up
			}
			else
				id = spawn.race == 49 && m_turning ? Anim::RunJump : Anim::Swim;
		}
		else if (!body_wet) {
			if (feet_wet)
				return;
			if (m_velocity.z >= JumpHeight * 0.5f) {
				id = Anim::StandJump;
				end = End::Hold;
			}
			else if (m_velocity.z < -2.25f) {
				id = Anim::Fall;
				end = End::Hold;
			}
			else
				id = spawn.race == 49 && m_turning ? Anim::RunJump : Anim::Idle;
		}
		else {
			id = Anim::TreadWater;
			priority = 0;
		}
	}
	if (id == Anim::Idle && m_deferred != Anim::Idle && spawn.stance == 100) {
		// PlayAnimationTrack2 asked for the idle with something waiting: that plays, once, at speed 1, as
		// soon as what plays now has gone round. The next idle after it is P08 when what played before
		// it wasn't a movement animation.
		int waiting = m_deferred;
		m_deferred = IsMovementAnimation(m_animation) ? Anim::Idle : Anim::Stand2;
		if (waiting != Anim::Stand2) {
			if (TakesOverTrack(m_animation, PlayedThrough(model), waiting, priority))
				Play(spawn, model, waiting, Kind::Action, End::Once, false, 1, Forced);
			else
				m_deferred = DeferAnimation(waiting, m_deferred);
			return;
		}
		id = Anim::Stand2;
	}
	if (Play(spawn, model, id, kind, end, reversed, rate, priority) && legs && m_animation == legs)
		m_ms = m_legs_ms; // the action's over: the walk goes on from where the legs are
}

void SpawnActor::Act(const ZoneSpawn &spawn, const CharacterModel &model, int id, float rate)
{
	if (std::exchange(force_next_action, false) || TakesOverTrack(m_animation, PlayedThrough(model), id, 1))
		Play(spawn, model, id, Kind::Action, End::Once, false, rate, Forced);
	else
		m_deferred = DeferAnimation(id, m_deferred);
}

void SpawnActor::MoveLegs(const ZoneSpawn &spawn, const CharacterModel &model)
{
	// PlayAnimationTrack2 on a humanoid (body type 1) playing one of those: ProcessAnimation's walk or
	// run goes to the lower bones alone. Eqgame starts the walk over as the action starts and holds the
	// first one it took till the action ends; ours goes on, and follows the speed.
	int was = m_legs;
	m_legs = 0;
	if (spawn.body_type != 1 || !IsUpperBodyAnimation(m_animation) || spawn.stance != 100)
		return;
	float walk = spawn.race == 216 ? (spawn.walk_speed + spawn.run_speed) * 0.5f : spawn.walk_speed;
	int id = walk < m_speed ? Anim::Run : Anim::Walk;
	if (!model.HasAnimation(AnimationCode(id)))
		id = FallbackAnimation(id, spawn.race);
	if (!model.HasAnimation(AnimationCode(id)))
		return;
	if (was != id)
		m_legs_ms = 0;
	float across = std::sqrt(m_velocity.x * m_velocity.x + m_velocity.y * m_velocity.y);
	m_legs = id;
	m_legs_reversed = m_speed < 0;
	m_legs_rate = render::AnimationRate(id, across * 0.5f + 1, model.Luclin(), model.Variation(), spawn.race, spawn.gender);
}

uint64_t SpawnActor::LegsTime(const CharacterModel &model) const
{
	double length = model.AnimationMs(AnimationCode(m_legs));
	if (m_legs == 0 || length <= 0)
		return 0;
	double t = std::fmod(m_legs_ms, length);
	return static_cast<uint64_t>(m_legs_reversed ? std::max(length - 1 - t, 0.0) : t);
}

bool SpawnActor::Play(const ZoneSpawn &spawn, const CharacterModel &model, int id, Kind kind, End end, bool reversed,
	float rate, int priority)
{
	// The dead, the feigning and the unconscious only fall over.
	if ((spawn.hp < 1 || spawn.stance == 115 || spawn.stance == 120) && id != Anim::Death && spawn.hp < 10)
		return false;
	// Sitting: the sitting idle and fidget; no casting gestures.
	if (spawn.stance == 110) {
		if ((id == Anim::Fidget || id == Anim::Fidget2) && spawn.race != 60)
			id = Anim::SitFidget;
		else if ((id == Anim::Idle || id == Anim::Stand2) && spawn.race != 60)
			id = Anim::Sitting;
		else if (id == Anim::Fidget || id == Anim::Idle)
			return false;
		else if (id >= 39 && id <= 41)
			return false;
	}
	auto has = [&](int a) { return model.HasAnimation(AnimationCode(a)); };
	if (!has(id)) {
		if (id == Anim::Sitting || id == Anim::SitFidget)
			return false; // sitting down stays where it ended
		id = FallbackAnimation(id, spawn.race);
		if (!has(id))
			id = Anim::Idle;
	}
	if (int variant = render::StandingVariant(id, m_animation); has(variant))
		id = variant;
	if (spawn.stance != 100 && (id == Anim::Idle || id == Anim::Shuffle || id == Anim::Stand2 || id == Anim::Fidget ||
								   id == Anim::Fidget2 || (id > 11 && id < 16)))
		return false;
	// PlayAnimationTrack2's speeds (a Luclin model's, and a few old models play slower).
	rate = render::AnimationRate(id, rate, model.Luclin(), model.Variation(), spawn.race, spawn.gender);
	if (priority >= 0) {
		// isKeyEventValid and the cycle count: refused, what plays goes on (a swing waiting is dropped
		// by a walk refused). Taken, the same looping track only changes speed and way (t3dSetDagSpeed,
		// t3dSetDagReverse); an idle, the crouch walk and what plays once start over.
		if (!TakesOverTrack(m_animation, PlayedThrough(model), id, priority)) {
			m_deferred = DeferAnimation(id, m_deferred);
			return false;
		}
		m_played.push_back(id); // CDisplay_PlayAnimationSound, for every track taken
		if (id == m_animation && end == End::Loop && !IsStandingAnimation(id) && id != Anim::CrouchWalk) {
			m_rate = rate;
			m_reversed = reversed;
			m_kind = kind;
			return true;
		}
	}
	else {
		m_played.push_back(id);
		if (priority == Ungated && id == m_animation && reversed == m_reversed && !(m_end == End::Once && Finished(model))) {
			m_rate = rate;
			m_kind = kind;
			return true;
		}
	}
	if (m_has_track) {
		// t3dDagFadeToNewTrack: from the pose it's in now, held, over the next 100 ms.
		m_fade.animation = AnimationCode(m_animation);
		m_fade.time_ms = AnimationTime(model);
		m_fade.loop = AnimationLoops();
		m_fade.legs = m_legs ? AnimationCode(m_legs) : "";
		m_fade.legs_ms = LegsTime(model);
		m_fade_ms = 0;
	}
	m_has_track = true;
	if (kind == Kind::Action) {
		// Taken up in mid-stride: the legs go on from there (MoveLegs).
		if (m_animation == Anim::Walk || m_animation == Anim::Run) {
			m_legs = m_animation;
			m_legs_ms = m_ms;
		}
	}
	m_animation = id;
	m_kind = kind;
	m_end = end;
	m_reversed = reversed;
	m_rate = rate;
	m_ms = 0;
	return true;
}

bool SpawnActor::Finished(const CharacterModel &model) const
{
	return m_end != End::Loop && PlayedThrough(model);
}

bool SpawnActor::PlayedThrough(const CharacterModel &model) const
{
	// t3dGetDagNumCycles: a looping track's round is done as it wraps, one played once (or held) as it
	// reaches its last frame.
	const std::string code = AnimationCode(m_animation);
	return m_ms >= (m_end == End::Loop ? model.AnimationMs(code) : model.AnimationOnceMs(code));
}

render::PoseLayers SpawnActor::Layers(const CharacterModel &model) const
{
	render::PoseLayers layers;
	if (m_legs) {
		layers.legs = AnimationCode(m_legs);
		layers.legs_ms = LegsTime(model);
	}
	if (m_fade_ms < static_cast<float>(TrackFadeMs) && !m_fade.animation.empty()) {
		layers.fade = m_fade;
		layers.fade.weight = 1 - m_fade_ms / static_cast<float>(TrackFadeMs);
	}
	return layers;
}

uint64_t SpawnActor::AnimationTime(const CharacterModel &model) const
{
	double length = model.AnimationMs(AnimationCode(m_animation));
	if (length <= 0)
		return 0;
	// One that doesn't loop stops on its last frame (and a reversed one on its first: frame f drawn as
	// n - 1 - f, t3dSetDagReverse).
	if (m_end != End::Loop) {
		double last = model.AnimationOnceMs(AnimationCode(m_animation));
		double t = std::min(m_ms, last);
		return static_cast<uint64_t>(m_reversed ? last - t : t);
	}
	double t = std::fmod(m_ms, length);
	if (m_reversed)
		t = std::max(length - 1 - t, 0.0);
	return static_cast<uint64_t>(t);
}

int SurfacePitchType(int race, uint8_t stance)
{
	if (stance == 115 || stance == 120)
		return 3;
	switch (race) {
	case 22: case 31: case 36: case 37: case 38: case 57: case 80: case 84: case 91: case 129: case 145: case 149:
	case 201: case 203: case 223: case 233: case 244: case 246: case 259: case 276: case 281: case 302: case 316:
	case 326: case 327:
		return 3;
	case 14: case 16: case 41: case 42: case 43: case 48: case 49: case 50: case 63: case 76: case 83: case 87:
	case 107: case 119: case 120: case 121: case 122: case 124: case 135: case 158: case 196: case 199: case 200:
	case 206: case 216: case 217: case 221: case 232: case 241: case 245: case 273: case 280: case 282: case 287:
	case 297: case 304: case 305: case 314: case 319: case 321:
		return 2;
	default:
		return 1;
	}
}

render::Quat SurfaceTilt(int type, float heading, const render::Vec3 &n)
{
	if (type < 2)
		return {};
	// The floor's side axis (normal x heading), and the slope's rise along the heading (pitch) and,
	// for type 3, the side axis's rise (roll).
	float h = render::HeadingToRadians(heading);
	float ch = std::cos(h), sh = std::sin(h);
	float a = -sh * n.z, b = ch * n.z, f = sh * n.x - ch * n.y;
	float length = a * a + b * b + f * f;
	if (length != 0) {
		float inverse = 1 / std::sqrt(length);
		a *= inverse;
		b *= inverse;
		f *= inverse;
	}
	float rise = a * n.y - b * n.x;
	float pitch = rise == 0 ? 0 : std::asin(std::clamp(rise, -1.0f, 1.0f));
	float roll = type == 3 && f != 0 ? std::asin(std::clamp(f, -1.0f, 1.0f)) : 0;
	return render::AxisAngle({0, 1, 0}, -pitch) * render::AxisAngle({1, 0, 0}, roll);
}
