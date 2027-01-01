#pragma once

// The 3D view in a zone, as CDisplay::StartWorldDisplay sets it up: <zone>.s3d
// with the objects from <zone>_obj.s3d and the lights.wld point lights, the
// fog and far plane from OP_NewZone (CDisplay::SetFog: the yon is the fog's
// end), the sky when the zone has one, and our own character dressed from
// OP_ZoneEntry, standing where the server put them. The weather (weather.h) draws over it: its
// particle clouds, and its fog in place of the zone's and the sky.
//
// The zone loads on a background thread; Render draws nothing until it's ready.
// Positions are the server's (x, y, z; heading 0..512 counterclockwise from north).

#include "actor_sound.h"
#include "canvas.h"
#include "character_model.h"
#include "day_light.h"
#include "grass.h"
#include "missiles.h"
#include "name_sprites.h"
#include "particles.h"
#include "player_movement.h"
#include "rasterizer.h"
#include "sky.h"
#include "spawn_actor.h"
#include "spell_effects.h"
#include "weather.h"
#include "zone_doors.h"
#include "zone_scene.h"
#include "zone_session.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>
#include <optional>
#include <string>
#include <thread>

class ZoneView
{
public:
	// eqgame's camera views (Zeal_camera_view), F9's order: 0 first person, 1 overhead (straight
	// above our head, looking down: being knocked out or dying puts us there), 2 the chase camera,
	// 3 and 4 the user cameras (somewhere round us, looking at us, moved by the camera keys and the
	// mouse).
	enum class CameraView { FirstPerson, Overhead, Chase, User1, User2 };
	static constexpr int CameraViews = 5;
	static constexpr float ChasePitch = -12; // degrees: where our chase camera starts out
	// CDisplay_default_camera's table, 7 floats a view from 0x799688 (Zeal's camera info), with
	// the view (Zeal_camera_view), F9's last (DAT_0063b8ec) and the lens (CDisplay+0x2890,
	// SetViewAngle's). They're eqgame's globals, so the front end keeps one from zone to zone.
	struct CameraSetup
	{
		struct View
		{
			float distance = 0; // +0: how far out (DoCamAi keeps it 2..200; 0 none)
			float heading = 0;  // +4: where round us, 0..512 (views 3 and 4)
			float height = 0;   // +8: over our eye (DoCamAi keeps it 0..30)
			float bearing = 0;  // +0xc: 0 the camera faces our heading, else it looks at us (get_bearing)
			float pitch = 0;    // +0x10: 512ths, -128..128; LookAtUs looks at us
			float angle = 90;   // +0x14: the lens F9 gives it (SetViewAngle)
			bool user = false;  // +0x18: the zoom, slide and mouse move it
		};
		static constexpr float LookAtUs = 0.001f; // a bearing or pitch that looks at us
		View views[CameraViews];
		CameraView view = CameraView::FirstPerson;
		CameraView default_view = CameraView::FirstPerson;
		float angle = 90; // the lens now; character select's 90 until something sets it
		CameraSetup();    // CDisplay_default_camera (English: DAT_00799770 0)
		View &Current() { return views[static_cast<int>(view)]; }
		const View &Current() const { return views[static_cast<int>(view)]; }
	};
	// The front end's setup, kept from zone to zone; without one the view has its own.
	float CurrentCameraPitch() const { return m_cam->Current().pitch; } // the view's own (the preview)
	void SetCameraSetup(CameraSetup *setup)
	{
		m_cam = setup ? setup : &m_own_camera;
		m_pitch = m_cam->view == CameraView::Chase ? ChasePitch : 0;
	}
	using Vision = ::Vision; // day_light.h
	static Vision RaceVision(uint16_t race) { return ::RaceVision(race); }

	// renderer: the GPU one, or nullptr for the software Rasterizer.
	ZoneView(std::string eq_dir, std::unique_ptr<render::Renderer> renderer = nullptr);
	~ZoneView();

	void StartLoading(const ZoneInfo &info);
	bool Loaded() const { return m_loaded; }
	// How far the loading's got, for the loading screen's bar: 0..100, and what's loading
	// (InitWorld's "Loading Character Equipment Files" and the rest, then the zone's own).
	void LoadProgress(int &percent, std::string &what) const;
	const std::string &Error() const { return m_error; } // valid once loaded
	const std::string &ZoneName() const { return m_info.short_name; }

	// Our own character: appearance (and size) and speeds from OP_ZoneEntry, the starting
	// position from the server. From then on Move() moves them.
	void SetPlayer(const render::CharacterAppearance &appearance, float walk_speed, float run_speed);
	// The Velious armor textures (VeliousTextures); before StartLoading.
	void SetVeliousTextures(bool on) { m_velious_textures = on; }
	// The Luclin player models to use (Gnomebrew.ini's UseLuclin*); before StartLoading.
	void SetLuclinModels(const render::LuclinModels &models) { m_luclin = models; }
	// Before StartLoading: the models to load into, or that are already loaded (their global files
	// Opened), shared with the zones before and after this one.
	void SetWorldModels(std::shared_ptr<render::CharacterModels> models)
	{
		if (models)
			m_models = std::move(models);
	}
	// Before StartLoading: the spell effects (and the weather's sprites) to load into, or already
	// loaded, and the sky's file, shared with the zones before and after this one.
	void SetWorldEffects(std::shared_ptr<SpellEffects> effects, std::shared_ptr<render::SkyFiles> sky)
	{
		if (effects)
			m_spell_effects = std::move(effects);
		m_sky.SetFiles(std::move(sky));
	}
	void SetPlayerPosition(float x, float y, float z, float heading);
	// Ours (bots): we're another character of this zone from now on, `id`, still and standing; SetPlayer and
	// SetPlayerPosition say the rest. Whoever we were is a spawn like any other from the next UpdateSpawns.
	void ChangePlayer(uint16_t id);
	// HitBySpell's moves (gate, the teleports, Shadow Step): there (the server's x, y and z of our
	// center), off any boat; `drop`: onto the floor under it (GetPlayerFloorHeight's, which leaves
	// it where it is with none), the center ModelHeightOffset over that.
	void SpellMove(float x, float y, float z, float heading, bool drop);
	// CDisplay::IsValidTeleport (@004af646), for Shadow Step: nothing solid from our center to there
	// (s3dCollideSphereWithWorld, a sphere of 1), no zone line there (CDisplay::GetEnvironment's out
	// flag; its return, water or lava, isn't looked at), nor at each 2 back toward us along
	// `heading` while more than 2 of `distance` is left.
	bool ValidTeleport(float x, float y, float z, float heading, float distance) const;
	void SetSwimSkill(int skill) { m_movement.SetSwimSkill(skill); } // the profile's swimming skill
	void SetSafeFallSkill(int skill) { m_safe_fall = skill; }        // for the landing sounds
	// EQPlayer::IHaveFallen for us: TakeFallDamage of the fall past 2.5, the damage it did.
	void SetFallDamage(std::function<int(float fall)> take) { m_fall_damage = std::move(take); }
	// What our buffs add to our speed (eqspa_movement_rate's MovementSpeedModifier).
	void SetSpeedModifier(float modifier) { m_movement.SetSpeedModifier(modifier); }
	// __Attack, which ProcessAnimation reads: no fidgets for anyone while it's on.
	void SetAutoAttack(bool on) { m_auto_attack = on; }
	// Our LevitationState (EQPlayer::SetNoGrav; PlayerMovement::SetLevitation), or our horse's on one.
	void SetLevitation(uint8_t state) { m_movement.SetLevitation(state); }
	// DoPassageOfTime's drunken stagger and nudge, on our own actor (not an eye we steer).
	void SetDrunkMovement(bool on, float modifier, int size) { m_movement.SetDrunkMovement(on, modifier, size); }
	void DrunkNudge() { m_movement.DrunkNudge(); }
	// Vision1 and Vision2 from our buffs and items (SPA 65 infravision, 66 ultravision: HitBySpell,
	// RemovePCAffectex's InitInnates, CanISeeInvis), over our race's.
	void SetVisionBuffs(bool infravision, bool ultravision)
	{
		m_infravision_buff = infravision;
		m_ultravision_buff = ultravision;
	}
	// CDisplay::TurnInfravisionEffectOff (@004b1559), from RemovePCAffectex's SPA 65 and 66: the
	// glow's flag off (every spawn's constant ambient 0), so SetAmbientLight turns it back on only
	// once the sky's light is under 0.53 again.
	void TurnInfravisionEffectOff() { m_infravision_glow = false; }
	// RemovePCAffectex's SPA 67: EQPlayer::headEnvironmentChange of pinstCharSpawn (the eye we
	// walk) to our own IsSwimmingUnderwater: the underwater sound as ours is again.
	void EyeHeadToOurs();
	// CDisplay::SetViewAngle (@004acaa6): the lens (SPA 87's value as it lands).
	void SetViewAngle(float angle) { m_cam->angle = angle; }
	// Blind (SPA 20 or 34 on us: ActorInfo+0x18d): RealRender_World clears the world it drew to
	// black (CDisplay::ClearScreen's eqgfx call), the windows drawn over it as ever.
	void SetBlind(bool blind) { m_blind = blind; }
	bool Blind() const { return m_blind; }
	// CDisplay::SetViewActor: whose eyes the camera sees from (Bind Sight), 0 our own.
	void SetViewActor(uint16_t id) { m_view_actor = id; }
	uint16_t ViewActor() const { return m_view_actor; }
	// A spawn there with a model to see from (SetViewActorByName's ActorInfo->ViewActor_).
	bool CanViewFrom(uint16_t id) const;
	void SetSneakModifier(float modifier) { m_movement.SetSneakModifier(modifier); }
	// The sound the doors, we and the spawns make (none when unset).
	void SetSound(audio::EqSound *sound) { m_sound = sound; }
	// The zone line (a "DRNTP..." region type) our feet stepped into since the last call, once.
	std::string TakeZoneLine() { return m_movement.TakeZoneLine(); }
	// Runs our movement up to now. Returns true when a jump started. `looking` is a mouse
	// drag being held, which keeps the chase camera where it's put while moving.
	bool Move(const MoveControls &controls, uint64_t now_ms, bool looking);
	bool Placed() const { return m_placed; }
	bool Crouching() const { return m_movement.Crouching(); } // stance 111: a jump winding up or ducking
	bool JumpWindingUp() const { return m_movement.JumpWindingUp(); }
	void Duck() { m_movement.Duck(); }                      // ExecuteCmd 10 standing
	bool StandUp() { return m_movement.StandUp(m_zone); }   // and ducking: false with no room
	void StopDucking() { m_movement.StopDucking(); }
	bool Swimming() const { return m_movement.Swimming(); }    // ActorInfo SwimmingWaterType over 4
	render::Environment HeadEnvironment() const { return m_movement.HeadEnvironment(); } // IsSwimmingUnderwater
	render::Environment BodyEnvironment() const { return m_movement.BodyEnvironment(); } // SwimmingWaterType
	// A spawn's SwimmingWaterType (ours for our id): its body's region as MovePlayer last found it,
	// the last one kept while it's outside every region; Dry until it's been in one.
	render::Environment SpawnBodyEnvironment(uint16_t id) const;
	// A spawn's arena flag (ours for our id), SwimmingUnknown2; and ours set anew since the last call.
	bool SpawnInArena(uint16_t id) const;
	bool TakeArenaEntered() { return m_movement.TakeArenaEntered(); }
	// DoFishingEvent's DoParticleEffect(2, spells.eff record 61, us, `at`, 0, 500): the hook's splash.
	void FishingSplash(const render::Vec3 &at, uint16_t caster = 0); // 0: us
	// EQPlayer::ChangeStance's animations for us: 110 sitting (P02), 105 kneeling (P05) and 115
	// lying (D05, held as a death is) go down and stay there; 100 from them gets up (kneeling's
	// P05 backwards, the others' P02), all of it, even as we move off. In first person the view
	// goes down and up with our head.
	// `already`: we're like that as we appear, with nothing played (a switch into someone sitting).
	void SetStance(uint8_t stance, bool already = false);
	bool StandingUp() const { return m_standing_up; } // getting up: the pose backwards hasn't finished
	// EQPlayer::IWasHit: a hit's push on us, `force` along `heading` (512ths) and up at `pitch`.
	void Push(float force, float heading, float pitch);
	// EQPlayer::IDied for us: we fall (D05) and lie there, nothing else played.
	void SetDead(bool dead) { m_dead = dead; }
	// One of the client's own one-shot animations on us (a spell's casting or its hit, a swing the
	// zone sends; PlayAnimationTrack's id), played once while we stand or move on the ground, with
	// its sound; a jump, a fall, the water, crouching or sitting cut it short.
	void PlayAnimation(int id, float speed = 1);
	// CDisplay::GetNearestActorTag (@004aa727) for spawn `id` (us too) taking race 142 or 143: the
	// nearest zone object's actor around where it is, a palm tree (type 8) for 143, a small object
	// (type 7, its scaled bounding radius 20 or less) for 142. False when there's none, or no such
	// spawn here.
	bool NearestActorTag(uint16_t id, uint16_t race, std::string &tag) const;
	// do_change_form's t3dParticleSystemReplaceEmitterBinding: spawn `id`'s spell emitters onto its
	// new model's root; its clouds go with the old one (SpellEffects::ChangeForm).
	void CarryParticles(uint16_t id) { m_spell_effects->ChangeForm(id); }
	// DoFishingEvent's hook `distance` ahead of us: the floor there (GetFloorHeight) 3 up in water
	// (GetEnvironment not dry or lava) and its surface (FindZoneTopZ) within 30 of our height; the
	// surface's point (WLD space) for the splash.
	bool FishingHook(float distance, render::Vec3 &surface) const;
	// CEverQuest_StartCasting (@0052cbe7) of spell 0xffff: spawn `id` fishing, its hook `distance`
	// ahead along its heading. The same water test as FishingHook's, without the 30 from its height;
	// in water, the splash (DoParticleEffect(2, spells.eff 61, it, the surface, 0, 500)) and sound
	// 99 at the surface.
	void OthersFishingSplash(uint16_t id, float distance);
	// The preview's: a dry spot near us (server x, y, z) and a heading that FishingHook would land
	// 16 and 32 ahead in water from; false none within `radius`.
	bool FindShoreForTests(float radius, render::Vec3 &stand, float &heading) const;
	void PlaySoundAt(int slot, const render::Vec3 &position); // CDisplay_PlaySoundAtLocation
	float EyeDrop() const { return m_eye_drop; }
	ZoneMovement Movement() const; // for OP_ClientUpdate

	// The doors and switches (OP_SpawnDoor), and one's new state (OP_MoveDoor). They move as Move runs.
	void SetDoors(const std::vector<ZoneDoor> &doors, uint64_t now_ms, uint32_t zone_id = 0)
	{
		m_doors.Spawn(doors, now_ms, zone_id);
	}
	void MoveDoor(uint8_t id, uint8_t state, uint64_t now_ms) { m_doors.ChangeState(id, state, now_ms); }
	size_t DoorCount() const { return m_doors.Count(); }
	bool FirstTrap(float &y, float &x) const { return m_doors.FirstTrap(y, x); }
	size_t DoorsShown() const { return m_doors.Shown(); }
	// CDisplay::MovePlayer's EQPlayer::TouchingSwitch for us, after Move: the switch our floor check
	// met this frame, what touching it does. Riding it's still us: RealRender_World runs MovePlayer
	// on the horse (whose touches are dropped: only pinstLocalPlayer's count) and then on us, whose
	// floor check looks down from our Position, the saddle. `sent`: OP_SendZonepoints' table.
	ZoneDoors::Touch TouchSwitch(uint16_t me, uint16_t cursor_item, uint32_t zone_id, uint64_t now_ms, int percent,
		const std::vector<ZonePoint> &sent);
	// The teleport table's entry (ZoneDoors::Teleport); null for none.
	const ZonePoint *Teleport(int index, const std::vector<ZonePoint> &sent) const { return m_doors.Teleport(index, sent); }
	// Another spawn's Position as it is now (WLD axes, its center; a rider's, the saddle it's on);
	// false when it isn't placed.
	bool SpawnPosition(uint16_t id, render::Vec3 &position) const;
	uint16_t VehicleOf(uint16_t id) const // another's AttachedEntity
	{
		auto it = m_actors.find(id);
		return it != m_actors.end() ? it->second.actor.Vehicle() : 0;
	}
	const render::Vec3 &SaddleForTests() const { return m_touch_position; } // our own Position, riding or not
	void Halt() { m_movement.Halt(); } // pinstCharSpawn's MovementSpeed 0: us, or our horse
	// A left click on the window at (x, y), after Render: the door it's on, if any, and whether we
	// can use it (EQSwitch::UseSwitch). `held` is what goes with the click (ZoneDoors::Held); `id`,
	// `item` and `skill` are for OP_ClickDoor.
	ZoneDoors::Use ClickDoor(int x, int y, const ZoneDoors::Held &held, uint8_t &id, uint16_t &item, int16_t &skill) const;
	// CEverQuest_ClickedObject's GetClickedActor(..., 1): the ladder (a zone object of type 6) under
	// the cursor, nearer than any door and with the zone not in front, by its scaled bounding
	// sphere; then GetOnActor (PlayerMovement::GetOnLadder's result, -1 no ladder). On it, our pitch
	// goes to eqgame's -75 (of 512, down).
	int ClickLadder(int x, int y);
	bool Climbing() const { return m_movement.Climbing(); }
	int GetOnLadder(const render::ZoneObject &ladder); // GetOnActor, without the pick
	const render::ZoneScene &SceneForTests() const { return m_zone; }
	// CastRay: nothing of the zone's between two points (render space); true until it's loaded.
	bool CanSee(const render::Vec3 &from, const render::Vec3 &to) const;

	// Who's on which horse (Mounts' rider -> horse, our own id for us), every frame before
	// UpdateSpawns. A rider is drawn on its horse's <tag>RIDER_DAG (process_physics puts it there,
	// CDisplay_AttachPlayerToPlayerDag hangs its model there) with the horse's heading, playing P09,
	// or L10 while the horse goes as fast as it runs (PlayAnimationTrack2). Another's horse goes where
	// its rider's updates put it (ProcessUpdateStats moves a spawn's Mount, and a horse with a Rider
	// takes none of its own), as tall as its rider (EQPlayer::ChangeHeight), so the update's z, our
	// floor plus the rider's ModelHeightOffset, is its too. Ours is where our movement takes it
	// (pinstCharSpawn: PlayerMovement::SetMounted), which is what OP_ClientUpdate tells the zone;
	// the camera rides along, its height 0.85 of ours (MountEQPlayer's CameraHeightOffset).
	// Getting off, we're left where the saddle was, over the horse.
	void SetMounts(std::map<uint16_t, uint16_t> mounts) { m_mounts = std::move(mounts); }
	bool Riding() const { return m_horse != 0; }
	// EQPlayer::headEnvironmentChange on pinstCharSpawn: our horse's head going into (or out of)
	// water takes the SPA 113 buff off (RemovePCAffect). True once for each change.
	bool TakeHorseHeadChanged() { return std::exchange(m_horse_head_changed, false); }
	// Everyone else, every frame: their models, carried on from their last update. The boats go first
	// and are solid where they are (their models' solid triangles, ZoneScene::SetActor); what stands
	// on one (us, and the others whose floor is one) goes along with it (vehicle.h).
	void UpdateSpawns(const std::map<uint16_t, ZoneSpawn> &spawns, uint16_t my_id, uint64_t now_ms);

	// The boats (vehicle.h). Our ActorInfo AttachedEntity: the boat under our feet, 0 none. Riding,
	// our own floor check goes down past the horse to the same boat as its.
	uint16_t Vehicle() const { return m_placed ? m_movement.Vehicle() : 0; }
	// CEverQuest::DoMainLoop (@0053df6e) zoning in with the profile's boat: once we're placed and the
	// boat's model is in, the profile's position (ZoneEnter: the server's x, y and z of our center,
	// taken in the boat's own frame, as SavePC keeps it on a boat) and heading go out from the boat
	// (vehicle_postmove), and we drop onto the floor there; if that floor isn't the boat, from its
	// center 25 up; if that isn't either, the zone's safe point (MoveLocalPlayerToSafeCoords).
	void PutOnVehicle(uint16_t boat, float x, float y, float z, float heading);
	// vehicle_premove, as SavePC puts ZoneEnter on a boat: `movement` (the world's, our center)
	// from the boat's center, turned back by its heading; false when the boat isn't placed.
	bool ToVehicleFrame(uint16_t boat, ZoneMovement &movement) const;
	enum class VehicleResult
	{
		None,
		Placed, // on the boat
		Failed, // "Still can't set vehicle": at the safe point, the profile's boat to clear
	};
	VehicleResult TakeVehicleResult() { return std::exchange(m_vehicle_result, VehicleResult::None); }
	// CDisplay_MoveLocalPlayerToSafeCoords (@004b459c): at once at the zone's safe point (the server's
	// x, y, z), on the floor there, still, off any boat and any ladder; the Eye of Zomm we walk too
	// when it stands on a boat.
	void MoveToSafePoint(float x, float y, float z);
	// msg_vehicle_reset (@004de593): the same for us only when we're on a boat (MoveTo keeps that
	// boat), and for the Eye of Zomm when it is.
	void VehicleReset(float x, float y, float z);
	// CDisplay::CheckForUnderFloor (@004b479e) after a move: our feet (our horse's) under the zone's
	// underworld (ZoneInfo::underworld). True once each time; the front end sends us back.
	bool TakeUnderWorld() { return std::exchange(m_under_world, false); }
	// The helm of a race 141 boat (HandleWorldMessage's 0x4126: pinstCharSpawn the boat; 0 lets go,
	// pinstCharSpawn us again). While we steer, the keys move the boat, not us (ProcessControls on
	// pinstCharSpawn): forward at its run (or walk) speed, back at its walk speed, turning as we do,
	// damped as a moving NPC (process_physics' 0.625 halved, 0.8); and MovePlayer's boat branch:
	// 6 ahead (11 behind, backing up) has to be water with nothing solid on the way, or the move's
	// undone and the boat stops. We ride along on it.
	// Any other spawn (our Eye of Zomm: ProcessAffects' SPA 67) walks as we do (ProcessControls and
	// process_physics on pinstCharSpawn, MovePlayer's collision: a PlayerMovement of its own, with
	// its size, race, walk and run speeds; `levitating`: its LevitationState, no gravity), while
	// we stand.
	void Steer(uint16_t id, uint8_t levitation = 0);
	uint16_t Steered() const { return m_driven; }
	bool SteeringBoat() const { return m_driven != 0 && !m_drive_walk; }
	ZoneMovement SteeredMovement() const; // its OP_ClientUpdate (the server's terms, its center)
	// The light we carry (our ZoneSpawn::light; we're not among the spawns).
	void SetMyLight(uint8_t light)
	{
		if (light != m_my_light && m_dynamic_lights)
			m_my_lit = light;
		m_my_light = light;
	}
	// ShowDynamicLights (DAT_007cf25c, /dynamiclights): off, CDisplay::ChangeLight does nothing, so
	// the lights carried stay as they were and a spawn that comes in has none.
	void SetDynamicLights(bool on) { m_dynamic_lights = on; }
	// ShowGrass (DAT_007cf268, /showgrass): the zone's grass, read as the zone loads, or now if it
	// wasn't (DAT_007cf26c).
	void SetShowGrass(bool on);
	const render::Grass &Grass() const { return m_grass; }
	void SetDetails(bool on) { m_zone.SetDetails(on); }            // the preview's: the detail textures
	size_t DetailsDrawn() const { return m_zone.DetailsDrawn(); } // triangles of them
	// ShowSpellEffects (DAT_007cf290, /showspelleffects): the old spells.eff effects drawn.
	void SetShowOldSpellEffects(bool on) { m_spell_effects->SetShowOld(on); }
	size_t OldSpellEffectCount() const { return m_spell_effects->OldCount(); } // the preview's
	size_t CarriedLightCount() const { return m_carried_lights.size(); } // the preview's
	void SetMyLevel(uint8_t level) { m_my_level = level; } // which of a spell effect's emitters our casts get
	// A spell's effect (DoSpellEffect's stage) on the spawns it names, our own id for us; once
	// loaded. They follow the spawns from then on, drawn with the rest.
	void StartSpellEffect(const SpellEffects::Request &request);
	// MSG_SPELLWORNOFF: the Luclin emitters of `spell` on spawn `on` gone, particles and all.
	void StopSpellEffects(uint16_t on, int spell) { m_spell_effects->StopSpell(on, spell); }
	size_t SpellEmitters() const { return m_spell_effects->EmitterCount(); } // the preview's
	// EQPlayer::PlaySoundA: wave `slot` from a spawn's center, or ours (our own id); false when it's
	// not drawn.
	bool PlayActorSound(uint16_t on, int slot);
	// OP_PlaySound (HandleWorldMessage's 0x4048): the wave where the spawn is, 100 out.
	void PlaySpawnWave(uint16_t on, int slot);
	const SpellEffects &Effects() const { return *m_spell_effects; }
	// OP_Projectile: a missile (Missiles) on its way from the next Render, drawn with its model and
	// light, a spell's effect riding on it. The spells are for a bolt's (kind 9).
	void SetSpellFile(const SpellFile *spells) { m_missiles.SetSpells(spells); }
	void LaunchMissile(const ZoneMissile &missile);
	// CDisplay::SpurtBloodOnDag on a spawn (SpellEffects::SpurtBlood).
	void SpurtBlood(uint16_t id);
	const Missiles &Flying() const { return m_missiles; }
	std::vector<uint16_t> TakeSentinelHits() { return m_missiles.TakeSentinelHits(); }
	// The spells' stage sounds lately (for the debug menu), newest last: played from the spawn on
	// the game sounds' switch, as EQPlayer::PlaySoundA plays them.
	struct SpellSound
	{
		uint64_t at_ms = 0; // on Effects().Now()'s clock
		int slot = 0, spell = 0, stage = 0;
		uint16_t on = 0;
	};
	const std::vector<SpellSound> &SpellSounds() const { return m_spell_sounds; }
	struct NameTag
	{
		uint16_t id;  // 0: us
		int x, y;     // over the head, after Render
		float depth;  // in front of the camera
		float focal;  // pixels a unit covers at depth 1
	};
	// eqgfx's name sprites (CDisplay::SetNameSpriteState's string sprites, renderNameTag), drawn
	// by the next Render in the 3D pass: a line or two of text over a spawn's head point (id 0
	// us, in the chase view), each line a texture of its text's coverage. They face the camera
	// at the head point's depth, tested against the depth buffer and not written to it, so what's
	// in front hides them pixel by pixel, as eqgfx draws its deferred name text with ZENABLE on.
	using NameLine = ::NameLine;
	struct NameSprite
	{
		uint16_t id = 0;
		NameLine lines[2];         // the name, then the guild (0.85 of its size)
		uint32_t color = 0xffffff; // the tint before the light (NameSpriteColor, the target's pulse)
	};
	void SetNameSprites(std::vector<NameSprite> sprites, float yon)
	{
		m_name_sprites = std::move(sprites);
		m_name_yon = yon;
	}
	// The spawns drawn last frame (in the view and the zone's visible regions).
	std::vector<uint16_t> DrawnSpawns() const;
	// Spawns kept out of sight (EQPlayer::ForceInvisible, CDisplay::UpdatePlayerVisibility's horses):
	// not drawn, so no name, no click and no target in view.
	void SetHiddenSpawns(std::set<uint16_t> ids) { m_hidden = std::move(ids); }
	// Our own model kept out of sight too (UpdatePlayerVisibility: invisible to ourselves).
	void SetSelfHidden(bool hidden) { m_self_hidden = hidden; }
	// What the models tell the mounts, once loaded (CharacterModels' LuclinPcModels, IsLuclin and
	// HasOwnModel).
	bool LuclinPcModels() const { return m_loaded && m_models->LuclinPcModels(); }
	bool IsLuclinModel(uint16_t race, uint8_t gender);
	render::CharacterModels *Models() { return m_loaded ? m_models.get() : nullptr; } // what CFacePick asks
	bool HasOwnModel(uint16_t race, uint8_t gender) const { return m_loaded && m_models->HasOwnModel(race, gender); }
	// The name sprites the last Render drew: their head point's screen position, nearest first.
	std::vector<NameTag> NameTags(float yon) const;
	// s3dGetWorldVisibleActorList (flags 0x11): the spawns drawn last frame (in the view and the
	// zone's visible regions) no farther than `range` from the camera.
	struct ViewedSpawn
	{
		uint16_t id;
		float from_camera;   // to its location (CDisplay_SimpleDistance)
		bool camera_clear;   // s3dCollideSphereWithWorld: nothing from 1 over the camera to 2.5 over it
		float from_me;       // feet to feet
		float from_me_2d;    // the same, level
		bool me_clear;       // Zeal's: a clear line between our head or feet and its head or feet
	};
	std::vector<ViewedSpawn> SpawnsInView(float range) const;
	// This frame's ambient light, the sky's (SetAmbientLight), which lights the names too.
	const render::Vec3 &Ambient() const { return m_daylight.ambient; }

	// CDisplay_ToggleView (F9): the next view (4 back to 0) with its lens, or with Drunkness 70 and
	// over first person, its lens widened by the drunkenness past 70. `magnification` is
	// TotalSpellAffects(SPA 87), whose value is the lens coming round to first person. True when it
	// left a user camera (3 or 4), whose places it saves (CEverQuest_saveOptions).
	bool ToggleView(int drunkenness, int magnification = 0);
	// Straight to a view with its lens, as F9 would leave it (the preview tools).
	void SetCameraView(CameraView view);
	CameraView View() const { return m_cam->view; }
	// EQPlayer::KnockedOut and CEverQuest_ReportDeath_ClearOutRentables: view 1, the overhead camera
	// (CDisplay_default_camera's: 25 above our eye, pitched -100 of 512 down, our heading), with F9's
	// choice kept; CDisplay_SwitchToDefaultCameraMode puts F9's back (DAT_0063b8ec).
	void SetOverheadView() { m_cam->view = CameraView::Overhead; }
	void SwitchToDefaultCamera() { m_cam->view = m_cam->default_view; }
	// EQ_PC::PrepareForRepop: the lens of the view we're in.
	void ResetViewAngle() { m_cam->angle = m_cam->Current().angle; }
	// EQ_Character::DoPassageOfTime with Drunkness over 69: first person, its lens wider by the
	// drunkenness past 70.
	void DrunkView(int drunkenness);
	// ProcessControls' camera keys, in frame units held: Raise and Lower camera (any view but first
	// person: the height), Tether-slide right and left (a view the camera keys move: 12 a unit
	// round us), and Pitch camera up and down (any view but first person: 8 a unit, to 128 either
	// way). Not our chase camera, which isn't eqgame's view 2.
	void CameraKeys(float raise, float slide, float pitch);
	// CEverQuest_procMouse with mouse look (the right button held) in the overhead and user views:
	// `dx`, `dy` the mouse's move. The user cameras go round us (dx) and in or out (dy, no nearer
	// than 3); the overhead camera pitches (dy). False in a view where the mouse turns us (dx).
	// `sensitivity` the Mouse page's 1..8 (_DAT_0079858a); dy turned over already when inverted.
	bool MouseLookCamera(float dx, float dy, int sensitivity);
	// ExecuteCmd 17 (Center view): first person level, the overhead camera pitched -100 again, a user
	// camera looking at us (its table's pitch 0.001). Our chase camera, which always looks at us, goes
	// back to its own level.
	void CenterView();
	// CFacePick::Activate's camera: view 3 in front of our face (CDisplay_SetCCreateCamera(100)'s distance
	// and height for a Luclin model of `race`, 1.5 more out), level, looking at us; and Deactivate's:
	// F9's view again, view 3's place its default.
	void FacePickCamera(uint16_t race, uint8_t gender);
	void EndFacePickCamera();
	// ProcessControls' look spring: in first person the pitch 10 (of 512) a frame back to level.
	void SpringPitch();
	void Orbit(float delta) { m_orbit += delta; }
	// Mouse look's turn, `delta` 512ths. On foot at once. On a horse or at a boat's helm it waits
	// for the frame (Update), which holds it to procMouse's cap: a heading speed of 8 (the horse,
	// race 216) or 3 (race 141, the boat turned rather than us) times the frame's ticks, the same
	// top speed as the keys. The rest of a fast move is lost, as in eqgame.
	void Turn(float delta);
	void FaceNorth(); // True North (HitBySpell's SPA 56): we, or the horse we ride
	void FaceCamera();
	void Pitch(float degrees);
	// Mouse look's pitch: procMouse's view 0 with a Mount keeps the rider's Pitch to -64 (45° down;
	// the keys still go to -128), and at a race 141's helm the mouse doesn't pitch at all.
	void MouseLookPitch(float degrees);
	float ClampPitch(float pitch) const; // m_pitch kept to the player's Pitch of -128..128
	// EQPlayer::Pitch, in 512ths (+ up): the view's pitch from where its camera starts out, as we
	// swim. Set held to -128..128 (ClampPitch).
	float PlayerPitch() const;
	void SetPlayerPitch(float pitch);
	// The wheel, Zeal's camera zoom (its camera_mods): each notch moves where the chase camera is
	// headed 5, 5 to 100 out, and the camera glides there (GlideZoom); out of first person it starts
	// where it last was; in under 5, first person. Ours, not eqgame's (HandleMouseWheelZoom's
	// instant 3 a frame).
	void Zoom(int notches);
	// The glide done at once (scene_preview, which renders no frames between).
	void SettleZoom()
	{
		if (m_zoom_target > 0)
			m_distance = m_zoom_target;
	}
	// ProcessControls' Zoom in and out keys: the chase camera or a user camera (one the camera keys
	// move) delta nearer or farther, no nearer than our ModelHeightOffset and no farther than 400,
	// then DoCamAi's 2..200.
	void ZoomBy(float delta);

	// Norrath's time (ZoneSession::GameTime): the ambient light, the sky and the fog follow it.
	void SetGameTime(int hour, float minute);
	using DayLight = ::DayLight;
	DayLight Lighting() const;

	// For the sound: where we hear from (our character's center, where the client puts its 3D
	// listener) and the way the camera faces; and what's over us, for the zone's emitters
	// (CDisplay::SetupEmitterEnvironment and SetGenericEnvironment): whether the floor under us is
	// covered (its exposure under 0.48), and how high the ceiling is over the floor (none: -1).
	struct Hearing
	{
		render::Vec3 position, forward{1, 0, 0};
		bool covered = false;
		float ceiling = -1;
	};
	Hearing SoundListener(bool surroundings) const; // surroundings: work out covered and ceiling too

	void Render(Canvas &canvas, uint64_t now_ms);
	// Where to draw the name over our character's head, after Render (chase view only).
	// renderNameTag: the name sprites, after the models and effects.
	void DrawNameSprites(const render::Camera &camera);
	// UpdateDAGPointers' DagHeadPoint: <tag>HEAD_POINT_DAG, else <tag>HE_DAG; a Luclin model's
	// <tag>HEHEAD_DAG. -1: none, and no name. `lift` is renderSceneHierarchy's for its name:
	// 1.1 of the actor's scale on a DAG whose sixth letter is H (1.2 an ogre's), else 0.55.
	int HeadPoint(const render::CharacterModel &model, float &lift);

	// For the preview tool.
	const render::CharacterModel *Model() const { return m_model.get(); }
	size_t TrianglesDrawn() const { return m_triangles_drawn; }
	// CPU time of the last Render's parts, ms (the debug menu's performance rows).
	struct RenderTimes
	{
		double zone = 0, models = 0, submit = 0;
	};
	const RenderTimes &Times() const { return m_times; }
	// For the debug menu: what the last frame drew, and how we're moving and looking.
	struct DebugStats
	{
		size_t triangles = 0;
		const char *renderer = ""; // Renderer::Name
		size_t spawns_drawn = 0, spawns_built = 0, spawns = 0; // models drawn, built, spawns tracked
		size_t models_cached = 0;                               // distinct spawn models loaded
		size_t models_bytes = 0;                                // their geometry (CharacterModel::Bytes)
		float heading = 0;                                      // 0..512, 0 north, 128 west
		render::Vec3 velocity;                                  // per tick, world space
		bool on_ground = true;
		std::string animation;
		float animation_rate = 1;
		CameraView view = CameraView::Chase;
		float camera_distance = 0, camera_pitch = 0;
		bool have_floor = false;
		float feet_z = 0, floor_z = 0;                          // world z of our feet and the floor under them
		render::Environment feet_environment = render::Environment::Dry, body_environment = render::Environment::Dry,
		                    head_environment = render::Environment::Dry;
		std::string region_types; // the body's region's group types, comma-separated
		size_t zone_triangles = 0, zone_objects = 0;
		size_t meshes_in_view = 0, meshes_hidden = 0; // zone meshes in the view, and hidden behind others
		DayLight light;
	};
	DebugStats Stats() const;
	// One spawn as we show it; false when we aren't tracking it.
	struct SpawnDebug
	{
		std::string model; // actor tag, empty without a model
		std::string animation;
		float animation_rate = 1;
		bool drawn = false;
		float camera_distance = 0;
		render::Vec3 feet; // world space
		float heading = 0; // 512ths
		render::Environment body_environment = render::Environment::Dry;
	};
	// The animation a spawn's model is playing (ActorInfo's Animation), -1 when it has no actor.
	int SpawnAnimation(uint16_t id) const;
	bool SpawnStats(uint16_t id, SpawnDebug &out) const;
	// The spawn that's the nearest thing drawn under a window pixel (after Render; not a ground
	// item in front of it); 0 for none. In the chase view our own model is one of them, as `me`.
	uint16_t PickSpawn(int x, int y, uint16_t me) const;
	// A spawn's ModelHeightOffset (its center over its feet, server units); 0 before its model's in.
	// Ours for our own id.
	float CenterHeight(uint16_t id) const;
	// t3dGetScaledActorBoundingRadius of a spawn's model, or ours for our own id; -1 with no model.
	float BoundingRadius(uint16_t id) const;
	// Things on the ground (OP_GroundSpawn's EQItemList): CreateActor's "<tag>_ACTORDEF", set on
	// the floor under where the zone put it (GetFloorHeight from 1 over it, then 0.5 up), turned
	// to its heading. Server coordinates. Drawn from when the zone's models are in.
	void AddGroundItem(uint32_t drop_id, const std::string &model, float x, float y, float z, float heading);
	void RemoveGroundItem(uint32_t drop_id);
	// EQItemList_is_item_actor on GetClickedActor: the ground item that's the nearest thing drawn
	// under a window pixel (not a spawn in front of it); false for none.
	bool PickGroundItem(int x, int y, uint16_t me, uint32_t &drop_id) const;
	size_t GroundItemsShown() const; // with a model
	size_t SolidGroundItems() const { return m_loaded ? m_zone.SolidGroundItems() : 0; }
	// Debug drawing: triangle outlines instead of the scene, no fog (out to the zone's max clip),
	// no clip plane (no far plane or fog at all), collision walls near us outlined, a marker on
	// the floor under our feet, none of the weather (its sound goes on), and the spells' old
	// effects (spells.eff) in place of their Luclin ones (as eqgame without SpellsNew.eff).
	struct DebugDraw
	{
		bool wireframe = false, no_fog = false, walls = false, floor = false;
		bool no_culling = false; // draw what the zone hides too (no Umbra)
		bool no_clip = false;
		bool no_weather = false; // no rain or snow, and the zone's own fog, sky and light
		bool new_spell_effects = true; // SpellsNew.eff's; off, every spell's spells.eff one
		int vision = -1; // a Vision, or -1: our own (our race's; spells and items to come)
	};
	// What we see in: the debug menu's choice, or our own (our race's; spells and items to come).
	Vision CurrentVision() const;
	Vision OwnVision() const;
	void SetDebugDraw(const DebugDraw &draw) { m_debug_draw = draw; }
	// t3dSetCameraRenderWindow (/viewport): the rectangle of the window the world's drawn in, black
	// round it; the whole window until it's set. The clicks' places stay the window's.
	void SetViewport(const Rect &view)
	{
		m_viewport = view;
		m_has_viewport = true;
	}
	// The debug draws that put lines straight onto the canvas (DrawDebugOverlays).
	bool DrawsDebugLines() const { return m_debug_draw.wireframe || m_debug_draw.walls || m_debug_draw.floor; }
	const render::Vec3 &Feet() const { return m_feet; }

	// The options' Far Clip Plane slider (_DAT_00799660: 0.1 to 4 in steps of 0.2; 1, eqgame's
	// default, is the zone's own fog; my-client starts at the maximum, the view reaching the zone's
	// max clip).
	void SetClipPlane(float clip_plane) { m_clip_plane = clip_plane; }
	float ClipPlane() const { return m_clip_plane; }
	// The options' Sky (DAT_00798ae0): 0 3D sky off (CDisplay's sky type 0), 1 one layer, 2 both
	// (t3dSetSkyDualLayer).
	void SetSkyMode(int mode) { m_sky_mode = mode; }
	// The options' Level of Detail (setLOD's s3dSetDynamicLOD): far, small actors not drawn.
	void SetDynamicLod(bool on) { m_dynamic_lod = on; }
	// The options' Spell Particles: density (0, 0.25, 0.5, 1), opacity (0..1), near clip plane.
	void SetSpellParticles(float density, float opacity, float near_clip)
	{
		m_spell_effects->SetDetail(density, opacity);
		m_spell_effects->SetNearClip(near_clip);
	}
	// CDisplay::SetFog: the zone's fog moved out by the Clip Plane slider (it keeps its depth),
	// without the weather's.
	void ZoneFog(float &start, float &end) const;
	// The weather's effects (Weather::GetEffects), each frame before Render.
	void SetWeather(const Weather::Effects &effects) { m_weather = effects; }
	// For the debug menu: the weather's particles falling, and those carried on into its clouds
	// on the ground and on the water.
	struct WeatherCounts
	{
		size_t falling = 0, ground = 0, water = 0;
	};
	WeatherCounts WeatherParticles() const;

private:
	// FishingHook from a spot (server x, y, z) along a heading.
	// `near`: the surface within 30 of `from`'s height (DoFishingEvent's; StartCasting has none).
	bool HookFrom(const render::Vec3 &from, float heading, float distance, render::Vec3 &surface, bool near = true) const;
	static constexpr float MinDistance = 3, MaxDistance = 200;
	static constexpr float NoClipFarPlane = 1e7f; // the debug menu's no clip plane

	void Load();
	void PlacePlayer();
	// Getting on and off our horse (MountEQPlayer, Dismount: pinstCharSpawn), as SetMounts changes.
	void UpdateRiding();
	void StartRiding(uint16_t horse);
	void StopRiding();
	// The horse's walk and run speeds and race on our movement.
	void ConfigureHorse();
	// The boats' solid triangles where they are now (near us), for the collision.
	void UpdateBoatShapes(const std::map<uint16_t, ZoneSpawn> &spawns, uint16_t my_id);
	// PutOnVehicle once it can be done; false while it waits.
	bool PlaceOnVehicle();
	// The boat we steer moved by the keys (Steer).
	void SteerStep(const MoveControls &controls, float ms);
	// Our horse moved with us, and where that puts us on it.
	void DriveHorse(uint64_t now_ms);
	// Where our model is drawn: on the feet, or on the horse's saddle; and the feet the camera and
	// the eyes go from (under the saddle's place, standing).
	render::Transform MyPlacement() const;
	render::Vec3 MyFeet() const;
	float MyEyeHeight() const; // CameraHeightOffset
	float MyCenter() const;    // ModelHeightOffset: the server's z over our feet (0.1 for races 142, 143)
	struct SpawnView;
	void PoseSpawn(SpawnView &view, const ZoneSpawn &spawn, uint64_t now_ms);
	// The model built (or rebuilt) for a spawn near enough to be seen.
	void ResolveModel(SpawnView &view, const ZoneSpawn &spawn);
	// The horse's <tag>RIDER_DAG where it's posed now (world space); false without one.
	bool RiderDag(const SpawnView &horse, render::Transform &out) const;
	void SitOnHorse(const SpawnView &horse); // our model on our horse's RIDER_DAG
	// PlayAnimationTrack2's riding animation for a horse going `speed` with run speed `run`.
	static int RidingAnimation(float speed, float run);
	static std::string SpawnModelKey(const ZoneSpawn &spawn);
	std::shared_ptr<render::CharacterModel> SpawnModel(const ZoneSpawn &spawn, const std::string &key, const std::string &object);
	// GetNearestActorTag from a place (WLD space): objects of `type` (SpriteCallBack's) within
	// GetNearestActorTag's reach, the nearest; `small` only those of scaled radius 20 or less.
	bool NearestActorTagAt(const render::Vec3 &at, int type, bool small, std::string &tag) const;
	// CreatePlayerActor's model: races 142 and 143 wear the zone object `object` (GetNearestActorTag's,
	// as the actor's made), or without one HUF_ACTORDEF for a woman and HUM_ACTORDEF for the rest.
	std::unique_ptr<render::CharacterModel> BuildModel(const render::CharacterAppearance &appearance, const std::string &object,
		std::string &error);
	void DrawSpawns(uint64_t now_ms);
	void DrawGroundItems(uint64_t now_ms);
	// The missiles stepped (once loaded), then drawn.
	void UpdateMissiles(uint64_t now_ms);
	void DrawMissiles(uint64_t now_ms);
	render::Transform MissilePlacement(const Missiles::Missile &missile, uint64_t now_ms) const;
	render::CharacterModel *MissileModel(const std::string &name);
	// s3dPickObjectOnScreen: what's drawn nearest along the ray through a window pixel, a spawn
	// (our own model in the chase view, as `me`) or a ground item.
	struct Picked
	{
		uint16_t spawn = 0;
		bool ground = false;
		uint32_t drop_id = 0;
		int door = -1;       // the scene's door, nearer than any of the rest
		float distance = 0;  // along the ray, to what was picked
	};
	Picked Pick(int x, int y, uint16_t me) const;
	struct GroundItemView;
	static render::Transform GroundItemPlacement(const GroundItemView &view);
	// The lights spawns carry (point_lights.h), placed for this frame, and the regions each reaches.
	void PlaceCarriedLights(uint64_t now_ms);
	// The (up to 3) carried lights that light something centered at `center`.
	const std::vector<render::PointLight> *LightsFor(const render::Vec3 &center);
	// How a character centered at `center` is lit (calculateMeshLighting).
	// `warm`: infravision makes it glow at night (not undead, constructs or vampires).
	render::ModelLighting ModelLightingAt(const render::Vec3 &center, bool warm = true);
	// The floor's exposure under `center` (s3dGetActorScaledAmbient), 1 where there's none.
	float ExposureAt(const render::Vec3 &center) const;
	// The fog without a liquid's: the weather's while it's on, else the zone's.
	void FogRange(float &start, float &end) const;
	// The environment the camera's in (DoCamAi's GetEnvironment) and the fog and far plane with it.
	void SetCameraFog(render::Camera &camera);
	bool CameraFog(LiquidFog &fog) const; // the liquid's the camera is in; false when it's in none
	render::Environment m_camera_environment = render::Environment::Dry; // DAT_0063b7c8
	// A thunder clap's frame, which SetAmbientLight passes over with the camera in lava or VWater.
	bool Flashing() const
	{
		return WeatherShown() && m_weather.flash && m_camera_environment != render::Environment::Lava &&
		       m_camera_environment != render::Environment::VWater;
	}
	// Views 1, 3 and 4's s3dCollideSphereWithWorld, ours: how far out of `length` the camera may go
	// from `from` along `direction` (a unit vector) before a wall or the floor. Five lines side by side,
	// the middle and a box's corners `right` and `up` of it, so a surface it passes or backs into at a
	// shallow angle stays clear of the near plane.
	float CameraReach(const render::Vec3 &from, const render::Vec3 &direction, float length, const render::Vec3 &right,
		const render::Vec3 &up) const;
	bool WeatherShown() const { return !m_debug_draw.no_weather; }
	// The weather's particle clouds (CDisplay's do_rain and do_snow), moved on and drawn.
	void DrawWeather(uint64_t now_ms);
	// The fog's end, at least the zone's max clip with no fog, unbounded with no clip. `liquid` false:
	// as with the camera out of any liquid (how far off the spawns are kept on their floors).
	float FarPlane(bool liquid = true) const;
	void DrawDebugOverlays(Canvas &canvas) const;
	void ChooseAnimation(float ms);
	// The sounds: the doors' (EQSwitch::ChangeState), ours and a spawn's (actor_sound.h).
	void DoorSounds();
	ActorSound::Actor MyActor() const;
	int SoundAnimation(bool jumped) const; // what ProcessAnimation would ask PlayAnimationTrack for, for us
	void SpawnSounds(SpawnView &view, const ZoneSpawn &spawn, uint16_t id, uint64_t now_ms);
	render::Camera MakeCamera(float &distance) const; // distance: the chase camera's, after walls pull it in

	std::string m_eq_dir;
	ZoneInfo m_info;
	std::thread m_loader;
	std::atomic<bool> m_loaded{false};
	std::string m_error;
	mutable std::mutex m_progress_mutex;
	int m_progress_percent = 0;
	std::string m_progress_what;
	void SetLoadProgress(int percent, std::string what); // from the loader

	render::ZoneScene m_zone;
	render::Sky m_sky;
	int m_sky_mode = 2;
	bool m_dynamic_lod = false;
	float m_clip_plane = 4;
	// The world's models (InitWorld's global files and the zone's own), the FrontEnd's to keep from
	// zone to zone; one of its own unless SetWorldModels gives them.
	std::shared_ptr<render::CharacterModels> m_models = std::make_shared<render::CharacterModels>();
	bool m_velious_textures = true;
	render::LuclinModels m_luclin;
	std::unique_ptr<render::Renderer> m_renderer;

	std::optional<render::CharacterAppearance> m_appearance;
	bool m_model_dirty = false;
	std::unique_ptr<render::CharacterModel> m_model;
	render::HeldParticles m_held; // our torch's flame and smoke
	bool m_model_shown = false;
	// DoCamAi's first person while a combat animation plays or we ride: the camera's at our head
	// point, and we see ourselves (not to click on, nor our name).
	bool m_head_camera = false;
	render::Vec3 m_head_position;
	void PlaceHeadCamera();
	render::Transform MyDrawnPlacement() const; // MyPlacement, leaning with the look for the head camera
	bool m_self_hidden = false; // SetSelfHidden
	render::Vec3 m_server_position; // x, y, z as the server sends them
	float m_heading = 0;
	bool m_position_dirty = false;
	render::Vec3 m_feet; // world space
	float m_height = 6;  // the model's
	float m_walk_speed = 0.46f, m_run_speed = 0.7f;
	PlayerMovement m_movement;
	ZoneDoors m_doors;
	bool m_placed = false;
	uint64_t m_last_move_ms = 0;
	bool m_jump_pressed = false; // a press that came on a frame with no time to move in
	std::string m_animation = "P01";
	double m_animation_ms = 0;
	float m_animation_rate = 1;
	DebugDraw m_debug_draw;
	bool m_animation_reversed = false;
	std::string m_action; // PlayAnimation's, while it plays
	float m_action_rate = 1; // its speed (PlayAnimationTrack's)
	// Our legs' own animation while the rest of us casts or swings on the move ("": none), and
	// how far in it is.
	std::string m_legs;
	double m_legs_ms = 0;
	bool m_legs_reversed = false;
	void MoveLegs(float ms);
	// Our legs, and the track we're fading from, for Draw and the rest with m_player_time_ms.
	render::PoseLayers MyLayers() const;
	// PlayAnimationTrack2 for us (render::TakesOverTrack, DeferAnimation): an attack, a cast or a jump
	// plays out; a swing that comes meanwhile waits for our next idle, in m_deferred.
	int m_deferred = render::Anim::Idle;
	bool MyTrackPlayedThrough() const; // t3dGetDagNumCycles: what we play has gone round once
	bool m_pick_taken = false;         // ChooseAnimation's pick taken this frame: its sounds play
	bool m_jump_taken = false;         // off the ground this time, the jump's animation has started
	// What we play goes once or is held (t3dSetDagOneCycle): it's done, and stops, at its last frame.
	bool m_once = false;
	static bool HeldAnimation(const std::string &code); // the ones of ours held whatever they're asked as
	void StartAction(const std::string &code, int id, float speed);
	// t3dDagFadeToNewTrack: each new track of ours (or one started over, m_track_serial) fades in
	// over TrackFadeMs from the pose we were last drawn in, held.
	uint32_t m_track_serial = 0;
	bool m_track_drawn = false;
	std::string m_drawn_animation;
	uint32_t m_drawn_serial = 0;
	uint64_t m_drawn_time = 0;
	bool m_drawn_loops = true;
	render::PoseLayers m_drawn_legs;
	render::TrackFade m_fade;
	uint64_t m_fade_start_ms = 0;
	std::string m_pose;            // the stance's held animation: P02, P05, D05; empty standing
	std::string m_stand_animation; // what getting up plays backwards
	bool m_standing_up = false;
	float m_eye_drop = 0; // how far below standing our head is now (sitting down, getting up)
	float m_mouse_heading_speed = 0; // procMouse's MovementSpeedHeading: the mouse's turn since the last ChooseAnimation
	MouseTurnSpeed m_mouse_turn_speed; // the same, as the zone is told it (Movement)
	float m_turn_heading = 0; // our heading at the last ChooseAnimation: MovePlayer's turning
	double m_idle_ms = 0, m_fidget_ms = 0; // ProcessAnimation's clock for us, and its last roll (+0x180)
	uint32_t m_fidget_random = 0x2468aceu; // number_percent's for our fidgets
	bool m_auto_attack = false;            // __Attack: no fidgets (ProcessAnimation)
	uint8_t m_stance = 100;                // our StandingState as SetStance last had it
	bool m_infravision_buff = false, m_ultravision_buff = false; // SetVisionBuffs
	uint16_t m_view_actor = 0;             // SetViewActor: 0 ourselves
	std::vector<std::pair<int, float>> m_doors_under; // the doors under us after the last Move
	render::Vec3 m_touch_from;
	render::Vec3 m_touch_position; // our Position then (the saddle, riding)
	bool m_touch_probed = false;
	bool m_blind = false;                  // SetBlind
	bool m_dead = false;

	// Other spawns: models shared by everyone who looks the same, built once they're in range.
	struct SpawnView
	{
		std::shared_ptr<render::CharacterModel> model;
		std::string model_key; // the look it was built for
		uint32_t look_serial = 0; // ZoneSpawn::look_serial then: an OP_WearChange since builds again
		bool resolved = false; // model looked up (it may still be null: no model for the race)
		SpawnActor actor;      // how it moves and what it's playing
		uint64_t last_ms = 0;
		float distance = 0; // from the camera, last frame
		bool drawn = false;
		// How it was last drawn, for clicks on it.
		render::Transform placement;
		uint64_t time_ms = 0;
		std::string animation;
		bool loops = true;
		render::PoseLayers legs;
		uint8_t light = 0;         // ZoneSpawn::light
		uint8_t lit = 0;           // what of it ChangeLight made
		bool warm = true;          // body type not 3, 5, 8 or 12 (SetPlayerConstantAmbient2)
		float center_height = 0;   // ModelHeightOffset: the server's z over the feet
		float size = 6;
		ActorSound sound;
		render::HeldParticles held; // a torch's flame and smoke
		render::Environment sound_feet = render::Environment::Dry; // the feet's, as the sound last saw them
		uint16_t race = 0;   // for the spell effects
		bool player = false;
		uint8_t level = 1;
		bool dead = false;   // a corpse: missiles stop steering at it
		uint8_t stance = 100; // StandingState, for its tilt (SurfacePitchType)
		float walk_speed = 0, run_speed = 0; // the spawn's (a horse's, for its rider)
		// A rider on its horse: drawn at the horse's RIDER_DAG, `attach`, not on its feet.
		bool attached = false;
		render::Transform attach;
		uint16_t rider = 0; // another's horse: who was on it last frame
		const render::Vec3 &Feet() const { return actor.Feet(); }
	};
	std::vector<NameSprite> m_name_sprites;
	float m_name_yon = 0;
	std::vector<NameTag> m_name_tags; // drawn last Render
	std::map<const render::CharacterModel *, std::pair<int, float>> m_head_points; // HeadPoint's, by model
	std::vector<render::Vertex> m_name_vertices;
	std::map<uint16_t, SpawnView> m_actors;
	std::set<uint16_t> m_hidden; // SetHiddenSpawns'
	std::map<uint16_t, uint16_t> m_mounts; // SetMounts': rider -> horse
	uint16_t m_horse = 0;          // the horse we ride (pinstCharSpawn), 0 none
	ZoneSpawn m_horse_spawn;       // as the zone last had it, for its model
	bool m_rider_attached = false; // our model on the saddle, at m_rider_placement
	render::Environment m_horse_head = render::Environment::Dry; // its IsSwimmingUnderwater
	bool m_horse_head_changed = false;
	bool m_under_world = false; // TakeUnderWorld's
	render::Transform m_rider_placement;
	std::map<uint32_t, bool> m_luclin_models; // IsLuclinModel's, by race << 8 | gender
	// PutOnVehicle's, until it's done.
	uint16_t m_vehicle_pending = 0;
	render::Vec3 m_vehicle_local; // our center in the boat's frame (WLD axes)
	float m_vehicle_heading = 0;
	VehicleResult m_vehicle_result = VehicleResult::None;
	// The boat we steer (pinstCharSpawn), and where the keys have it.
	uint16_t m_driven = 0;
	render::Vec3 m_drive_feet, m_drive_velocity;
	float m_drive_heading = 0, m_drive_speed = 0, m_drive_heading_speed = 0, m_drive_turn_ramp = 0;
	float m_mouse_turn = 0; // mouse look's turn on a horse or a boat, waiting for the frame (Turn)
	float m_frame_mouse_turn = 0; // this frame's, held to the cap (Update; SteerStep for a boat)
	float m_drive_center = 0; // its ModelHeightOffset
	float m_drive_floor_z = -1e27f; // the steered race 141's ActorInfo Z (its last floor)
	BoatLevitation m_drive_levitation; // and its bob
	bool m_drive_walk = false;     // not a boat: m_drive_walker moves it
	// The eye's IsSwimmingUnderwater: MovePlayer runs on pinstCharSpawn, so its head, not ours,
	// gives the underwater sound while we walk it (headEnvironmentChange).
	render::Environment m_drive_head = render::Environment::Dry;
	PlayerMovement m_drive_walker;
	struct GroundItemView
	{
		std::string model_name;
		render::Vec3 at;     // the server's position, in world space
		float heading = 0;
		bool placed = false; // its model looked for and set on the floor
		std::unique_ptr<render::CharacterModel> model;
		render::Vec3 feet;   // where it's drawn
		float scale = 1;     // CreateActor's for tradeskill containers
		float distance = 0;  // from the camera, last frame
		render::HeldParticles particles; // its own clouds (a torch's flame and smoke)
	};
	std::map<uint32_t, GroundItemView> m_ground_items;
	std::map<std::string, std::shared_ptr<render::CharacterModel>> m_model_cache;
	std::set<std::string> m_missing_models;
	render::Vec3 m_camera_position;
	bool m_have_time = false;
	DayLight m_daylight; // this frame's
	// SetAmbientLight: our floor's exposure, followed 0.01 a frame, and whether infravision's glow
	// is on (from sky light under 0.53 until over 0.7).
	float m_vision_exposure = 1;
	bool m_infravision_glow = false;
	uint64_t m_vision_ms = 0;
	uint8_t m_my_light = 0; // our ZoneSpawn::light
	render::Grass m_grass;
	bool m_show_grass = false, m_grass_read = false;
	bool m_textures_prepared = false; // PrepareTextures has run since the last textures were read
	void PrepareTextures();
	uint8_t m_my_lit = 0;   // what of it ChangeLight made
	bool m_dynamic_lights = true;
	uint16_t m_my_id = 0;
	uint8_t m_my_level = 1;
	// Our model as Render last posed it, for the spell effects on us.
	uint64_t m_player_time_ms = 0;
	bool m_player_loops = true;
	// InitWorld's spell effects, the FrontEnd's to keep from zone to zone (SetWorldEffects); one of
	// its own otherwise.
	std::shared_ptr<SpellEffects> m_spell_effects = std::make_shared<SpellEffects>();
	bool FindActor(uint16_t id, SpellEffects::Actor &actor) const;
	void PlaySpellSound(const SpellEffects::Request &request, uint16_t on, int slot);
	std::vector<SpellSound> m_spell_sounds;
	Missiles m_missiles;
	std::map<std::string, std::unique_ptr<render::CharacterModel>> m_missile_models; // by name; null not there
	uint64_t m_missiles_ms = 0; // the last UpdateMissiles
	std::vector<render::PointLight> m_carried_lights;
	std::vector<std::vector<int>> m_carried_light_regions;
	std::vector<render::PointLight> m_lights_for; // LightsFor's
	int m_hour = 12;
	float m_minute = 0;
	audio::EqSound *m_sound = nullptr;
	ActorSound m_my_sound;
	render::Environment m_sound_feet = render::Environment::Dry, m_sound_head = render::Environment::Dry;
	int m_safe_fall = 0;
	std::function<int(float)> m_fall_damage;

	CameraSetup m_own_camera;
	CameraSetup *m_cam = &m_own_camera;
	Rect m_viewport, m_view; // SetViewport's, and where the last Render drew
	bool m_has_viewport = false;
	float m_aspect = 4.0f / 3; // the last Render's width over height, for the lens
	float m_orbit = 0;      // chase camera heading relative to the character's
	float m_pitch = 0;      // degrees, negative looks down
	float m_distance = 0;   // chase camera distance; 0 = from the character's height
	float m_zoom_target = 0; // where the wheel has the chase camera headed (Zeal's desired_zoom)
	void GlideZoom(float ms);
	size_t m_triangles_drawn = 0;
	RenderTimes m_times;

	Weather::Effects m_weather;
	// A rain's or snow's clouds: those falling carry on into the others where they hit. The
	// newest is last; any before it are stopped, their last particles still falling.
	struct WeatherClouds
	{
		std::unique_ptr<render::ParticleCloud> ground, water, falling;
	};
	std::vector<WeatherClouds> m_weather_clouds;
	Weather::Kind m_cloud_kind = Weather::Kind::None;
	const render::Texture *m_rain_ring = nullptr, *m_snowflake = nullptr; // gequip's, m_spell_effects
};
