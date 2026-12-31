# Headless client bots

Status: 2026-12-24, on `main`. Built: phase 1 (a bot, and the switch, in a raid too), much of phase 2 (the
brain), and of phase 3 the window, saved groups, orders and delete. Where it was left, and what's next, is just below. The rest is
design. "Checked" means read in the source, not run.

## Where it was left

The last thing done is a resurrected bot looting its corpse and putting its gear back on (Resurrection, as built), tried on the local
server. Nothing is half done in the code. Next, in the order suggested:

1. **The rest of the brain:** resist debuffs, snares, off-tanks, enchanters' animations, healing pets; camp and crawl, mana breaks, recovering from a wipe. With those:
   Lay on Hands, Harm Touch, Feign Death, disciplines, bows and throwing.
2. **The roster:** hiring that syncs by itself, a bench, and orders and stances kept from one game to the next.
3. **Swimming:** bots go at their running speed in water, and others see them jump. It's looks for the most part: they still get
   there. The `.wtr` files say where water is; the damping is in `frontend/spawn_actor.cpp`.

Left out on purpose: spreading melee out round an enemy. All of them behind it is what counts (Movement, 5).

Left out on purpose: a rule for a bot that's stuck. Routes needn't be perfect, since `/bot come` summons it (Movement, 3).

Looked at and left: Lua can't give a route (only line of sight and the floor's height), so it's for `#botcome` and the like. No
server C++ is needed for any of this.

Not tried yet: anything of the new walking on Windows; the line indoors (only simulated); a real dungeon with a full group; you as
its tank or healer; a bot that stays with an enemy coming to it; recalling a group of five, or in a raid.

## Goal

**Play with a full party, alone.** Day to day that's a normal group: you and five bots, leveling, camping and clearing
dungeons. When you want a raid, bring more of your roster. You hire bots as you go, gear them with what you win
together, command them, and can step into any of them.

The group is the normal case and has to be good by itself. A raid is the same system with more bots and a few extras.

1. **Your roster is permanent.** You hire by class. A bot arrives at your level with spells and skills but no
   armor or weapons, and keeps its name, level and gear for good.
2. **Bots level with you.** They earn experience as you play. One left on the bench catches up when you bring it
   back, and that boost is permanent.
3. **Gear is the progression.** Hiring gives none. All of it is won, and you hand it out.
   You loot; bots loot only when told.
4. **Bots play well on their own.** They follow you, attack your target when you're fighting, heal, buff and recover.
5. **You can override them.** Turn spells on or off, move and position them, call panic orders, and save boss plans.
   In a raid, orders go to roles and groups first, and to one bot when needed.
6. **You can be anyone.** Jump into any bot, mid-fight if it can be made to work, otherwise only out of combat.
   The character you leave goes on auto.

It's for Single Player only. Normal online play never starts it, but a server could allow it later.
60 clients is the working ceiling until it's measured.

**What it isn't:** bots don't play without you, and hiring isn't a shortcut to raid gear.

**It works when:**

- **Group:** you log in, bring five bots, and clear a dungeon or hold a camp for an evening. You mostly play your own
  character and rarely give an order.
- **Raid:** you take a raid of bots into a boss fight on a saved plan, a healer gets in trouble, you jump into that
  healer, save the pull and jump back, then hand out the loot.

## Decision

Each bot is a headless Gnomebrew client: a normal connection to the server, driven by code.

| Option | Why not |
|---|---|
| Port EQEmu's bots | They're NPCs with their own tables, so you can't switch into one without converting it |
| AI-driven characters inside the zone server | Best pathfinding and information, but it needs new server work for loading and zoning, and every switch needs a zone-in |

Headless keeps nearly everything in this repo. The price is that a bot knows only what packets tell
it, and the client needs its own pathfinding.

## How it fits together

```
Gnomebrew
   +-- your screen, attached to one session
   |
   +-- bots library (its own thread)
          +-- shared picture and leader (the brain)
          +-- Your character: session, no jobs ---+
          +-- Cleric:         session + bot ------+--> EQ server
          +-- Warrior:        session + bot ------+
          +-- Wizard:         session + bot ------+
```

- **`bots/` library:** holds every session, yours included, and one central brain. Uses `core/`, with no windows or
  drawing.
- **Gnomebrew:** runs the library on its own thread, shows one session, and has the bot window.
- **`gnomebrew-bots`:** the same library in a small console program, for testing on Linux and for load tests.
- **Server:** sees ordinary players. It gains one command, `#botsync`.

**Why not a separate bot program?** An earlier draft had one. Jumping between characters mid-fight needs one program
to hold every connection. A separate one would have to hold yours too, and pass the whole game through to the screen.
Inside Gnomebrew, a switch only changes which session the screen uses.

The cost: a crash takes everyone down, and bots compete with the game for CPU. Their own thread limits the second.
If phase 1 shows this doesn't work, fall back to a separate program with relog switching, out of combat only.

## What exists already

Checked in this repo:

- `LoginSession`, `WorldSession` and `ZoneSession` are separate objects, and I found no shared game state between them.
- `ZoneSession::Pump(0, ...)` doesn't wait, so one loop can serve many sessions.
- `ZoneSession` has calls for movement, targeting, casting, memorizing, melee, assist, pets, groups, raids,
  looting, trading, resurrection answers, zoning and camping.
- `WorldSession::BeginZoning` handles going back through world to the next zone.
- `eqclient` exercises most of this from the command line, but handles one character at a time.
- `SpellFile` reads what a brain needs from a spell: mana, range, times, effects, target type and class levels.
- `.eqr` record and replay can test a brain with no server.

- `WorldSession` can create and delete characters, which hiring and dismissing need.

Missing: a multi-bot loop, a brain, pathfinding, commands, switching and the window.

## Bot loop

One loop, about every 50 ms:

1. Pump every bot's session, and update the shared picture.
2. If it's due, or something urgent happened, run the leader and hand out jobs.
3. Each bot takes the next step of its job, and moves.

Spells, strings and maps are loaded once and shared. Start on one thread. Split bots across threads only if
measurement says so.

Each bot moves through these states: offline, logging in, at world, entering, in zone, zoning, camping, failed.
A failed bot retries with a growing delay and reports why. Log bots in one at a time.

### Jobs the client has to do

These come from the server code, and a bare session doesn't do them:

- **Buffs:** the client keeps the live list and counts it down.
- **Food and drink:** the server makes a character hungry, but the client has to eat. Hungry bots recover more slowly.
- **Zone lines:** the server accepts an ordinary zone request only near a matching zone point, so bots must walk there.
- **Questions:** resurrection, translocation and group or raid invitations all need an answer.

### Rules that live in the front end

`core/` sends a cast, but the checks around it are in `frontend/`:

| Module | Reuse |
|---|---|
| `skills.*` | As it is: uses only `core/`, and `eqclient` already links it |
| `buffs.*`, `spell_focus.*` | Mostly: no window code included, but some chat text |
| `spell_cast.*` | Needs its rules split from `WindowManager` |
| `melee_attack.cpp`, `ranged_attack.cpp` | Need their rules split from `Frontend` |
| `game_values.*` | Tied to the UI's value source; split out the max HP and mana sums |
| `player_movement.*` | Needs a `render::ZoneScene`; too heavy to start with |

Buffs matter most. The front end keeps the live buff list and supplies it through `ZoneSession::current_buffs`,
so each bot needs its own `Buffs`, or an equivalent.

Split these out when a phase needs them, with no change to how the game behaves.

## The brain

One central brain runs the party, whether that's one bot, a group or a raid. Bots don't work out each other's state or talk to each other.

```
sessions --> Shared picture --> Leader --> one job per bot --> Bot --> its session
                                  ^
                  your orders, boss plan, spell switches
```

### Group first, raid on top

The leader works from who is there, not from raid slots. The same code runs at every size:

| | Group (you + 5) | Raid adds |
|---|---|---|
| Healing | Usually one healer watching everyone, saving mana for the next pull | Healers assigned to tanks and groups, a rotation, a reserve |
| Tanking | One tank picks up everything | Off-tanks for adds |
| Adds | Mez, else root, else off-tank, else kill them one at a time | One controller per add, with a backup |
| Roles | One bot covers several: a druid heals, snares and nukes | More specialists |
| Pace | Pull after pull, with mana breaks | One big fight at a time |
| Setup | None: it works from the classes present | Assignments and boss plans |

What a group needs that a raid hardly does:

- **Your own role counts.** You're a sixth of the group. If you're the tank, bots heal you and hold damage until you
  have the target. If you're the healer, a bot tanks and no bot takes over your job, though one can help in an emergency.
  Your role comes from your class and can be changed.
- **Missing classes are normal.** Each job has a list of who does it best, and the next one down takes it: no cleric
  means the druid or shaman heals, no enchanter means rooting or off-tanking. Any five bots should work, just not equally well.
- **Pace.** The leader knows everyone's mana. Bots sit between fights, and it tells you when the healer is low. If a
  bot is the puller, it waits until the group is ready.
- **Camp or crawl.** Follow you through a dungeon, or hold a camp and bring pulls back to it. Bots pull only when told.

### Why central

Read in the source of EQEmu (8cc44c5) and mod-playerbots (43b4ac6), December 2026:

- **EQEmu:** each bot runs its own AI (`Bot::AI_Process`). Before a cast, `IsTargetAlreadyReceivingSpell` looks for another
  bot casting the same spell on the same target. Two different heals can still land on one person.
- **EQEmu's `HealRotation`:** one shared object that picks the target and whose turn it is. Central, but only for
  healing, and the player has to set it up.
- **Playerbots:** each bot runs its own engine, and healers pick by lowest health, adjusted for distance.
  `PartyMemberToHeal` skips someone already being healed only outside raids and above a medium health level. In a raid, healers can
  pile onto one target. Some raid bosses have shared state of their own.

We also know things a lone client can't:

- The server sends a raid member's health only to their own raid group and whoever targets them
  (`Raid::SendHPPacketsFrom`), and only as a percentage.
- `OP_BeginCast` names the caster and the spell, but not the target.
- We hold every bot's session, so one place can know exact health, mana, buffs, gems, recasts, casts and targets for all.

### 1. The shared picture

Every session's events update one shared view:

- **Members:** health, mana, buffs, place, target, cast in progress and when it lands, which gems are ready, role, group.
- **Enemies:** place, health percentage, who they're hitting, what's on them (slowed, mezzed, rooted, and until when).
- **Incoming:** heals on the way to each member, and recent damage taken per second.

Sessions in the same zone see many of the same things. Spawn ids are the zone's, so views merge by zone and id. Drop an
enemy only once no session sees it.

**What it can't know:** an enemy's exact health or its hate list. Who's being hit is visible. Aggro is an estimate from
damage and healing done, so casters hold back early and the leader reacts when a target turns.

### 2. The leader

It runs about four times a second, and at once on urgent events: a big hit, a death, a new add, a panic order. It hands
out jobs in this order:

1. **Panic orders.**
2. **Tanking:** who holds the main target and each add.
3. **Healing:** see below.
4. **Crowd control:** one bot per add, renewed before it wears off, with a second bot ready if it's resisted.
5. **Debuffs:** one slow and one of each resist debuff per target.
6. **Damage:** your target, held back until the tank has it.
7. **Resurrection, cures and buffs:** one bot per need. Buffs only out of a fight, unless they're short ones.
8. **Rest:** who sits, so mana recovers in turns.

Jobs nobody can do are skipped, and one bot can hold several, taking the most urgent first. A lone healer heals before
it does anything else.

Your orders and the boss plan limit what it may choose. A spell that's off is never assigned, and a bot told to
stay gets only jobs it can do from there.

**Healing** is the best example of why this is central. For each member the leader works out:

`expected health = health now + heals on the way - damage expected before the next heal lands`

It heals whoever is expected to fall below their limit, tanks first, choosing the healer who is in range, has the mana, and
whose spell lands in time and wastes least. With one healer, that comes down to who to heal first
and which spell saves the most mana. In a raid, a boss tank gets a rotation of evenly spaced long heals, with a fast healer
in reserve. If a heal is no longer needed, that healer stops the cast and saves the mana:
`ZoneSession::StopCasting()` (an empty `OP_ManaChange`) makes the server interrupt any spell, not only a song, and
mana is only spent when a spell finishes.

A job isn't changed without a good reason, so bots don't dither between two targets.

### 3. The bot

It carries out one job: get in range, face, find line of sight, wait for the gem, cast, report how it went.

It keeps a few reflexes that don't wait for the leader:

- Get out of trouble: drop aggro, or step out of something harmful.
- Stand up, eat and drink, answer a resurrection.
- Retry after a fizzle or interruption.
- With no job: defend itself and follow. In another zone from everyone: defend itself and stay there.

### Class tables

Which spells and abilities do each job, at each level, as data rather than code. A role (tank, healer, melee,
caster, crowd control, puller) comes from the class and can be changed.

First classes: warrior, cleric, enchanter and wizard. They cover tanking, healing, control and damage.

### Auto mode, the default

- Follow once you're a little out of range, not on every step.
- Attack your target once you're in combat with it. Targeting something isn't enough.
- Stop when you stop, or when the target dies.

Your own character is in the shared picture too, so bots heal and protect you. The leader gives you no jobs, but counts
the role you fill.

### When the party dies

This will happen often in dungeons, so it's part of a good group, not an extra. Proposed:

- **Someone can still resurrect:** the leader waits until the fight is over, then has the best resurrecter bring people
  back, other resurrecters and healers first. Bots accept a resurrection by themselves.
- **Nobody can:** each bot returns to its bind point and waits there. Bots don't run back on their own. You give the
  order, and they travel with you, as they do anywhere else.
- **Corpses:** a bot back at its own corpse loots it and puts its gear back on without being told. This is the one
  exception to "bots loot only when told". The window lists each corpse still out there, and its zone.
- **Bind points:** bots should be bound where you are, or a wipe scatters them over several zones.

### Seeing why

Every decision is logged with its reason, such as "Cleric 3: heal the tank, expected 31% in 4 s". The bot window can show the
current job, and a recorded picture can be replayed with no server to test a change.

### Cost

One leader looks over the party once, where separate brains would each look at everyone. All of it runs on the
bot thread, so there's nothing to keep in step between bots. Only your own character's state comes from the game thread.

## Commanding

In a group, auto mode should cover most of it. The everyday orders are few: follow, camp here, pull, hold, back off,
and one bot's spell switches. All five bots fit in the window at once, so you can click one directly. Roles and raid groups matter once there
are too many to name.

**Who:** everyone, a role (healers, melee, casters, tanks), a raid group, or one bot. The narrowest order wins, so
"cleric 2, stay" holds while everyone else follows.

**How long:** an order overrides auto until you release it. "Back to auto" releases everyone, or whoever you name.

| Kind | Orders |
|---|---|
| Movement | go here (where you stand, or a click on the ground), stay here, come back, follow |
| Position | melee behind the target, casters at range, tank faces it away, spread out |
| Fight | attack this, off-tank this, hold, only assist |
| Panic | back off, everyone run to me, evacuate, save the tank |
| Spells | on or off for one spell, a kind of spell (nukes, slows), a bot or a class |

You can also order bots through group or raid chat, which helps testing.

Panic orders beat everything and act at once, interrupting casts. Give them keys, not just buttons.

**Boss plans** are for raids, and a group never needs one. A plan saves a setup under a name: who tanks, who off-tanks, which healers watch whom, the heal rotation,
where each role stands, and which spells are off. You load one before the pull. Places are saved as spots in the
zone, so a plan belongs to a zone and a boss. A plan refers to roles and slots rather than names, so it survives
a change of roster.

Start with plans that set things up. Reactions, such as "at 20% everyone runs", can come later.

## Roster and gear

**Hiring:** pick a class. Race, name and look are filled in and can be changed. It's created, logged in, synced to your
level and invited. It gets no armor or weapons.

**Your usual group:** save a set of bots under a name and bring them all with one click. Up to five bots join your group.
Beyond that Gnomebrew forms a raid, and goes back to a group when you're down to five, so ordinary play never gets the
raid experience rate.

**Bench:** logged out but kept. The roster remembers each bot's level and gear, so you can look without logging it in.

**Dismissing:** lists the gear that would be lost and asks you to confirm. Suggested: bots with gear you gave them
also need their name typed.

**Handing out gear:**

- The window shows who can use an item and what it would replace.
- Tradable items go through a normal trade that Gnomebrew runs from both sides, so the server needs nothing. The two
  characters must be close together.
- No-drop items are assigned from the corpse: you pick a bot in the loot window and it loots the item itself. No-drop
  trading stays off.
- In a group, every member may loot. A new raid starts at loot type 1, where only the raid leader can. Gnomebrew sets
  type 3 (leader and named looters) when it forms a raid, and adds you and the bots as looters.
- Raid leadership stays with the character that has it when you switch, so the character you switch to needs to be a
  looter too.

## Movement

1. **Walking and the trail** (built: `bots/walk.*`, `bots/trail.*`): the bots know where you are each frame, since your session is
   in the same program. This needs no map and covers most play.
   - A bot moves by the physics every client draws it with between its updates (`frontend/spawn_actor.*`), and sends its
     velocity, so it's where others see it. The first version covered half the ground that its speed told of, and every update
     pulled it back 15 units; now it's under 1 as a rule, 2.2 at worst (three bots, 24 s of running and stopping).
   - It matches your pace and walks the way you walked, to 7 units behind you (`PlanFollow`). All of them have that same place,
     so they stand in each other. Places of their own, in rows, were tried and taken out: a bot could go between its place and
     your trail for good, and never stand still. One that's resting lets you stray further before it gets up.
   - Between two places a bot's height goes evenly, and where a hill bulges between them that's through the ground, where others see it
     black or not at all. So after each step feet that are under the ground go up onto it (`Bot::KeepAboveGround`), by the `.map`; never
     down to it, since they may be swimming. Checked on 2026-12-25 in Steamfont: 0 steps under the ground, following, catching up and fighting.
   - Heights go by the middle of the body, so they're put right for the difference between your size and the bot's.
   - Not yet: swimming, which is slower than a bot thinks.
2. **Routes** (built: `bots/zone_walls.*`, `bots/zone_routes.*`): round the walls, from the server's `Maps` folder, when a bot is
   more than 8 units off your trail: to an enemy, to whoever it casts on, back to where it stays, to you, and to a zone line.
   - The folder is the running server's: the launcher says where with the login (`BotHooks::Login::maps`), `gnomebrew-bots`
     has `--maps`. Without it, or until a zone's been read, bots walk as before: straight.
   - `ZoneWalls` reads the `.map` (178 zones) into a tree of triangles: `Clear` between two places, the `Floor` under one, and
     `CanWalk`, straight along the floor with no wall or ledge. Checked against the server's own reader on random lines in
     every zone: 99.8% the same, and the floors all but 11 of 712,000.
   - `ZoneRoutes::Find`: straight if that can be walked within 200 units. Else over the `.path` (61 zones, most dungeons: places and
     their neighbours, a search of our own) or the `.nav` (117: Detour, in `third_party/detour`). Else felt out over the floor in
     steps of 7 (`OverFloor`), up to 500 units and a fixed amount of work, since the files leave gaps: Ak'Anon's covers part of
     the city, East Cabilis's is in five pieces, South Karana's has holes.
   - `ZoneMaps` reads each zone once, on a thread of its own, for all the bots there, and lets go a minute after the last has left.
     `RouteWalk` keeps a bot to its route, and looks again at most twice a second when the goal moves.
   - Melee doesn't stop at a wall any more because the enemy's within reach behind it.
   - Portals and teleports in the files aren't used. No way known: straight there, as before, and `/bot log` says so.
   - Between two places where monsters stand, up to 400 units apart, there's a way in 94% of 64,700 tries over all the zones. The worst
     are Felwithe's guild halls (28%; most need a teleport pad), East Cabilis and Acrylia (42%), Ak'Anon (48%).
   - Cost: a zone is 10 to 80 MB and up to about a second to read; a route is well under 1 ms as a rule, and 10 to 50 ms
     at worst, when nothing's found.

   Checked on 2026-12-24 on the local server with a warrior and a cleric, `gnomebrew-bots`' `walls` step counting every step that went
   through one: Lower Guk (1,592 units each over four moves), Blackburrow with fights, a heal and a stay, Qeynos and Erudin (meshes). None
   did. In the front end's own bot thread too. Not yet: on Windows, a full group, the way out of a zone off the trail.
3. **Stuck:** the player's call. Following is on foot; `/bot come` summons, always, however near the bot is (`#botcome`). Within 200
   units it used to be left to walk, which was no help to one behind a wall. Checked on 2026-12-24 on the local server: six
   summons from 40 units off, each there in 0.1 s. It doesn't break off a fight: a bot with an enemy goes back to it.
4. **Sight for casters** (built: `Bot::CastJob`, `Sighting` and `RouteWalk::Leads` in `bots/zone_routes.*`): the zone looks for a clear
   line once, as a cast begins, from body to body, and only for what harms (`Mob::CastSpell`). Heals and buffs go through walls, so
   nobody moves for those.
   - Before a nuke, mez, slow or root a bot looks along the same line. If a wall's in it, it walks its route until it sees the
     enemy, and 0.3 s more, so as not to stand at the very edge of a corner.
   - If the enemy's on the move it waits up to 4 s first: a pull comes to it.
   - Only if the way comes into sight within 150 units, and for one that stays, within its 75. Else the enemy may be a floor up, and
     thousands of units away on foot. Then it leaves that one out for 15 s, or until it sees it, and the brain gives it something else;
     `/bot log` says so. Where the map shows no way it goes straight, as for the rest.
   - Without the maps it's as before: 25 closer after each cast that never began.
   - Checked on 2026-12-24 on the local server, an enchanter and a druid round a corner in Blackburrow, the same fight before and after: 17
     casts lost to "You cannot see your target", now none, and the first slow begun after 1.5 s, not 5.3. Following, staying too far
     off, and an enemy a floor up too. Not yet: a pull, a mez on an add, a mesh zone, a full group, Windows.
   - Found on the way: bots learn of a fight from its blows, which the zone sends 75 units (`Range:DamageMessages`). One that stays further
     off than that knows nothing of it.

5. **Melee from behind** (built: `bots/flank.*`, `Bot::Fight`): an enemy dodges, parries, blocks and ripostes only what comes from within 56
   degrees of the way it faces (`Mob::AvoidDamage`), an enraged one too, and a backstab needs more than 90 (`Mob::BehindMob`).
   - Every bot in melee goes to the enemy's back, 7 units from it, and round it, not through it. They share the one place.
   - Not the tank, nor the bot it's hitting (`Job::behind`): it would only turn with them. They fight from where they are.
   - A bot past 95 degrees stays there. If the enemy turns, it goes round again after half a second, since it may only have looked round.
   - No room behind (a wall, a ledge): 150, 120 or 100 degrees round, either way; then its sides, at 75; else from where it is.
   - An enemy on the move is run after, as before. One that turns as fast as the bot goes round it is hit from the front after 4 s, for 3 s.
   - A bot's height beside a monster is by the floor under it. The sum from its size was 9 units out for a raptor of size 35, and the bot
     sank into the ground.
   - Checked on 2026-12-25 on the local server, one warrior bot and the player's warrior in Blackburrow, with `gnomebrew-bots`' `blows` step: a
     froglok knight in the open (14 of 14 swings from behind), a giant raptor (7 of 7), and two enemies backed against a wall (15 of 16 from
     behind or the side, 1 on the way round). It went round again when the player took the enemy back. No steps through a wall.
     Not yet: several in melee, a bot as the tank for others, an enemy that runs, a rogue, a mesh zone, Windows.

Bots move at their real run speed. The server's warp detector is off by default. The zone,
gate and fast-memorize detectors are on, but they only log, so they won't block a bot.

**Zoning:** the bots see which zone you're entering and where you crossed. Each one walks to that spot
and asks to zone. If the zone refuses, the bot retries. The bundle has 30 dynamic zones.

## Threads

With the bots inside Gnomebrew there's no network link between them. What passes between the threads:

- **To the bots:** orders, switch, hire, bench, sync.
- **To the bots, every frame:** your character's state, for the shared picture.
- **From the bots:** each one's zone, HP, mana, target, action and problems, as a snapshot the window draws.

The screen's session is run by the game thread, and the rest by the bot thread. A switch hands one session over
each way, at the top of the loop, so no session is ever used by two threads.

## Server: `#botcome`

Built. The bots' `#` commands are Lua, in the server's `quests/lua_modules/gnomebrew-bots/` (its README), with no C++
changed: `quests/global/global_player.lua` hands them the commands the server doesn't know. `#botcome <zone> <x> <y> <z>`
moves whoever sends it. They're off unless the data bucket `gnomebrew-bots` is `1`, which the launcher sets each time it
starts the server. `#botsync` goes in the same place.

## Server: spells in the book by themselves

Built, in the same directory and behind the same bucket: `autoscribe.lua` runs as a character comes into a zone (logging
in too) and as it gains a level, and puts every spell of its class up to its level in its book. Every character, your main
one too. When the 256 pages run out (a druid's or an enchanter's near 65), the lowest spells that aren't memorized make
room for higher ones. It can't use `EVENT_CONNECT`: nothing in this server sets `firstlogon` back to 1, so it never comes.

## Server: skills by themselves

Built, in the same directory and behind the same bucket: `autoskill.lua` runs where `autoscribe.lua` does, and raises every
skill of the class to the most its level allows, with specializations to 50. Every character, your main one too, from level 1. Not
fishing, trade skills, alcohol tolerance or begging, which `MaxSkills()` would raise too. It raises them silently and says so in
one line; a server built before `SetSkill` took `silent` in Lua has "You have become better at..." for each.

Checked on 2026-12-24 on the local server against `skill_caps`: a new cleric at level 1, and a warrior from 1 to 59. Not the silent
way, which needs the server rebuilt.

## Server: `#botsync <level> [name]`

Built, in the same directory and behind the same bucket: `botsync.lua`. In the game, `/bot sync NAME` sends it for one bot
and `/bot sync` for all of them, with your level and your name. It:

1. Raises the level to the one asked for, up to the server's cap (`Character:MaxLevel`). Never lowers it.
2. Copies the keys and zone flags of the character named, if they're in the same zone. Not a GM's: the server says a GM has
   them all.

Checked on 2026-12-23 on the local server: a cleric from 19 to 24 and to 59, which then memorized its new heals, and a key and a
flag copied between two characters who aren't GMs.

It gives no armor or weapons: bots start with what the server gives a new character.

**It's for every character in the party, your main one too.** You can switch into any of them, and the one you leave
becomes a bot, so there's no "bot account" to check for. A character that isn't behind gets no level from it.
Spells and skills need nothing from it: the level gained brings them (above).

**It needs no GM.** The command is Lua, works for ordinary accounts and never touches the GM flag. It and
`#botcome` are the only `#` commands the bots use, and only for what a client can't do. Everything else goes through what a player's client sends:
making the character, wearing gear, memorizing, casting, trading and looting. A bot also scribes by itself any scroll
it's carrying that it can use. (The test scripts for `gnomebrew-bots` do use GM commands, to set up a test.)

`SetLevel(level, true)` starts the level's experience over, so it's skipped when the character is already there.

**Keys and flags follow you.** If you can enter a zone, your bots can. The sync copies them from your character, so it
names you. Keys are in `character_keyring`
and zone flags in `character_zone_flags`. Lua can check and add both (`KeyRingCheck`, `KeyRingAdd`, `HasZoneFlag`,
`SetZoneFlag`), but no call to list keys was found, so `botsync.lua` has a list of the keys in `keyring_data`, and tries every zone. Alternate abilities don't follow: bots earn them by playing.

**Experience** is split by the normal rules, with a Single Player setting to raise the rate. The server already has the
rules: `Character:ExpMultiplier`, `GroupExpMultiplier`, `RaidExpMultiplier` (0.6 by default) and `AAExpMultiplier`.

Later the same sync runs by itself when you hire a bot, when anyone comes off the bench, and when anyone gains a level.

After a sync, the bot memorizes its spell set. That's the brain's job.

**Turning it on:** the launcher sets a `gnomebrew-bots` data bucket through SQL, and the Lua checks it. `native/bots.sh on` in the server's repo sets it on the native
server. No other install has it set, so the commands are off everywhere else.

## Accounts

`World:AccountSessionLimit` is 1, so **use one account per bot**. World also looks up some clients by account id
alone, which is ambiguous when two characters share an account.

- The Single Player login server creates an account at first login. That first login is rejected; try again.
- In SINGLE PLAYER every character has an account of its own: the question after the server starts lists them all from
  its database and makes a new character on the first free `singleplayerN`, and character select has one slot. So any
  character can be a bot, and a switch plays another account.
- `[SinglePlayer] GM=1` makes every local account a GM, the bots' too (they're all the player's, and a switch plays
  a bot's).
- The roster, roles, spell switches and boss plans are saved in `Gnomebrew.ini`, like all settings.

## Switching

The aim is to jump into any bot in the same zone, mid-fight, with no loading screen.

1. The bot thread finishes its current step for that bot and hands its session over.
2. Your old session goes to the bot thread, and the leader starts giving it jobs. Your orders stay in force.
3. The screen attaches to the new session and rebuilds its windows.
4. The party follows whoever you are now.

**What makes it hard:** `Frontend` owns its `LoginSession`, `WorldSession` and `ZoneSession` by value
(`frontend/frontend.h`), and about 20 modules keep a pointer to that one zone session. The session has to become
replaceable everywhere before anything can switch. Some modules also keep their own state. Spawns, items and
the profile live in the session, so they come along. Buffs, casting, group, raid and ability timers live in the
modules, so the bot has to keep the same things and hand them over.

**What makes it easier:** in the same zone, the zone and its models are already loaded.

Details to settle: a cast in progress should carry on. Chat windows keep their text. "Attack your target" means
whoever you are now, so set the new target before the party reacts, or it could change targets by accident.

A bot in another zone needs a zone load, so that switch isn't instant.

**If mid-fight proves bad,** require everyone involved to be out of combat. If the whole approach fails, relog:
both characters log out and back in with roles swapped.

## Keeping it out of online play

- Only the SINGLE PLAYER path starts the bots.
- Bots connect only to 127.0.0.1. Lifting that later should be a deliberate change.
- `core/login_guard` still blocks TAKP's servers, because bots log in through `LoginSession`.
- A server that wants bots later should have to say so, and the client should check.
- With bots off, the game must behave exactly as it does now.

## Plan

Built on `main`; phases 1 to 3 so far came from a `headless-bots` branch, merged on 2026-12-24.

The group comes first, and is worth having even if raids never work out. Raid work starts at phase 6. Each phase ends
in something you can run.

### 1. One bot, and a switch

**1a. One cleric.** The `bots/` library and `gnomebrew-bots`. One cleric joins your group, follows, assists and heals.
**Done when** the cleric survives ten zone lines and a death.

Built. Found on the way:

- A client has to notice its own death: the server tells the victim only when an NPC did it. So the connection takes
  hits off its own hit points and reports a death below -10, as eqgame does. A GM's `#kill` tells the victim nothing, so
  it can't be used to test this.
- A new caster starts with its first spells as unscribed scrolls (`autoscribe.lua` has them in the book already).
- Raising a level without its skills makes most casts fizzle (`autoskill.lua` raises them with it).
- In the test fights against a much higher monster, it turned on the healer every time. Bots don't manage aggro yet.

**1b. Early load check.** 6, 12 and 24 simple bots that follow and cast, with `gnomebrew-bots`. It's a warning, not the
final answer: phase 6 is the full test.
**Done when** the client CPU, zone CPU and action delay at each size are written down here, and nothing rules out 24.

Done, and nothing rules out 24. Measured 2026-12-22 on Linux (4 cores of a Ryzen 5 3600, server and bots on the same
machine). Level 20 clerics follow a leader and cast Minor Healing on it as fast as it comes back, about one cast every
3.3 s each. CPU is in percent of one core, from the 30 s of casting:

| | 6 bots | 12 bots | 24 bots |
|---|---|---|---|
| Client CPU, all threads | 1.2% | 2.4% | 6.3% |
| Zone CPU, the bots' zone | 2.8% | 4.9% | 11.5% |
| The loop's work each turn, mean / 99th percentile | 0.19 / 1.0 ms | 0.37 / 1.5 ms | 0.72 / 2.6 ms |
| Action delay (ask to cast, to hearing it began), median / 95th | 51 / 53 ms | 52 / 53 ms | 53 / 104 ms |
| Traffic, all bots | 99 packets/s, 1.5 KB/s | 368, 6 KB/s | 1322, 22 KB/s |
| Casts landed, of those asked | 54 of 55 | 108 of 109 | 216 of 220 |
| Everyone through a zone line and beside the leader | 2.7 s | 2.9 s | 3.4 s |

- The action delay is mostly our own loop: it looks every 50 ms, so an answer is seen one turn later, or two.
- Traffic grows about fourfold for twice the bots, as expected. The CPU doesn't yet, but would in a raid.
- Not covered: fights, looking for paths, the leader's brain, Windows, and the game drawing beside it. That's phase 6.
- To run it again: `drill` and `measure` in a `gnomebrew-bots` script.
- **A server fault on Linux, and it can hit the player too.** In two of three camp-outs of 24 bots, the zone dropped
  one character as linkdead as others left, without telling its client (`transport=[SendError(0x00070000)]` in the zone's
  log). From the code: rdplib turns on `IP_RECVERR` for the one socket a zone's clients share, so the refused packet of a
  client that has gone makes the next `sendto`, to someone else, fail, and `tx.c` ends that connection. `IP_RECVERR` is
  Linux only. Fixed in the server with upstream's newer rdplib (171f565): six more camp-outs of 24 bots and
  their leader dropped nobody. A server without it still has the fault. Bots give up on
  an unanswered camp after 40 s, and one that's refused with error 1018 keeps trying.

**1c. The switch.** Make the front end's session replaceable, with no change to normal play. Switch between two idle
characters first, then in a fight.
**Done when** you can switch into the cleric and back in a fight, with buffs, casts and timers right.
This decides mid-fight or out-of-combat switching.

**Mid-fight switching holds**, so there's no out-of-combat rule. Checked on 2026-12-22 on the local server with
`frontend_preview`, a level 58 warrior (the player) and a level 19 cleric in North Qeynos:

- Into the cleric 0.7 s into its 3 s Healing, with a monster hitting it: the cast bar, the gem's and the recovery's
  times carried on, and the heal landed on the warrior. Out of the cleric in its Light Healing: the bot finished it.
- Four switches in a row in the fight, under a second apart. The warrior's target and auto attack came back each time, the
  bot kept attacking or healing, and Courage kept its ticks on both.
- Idle there and back, to a bot in another zone and back, and from a character who had just died and gone home.
- `/bot camp`, and a camp cancelled with `/stand`: the bot stops camping too.
- Normal play: one recorded session replayed in this build and in the one before 1c. The logs and pictures differ no more
  than two runs of the old build do.

A bot may have sat down to rest, so you can find yourself sitting after a switch, and have to stand to cast. `/bot switch`
typed while a zone is still loading is lost, like anything typed then.

How it works:

- The session object stays where it is and the two characters trade what's inside (`ZoneSession::SwapCharacter`), so no
  window or module had to change. What belongs to whoever runs a session (its log, its hooks) stays put.
- `CharacterState` (`frontend/character_state.h`) is the rest: buffs, the cast, gem and ability timers, the group's
  leader, the fight, and the account. A bot keeps the parts it doesn't use and gives them back.
- `BotRunner` (`bots/bot_runner.*`) is the bot thread. The game reaches it only through `BotHooks`
  (`frontend/bot_hooks.h`), and tells it each frame how you are. The swap runs between two steps, under the lock.
- In the game, after a SINGLE PLAYER login: `/bot add NAME CLASS [RACE]`, `/bot switch NAME`, `/bot come NAME`, `/bot sync [NAME]`, `/bot log [COUNT]`, `/bot camp NAME`, `/bot list`,
  `/bot invite NAME`, `/bot group`, and `/bot`, the window (phase 3). A bot's
  account is the one its character is on (the roster keeps it), or for one `/bot add` makes, `bot` and its name; all
  have your password. Bots camp when you do, and stop if you do.
- `/bot list` lists every character on the server, online or offline: SINGLE PLAYER's question gives the bots its list
  (`BotHooks::set_characters`), and `[SinglePlayer] Bots` keeps it with each one's account, and those made or switched
  out of since.
- Refused: between zones, dead, camping, on a boat. A boat isn't worth the work.
- In a raid it works as in a group. `RaidState` (`frontend/raid_state.h`) is what the raid module knows of a raid; a bot keeps
  its own up to date, and takes a raid invitation from whoever it follows. Checked on 2026-12-23 on the local server, two
  characters in a raid: there and back in one zone, and into a bot in another zone, with the members, groups, leader, loot
  type and raid window right each time. Not yet in a raid's fight, nor with more than two.
- A bot leaves your own character's spells alone; it only scribes and memorizes for characters that came in as bots.
- **Only a bot that's just been made comes to you by itself.** It sends `#botcome` with where you are, and the server's Lua
  moves it (above). One that's brought back with `/bot add NAME` stays where it logged out, and the character you leave by a
  switch stays where it is: you may want it there. `/bot come NAME` brings one from any zone.
- A bot follows you out of a zone only by a line you walk through, and only if it was with you there. A gate, a teleport, a
  death or a switch to somewhere else leaves it. One in the zone you're in follows you again.

### 2. A good group
First `#botsync` (built: `/bot sync`) and spell sets, run by hand, because testing a group needs leveled bots. No armor or weapons come
with it.
Then the shared picture and the leader (built, below), with warrior, cleric, enchanter and wizard tables. Routes are built too (Movement). Still to build: camp and crawl, mana breaks, and recovering from a wipe.
**Done when** you and five bots clear a dungeon and hold a camp on auto, with you as the tank, as the healer and as
damage, and again with no enchanter. After a full wipe, the party gets back to its corpses, has its gear on
and carries on, with no more than a few orders from you.

**The brain, as built** (December 2026):

- `bots/brain.*`: `ZoneWatch` keeps the enemies from every bot's session in a zone (whom each is hitting, what's on it and until
  when, resists in a row), and `Brain::Decide` turns a `Picture` into one `Job` per bot. Neither needs a session, so the
  tests give it made-up fights. `Party::Think` builds the picture and runs it every 250 ms, and at once after a death or a finished
  cast. Bots in another zone from you get a brain of their own.
- `bots/spell_use.*`: what a spell is for in a fight (heal, nuke, mez, root, slow), told from its effects, and how many of each kind a class
  keeps in its gems, 7 at the most: one is left for what's cast out of the book. Only single-target spells: one that hits an area would wake what's mezzed. Lifetaps are nukes: the one that does most
  for its mana is cast, and a tap counts double for a caster under 75% health. A shadow knight's spells aren't used yet.
- **Tank:** your class if you're a warrior, paladin or shadow knight, else the best bot, else anyone who fights hand to hand. A bot tank
  taunts whatever is on somebody else, whoever is worst off first.
- **Target:** yours, else the one it's on, else one that's awake. The mezzed come last, the first to wake first.
- **Heals:** one healer per wound, counting heals on the way. If you're the healer, bots heal only below 35%. Under 20% mana,
  only below 50%.
- **Adds:** mezzed again 6 s before they wake. Rooted if nobody can mez, while still on their way to someone. Given up on after
  three resists.
- **Damage** waits until the enemy has been on the tank for 2 s, or is down to 90%, whoever has it, or 8 s into the fight. Once begun
  on an enemy it goes on: it used to stop for 2 s each time the enemy looked away from the tank and back. Only a caster who's
  just had it taunted off them still waits. Bots that wait have the enemy targeted: the zone tells only them its health. Casters keep mana back (wizard 15%, enchanter 50%, healers 75%).
- **Abilities** (`frontend/strikes.*`, `Bot::UseStrike`; the player's own, `FrontEnd::AutoAbilities`): the server has kick, bash, slam, backstab and every strike of a monk's on one timer
  (`Client::OPCombatAbility`, `pTimerCombatAbility`), so a bot uses the one that's worth most for its time, as soon as the timer's out:
  its damage over its reuse, haste and all. Taunt has a timer of its own.
  - Monk: the best it knows. Kick, round kick (level 5), eagle strike (20), dragon punch or tail rake (25), flying kick (30). Tiger claw
    loses to eagle strike by the time it's learned well.
  - Warrior: bash with a shield (it adds the shield's armor, up to a fifth of the level and 2, and can stun), else kick. An ogre, troll or
    barbarian without a shield slams for the stun, until 55, when a kick stuns too.
  - Paladin, shadow knight and cleric: bash, with a shield. Ranger and beastlord: kick. The big races: slam, whatever their class.
  - Rogue: backstab, with a piercing weapon in the main hand. It waits up to 5 s for the enemy's back; from in front it's one more swing.
  - If the blow doesn't show within a second it's tried again, twice.
  - A monk mends itself under half its health (`Bot::Mend`), once the skill's over 50 and can't do harm.
  - Checked on 2026-12-25 on the local server: a monk's flying kick every 8.5 s, a rogue's backstab every 10 s with 22 of 22 swings from behind,
    a warrior's bash with a shield every 8 s. Not checked: slam, Mend.
- **The log:** each decision is a `BotHooks::Note` (a number, the time, who, what, why), the last 500 kept, for the window to
  ask what's new, and `/bot log [COUNT]` shows the latest in chat.

Checked on 2026-12-23 on the local server: a level 20 warrior, cleric, enchanter and wizard with a rogue leading, all without gear.
One level 16 gnoll, then two at once, with nobody lost; three more starting with almost no mana was a wipe. Four switches in one fight
with a warrior and a cleric. Not yet: you as the tank or the healer in a full group, a real dungeon, more than one group.

**Damage over time, as built** (`SpellUse::Dot`, `ZoneWatch`, `Brain::Decide`):

- **Who:** necromancers keep three in their gems, shamans and druids one: those that do most in a minute and can all be on it at once.
  Not yet shadow knights, rangers, beastlords, magicians and enchanters.
- **Whether it's worth it:** an enemy's health lost over the last 15 s says how long it has; until there's 4 s of that, a fight is
  taken to last 40 s from full health. A spell has to have the time for half its ticks, and what those do for its mana is weighed against the nukes.
- **Not twice:** `DotsStack`, after the zone's `Mob::FindAffectSlot`. The same one from the same caster only starts over. From two casters
  both count, but for those that slow or weaken it too (the Darkness line). The server can exempt a spell from that
  (`dot_stacking_exempt`), which the client's file doesn't say.
- Given up on by itself after three resists. Only on the one we fight. An add that's still being hurt isn't mezzed, since a tick would wake it: it's rooted.

**Cures, as built** (`bots/curing.*`, `Brain::Cure`):

- **What can be cured:** poison, disease, curses and blindness. The zone's rule (`Mob::SpellEffect`): a cure counts only where it's
  within 6 of what the ailment has in the same place, so Cure Poison does nothing at all to Envenomed Bolt and Abolish Poison takes it
  off at once. `CastsToCure` works it out, and nobody casts one that can't work.
- **When:** in a fight, from the gems, only what will take a tenth of someone's health or slows, blinds or drains them; heals come first. After
  it, everything, from the book too. The zone doesn't say how far a cure got: two casts more than it should take, and it's left.

**Resurrection, as built** (`Brain::Raise`, `Party::CorpsesIn`, `Bot::Raised`):

- After a fight, for a bot or the player who has died and isn't back at the corpse: healers first, then the player, then the rest. The best
  spell of whoever knows one (cleric 14, paladin 22, a necromancer's Convergence with its reagent), who rests for the mana and buffs nobody till then.
- The zone takes a spell for just cast as it's memorized (`Client::MemSpell`), and looks as a cast ends: a resurrection out of the book
  waits out its 15 or 20 s first (`ReadyOnceMemorized`).
- They're asked again after a minute without an answer, then left. One who's walked back isn't raised without being told: `/bot rez` does
  that, for the experience, once for each corpse.
- A bot says yes to one by itself and goes back. Before this it said yes and never went: the zone leaves the way there to the client
  (`FrontEnd::ResurrectComplete`).
- Back at the corpse it gets its gear back (`Bot::Recover`, `Bot::Dress`). As it dies it notes what it wears in each slot (the zone
  moves it all to the corpse without a word). Raised, it finds its corpse by name nearest where the resurrection put it, walks within
  20 (the zone loots from 33), opens it (the zone puts the coins in its purse), and takes each item with the right button's auto loot,
  what it wore first: the zone puts each in the first worn slot it fits, else the bags, a bag with what's in it. Then it swaps each item
  into the slot it wore it in, and what the zone put on it that it didn't wear goes back in the bags. A corpse that showed all 30 is
  opened again; one the zone stops (a lore item it has) is opened again without that item. The brain gives it no job meanwhile.

Checked on 2026-12-27 on the local server: a level 50 necromancer's Cascading Darkness and Asystole beside its nukes, cast again when resisted;
a cleric's Antidote on Envenomed Bolt, in the fight; a warrior, a necromancer and an enchanter raised from other zones, by themselves
and by `/bot rez`; and the player, in the game's own front end. Not checked: a druid's and a shaman's damage over time, two casters' on one enemy, the other kinds
of ailment, a paladin's or a necromancer's resurrection, and one after a real wipe.
Checked on 2026-12-30: a warrior raised by a cleric from North Qeynos back to South Qeynos looted its corpse (7 loots, a backpack with
what was in it) and wore its 5 items in their slots again, Ear2 and Wrist2 among them; a spare ring the zone put on it went back in the bags.

**Buffs, as built** (`bots/buffing.*`, `Brain::Buff`, `Brain::BuffInFight`):

- **Kinds**, told from the effects: a caster's own shield, health with armor, health alone (the Symbols, shamans' talismans), armor
  alone, mana regeneration, haste, strength, dexterity, damage shield, run speed. Haste, strength and dexterity are for those who
  fight hand to hand, mana for those who have it, the damage shield and runes for the tank, the rest for everyone. Not illusions,
  invisibility, levitation, nor what lasts under 5 minutes (90 s for haste, damage shields and one's own).
- **Resists**, a kind for each of the five: only against what enemies in the zone have cast on us three times in the last half
  hour. For everyone when there's a group's version, else for the tank.
- **In a fight**, from the gems: a rune on the tank when it's being hit, Avatar and its like on those who fight hand to hand, and a heal
  over time (the Celestial line) on the tank under 90% that's losing enough health to need it. Not once the enemy's nearly dead.
- **Who casts what:** `/bot buffs NAME KIND always|never|auto`, or the window's Buffs page (`BotOrders::buffs`, kept in `[SinglePlayer] BotBuffs`).
  The page (`ListBuffs`) has every kind the bot knows, with the best spell for one and for the group, gray with why when it can't cast it here
  (`Bot::WhyNot`). It shows the bot clicked on the Bots page, or one picked from its list: only those with a buff to cast are there.
  Always: before any other bot, and a resist or a rune on everyone, called for or not. Never: it's left to others.
- **Whether it takes** is `Buffs::WouldTake`, eqgame's FindAffectSlot on a copy. One that would take the place of a better one isn't
  cast, and one that's less than a fifth better than what's there isn't either, so two bots never undo each other's.
- **Who casts,** left to themselves: whoever has the best of the kind. A group's version when three or more in the caster's group need it and it isn't
  much worse. If the best is somebody low on mana, the others wait for them.
- **When:** nothing to fight, the player standing for 2 s, the caster keeping 40% of its mana (or full). Again with a minute left, or a
  quarter of a short one. `/bot buff` recasts what's under three quarters, down to 10% mana. A fight stops the cast.
- **Gems:** what's in one is cast on everyone first. Then the gem that's gone unused the longest, never one of a fight's, makes room.
  Your own characters keep the gems you gave them, and buff only from those.
- **Reagents** only if it carries them. A buff that goes off twice and doesn't show, or is lost four times, is left for 5 minutes.
- Your buffs come from the game each frame (`BotHooks::You`). With somebody else's client leading (`--follow`), theirs aren't known,
  and they get none unless a group's spell catches them.

**Pets, as built:** the best one a necromancer, shadow knight, magician, shaman, druid or beastlord knows is a buff of its own kind
(`BuffKind::Pet`): summoned out of a fight, from the book, when there's none and it carries the reagents (bone chips, malachite). The
focus items the spells name aren't needed: the zone doesn't ask for them. Of a magician's four of a level, water. A pet goes when its
owner zones or dies, so that's another reagent. `Brain::Decide` sends it (`Job::pet_on`, `Bot::LeadPet`) at whom the party fights, when
the damage dealers may start; never at what's mezzed; it's called off when the fight changes or its owner is told to keep out of it. It
taunts only when no warrior, paladin or shadow knight tanks. A pet's blows count as its owner's, the player's pet's too: the bots join
in. Not yet: enchanters' animations (they take no orders, and would wake what's mezzed), short-lived pets, and healing or buffing a pet.

**Trades, as built** (`Bot::Handle`): a bot says yes to its leader's trade, and accepts when they press Trade. With no room for it all it
calls the trade off and says so. It turns down anyone else. It gives nothing back yet: switch to it for that. Until it answered, the zone
kept whoever asked as asking, which made them busy to anyone else who then tried to trade with them.

Checked on 2026-12-25 with a level 1 necromancer: given bone chips it memorized and cast Cavorting Bones, sent the pet at what the player
hit, and summoned another after dying; trades to and from it over a switch, a switch in the middle of one, and one it had no room for.

Checked on 2026-12-24 on the local server: a level 59 cleric, druid and enchanter with a warrior leading ended with 5 to 7 buffs each,
through two fights, with a GM giving mana. On 2026-12-27: Rune V on a warrior before a fight and again in it, Celestial Elixir on it at 84%, Resist
Fire on it after enough fire (what we resist counts too), and `/bot buffs`, its page and what it keeps. Not checked: Avatar. Then played with from the game itself, and they work well there. Not yet: a raid.

What's missing: a shadow knight's spells, panic orders, off-tanks, resist debuffs, snares, Lay on Hands, Harm Touch, Feign Death and disciplines.
A fight with one that runs is over 10 s after the last blow, even if it comes back. Without gear a warrior bot can't hold an enemy
for long against a wizard's nukes.

### 3. Hiring and the roster
Hire (which runs `#botsync` for you), bench, catch-up, dismiss and saved groups, in a window. The window also does the
`/bot` commands and shows live what the bots are doing and why, from the brain's log.

Built: the window (`frontend/bots_window.*`), and saved groups (`frontend/bot_groups.*`). It's one of EQ's own kind, not like our
OPTIONS screen: those already move, size, minimize, fade and keep their place, and its background can be made see-through by
itself. The Bots page can leave out those that aren't in the game, and sorts by any column. Recalling a group logs its bots in, sends each `/bot come`, and invites them one at a time once they're in
your zone, asking three times; one that isn't there in 2 minutes is given up on, and said so.

`/bot delete NAME`, and the window's Delete, ask in EQ's confirmation dialog, then the bot camps if it's in the game, logs in as far
as the character list, and deletes itself from it (`BotConnection::Delete`). The account stays, empty. The server only marks a
character of level 30 or more as deleted, so its name stays taken.

Orders (`BotOrders`, kept by character in `Party`): stay or follow, and a stance. The brain knows them (`BrainMember`), so a bot
that's out of the fight isn't the tank and gets no jobs it won't do. One that stays fights what comes within 75 of its place while
the party's fight is elsewhere. A cast under way that the new stance doesn't allow is stopped.

What's missing: hiring that syncs by itself, a bench, and orders kept from one game to the next.

**Done when** you can hire a cleric at level 20 and have it fighting beside you without typing a command.

### 4. Commanding
Orders by bot, role and group, spell switches, positions, pulling, and panic keys.
**Done when** you can hold a camp, pull to it, and call everyone back without touching a single bot.

### 5. Gear, and the remaining classes
Who can use it, handing it over, and no-drop looting. Tables for every class, so any five make a group.
**Done when** you can hand out a dungeon boss's loot from one window, and a group with none of the first four classes works.

### 6. Raid-sized load test
The real bots, moving and fighting, at 24, 40 and 60, in raid groups.
**Done when** we know the largest size that plays well. That sets the raid limit and changes nothing for groups.

### 7. The raid
Healer and tank assignments, off-tanks, raid group orders, and saved boss plans.
**Done when** the raid scene in Goal works from start to finish.

## Testing

- **Brain:** give the leader a recorded or made-up shared picture, then check the jobs it hands out. No server needed.
  Most cases are six-person groups with different classes, including awkward ones; raids get their own set.
- **Loop:** `gnomebrew-bots` on Linux, against the local server, with a script of orders.
- **Switching:** many switches in a row in one fight, checking buffs, casts and timers after each.
- **Load:** all bots moving and fighting, not idle. Everyone's updates go to everyone nearby, so traffic grows
  much faster than the number of bots. Measure client CPU, frame rate, zone CPU, bandwidth, resent packets and action delay.
  The earlier 24-client test has no written result here; repeat it this way.

## Risks

| Risk | Plan |
|---|---|
| Mid-fight switching is too hard | Tested in phase 1c, with two fallbacks |
| A raid of fighting bots is too much for the PC or the zone | Early check in phase 1b, measured in phase 6. Groups don't depend on it |
| The brain grows without end | Class data in tables, four classes first |
| Raid needs make the group worse | The group is built and finished first; raid extras stay off in a group |
| One bad decision affects the whole party | Logged reasons, replayable pictures, reflexes in each bot |
| Commanding is fiddly | Little to command in a group; in a raid, roles first, keys for panic, plans for bosses |
| Bots get stuck | Trail first, then maps, then ask the player |
| Splitting front-end rules breaks the game | Small moves, checked with replays |

## Decided

- The normal case is a group: you and five bots. Raiding alone is the top end, on the same system.
- Bots are hired by class and kept for good.
- Bots level with you, and a catch-up boost is permanent.
- Bots earn their gear. You loot; bots loot only when told.
- In a raid, orders go to roles and groups first. In a group, mostly to everyone or one bot.
- Switching works mid-fight and in a raid. On a boat it doesn't, and needn't.
- Bots stay in the zone they're in. Only a new one comes to you by itself; the rest are told to.
- The bot window looks like our OPTIONS screen.
- One central brain runs the party at any size; bots carry out jobs.
- Experience follows the normal rules, with a setting to raise the rate. The default raid rate is fine for now.
- Keys and flags follow you. Bots earn alternate abilities.
- `#botcome` and `#botsync` are the only server commands the bots use. `#botsync` gives no armor or weapons, needs no GM, and applies to every character in the party, your
  main one too. Spells go in the book by themselves, on the server.
- No-drop loot is assigned to a bot from the corpse.
- "Go here" works from where you stand first, then by clicking the ground.
- Bots also take orders through group or raid chat.
- A sixth bot turns the group into a raid, and dropping to five turns it back.
- The work happens on `main`.

## To find out

1. How closely aggro can be estimated from what clients see. A rough estimate is enough to start.
2. Whether some zone access depends on quest globals or other quest state, which `#botsync` would have to copy too.
3. How bots get bound near you: a caster in the party, or `#botsync`.

## References

- Server: `zone/command.cpp`, `zone/exp.cpp` (`SetLevel`), `zone/inventory.cpp` (`SummonItem`),
  `zone/pathfinder_*.cpp`, `world/clientlist.cpp`, `common/ruletypes.h`
- Client: `core/zone_session.h`, `core/world_client.h`, `console/main.cpp`, `singleplayer/README.md`
- EQEmu bot commands, for ideas: [community guide](https://vegaseq.com/docs/server/bots/bot-commands)
- EQEmu bots: [source](https://github.com/EQEmu/Server), `zone/bot.cpp`, `zone/botspellsai.cpp`, `zone/heal_rotation.cpp`
- Playerbots: [source](https://github.com/mod-playerbots/mod-playerbots), `src/Bot/Engine/Engine.cpp`,
  `src/Ai/Base/Value/PartyMemberToHeal.cpp`; for ideas, not for copying

The EQEmu command guide was read only as a search summary.
