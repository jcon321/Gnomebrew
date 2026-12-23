#include "player_movement.h"

#include "vehicle.h"
#include "zone_scene.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
	constexpr float GroundFriction = 0.625f; // MovementFriction1
	constexpr float GroundControl = 0.8f;    // MovementFriction2
	constexpr float AirFriction = 0.99f;
	constexpr float JumpHeightModifier = 1.35f; // EQPlayer::SetHeights
	constexpr float MaxTurnRate = 12;           // heading units per tick
	constexpr float MaxHorseTurnRate = 8;      // on a horse
	constexpr float JumpCooldownMs = 1500;      // ProcessControls: since the last jump
	constexpr float JumpWindUpMs = 500;         // DoMainLoop: how long a press stays armed
	// process_physics applies the friction once a frame, not once a tick, so the real client
	// stops (and gets up to speed) quicker the faster it draws, and jumps a little lower. We
	// play like it does at 60 frames a second, a third of a tick each; the top speed doesn't
	// change.
	constexpr float FrameTicks = 1.0f / 3;
	constexpr float BodyHeight = 0.625f; // ModelHeightOffset: 5/8 of the height above the feet, where the server's z is

	float WrapHeading(float heading)
	{
		heading = std::fmod(heading, 512.0f);
		return heading < 0 ? heading + 512 : heading;
	}

	render::Vec3 Along(float heading, float amount)
	{
		float a = render::HeadingToRadians(heading);
		return {std::cos(a) * amount, std::sin(a) * amount, 0};
	}
}

void PlayerMovement::Place(const render::Vec3 &feet, float heading, float height, float walk_speed, float run_speed, float gravity)
{
	m_feet = feet;
	m_heading = WrapHeading(heading);
	m_height = height > 0 ? height : 6;
	if (walk_speed > 0)
		m_walk_speed = walk_speed;
	if (run_speed > 0)
		m_run_speed = run_speed;
	m_gravity = gravity;
	m_speed = m_heading_speed = m_turn_ramp = m_strafe = 0;
	m_velocity = {};
	m_on_ground = true;
	m_eye = m_height * 0.9f;
	m_clock_ms = m_swim_jump_ms = 0;
	m_last_jump_ms = -JumpCooldownMs;
	m_jump_armed = m_crouching = false;
	m_feet_region = m_body_region = m_head_region = -2;
	m_feet_environment = m_body_environment = m_head_environment = render::Environment::Dry;
	m_slippery = m_was_swimming = false;
	m_zone_line.clear();
	m_vehicle = 0;
	m_floor_z = m_feet.z; // put on the floor
	m_climbing = false; // DoTeleportB, MoveLocalPlayerToSafeCoords
}

void PlayerMovement::Carry(const VehicleMove &move)
{
	m_feet = move.Carry(m_feet);
	m_heading = move.CarryHeading(m_heading);
	m_velocity = move.Rotate(m_velocity);
}

bool PlayerMovement::MoveTo(const render::Vec3 &feet, float heading, const render::ZoneScene &scene)
{
	m_feet = feet;
	m_heading = WrapHeading(heading);
	m_speed = m_heading_speed = m_strafe = 0;
	m_velocity = {};
	float floor_z;
	render::Vec3 lift{0, 0, ModelHeightOffset() + StepHeight()};
	if (!FloorUnder(m_feet + lift, scene, floor_z, &m_vehicle)) {
		m_vehicle = 0;
		return false;
	}
	m_feet.z = m_floor_z = floor_z;
	m_on_ground = true;
	return true;
}

void PlayerMovement::PutAt(const render::Vec3 &feet, float heading, const render::ZoneScene &scene)
{
	m_feet = feet;
	m_heading = WrapHeading(heading);
	m_speed = m_heading_speed = m_strafe = 0;
	m_velocity = {};
	m_climbing = false;
	m_vehicle = 0;
	float floor_z;
	if (FloorUnder(m_feet + render::Vec3{0, 0, ModelHeightOffset() + 1}, scene, floor_z, &m_vehicle))
		m_floor_z = floor_z;
	else
		m_vehicle = 0;
	m_on_ground = m_feet.z <= m_floor_z + 0.001f;
	if (m_feet.z < m_floor_z)
		m_feet.z = m_floor_z;
}

bool PlayerMovement::TakeArenaEntered()
{
	return std::exchange(m_arena_entered, false);
}

std::string PlayerMovement::TakeZoneLine()
{
	return std::exchange(m_zone_line, {});
}

void MouseTurnSpeed::Step(float turned, float ms)
{
	if (ms <= 0)
		return;
	const float speed = turned / (ms * 0.02f);
	m_still_ms = turned != 0 ? 0 : m_still_ms + ms;
	if (m_still_ms >= StillMs)
		m_speed = 0;
	else if (turned != 0 && speed * m_speed <= 0)
		m_speed = speed; // starting, or the other way
	else
		m_speed += (speed - m_speed) * std::min(ms / 50, 1.0f);
}

float MouseTurnSpeed::Speed() const
{
	return m_speed == 0 ? 0 : std::copysign(std::clamp(std::fabs(m_speed), 1.0f, MaxTurnRate), m_speed);
}

void PlayerMovement::Turn(float delta)
{
	m_heading = WrapHeading(m_heading + delta);
}

bool PlayerMovement::Step(const MoveControls &controls, float ms, const render::ZoneScene &scene)
{
	// ProcessControls: forward runs or walks (swimming adds a hundredth of the skill), back walks
	// (or stays put in water); SetAccel takes effect at once.
	m_clock_ms += ms;
	m_pitch = controls.pitch;
	// A horse (pinstCharSpawn, an NPC) has no look of its own: process_physics zeroes an NPC's Pitch
	// each tick, so it swims level, and PlayAnimationTrack2 makes a horse's 64 as it plays, which
	// is what ProcessControls sees the next frame: swimming forward, it swim-jumps as if looking up.
	float jump_pitch = m_pitch;
	if (m_mounted) {
		jump_pitch = 64;
		m_pitch = 0;
	}
	bool swimming = Swimming();
	// What our buffs add (MovementSpeedModifier): a snare slows us to a crawl at most; rooted, nothing.
	// A horse gets only the snares.
	float modifier = m_mounted ? std::min(m_speed_modifier, 0.0f) : m_speed_modifier;
	bool rooted = modifier < -1000;
	// Sneaking (IsSneaking) forward goes at the sneak modifier of the walk speed, back and beside at
	// half of it, water or not. A horse doesn't sneak.
	bool sneaking = m_sneak_modifier > 0 && !m_mounted;
	// Crouched (stance 111), not sneaking: half the walk speed forward and back.
	bool crouched = !sneaking && Crouching();
	float speed = 0;
	if (controls.forward && !controls.back) {
		if (sneaking)
			speed = m_sneak_modifier * m_walk_speed + modifier;
		else if (crouched)
			speed = m_walk_speed * 0.5f + modifier;
		else
			speed = (controls.run ? m_run_speed : m_walk_speed) + (swimming ? m_swim_skill * 0.01f : 0) + modifier;
		speed = rooted ? 0 : speed < 0 ? 0.01f : speed;
	}
	else if (controls.back && !controls.forward) {
		speed = (sneaking || crouched ? -m_walk_speed * 0.5f : swimming ? 0 : -m_walk_speed) - modifier;
		speed = rooted ? 0 : speed > 0 ? -0.01f : speed;
	}
	float ticks = std::min(ms * 0.02f, 3.0f);
	if (!m_mounted || rooted)
		m_speed = speed;
	else if (speed > m_speed)
		m_speed = std::min(speed, m_speed + 0.02f * ticks); // SetAccel with a Rider
	else
		m_speed = std::max(speed, m_speed - 0.03f * ticks);

	int direction = (controls.left ? 1 : 0) - (controls.right ? 1 : 0);
	m_strafe = 0;
	if (controls.strafe && direction != 0) {
		// process_physics: half the run (or walk) speed beside the forward push, or the strafe
		// speed (2, unencumbered) times that when standing still.
		m_strafe = direction * (controls.run && !sneaking ? m_run_speed : m_walk_speed) * 0.5f;
		if (m_speed == 0)
			m_strafe *= m_mounted ? 0.5f : 2;
		if (sneaking)
			m_strafe *= 0.5f;
		if (rooted)
			m_strafe = 0;
		direction = 0;
	}
	if (direction != 0) {
		// The real client adds one per frame: at 60 frames a second, three a tick.
		m_turn_ramp = std::min(m_turn_ramp + ticks / FrameTicks, m_mounted ? MaxHorseTurnRate : MaxTurnRate);
		m_heading_speed = direction * std::max(1.0f, std::floor(m_turn_ramp));
	}
	else
		m_turn_ramp = m_heading_speed = 0;

	// DoSwimJump: swimming forward and looking up, every 1.5 s, climbs out where it isn't water ahead.
	if (swimming && m_speed > 0 && jump_pitch > 0 && m_clock_ms > m_swim_jump_ms) {
		m_swim_jump_ms = m_clock_ms + 1500;
		if (CanSwimJump(scene)) {
			m_velocity.z += 3 * 2.5f * JumpHeightModifier;
			m_velocity += Along(m_heading, 0.5f);
		}
	}

	// ProcessControls: a press on the ground, out of the water, 1.5 s after the last jump arms one.
	if (controls.jump && !swimming && !m_mounted && m_levitation == 0 && !m_jump_armed && m_on_ground &&
	    m_clock_ms - m_last_jump_ms > JumpCooldownMs) {
		m_jump_armed = true;
		m_jump_armed_ms = m_clock_ms;
	}
	// DoMainLoop: for half a second, moving forward jumps at once, pushed along the heading, and
	// standing still crouches; then the crouch stands back up and jumps straight up. Backing up
	// calls it off and leaves us crouched (ducking). A jump stands a duck up.
	bool jumped = false;
	if (m_jump_armed) {
		bool push = false;
		if (m_clock_ms - m_jump_armed_ms < JumpWindUpMs) {
			if (m_speed > 0) {
				m_jump_armed = m_crouching = m_ducking = false;
				jumped = m_on_ground;
				push = true;
			}
			else if (m_speed < 0) {
				m_ducking = m_ducking || m_crouching;
				m_jump_armed = m_crouching = false;
			}
			else
				m_crouching = true;
		}
		else {
			m_jump_armed = false;
			jumped = (m_crouching || m_ducking) && m_on_ground;
			m_crouching = m_ducking = false;
		}
		if (jumped) {
			m_velocity.z += 1.65f * JumpHeightModifier;
			if (push)
				m_velocity += Along(m_heading, 1.0f); // push_along_heading(1)
			m_on_ground = false;
			m_last_jump_ms = m_clock_ms;
		}
	}

	// A frame (at 60 a second) at most per step: water damps a lot each frame, and collision
	// sees every stretch of the move.
	while (ticks > 0) {
		float step = std::min(ticks, FrameTicks);
		Tick(step, scene);
		ticks -= step;
	}
	return jumped;
}

void PlayerMovement::Tick(float t, const render::ZoneScene &scene)
{
	m_heading = WrapHeading(m_heading + t * m_heading_speed);

	// process_physics: gravity, then damping and the push along the heading (and in water, or
	// with no gravity, up or down the way we look).
	bool swimming = Swimming();
	bool climbing = m_climbing;
	// IsAffectedByGravity: SetNoGrav's, LevitationState 3's only in water (bodyEnvironmentChange);
	// none on a ladder.
	bool gravity = !climbing && (m_levitation == 0 || (m_levitation == 3 && !swimming));
	if (gravity)
		m_velocity.z -= m_gravity * t;
	float friction = AirFriction, control = 0, rise_friction = AirFriction, rise_control = 0;
	if (!gravity) {
		// process_physics' 0x189 == 6 (a ladder) and no gravity: the push 0.8 of itself, the rise
		// too; 0.625 of the motion kept.
		friction = rise_friction = GroundFriction;
		control = rise_control = GroundControl;
		if (!climbing && m_levitation == 2) {
			// Levitating: water's damping in water (but a rowboat's), and above the top of what's
			// under us (FindZoneTopZ from ActorInfo's Z) past 15 we sink toward it (a rowboat
			// down to 0.4 over), off MovementSpeedZ before the damping.
			if (swimming && m_race != 141) {
				bool thick = m_body_environment == render::Environment::Slime || m_body_environment == render::Environment::Lava ||
				             m_body_environment == render::Environment::VWater;
				friction = thick ? 0.94f : 0.95f;
				control = thick ? 0.02f : 0.025f;
				rise_friction = thick ? 0.15f : 0.2f;
			}
			if (m_floor_z > -1e26f) {
				float over = m_feet.z + ModelHeightOffset() - FindZoneTopZ(scene.Regions(), {m_feet.x, m_feet.y, m_floor_z});
				if (over > 15 || m_race == 141)
					m_velocity.z -= BoatLevitation::Sink(over, m_speed != 0, t);
			}
		}
	}
	else if (swimming) {
		bool thick = m_body_environment == render::Environment::Slime || m_body_environment == render::Environment::Lava ||
		             m_body_environment == render::Environment::VWater;
		friction = thick ? 0.94f : 0.95f;
		control = thick ? 0.02f : 0.025f;
		rise_friction = thick ? 0.15f : 0.2f;
		rise_control = 0.8f;
	}
	else if (m_on_ground) {
		friction = m_slippery ? 0.99f : GroundFriction;
		control = m_slippery ? 0.02f : GroundControl;
	}
	float frames = t / FrameTicks;
	float keep = std::pow(friction, frames);
	float scale = control * (1 - keep) / (1 - friction);
	render::Vec3 push = Along(m_heading, m_speed * scale) + Along(m_heading + 128, m_strafe * scale);
	m_velocity.x = m_velocity.x * keep + push.x;
	m_velocity.y = m_velocity.y * keep + push.y;
	float rise_keep = std::pow(rise_friction, frames);
	float rise = m_speed != 0 && m_pitch != 0 ? m_speed * std::sin(render::HeadingToRadians(m_pitch)) : 0;
	if (m_levitation == 2 && !swimming && rise > 0)
		rise = 0; // levitating out of water, looking up doesn't take us up (down it does)
	m_velocity.z = m_velocity.z * rise_keep + rise * rise_control * (1 - rise_keep) / (1 - rise_friction);
	// Out of the water but still swimming's animation: a slow rise stops (no popping up at the surface).
	if (!swimming && m_was_swimming && m_velocity.z > 0 && m_velocity.z < 1)
		m_velocity.z = 0;
	if (m_on_ground && m_speed == 0 && m_strafe == 0 && !swimming) {
		if (std::fabs(m_velocity.x) < 0.01f)
			m_velocity.x = 0;
		if (std::fabs(m_velocity.y) < 0.01f)
			m_velocity.y = 0;
	}

	// process_physics: the levitation's bob (LevitationMovementCounter, LevitationSize 16 and
	// LevitationMovementModifier 0.1, EQPMInfo's), then the drunken stagger, after the motion and
	// before MovePlayer's collision.
	render::Vec3 move = m_velocity * t;
	if (m_levitation_counter >= 0) {
		if (m_levitation_counter > 0x200)
			m_levitation_counter = 0;
		move.z += std::sin(render::HeadingToRadians(m_levitation_counter)) * 0.1f * t;
		m_levitation_counter += 16 * frames;
	}
	if (m_drunk_counter >= 0 && !m_mounted && (m_velocity.x != 0 || m_velocity.y != 0)) {
		if (m_drunk_counter > 0x200)
			m_drunk_counter = 0;
		move += Along(m_heading + 128, std::sin(render::HeadingToRadians(m_drunk_counter)) * m_drunk_modifier * frames);
		m_drunk_counter += m_drunk_size * frames;
	}

	// CDisplay::MovePlayer: the actor's sphere, lifted by the step height, sweeps from where we
	// were to where the velocity takes us, sliding along what it meets; then the feet go onto
	// the floor below the lifted center (DoFloorCheck, PutPlayerOnFloor). So anything lower than
	// the sphere's bottom is walked onto, and a wall doesn't take the velocity: pressed against a
	// ledge we keep pushing at it, and a jump or a swim jump carries us over once we clear it.
	// MovePlayer, before its collision: process_physics moved us a thousandth or more on any axis
	// from the actor's location (t3dGetActorLocation: where the last frame left us), and the climb
	// is over. Only holding still keeps it.
	if (climbing && (std::fabs(move.x) >= 0.001f || std::fabs(move.y) >= 0.001f || std::fabs(move.z) >= 0.001f))
		m_climbing = false;
	render::Vec3 before = m_feet;
	render::Vec3 lift{0, 0, ModelHeightOffset() + StepHeight()};
	render::Vec3 center = Sweep(m_feet + lift, move, scene);
	// Where the move took us (the lifted center) outside every region, or CanIFitHere not there:
	// the move's undone and the motion stopped.
	bool outside = !scene.Regions().Empty() && scene.Regions().RegionAt(center) < 0;
	if (outside || !CanIFitHere(center - lift, scene, false)) {
		center = before + lift;
		m_velocity = {0, 0, 0};
	}
	render::Vec3 feet = center - lift;
	// DoFloorCheck: AttachedEntity cleared, then the boat the drop lands on, if any; with nothing
	// below, ActorInfo's Z keeps the last floor (PutPlayerOnFloor holds us up at it, and above it
	// we fall to it).
	if (!FloorUnder(center, scene, m_floor_z, &m_vehicle, &m_floor_normal))
		m_vehicle = 0;
	float floor_z = m_floor_z;
	float z = feet.z;
	// Walking down a slope or a step keeps us on the ground instead of falling off each edge (with
	// gravity: nothing pulls a levitation's bob down).
	float step_down = std::max(1.0f, m_height * 0.4f);
	if (gravity && m_on_ground && !swimming && m_velocity.z <= 0 && floor_z >= z - step_down)
		z = floor_z;
	if (z <= floor_z + 0.001f) {
		z = floor_z;
		if (m_velocity.z < m_landing) {
			m_landing = m_velocity.z;
			m_landing_wet = swimming;
		}
		if (m_velocity.z < 0)
			m_velocity.z = 0;
		m_on_ground = true;
	}
	else
		m_on_ground = false;
	feet.z = z;
	// Our height not changed (within a thousandth) by the move: falling faster than 1 a tick is
	// held to 1, so we don't come off a ledge we were stuck on at what built up meanwhile.
	if (std::fabs(before.z - feet.z) < 0.001f && m_velocity.z < -1)
		m_velocity.z = -1;
	m_feet = feet;
	m_was_swimming = swimming;
	UpdateEnvironment(scene);
}

void PlayerMovement::SetLevitation(uint8_t state)
{
	if (state == m_levitation)
		return;
	m_levitation = state;
	m_levitation_counter = state == 2 ? 1 : -1;
}

void PlayerMovement::SetDrunkMovement(bool on, float modifier, int size)
{
	if (!on)
		m_drunk_counter = -1;
	else if (m_drunk_counter < 0)
		m_drunk_counter = 0;
	m_drunk_modifier = modifier;
	m_drunk_size = size;
}

void PlayerMovement::DrunkNudge()
{
	if (m_velocity.y == 0)
		m_velocity.y = 0.001f;
	if (m_velocity.x == 0)
		m_velocity.x = 0.001f;
}

void PlayerMovement::UpdateEnvironment(const render::ZoneScene &scene)
{
	// MovePlayer looks again when a sample point's region changes, and keeps what it had
	// outside every region.
	const render::ZoneRegions &regions = scene.Regions();
	if (regions.Empty())
		return;
	render::Vec3 feet = m_feet + render::Vec3{0, 0, 0.25f};
	int region = regions.RegionAt(feet);
	if (region >= 0 && region != m_feet_region) {
		// Not where we were put: a zone-in point inside a zone line mustn't send us straight back.
		bool placed_here = m_feet_region == -2;
		m_feet_region = region;
		render::ZoneRegions::Feet info = regions.FeetAt(feet);
		m_feet_environment = info.environment;
		m_slippery = info.slippery;
		if (!info.zone_line.empty() && !placed_here)
			m_zone_line = info.zone_line;
		m_arena = info.arena;
		if (m_arena && region != m_arena_region)
			m_arena_entered = true; // eqstr 12009, at each of its regions
		m_arena_region = region;
	}
	render::Vec3 body = m_feet + render::Vec3{0, 0, ModelHeightOffset()};
	region = regions.RegionAt(body);
	if (region >= 0 && region != m_body_region) {
		m_body_region = region;
		m_body_environment = regions.EnvironmentAt(body);
	}
	render::Vec3 eyes = m_feet + render::Vec3{0, 0, m_eye};
	region = regions.RegionAt(eyes);
	if (region >= 0 && region != m_head_region) {
		m_head_region = region;
		m_head_environment = regions.EnvironmentAt(eyes);
	}
}

bool PlayerMovement::CanSwimJump(const render::ZoneScene &scene) const
{
	// CDisplay::GetEnvironment(player): ModelHeightOffset ahead, a unit under the body; no
	// region or a dry one there means the edge.
	float body = ModelHeightOffset();
	render::Vec3 ahead = m_feet + Along(m_heading, body) + render::Vec3{0, 0, body - 1};
	int region = scene.Regions().RegionAt(ahead);
	return region < 0 || scene.Regions().EnvironmentAt(ahead) == render::Environment::Dry;
}

float PlayerMovement::StepHeight() const
{
	// MovePlayer's lift: none ducking (a standing jump's wind-up too); barbarians, trolls and
	// ogres half their ModelHeightOffset, the rest three quarters, and 5.4375 at most.
	if (m_crouching)
		return 0;
	float offset = ModelHeightOffset();
	if (m_race == 2 || m_race == 9 || m_race == 10)
		return offset * 0.5f;
	return offset < 7.25f ? offset * 0.75f : 5.4375f;
}

float PlayerMovement::Radius() const
{
	// CreatePlayerActor: a player's sphere is half its ModelHeightOffset, wider for the short races.
	float radius = ModelHeightOffset() * 0.5f;
	switch (m_race) {
	case 8:  // dwarf
	case 11: // halfling
		return radius * 1.5f;
	case 9: // troll
		return radius * 0.9f;
	case 10: // ogre
		return radius * 0.8f;
	case 12:  // gnome
	case 216: // horse
		return radius * 2;
	default:
		return radius;
	}
}

render::Vec3 PlayerMovement::Sweep(const render::Vec3 &start, render::Vec3 move, const render::ZoneScene &scene) const
{
	// s3dCollideActorWithWorld, then ...AlongUnitDirection with what's left along the surface
	// (once in the client; a corner can take a second).
	const float radius = Radius();
	render::Vec3 center = start;
	for (int attempt = 0; attempt < 3; ++attempt) {
		if (render::Length(move) < 1e-5f)
			break;
		float fraction;
		render::Vec3 normal;
		if (!scene.SphereHit(center, center + move, radius, fraction, &normal)) {
			center += move;
			break;
		}
		// Up to the touch, just off it (the client nudges by 0.001), and slide with the rest.
		center += move * fraction + normal * 0.01f;
		render::Vec3 rest = move * (1 - fraction);
		move = rest - normal * render::Dot(rest, normal);
	}
	return center;
}

bool PlayerMovement::CanIFitHere(const render::Vec3 &feet, const render::ZoneScene &scene, bool standing)
{
	const float body = ModelHeightOffset();
	const render::Vec3 center = feet + render::Vec3{0, 0, body}; // Position.z
	float floor_z;
	if (!FloorUnder(center - render::Vec3{0, 0, 0.5f}, scene, floor_z))
		return false;
	constexpr float Top = 32767.0f, Radius = 0.5f;
	float fraction;
	m_ceiling = scene.SphereHit(center, render::Vec3{center.x, center.y, Top}, Radius, fraction)
	                ? center.z + (Top - center.z) * fraction + Radius
	                : Top + Radius;
	// The room it needs: ducking (StandingState 111) the ModelHeightOffset; a horse with a Rider
	// three times it; an actor with its own height (EQPlayer+0xf8, SetHeights' races 36 and 91:
	// three quarters of the ModelHeightOffset) that; anyone else twice it.
	float needed = body + body;
	if (!standing && Crouching())
		needed = body;
	else if (m_mounted)
		needed = body * 3.0f;
	else if (m_race == 36 || m_race == 91)
		needed = body * 0.75f;
	if (needed + floor_z + 0.5f < m_ceiling) {
		if (m_stand_latched && m_stand_latch_ms < m_clock_ms && floor_z + body + body + 0.5f < m_ceiling) {
			m_stand_latched = false;
			m_stand_latch_ms = 0;
			m_ducking = false; // ChangeStance(100)
		}
		if (needed <= m_ceiling - floor_z)
			return true;
	}
	else {
		m_stand_latched = true;
		m_stand_latch_ms = m_clock_ms + 2000;
	}
	return false;
}

bool PlayerMovement::StandUp(const render::ZoneScene &scene)
{
	if (!m_ducking)
		return true;
	const float body = ModelHeightOffset();
	if (!CanIFitHere(m_feet, scene, true) || m_ceiling - (m_feet.z + body) < body)
		return false;
	m_ducking = false;
	return true;
}

bool PlayerMovement::FloorUnder(const render::Vec3 &center, const render::ZoneScene &scene, float &floor_z,
	uint16_t *vehicle, render::Vec3 *normal) const
{
	// GetPlayerFloorHeight: a sphere a quarter of the ModelHeightOffset across, dropped from half a
	// unit over the lifted center; the floor is where its bottom comes to rest (a boat's deck too:
	// CDisplay_IsCollisionValid makes it our AttachedEntity). That callback also passes over the
	// switches it doesn't take for floors (the swinging doors among them), so an opening door
	// swings through us rather than lifting us onto it.
	float radius = std::max(ModelHeightOffset() * 0.25f, 0.1f);
	render::Vec3 from = center + render::Vec3{0, 0, 0.5f};
	// Its start outside every region (s3dGetRegionNumberFromWorldAndXYZ 0) has no floor.
	if (!scene.Regions().Empty() && scene.Regions().RegionAt(from) < 0)
		return false;
	// Down to z -32767, however far that is: the Plane of Sky's islands have only the bottom of the
	// invisible shell round the zone under their edges, and without a floor CanIFitHere undoes the
	// step off. The first 1000 on their own keep a near floor's height exact.
	constexpr float Near = 1000, Bottom = -32767;
	float fraction, depth = Near;
	render::Vec3 hit_normal{0, 0, 1};
	if (!scene.SphereHit(from, from - render::Vec3{0, 0, depth}, radius, fraction, &hit_normal, true, vehicle, true)) {
		depth = from.z - Bottom;
		if (depth <= Near || !scene.SphereHit(from, from - render::Vec3{0, 0, depth}, radius, fraction, &hit_normal, true, vehicle, true))
			return false;
	}
	if (normal)
		*normal = hit_normal.z < 0 ? hit_normal * -1.0f : hit_normal;
	floor_z = from.z - depth * fraction - radius + 0.001f;
	return true;
}

float PlayerMovement::TakeLanding(bool &in_water)
{
	float landing = m_landing;
	in_water = m_landing_wet;
	m_landing = 0;
	return landing;
}

int PlayerMovement::GetOnLadder(const render::ZoneObject &ladder, const render::ZoneScene &scene)
{
	// t3dGetActorLocation's (y, x, z, heading) is the placement's, in WLD terms as our feet are;
	// t3dGetScaledActorBoundingRadius its radius (what GetOnActor takes for its height).
	float lx = ladder.position.x, ly = ladder.position.y, lz = ladder.position.z, lh = ladder.heading;
	float height = ladder.radius * ladder.scale;
	if (m_climbing) {
		// Already on one: the heading snapped to the ladder's (HeadingDiff of 256 the other way).
		float d = std::fabs(lh - m_heading);
		if (d > 256)
			d = 512 - d;
		m_heading = d >= 256 ? WrapHeading(lh + 256) : lh;
		return 3;
	}
	// Our collision sphere's radius (at least 2) and half a unit.
	float reach = std::max(Radius(), 2.0f) + 0.5f;
	float offset = ModelHeightOffset(); // ModelHeightOffset
	float center_z = m_feet.z + offset;   // Position.z
	float top = lz + height;
	if (std::hypot(m_feet.x - lx, m_feet.y - ly) > 25) // TrueDistance with no height
		return 1;
	if (!(height * 0.7f + lz < center_z))
		return 2;
	float z = offset > 1.5f ? top - offset : 1.5f; // eqgame's own 1.5 for a body under 1.5
	float behind = WrapHeading(lh + 256);
	render::Vec3 at = render::Vec3{lx, ly, z - offset} + Along(behind, reach);
	float heading = lh;
	if (!CanIFitHere(at, scene, true)) {
		at = render::Vec3{lx, ly, z - offset} + Along(lh, reach);
		if (!CanIFitHere(at, scene, true))
			return 2;
		heading = behind;
	}
	m_feet = at;
	m_heading = heading;
	// Pushed at it (MovementSpeedY and X along the heading), no rise, stopped, climbing.
	m_velocity = Along(m_heading, reach + 2);
	m_speed = 0;
	m_climbing = true;
	m_on_ground = false;
	UpdateEnvironment(scene);
	return 0;
}
