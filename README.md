# Gnomebrew

A from-scratch client for EverQuest's Mac-era servers (TAKP, The Al'Kabor Project). It reads the
art, models, UI files and sounds from your own EverQuest install, never runs `eqgame.exe`, and
aims to look and behave like the original client.

Two programs share one core:

- **`eqclient_gui`** (Windows, built as `Gnomebrew.exe`): the game client. It takes you from the login screen and server
  select through character select and creation into the 3D world, with eqgame's own windows,
  music and ambient sound.
- **`eqclient`** (console, Linux and Windows): a headless client for testing against a server. It
  logs in, lists or creates characters, and can enter a zone, say something and camp out.

## Layout

```
core/       portable: RDP session, login/world protocol, packet logs (record/replay), DES, inflate, PFS (.pak/.s3d), BMP, DDS, TGA, XML, WLD, eqtext.txt,
            character creation rules
console/    eqclient
bots/       headless characters that play beside you (HeadlessClientBots.md), and gnomebrew-bots, which runs them
            from a console
audio/      portable sound: the mix (WAV, MP3, positional voices), XMI music and its synths, the client's sound manager
render/     portable 3D: renderer interface, software rasterizer, textures, zone scenes, sky, skeletons, race models,
            particle clouds and the spell particle system
frontend/   the front end (portable): canvas, widgets, eqmain's screens, the SIDL UI engine, character select and
            creation, the zone view, the in-game windows, chat and commands, Gnomebrew.ini (settings_file.cpp)
            + win32_main.cpp / win32_strings.cpp / win32_d3d11.cpp / win32_audio.cpp / win32_crash.cpp (Windows host,
            Direct3D 11 renderer, waveOut and MIDI out, crash dumps); font_text.cpp draws text with FreeType on both
singleplayer/  the SINGLE PLAYER launcher: downloads, sets up and runs the single player server (its own README.md)
tools/      frontend_preview, scene_preview and sound_preview (Linux), cross-check-windows.sh, package-release.sh,
            generate-spell-texts.py (writes frontend/spell_texts.cpp from the server's database dump)
            generate-quest-index.py (writes frontend/quest_data.cpp from the server's quest scripts and dump);
            server_dump.py and lua_quests.py are parts of these
tests/      parser_tests
release/    README.txt, the players' readme in the release zip
third_party/rdplib/  vendored rdplib (MIT, by solar), unmodified
third_party/detour/  vendored Detour (zlib license, recastnavigation), unmodified, the parts that find ways: the bots' routes
third_party/minimp3/  vendored minimp3.h (CC0, lieff/minimp3 @ea99364), unmodified: the MP3 music
third_party/tinysoundfont/  vendored tsf.h (MIT, schellingb/TinySoundFont @853a0a1), unmodified: the SoundFont synth
third_party/freetype/  vendored FreeType 2.14.2 (FTL), trimmed to the TrueType driver, SFNT and the smooth
            renderer, built with its own config (README.my-client): the text
cmake/      llvm-mingw.cmake (Linux -> Windows cross toolchain)
.github/    workflows/release.yml: a v* tag's Windows build and GitHub release
```

How the original client works, and how this code reproduces it, is in [GameLogic.md](GameLogic.md)
(see Game logic below). What isn't done yet is in [TODO.md](TODO.md).

The core and the front-end logic are portable, so both compile and run on Linux too. Only the
window, input, Direct3D and sound output glue is Windows-specific. Text is FreeType on both.

## Harness References
```
Workspace for an EverQuest Mac-era (TAKP / The Al'kabor Project) setup: emulator server, a
from-scratch client, and reference clones of the TAKP client and its mods. This folder is not a
git repo; each subfolder is its own checkout. Check a subfolder's own `CLAUDE.md` / `README.md`
before working in it.

- **`my-eqmac-server/`**: Gnomebrew Single Player Server. the EQMacEmu server stack in one repo (C++ source in `server/`, Lua
  `quests/`, `docker/` packaging). Built natively. Has its own `CLAUDE.md`.
- **`my-client/`**: Gnomebrew, the from-scratch C++ EQMac client (`eqclient_gui` Windows GUI front end plus a
  headless core). Cross-compiled for Windows into `build-win/` (GitHub `jcon321/Gnomebrew`).
- **`MyAKMQ2/`**: private MacroQuest2 fork for the TAKP client. Edited here, pushed, built by
  the user in Visual Studio on Windows.
- **`EQMacServer/`**: the user's GitHub fork of upstream EQMacEmu server (`jcon321/EQMacServer`),
  used for branches/PRs against upstream.
- **`Maps/`**: clone of `EQMacEmu/Maps` (zone `.map`/`.nav`/`.wtr`/`.path`). Used by the server
  as `../Maps` relative to `my-eqmac-server`; never copy it into that repo.
- **`TAKP-Client/TAKPv2-1/`**: TAKP v2.1 client install. Source of game assets that `my-client`
  reads (does not depend on `eqgame.exe` at runtime).
- **`TAKP-Client-Underthehood/`**: Ghidra projects, decompiled dumps (`decomp/`) and function
  symbol lists for `eqgame.exe`, `eqmain.dll`, `eqgfx_dx8.dll`, `eqw.dll`. Also holds the
  portable Ghidra/JDK/REA toolchain in `tools/`.
- **`TAKP-YewV4/`**: the user's ShowEQ-style tool; packet structs and decryption logic.
- **`eqgame_dll_takp/`**: TAKP `eqgame.dll` patches (input globals, client fixes).
- **`eqw_takp/`**: TAKP windowed-mode `eqw.dll`.
- **`kevr-eqmac/`**: clone of `kevrgithub/eqmac` (2015 EQMac cheat repo). Only `ida/` matters: an IDA DB of the
  Intel Mac EverQuest client with full C++ symbols. Used by `TAKP-Client-Underthehood/mac-symbols/` to propose
  real function names for eqgame.exe. Reference only.
- **`Zeal/`**: Zeal client mod source. The game client uses the GitHub release, not this build.

- **`toolchains/`**: `llvm-mingw` cross-compiler used to build `my-client` for Windows.
```

## Building

### Windows (Visual Studio 2022)

Open the folder in Visual Studio (File > Open > Folder) and build `Gnomebrew.exe`, or:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

No dependencies beyond the Windows SDK.

### Linux (console client and preview tools)

```bash
sudo apt install -y build-essential cmake ninja-build
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build      # parser_tests; MYCLIENT_EQDIR=<EQ folder> adds checks on the real files,
                            # MYCLIENT_MAPS=<the server's Maps> reads every zone's (half a minute)
```

`parser_tests` (`tests/parser_tests.cpp`) checks the file and data parsers against inputs it makes
itself: INI, XML, inflate (stored, fixed and dynamic Huffman blocks), PFS archives, BMP, TGA, DES,
`eqstr_en.txt` and `eqtext.txt`, packet logs and UTF-8. With `MYCLIENT_EQDIR` set it also opens
`global_chr.s3d` and reads every mesh in its WLD, and loads the strings, spells and `EQUI.xml`.

### Checking the Windows build from Linux

`tools/cross-check-windows.sh` compiles and links the Windows targets with
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw) into `build-win/`. It finds the toolchain
in `../toolchains/llvm-mingw-*-ucrt-*`, or you can set `LLVM_MINGW_ROOT`. The script is there
to catch errors before a Visual Studio build. Its `.exe` files only depend on system DLLs, so
they also run as-is on Windows 10+.

### Releases

A `v*` tag builds `Gnomebrew.exe` the same way, in GitHub's Linux runner with the same pinned
llvm-mingw (`.github/workflows/release.yml`), and publishes `Gnomebrew-<tag>-win64.zip` (the exe,
`release/README.txt` for players, `LICENSES/` for the libraries built in) and its `.sha256` as the
tag's GitHub release; pushing the tag again (`git push -f`) replaces it. `tools/package-release.sh
<tag>` makes the same zip locally into `dist/`, and refuses an exe that needs a DLL that isn't
Windows' own.

## Running the GUI

### Gnomebrew.ini

All settings live in `Gnomebrew.ini` next to `Gnomebrew.exe`. The EQ folder is only read for
assets; its `eqclient.ini` is never used. The first run writes the file with a comment on every
setting: what each raw value does and its `Default:` (`frontend/settings_file.cpp` has them all).
Later runs add any missing keys the same way, and keep the rest of the file, your own `;` comments
too; a file from before keeps its old comments. Every setting is listed except the optional
`[EqwOffsets]`, `[Camera]`, `[TextColors]` and `[KeyMaps]`. The start screen's OPTIONS sets most of
them, in the file's order within each section (ours, see Custom changes). Without the comments, a
fresh file looks like this (with a TAKP folder and a login server filled in):

```ini
[Paths]
EQDir=C:\TAKP

[Login]
Server=192.168.0.18:6000
User=

[Display]
Width=1920
Height=1080
FullScreenMode=0
Renderer=d3d11
VSync=1
Anisotropy=16
AntiAliasing=4

[SinglePlayer]
Folder=
Release=
Account=
Password=
DbPassword=
GM=0
KeepItemsOnDeath=1
AutoAbilities=1
EnhancedItemInfo=1
QuestJournal=1
HideQuestSpoilers=0
BundleFile=
BundleDir=

[Sound]
SoundRealism=0
MusicVolume=10
SoundVolume=10
Sound=1
Music=midi
SoundFont=synthus2.sf2

[Defaults]
FastItemDestroy=0
GuildInvites=1
PlayerTrade=2
UISkin=Default
FastDrop=0
CombatMusic=1
PlayMusic=TRUE
AttackOnAssist=0
LootNoDrop=0
InspectOthers=TRUE
ShowInspectMessage=TRUE
TrackPlayers=TRUE
TrackSortType=NORMAL
TrackFilterType=0
TargetGroupBuff=
Log=FALSE
ShowAlarmWindow=true
ChannelAutoJoin=*NONE*
ChatKeepAlive=0
PCNames=1
NPCNames=1
LevelOfDetail=0
Sky=2
Gamma=3.000000
ClipPlane=20
SpellParticleNearClipPlane=2.000000
SpellParticleDensity=1.000000
SpellParticleOpacity=1.000000
ParticleDensity=3
ShowNamesLevel=4
ShowDynamicLights=TRUE
ShowGrass=TRUE
ShowSpellEffects=1
VeliousTextures=1
UseLuclinHumanMale=0
UseLuclinHumanFemale=0
UseLuclinBarbarianMale=0
UseLuclinBarbarianFemale=0
UseLuclinEruditeMale=0
UseLuclinEruditeFemale=0
UseLuclinWoodElfMale=0
UseLuclinWoodElfFemale=0
UseLuclinHighElfMale=0
UseLuclinHighElfFemale=0
UseLuclinDarkElfMale=0
UseLuclinDarkElfFemale=0
UseLuclinHalfElfMale=0
UseLuclinHalfElfFemale=0
UseLuclinDwarfMale=0
UseLuclinDwarfFemale=0
UseLuclinTrollMale=0
UseLuclinTrollFemale=0
UseLuclinOgreMale=0
UseLuclinOgreFemale=0
UseLuclinHalflingMale=0
UseLuclinHalflingFemale=0
UseLuclinGnomeMale=0
UseLuclinGnomeFemale=0
UseLuclinIksarMale=0
UseLuclinIksarFemale=0
UseLuclinVahShirMale=0
UseLuclinVahShirFemale=0
UseLuclinElementals=0
AllLuclinPcModelsOff=0
LoadVeliousArmorsWithLuclin=1
InvertMouse=0
LookSpring=0
MouseLook=1
MouseSensitivity=4
MousePointerSpeedMod=0
EnableExtendedNameplateDistance=1
BuffTimers=1
CharSelectAnimWindow=1
CharSelectEmotes=0
LastCharSel=0
LoadOldSkeletons=1

[Filters]
GuildSay=1
Socials=1
GroupSay=1
Shouts=1
Auctions=1
Ooc=1
MyMisses=1
OthersMisses=0
OthersHits=1
AttackerMissesMe=1
DamageShields=0
NpcSpells=0
PcSpells=0
BardSongs=0
CriticalSpells=0
CriticalMelee=0
ServerFilter=0
BadWords=0

[Debug]
RecordPackets=0
MenuOpen=1
Folded=ServerSync,Camera,Packets,Zone
Wireframe=0
NoFog=0
CollisionWalls=0
FloorMarker=0
NoOcclusionCulling=0
NoClipPlane=0
NoWeatherEffects=0
Vision=-1
AllSound=1
Music=1
ZoneAmbience=1
GameSounds=1
WeatherSounds=1
```

What the keys mean, in the file's order. Sections named below ("see Keymap", "under Sound") are in
[GameLogic.md](GameLogic.md).

- **`[Paths]` `EQDir`** is the EverQuest folder. It needs `eqfeart*.pak` (the front-end art),
  `eqtext.txt` (the front-end strings), `uifiles/default` (the SIDL UI), `eqstr_en.txt` (the server
  message strings), and for the 3D character select scene `load2.s3d`, `load2_obj.s3d`, `sky.s3d`
  and `global_chr.s3d` / `global4_chr.s3d` / `global7_chr.s3d`, and in the zone `<zone>.s3d` and
  `<zone>_obj.s3d`. Only assets are read from it; the client never loads or reads `eqgame.exe`.
  Nothing from the install is copied into this repo. It's required: with `EQDir` empty (or not
  holding `eqfeart1.pak` and `eqtext.txt`) the GUI opens on the setup panel alone (see Custom
  changes) until a folder is picked; `--eqdir` sets it for the run and the panel can't change it.
- **`[Login]` `Server`** is the login server CONNECT logs in to (empty by default: CONNECT is off
  until it's set, in the ini or the setup panel). It isn't read from `eqhost.txt`, so you can't hit
  the live TAKP server by accident. `User` is the last username, saved as you log in.
- **`[Display]` `Width` and `Height`** are the game resolution, which is the window's size (default
  1920x1080); the monitor's own size is the whole monitor without a frame. The Video Modes window
  changes it in the game. A window that doesn't fit the screen's work area is shrunk to fit.
  `FullScreenMode=1` stretches it over the monitor (Alt+Enter toggles it in the game). Character
  select is drawn at this size, like eqgame: the SIDL windows at their real pixel size, the 3D scene
  filling the rest. eqmain's screens (start, login, server select) are 640x480 art, drawn at their
  native size in the middle of the window, black around them, not scaled.
- **`Renderer`** is `d3d11` (the GPU draws the 3D views and presents the window) or `software`
  (the CPU rasterizer, with GDI presenting, capped near 60 fps). If Direct3D 11 or
  `d3dcompiler_47.dll` isn't available, the GUI uses the software renderer and says why in
  `Gnomebrew.log`. `--renderer software` overrides it for one run. `VSync=1` waits for the
  monitor's refresh with Direct3D; `0` runs as fast as it can (to measure). `Anisotropy` (0, 2, 4, 8,
  16) and `AntiAliasing` (0, 2, 4, 8) are Direct3D's too (see Custom changes); `Gnomebrew.log` says
  what's in use as it starts.
- **`[SinglePlayer]`**: SINGLE PLAYER's `Folder` (empty: `singleplayer-data` next to the exe;
  relative paths are from the exe's folder too, so the whole game stays in one folder), `Release`
  (the server release last started from SINGLE PLAYER's question, kept until another is picked
  there: Gnomebrew writes it, nobody has to), `Account` (the account of the character last picked
  to play), `Password` (every local account's, the bots' too) and `DbPassword`, made the first time,
  `GM` (1 makes every local account a GM, status 255, for the server's # commands; it
  also gets into zones that need a flag and prints `[GM Debug]` kill reports), `KeepItemsOnDeath`
  (dying leaves your items and coin on you and an empty corpse to resurrect; see Single player only), `AutoAbilities` (the character you play uses its combat abilities by itself),
  `EnhancedItemInfo` (an item's value, a weapon's ratio and what spells and effects
  do, in the item display; `0` keeps eqgame's text), `QuestJournal` (QUEST ITEM in the item display, and
  `/journal`) and `HideQuestSpoilers` (it only tells phrases and rewards when asked), all in Single player only, and `BundleFile` / `BundleDir` (a server bundle on disk instead of a
  release, for testing).
- **`[Sound]`**: `SoundRealism` is the options' General page's third slider, the reverb's share of
  the positional sounds (see Reverb under Sound). `MusicVolume` and `SoundVolume` are its music and
  sound levels, 0 to 20 (10 by default, half volume, as the client starts). `Sound=0` turns all
  sound off (the real client's `Sound=FALSE`). `Music` is where the XMI music (the zones before
  Luclin) goes: `midi`, Windows' MIDI synth (the Microsoft GS Wavetable Synth), which is where the
  real client's went (Miles' XMIDI driver on the MIDI mapper); or `sf2`, our own mix through
  `SoundFont`, one of the General MIDI banks EverQuest ships (`synthus2.sf2`, `synthusr.sf2`; in the
  EQ folder unless it's a full path). Without a MIDI out, `midi` falls back to the SoundFont. The MP3
  music and the sounds always play through our mix (waveOut).
- **`[Defaults]`**, eqclient.ini's keys and the options eqgame keeps in `eqOptions1.opt` and
  `eqOptions2.opt`, each kept as it changes:
  - **The General page:** `FastItemDestroy` (1: Destroy doesn't ask), `GuildInvites` (Receive Guild
    Invites) and `PlayerTrade` (Allow trading with: 2 everyone, 1 party members only, 0 no one).
  - **`UISkin`** is the skin character select is drawn with, a folder of the EQ folder's `uifiles`
    (eqclient.ini's `[Defaults] UISkin` in the real client, read and written back as it starts). In
    the game each character has its own, the UI ini's `[Main] UISkin`, which /loadskin and the
    options' Load UI Skin set.
  - **Slash commands' switches:** `FastDrop` is `/fastdrop`: `1` drops an item clicked onto the
    ground at once, `0` asks first, `-1` never drops it (`DAT_0079966c`). `CombatMusic` is
    `/combatmusic on|off` (on unless set otherwise): whether auto attack plays the combat music.
    `PlayMusic` is /music's `TRUE` or `FALSE`, which nothing reads (eqgame's doesn't either).
    `AttackOnAssist` is `/assist on|off`. `LootNoDrop` is `/lootnodrop`: whether looting a NO DROP
    item asks first, `0` always, `1` only for what you can't use, `2` never (`DAT_00799674`).
  - **`InspectOthers`** is `/inspect on|off` (`DAT_007cf28c`): whether the right button on a player
    inspects them. eqgame reads it in `CEverQuest::CEverQuest`: on with no key (and `TRUE` written),
    or for a value starting `T`, `t` or `1`; /inspect writes `TRUE` or `FALSE` as it changes.
    `ShowInspectMessage` (`DAT_007cf208`, read the same way) says "%1 is looking at your
    equipment..." (eqstr 1404) when another player inspects us.
  - **Tracking:** `TrackPlayers` (`TRUE`, `FALSE`, `GROUP`) and `TrackSortType` (`NORMAL`,
    `DISTANCE`, `CONSIDER`, `RDISTANCE`, `RCONSIDER`) are /trackplayers' and /tracksort's;
    `TrackFilterType` is the ranger's hidden NPC colors (1 green, 2 blue, 4 white, 8 yellow, 16 red,
    32 light blue), read only (/trackfilter doesn't write it).
  - **`TargetGroupBuff`** is /targetgroupbuff's: 1 lands group buffs on the target's group, 0 on
    ours, sent to each zone as we enter it; empty (never set) sends nothing. `Log` is /log's start
    (`T`, `t` or `1` on: the chat also goes to `eqlog_<name>_<server>.txt`).
  - **`ShowAlarmWindow`** (`true` with no key; shown for a value starting `t`, `T` or `1`) puts the
    alarm window up as we first enter the world; its Never show again box writes `false` on OK or
    Cancel.
  - **The chat server:** `ChannelAutoJoin` is the channels /autojoin joins as we connect (`name`,
    `name:password`, several with commas; `*NONE*` none), and `ChatKeepAlive=1` keeps the connection
    alive after 14.8 s of sending nothing, `0` after 44 s (see Chat server under Protocol).
  - **The Display page:** `PCNames`, `NPCNames`, `LevelOfDetail` (0 or 1), `Sky` (0 none, 1 single
    layer, 2 double layer), `Gamma` (1 to 8), `ClipPlane` (0 to 20), `SpellParticleNearClipPlane`
    (2, 4, 6 or 8), `SpellParticleDensity` and `SpellParticleOpacity` (0 to 1) and
    `ParticleDensity` (0 off to 3 high); the reals are written as `%f`.
  - **`ShowNamesLevel`** is `/shownames`: 0 (off: no names over players or corpses), 1 first names,
    2 with surnames, 3 with guilds, 4 everything (AA titles too), and Zeal's 5 (title and first
    name), 6 (title, first and last) and 7 (first name and guild).
  - **More slash commands:** `ShowDynamicLights` is /dynamiclights and `ShowGrass` /showgrass (both
    read as `InspectOthers` is); `ShowSpellEffects` is /showspelleffects (1 with no key or a value
    but 0 and 1). `DoProperTinting` isn't written for you: /dopropertinting (@004fffdd) writes `TRUE`
    or `FALSE` and says "Proper Tinting will be *ON*/*OFF* next time you zone." (nothing typed: its
    two usage lines); nothing in eqgame or ours reads it.
  - **Models:** `VeliousTextures=1` dresses the Velious armor (materials 17..23) in its own textures
    from `global17_amr.s3d`..`global23_amr.s3d`, one switch for eqclient.ini's
    `LoadArmor17`..`LoadArmor23`; `0` shows it as the leather, chain or plate it stands in for, as
    eqgame does without them. `UseLuclin<Race>Male` / `UseLuclin<Race>Female` (`1` or `TRUE`) draw
    that race and sex with its Luclin model, `UseLuclinElementals` loads the Luclin elementals,
    `AllLuclinPcModelsOff` turns every Luclin player model but the Vah Shir's off, and
    `LoadVeliousArmorsWithLuclin=1` (the default) keeps the Velious armor files loaded with them:
    eqclient.ini's keys of the same names (see Luclin player models).
  - **The Mouse page:** `InvertMouse`, `LookSpring`, `MouseLook` and `MouseSensitivity` (1 to 8).
    `MousePointerSpeedMod` is /mousespeed's multiplier of the cursor's movement, 0 to 10 (0 and 1 as
    the mouse moves it).
  - **Ours:** `EnableExtendedNameplateDistance=1` shows names as far out as the zone is drawn, as
    TAKP's eqgame.dll and Zeal do; `0` keeps eqgame's own 70 units. `BuffTimers=1` shows
    the time left on each icon in the buff window; `0` the icons alone. `CharSelectAnimWindow=1` shows
    our own Animations window at character select: every animation the model has, by name, played
    by double clicking one. `CharSelectEmotes` picks what the character plays now and then: `0`
    eqgame's own picks for its class (combat moves, casting, the fidget), `1` half of them a social's
    instead (`S01`..`S29`, those its model has). `LoadOldSkeletons=1` draws skeletons (`SKE`, race 60
    and those using it) with the old model from `global_chr.s3d`; `0` with the later one
    `global6_chr.s3d` defines first, as eqgame does.
  - **`LastCharSel`** is the character select slot to start on. Like the real client's, it's saved
    as you select characters (written when the GUI exits).
  - **Not in a fresh file**, written only once something changes them: `DoProperTinting` (above),
    `DefaultLanguage` (the main chat window's Language menu) and `DefaultChannel` /
    `DefaultChannelTell` (read as the default channel's start; see The default channel under
    In-game windows and chat).
- **`[Filters]`** are `/filter`'s switches and `/serverfilter` (eqgame keeps them in
  `eqOptions1.opt` and `eqOptions2.opt`): `GuildSay` through `AttackerMissesMe` 1 shown, 0 hidden;
  `DamageShields` and `NpcSpells` 0 shown, 1 hidden; `PcSpells` 0 all, 1 off, 2 the group's;
  `BardSongs` 0 all, 1 ours, 2 the group's, 3 off; `CriticalSpells` and `CriticalMelee` 0 all,
  1 ours, 2 off; `BadWords` 0 the bad word filter on.
- **`[Debug]`**: `RecordPackets=1` writes each zone session's packets to
  `replays\<char>-<time>.eqr` next to the exe. `--replay FILE` plays one back: the GUI goes straight
  into that zone with no server, the recorded packets arriving when they did (spawns, chat, doors,
  weather...). You can run around; what you send goes nowhere. When the log runs out you stay in
  the zone. Camping logs out when its timer runs, and zone lines are turned down. The console
  client and `frontend_preview` play the same files. The rest is the debug menu's (`/debug`):
  whether it's open, the stat card's folded sections, its RENDER toggles and vision, and its SOUND
  switches, saved as you change them in the menu.
- **`[HitsMode]`** (`MyHitsMode`, `OtherHitsMeMode`, `OtherHitsOtherMode`) is `/hitsmode`'s, written
  as it changes (see Combat).
- **`[EqwOffsets]`**' `<width>by<height>X` and `Y` are where the window was at each resolution, as
  TAKP's eqw keeps them; Gnomebrew writes them as the window moves.
- **`[Camera]`** isn't written until you use it: `User1` and `User2` are the user cameras' places
  (F9's views 3 and 4), saved whenever F9 leaves one (eqgame keeps them in `eqOptions1.opt`). Each is
  `CDisplay_default_camera`'s table entry for it, seven numbers: distance, heading (0..512),
  height, bearing, pitch, lens angle and 1 (the keys move it); 0.001 for the bearing or pitch
  looks at you. Both lens angles must be over 0 and under 500 (`CEverQuest_loadOptions`'s check)
  or the defaults are used.
- **`[TextColors]`** is optional: the chat's text colors, keyed as eqgame's (`User_<n>_Red`,
  `User_<n>_Green`, `User_<n>_Blue`, n 1..72; all three, 0..255, or the built-in color). For
  example `User_1_Red=255` with Green and Blue makes says red. The Options window's Colors page
  writes them as you pick colors, and its Reset Default Colors writes every built-in one.
- **`[KeyMaps]`** isn't written for you either: the keys you bind on the Options window's Keyboard
  page go there as you bind them, in eqclient.ini's format (`KEYMAP_FORWARD=w`,
  `KEYMAP_FORWARD_2=SHIFT+CONTROL+UP`, `NOKEY` for none; see Keymap), and Reload defaults takes them
  out again. A command with no key there has its default.

Per character, as eqgame names them, in the `character-ini` folder next to the exe (made at
start-up): the window layout and chat windows in `UI_<character>_<server>.ini`; the hot buttons,
socials, abilities, combat skills, friends and ignore list in `<character>_<server>.ini` (the server
part is the login server's address cut to 7 characters); and a trader's prices in
`BZR_<character>_<server>.ini` (8 characters).

### Command line, logins and crashes

Command-line flags override the ini: `--eqdir DIR`, `--login HOST:PORT`, `--size WxH`,
`--renderer software`, `--replay FILE`. The GUI writes a log to `Gnomebrew.log` next to the exe.

Like the real client on an EQMacEmu server with `auto_create_accounts`, the first login of a new
name creates the account but is still rejected. Click CONNECT again. (SINGLE PLAYER's own login
tries again by itself.)

A crash (an unhandled exception on any thread, `std::terminate`, `abort`) writes a minidump to
`crashes\Gnomebrew-<date>-<time>.dmp` next to the exe (`frontend/win32_crash.*`, dbghelp's
`MiniDumpWriteDump`), says so in `Gnomebrew.log` and a message box, and ends the process. Open
it in Visual Studio or WinDbg with the exe and its `.pdb`.

## Game logic

How the original client works and how Gnomebrew reproduces it is in **[GameLogic.md](GameLogic.md)**:
eqgame's rules, formulas, constants, file formats and packets, with its function names and
addresses, as recovered from the decompile. Read the section for a system there before porting or
changing it. Its sections:

- [How the front end was recovered](GameLogic.md#how-the-front-end-was-recovered) (eqmain's screens)
- [Character select (SIDL)](GameLogic.md#character-select-sidl),
  [3D character select](GameLogic.md#3d-character-select),
  [Luclin player models](GameLogic.md#luclin-player-models), [Horses](GameLogic.md#horses),
  [Boats](GameLogic.md#boats), [Character creation](GameLogic.md#character-creation)
- [In the zone](GameLogic.md#in-the-zone) (the zone, camera, movement, spawns, lighting, loading)
- [In-game windows and chat](GameLogic.md#in-game-windows-and-chat) (windows, hot buttons, items,
  chat windows, slash commands, socials, names over heads, tooltips, the compass)
- [Keymap](GameLogic.md#keymap), [Spells](GameLogic.md#spells), [Combat](GameLogic.md#combat),
  [Skills and abilities](GameLogic.md#skills-and-abilities),
  [Alternate advancement](GameLogic.md#alternate-advancement),
  [Items and stats](GameLogic.md#items-and-stats), [Sound](GameLogic.md#sound),
  [Protocol](GameLogic.md#protocol) (packets and the chat server)

What Gnomebrew does differently on purpose is below, in Custom changes, Single player only and Left out.

## Custom changes

[GameLogic.md](GameLogic.md) describes the original client. These are deliberate changes and
additions of ours, or ones taken from TAKP's eqgame.dll or Zeal rather than stock eqgame, on every
server (what SINGLE PLAYER alone has is in Single player only, below). Sections named in them ("see The
ground", "see Keymap") are GameLogic.md's:

- **Luclin-built NPCs animate with Luclin models off** (`CharacterModels::AnimationOnlySources` in
  `render/character_model.cpp`): an NPC model built on a Luclin player model's bones with no tracks of its own (Shar
  Vahl's royal guards, race 239, `VSG`, which takes `KEM`'s) gets them from that player model's file, opened for its
  animations alone when its models aren't loaded. eqgame only looks in what's loaded, so with the Luclin Vah Shir off
  it leaves them in a T-pose. The player race itself keeps its old model.
- **Two shields eqgame holds in the hand** (`IsShieldModel` in `render/character_model.cpp`): IT229 and IT230, the
  same meshes as IT11002 and IT11001, go on the forearm (`SHIELD_POINT_DAG`) as shields do. eqgame's list leaves them
  out, so it holds them in the left hand, flipped: IT230 is the Shar Vahl Garrison Shield, and the shield of many Shar
  Vahl guards (Khala Dun Larg's; Khala Dun Bokh's IT11001 was right already).
- **The window layout new characters start with** (`frontend/default_ui.ini`, `FrontEnd::StartUiLayout`): eqgame puts
  the windows where the skin has them. Ours writes that file, built into the exe, as the `UI_<character>_<server>.ini` of a
  character who has none, on any server; from then on it's the character's own, and those who have one keep it. Its places are scaled to the
  player's resolution. To change it, put another character's whole UI ini in its place and build.
- **Turning, as others see it** (`MouseTurnSpeed`, `ZoneSession::SetMovement`): eqgame sends the
  mouse's turn of the one frame an update goes out on, up to 10 times the sensitivity a tick, and says a
  turn is over with the next second's update, the others turning us on till then. Ours sends the speed
  over the last frames, at most the keys' 12, and an update as soon as a turn ends, the keys' too.
- **A click in the chase view:** eqgame takes any click let go within 750 ms. In our chase view the
  left button also pans the camera, so there one that moved the mouse over 12 pixels isn't a click.
- **Mouse sensitivity** (`FrontEnd::MouseLook`, the Mouse page's slider, `[Defaults]
  MouseSensitivity`): mouse look's turn and pitch a pixel are ours (Left out's Mouse look's rates),
  scaled by the sensitivity over 4: the default 4 is 0.6 of a 512th turned and 0.25° pitched, 1 a
  quarter of that, 8 twice. eqgame's `procMouse` uses it only to cap a move (10 times it turned, 4
  times pitched), which ours still does; there the slider barely changes anything.
- **No TAKP live servers** (`core/login_guard.*`): Gnomebrew won't log in to The Al'kabor Project's
  servers, which are for the real client. `LoginSession::Begin` (so the GUI and `eqclient`) refuses
  a login server named `takproject.net` or anything under it, one of the built-in addresses
  (`70.35.159.18`, `loginserver.takproject.net`'s), or one that resolves to an address
  `loginserver.takproject.net` resolves to now (an IP typed in, or another name pointing there,
  after TAKP moves too). The login screen says why; the setup panel won't save such a name, and
  one left in Gnomebrew.ini counts as none (CONNECT off).
- **Start screen buttons:** CONNECT, SINGLE PLAYER, CREDITS, OPTIONS, EXIT. eqmain's
  `displayLuclinOptionsScreen` has ACCOUNT where SINGLE PLAYER is, and its OPTIONS is its own
  screen (below). CONNECT is off (drawn dimmed,
  no hover, Enter doesn't go to the login screen) until `[Login] Server` is set; SINGLE PLAYER is
  off in a build without the launcher (`GNOMEBREW_SINGLE_PLAYER`). eqmain's buttons are never off.
- **Setup panel** (`frontend/setup_panel.*`): in the black left of the 640x480 start screen (over
  its top left corner when the window's too narrow), drawn with fills and TrueType text, no EQ art.
  The TAKP folder (Browse: Windows' folder picker; a new one restarts the GUI, since the art and the
  UI come from it) and the login server (typed, Enter saves it), both kept in Gnomebrew.ini. With no
  TAKP folder the window shows only the panel, with Windows' arrow cursor, because there's no art
  to draw anything else.
- **OPTIONS screen** (`frontend/options_screen.*`): the start screen's OPTIONS opens our own
  screen over the whole window, in the setup panel's look, where eqmain's was the Luclin models by
  race and sex and the texture and memory settings (`handleModelPreferencesOptionsScreen`
  @1001e620, `ShowGraphicsAndMemorySettingsDialog` @1001fc80). It sets every Gnomebrew.ini key
  `frontend/settings_file.cpp`'s table puts on one of its pages, in the table's order. The first
  four are the in-game Options window's tabs that have keys (`EQUI_OptionsWindow.xml`: General,
  Display, Mouse, Filters; Keyboard's `[KeyMaps]` and Colors' `[TextColors]` stay with the in-game
  window), each with its controls' keys as the tab places them (the left column top to bottom, then
  the right; the labels and combo choices are the tab's), then, under a "Not on eqgame's Options
  window" heading, eqgame's keys it has no control for (slash commands, eqclient.ini keys, eqw's
  FullScreenMode; on Display also the Luclin models as a race by Male and Female grid with All
  Luclin and All classic). Then Gnomebrew (ours: the TAKP folder, login server, renderer, VSync,
  anisotropic filtering, anti-aliasing, extended nameplate distance, buff timers, the music synth and
  SoundFont, character select's Animations window, old skeletons, then every SINGLE PLAYER key under
  a "Single Player" heading: its folder, GM, keep items on death, automatic combat abilities, enhanced item and spell
  info, quest journal, hide quest spoilers and the test bundle zip and folder) and Debug. Each key's control, page, label and heading come from the table, so a
  key added there shows up here (`parser_tests` checks every key is placed or hidden, and that
  each placed key's comment gives its `Default:`); the hidden ones are state Gnomebrew writes itself
  (`LastCharSel`, `[Login] User`, Single Player's release and passwords, `TrackFilterType`,
  `PlayMusic`). The text under the list is the hovered key's `[section] key` in gold, then its
  comment from the file. Changed keys get a gold mark (and their page's tab); a key read only as
  Gnomebrew starts says "restart". Save writes only what changed (a bad login server or TAKP folder stops it,
  in red), then reads back what the front end keeps (`FrontEnd::LoadSettings`,
  `ReadConfigSettings`): the login server, VSync and the resolution change at once, and character
  select's room loads again for new model keys. For a restart key it asks to start Gnomebrew again.
  Cancel or Esc drops the changes; Reset page puts the page's keys back to their defaults (not the
  TAKP folder or the login server). Keymaps and chat colors stay with the in-game Options window.
- **Particles on dropped items:** an item on the ground has its model's particle clouds (a wand's
  flames, an orb's sparkles), as in a hand. eqgame draws them only on held ones (see The ground).
- **Full bright materials:** a material whose render method's lighting is 4 (user methods 0x12,
  0x17, 0x18, 0x19: a cigar's tip, the additive glows on gequip2's weapons, Justice's water) draws
  at full light whatever the time of day, on the zone (`ZoneScene`'s `unlit` meshes, not on a mesh
  with vertex colors) and on characters and items (`CharacterModel::Batch::full_bright`), as eqgfx's
  software path (`renderStaticMesh` @10050e20, `renderPrimitive`) draws it. Its TnL path, the one
  eqclient.ini's default `UseTnL` takes (`renderMeshElement` @1006c7f0), lights every material
  alike by its vertices, so in the real client these dim at night as the rest.
- **Settings in `Gnomebrew.ini`:** nothing is read from or written to `eqclient.ini`, and the login
  server is `[Login] Server`, not `eqhost.txt`, so the live TAKP server can't be reached by accident.
- **Characters' inis in `character-ini`** (`FrontEnd::CharacterIniDir`): `UI_*.ini`,
  `<character>_<server>.ini` and `BZR_*.ini` go in that folder next to the exe. eqgame has them loose
  in its own folder.
- **Renderer:** Direct3D 11 by default, or our software rasterizer (`Renderer=d3d11|software`, with a
  fallback when D3D11 isn't there), `VSync` on or off, and any `Width`x`Height`. The real client
  draws through eqgfx_dx8 (Direct3D 8).
- **Anisotropic filtering** (`Anisotropy=16`, `frontend/win32_d3d11.cpp`): slanted surfaces, the ground
  above all, keep their detail into the distance. The mip LOD bias is -0.5 with it, not eqgfx's -1,
  which would make them shimmer. `0` is eqgfx's own filtering, which has none.
- **Anti-aliasing** (`AntiAliasing=4`, `frontend/win32_d3d11.cpp`): the 3D views are drawn with 2, 4 or
  8 samples a pixel (as many as the GPU does up to that) and resolved under the windows. Masked
  textures (leaves, fences) use alpha to coverage, their edge still at half alpha. A GPU under
  feature level 10.1 goes without. eqgfx has none.
- **Movement keys on W, A, S and D:** the keymap's defaults move with W, S, D and A (the arrows their
  alternates), Autoattack is Q and Duck F. eqgame's `default_key_bindings` moves with the numpad
  (8, 2, 6, 4; the arrows the alternates), Autoattack on A and Duck on D. Everything else is
  eqgame's. Because ExecuteCmd runs nothing whose own key types a character while the chat line is
  open (see Keymap), the arrows don't move you while you type with these defaults; with the arrows
  as the keys and W A S D as the alternates, they would.
- **Options window size:** the window keeps its EQUI size.
- **Far Clip Plane** starts at its maximum (`[Defaults] ClipPlane=20` in Gnomebrew.ini, 4.0, the view
  out to the zone's max clip) where eqgame starts at 5 (1.0, the zone's own fog).
- **Sky** starts at Double Layer (`[Defaults] Sky=2`, the cloud layer drawn) where eqgame starts at
  Single Layer.
- **Look up and Look down** tilt the view 5 degrees a press and keep going with Windows' key repeat;
  eqgame's `ProcessControls` speeds the tilt up while the key's held.
- **Debug menu** (`/debug`, a command eqgame doesn't have, after its own in the table so their
  abbreviations stay; not in `/help`): the stat card with its folding sections, the 2D radar, the
  RENDER toggles
  (wireframe, no fog, collision walls and our sphere, floor marker, no occlusion culling, no clip plane, no
  weather effects, Luclin spell effects, VSync, vision) and the SOUND switches, kept in `[Debug]`.
- **Packet record and replay:** `RecordPackets=1` writes each zone session to an `.eqr`, and
  `--replay` plays one back with no server (GUI, `eqclient` and `frontend_preview`). A recording
  starts with the world's `OP_GuildsList` as it came (`ZoneSession::SetGuilds`), as if the zone had
  sent it (the zone's is the same opcode), so a replay names the guilds.
- **Mouse wheel camera zoom:** the wheel zooms from first person out to 200 units and back, in a zone
  and in character select's explore mode.
- **Emotes in character select's random animations** (`CharSelectEmotes=1`): eqgame's
  `DoClassRandomAnimation` picks only from its class's combat moves, casting and the fidget. With
  this on, half its picks are a social instead (`S01`..`S29`, of those the model has).
- **Character select Animations window** (`CharSelectAnimWindow`): ours, not eqgame's. It plays any
  animation the model has, by name, and switches between Combat only and All + emotes.
- **Character creation's random faces by the new race:** eqgame's `RandomizeFacialFeatures` rolls the
  hair, beard and eyes on the model before a race or gender button switches it, by the old race's
  rules, so a Luclin model coming from one without hair (Iksar, Vah Shir, Erudite, a troll or ogre
  man) is bald. Ours rolls them for the race and gender being switched to, so nobody starts bald.
- **Field of view:** eqgame's lens angles (`SetViewAngle`: character select's 90, first person's 110,
  the other views' 90, in 512ths of a turn) widened by the aspect ratio as Zeal's `SetCameraLens`
  hook widens character select's: the same as eqgfx's at 4:3 (63.3 and 77.3 degrees across), 88
  and 98 at 16:9. eqgfx keeps them as they are at any aspect; in the zone Zeal's hook puts its own
  `/fov` in their place.
- **Loading screen on every zone:** eqgame's (`EQ_LoadingS`: the picture, its bar, its lines and
  jokes) whenever a zone loads, entering the world and through a zone line, the bar following our
  zone loader (see In the zone). eqgame shows it with the bar only after server select
  (`InitWorld`'s global files, as ours does), the picture alone entering the world from character
  select, and on a zone line keeps the old zone's last frame, "LOADING, PLEASE WAIT..." in the
  chat.
- **Extended nameplate distance** (`EnableExtendedNameplateDistance=1`): names show as far as the zone
  is drawn, as TAKP's eqgame.dll and Zeal do, not eqgame's 70 units.
- **Buff timers** (`BuffTimers=1`): each icon in the buff window has the time left on it in a small
  label along its bottom (`2h`, `14m`, `35s`: the largest unit, rounded down, as Zeal's; seconds
  count down in the last minute), none for a buff that lasts for ever. The time is to our own tick
  that takes the buff off (`Buffs::SecondsLeft`); the zone keeps a tick of its own and can end it up
  to 6 s sooner. eqgame shows only the name (the tooltip) and blinks the icon in its last ticks.
- **Auto attack's lasso by the clock:** the red box in the player window is on for 125 ms and off for
  125 ms. eqgame turns it on and off every frame (`CPlayerWnd::UpdatePlayerWindowState`), which at
  today's frame rates looks like a solid, dimmer line.
- **Hitch log and memory rows:** a frame in the world that takes 50 ms or more writes a `hitch:` line
  to `Gnomebrew.log` with what it loaded (spawn models built, textures decoded and made on the GPU,
  `core/load_stats.h`) and the debug menu's frame parts; the first in a zone says "(entering the
  zone)". The debug menu's PERFORMANCE section shows the looks cached (and their geometry) and a
  Memory row: archives held whole, textures in memory (decoded or block compressed, until the GPU
  has them), their GPU copies.
- **Netstat texts held:** eqgame defers the netstat's texts only in the frames `DrawNetStatus` runs,
  so they blink out between packets; ours stay up with the last ones taken (see Toggle netstat).
- **`/shownames` 5, 6 and 7:** Zeal's levels (title and first name; title, first and last; first
  name and guild) on top of eqgame's 0..4.
- **Shift+click linking:** Shift+click on an inventory item while typing puts its link in the chat
  line. eqgame links only from the item display's icon. For it, a press on another window leaves
  an edit box or the chat line the keys, where eqgame's `SetFocusWnd` takes them.
- **SoundFont music** (`Music=sf2`): the XMI music through our own synth and a SoundFont the game
  ships, instead of Windows' MIDI synth where the real client's went.
- **One Velious armor switch** (`VeliousTextures`): stands in for all of eqclient.ini's
  `LoadArmor17`..`LoadArmor23` together.
- **Luclin models off by default** (`UseLuclin*`): a missing key is off, so every race starts with
  its old model. eqgame's `CDisplay::GetNewPCIniFlag` takes a missing key as TRUE (and writes it)
  for the Vah Shir, and for everyone when the Luclin or Planes of Power flag is set, as on TAKP.
- **Velious armor with Luclin models** (`LoadVeliousArmorsWithLuclin`): a missing key is on, so
  turning on a Luclin model doesn't take the Velious armor textures off everyone on the old models.
  eqgame takes it as off and skips the `Global<n>_amr` files then. The Luclin models themselves never
  wear them: those textures are cut for the old models (two chest pieces on the old UVs, where a
  Luclin chest has three), and eqgame with the key on puts them on half the chest over the bare
  shirt. A Luclin model wears the armor they stand in for (17..22 as leather, chain, plate), as eqgame
  does with the key off.
- **Cycle nearest target** (`KEYMAP_CYCLE_NEAREST_TARGET`, Tab by default, command 213 on the
  Keyboard page's Target list): Zeal's "Cycle through nearest NPCs" (`CycleTarget::get_next_ent(250,
  NPC)`). The NPCs drawn within 250 of us (across the ground), level above 0, not invisible to us,
  not a player's pet, with a clear line from our head or feet to their head or feet, nearest first;
  each press targets the next, skipping the one already targeted, and three seconds after the last
  press it starts again at the nearest. Not while the chat line has the keys (Zeal's
  `UI_ChatInputCheck`), where Tab is Cycle reply's. eqgame has no such command. Our commands are
  numbered from 200 (`KeyMap::OwnFirst`, Zeal's numbers where it has them) and can be bound past
  eqgame's 0x74 limit.
- **Toggle last two targets on no key:** eqgame's default is Tab (`default_key_bindings`), which
  is ours Cycle reply's (in the chat line) and Cycle nearest target's (outside it).
- **Old skeletons** (`LoadOldSkeletons`, on by default): eqgame loads `global6_chr.s3d` before
  `global_chr.s3d`, so its later skeleton model is the one drawn; we skip global6's `SKE` (its model
  and tracks) and draw global_chr's.
- **The Video Modes window's list made as it opens:** `CVideoModesWnd::Init` lists the adapter's
  modes once, as the UI's made, so a monitor changed since (or the window dragged to another one)
  isn't seen. Ours runs Init again on each `Activate`, for the monitor the window's on then.

## Single player only

What only a game started from SINGLE PLAYER has. On any other server (CONNECT) none of it's there:
the client is eqgame's, with the Custom changes above.

- **SINGLE PLAYER** (`singleplayer/`, its README): a private server on this PC. Clicked, it asks,
  every time: a list of the server releases (Gnomebrew-SinglePlayer-Server's GitHub releases, the
  newest first, read as the question opens, with what's already downloaded even offline), the
  player's own release picked and marked, and under it everything starting the picked one does:
  each download with its size and source, each file and folder made, changed or deleted with sizes
  (the release's folders from its `bundle-info.ini`), the database, the settings written, the
  programs started and their ports, and the totals. OK is off until a release is picked and its
  SHA-256 is known. The one started becomes `[SinglePlayer] Release` and stays picked, whatever
  comes out later, until another is picked there. Then it shows each step with Cancel, and
  once the server's up asks who to play, every time: each character on the server (its database:
  name, level, race, class and zone, the last played first) and New character, with the account
  picked last time (`[SinglePlayer] Account`) picked already. Each character has an account of its
  own, since the server lets only one character of an account into the game, so any of the others
  can be a bot beside it; New character uses the first of `singleplayer`, `singleplayer2`... with
  no character. One the bots are playing camps out first. Play logs in to that account by itself
  (`127.0.0.1:6000`; again if the first try only made the account), picks its world from the server
  list when it's up and goes on as PLAY does, to a character select with one slot: that character,
  or Create a New Character. Cancel goes back to the start screen with the server still up.
  Closing the GUI stops the server.
  Its messages are our own panel (`frontend/notice_panel.*`, centered, as tall as the text up to the
  window, then scrolled with the wheel or the arrow keys; 20 px type; a list to pick from), not
  eqmain's dialog, whose `dialogmedium.bmp` holds far less. The setup panel, the OPTIONS screen and
  it share `frontend/panel_style.*` (26/20/17 px type, wrapping that breaks long paths, and the
  checkbox, text field, drop-down and slider).
- **Bots** (`/bot`, only after SINGLE PLAYER's login; anywhere else it isn't a command): headless characters
  that play beside you (`bots/`, HeadlessClientBots.md). `/bot add NAME CLASS [RACE]` makes one, on an account of its own, of a
  race picked at random if none's given, with a gender and a face (0..7) at random; `/bot add NAME` brings back one that's made. A new one comes to where
  you are; one brought back stays where it logged out, and so does the character you leave by a switch. One
  you add is invited into your group once it's in your zone, if there's room. `/bot come NAME`
  summons one to you at once, from any zone or from round the corner if it's stuck (the server's `#botcome`: its `quests/lua_modules/gnomebrew-bots`, which SINGLE PLAYER
  turns on; an older server hasn't got it). `/bot sync [NAME]` brings one, or all of them, up to your level,
  and gives them your keys and zone flags if you're in the same zone (`#botsync`, the same scripts). Bots with
  you follow you the way you walked, all to the same place behind you, and through zone lines. Invite them to your group or raid. In a fight one brain gives each a job: tank, heal, mez,
  slow or damage, around the part your own class plays. `/bot log [COUNT]` says what they've been doing and why, the last 10 without a count. `/bot switch NAME` makes
  you that character and leaves the one you were to the bots; `/bot camp NAME` sends one out; `/bot list` lists
  every character there is, online or offline, as SINGLE PLAYER's question read them from the server
  and with those made since (kept in `[SinglePlayer] Bots`, each with its account). `/bot invite NAME` invites one that's in your zone.
  Bots walk the way you walked, and round the walls by the server's own zone maps when they're off it (to a fight or a heal, or back to you).
  Casters walk to where they see an enemy, if that's near; heals and buffs need no clear line. Bots in melee
  go round to an enemy's back, where it can't dodge, parry, block or riposte, but for the tank and whoever it's hitting.
  Bots who can have a pet (necromancers, shadow knights, magicians, shamans, druids, beastlords) summon their best out of a fight, if they
  carry what it takes (bone chips, malachite), and send it at whom you're all fighting; not enchanters. Give a bot things by a
  trade, as with any player: it accepts when you press Trade, if it has room.
  Come, sync, camp and invite take `all` too. Out of a fight, and while you stand still, bots keep each other and you buffed (health,
  armor, mana, haste, stats, a damage shield on the tank, run speed), with reagents only if they carry them; `/bot buff [NAME]`
  tops them up at once. They cast resists against what the enemies in a zone keep casting, and in a fight runes on the tank, Avatar and heals over time.
  `/bot buffs NAME` lists the kinds of buff a bot knows, the everyday ones too, with its spell for one and for the group and why it can't cast one just now
  (a reagent, outdoors only); and `/bot buffs NAME KIND always`, `never` or `auto` says which it does
  (`all` for everyone): always is before any other bot, and for resists and runes on everybody (`[SinglePlayer] BotBuffs`).
  Bots cast damage over time on what lives long enough for it, cure poison, disease, curses and blindness when the spell is strong enough
  to work, and after a fight resurrect whoever has died, you too; `/bot rez` does it for those already back at their corpses.
  A resurrected bot loots its corpse and puts its gear back on where it wore it. `/bot stay [NAME]` keeps one, or all of them, where they are: they go no
  further than 75 from there for a fight or a heal, and back again after; `/bot follow [NAME]` or `/bot come NAME` ends it. `/bot active`,
  `/bot permissive` and `/bot passive [NAME]` say how much they do: everything; no part in a fight, but heals and buffs; or neither, only
  following, resting and eating. Those orders last until the game's closed. `/bot delete NAME` asks first, then deletes the bot's character from the
  server, as character select's Delete does, and takes it off the list and out of the saved groups; one in the game camps out first.
  Any but the one you're playing can be deleted so.
  `/bot` by itself opens and closes the bots' window (`frontend/bots_window.*`), one like eqgame's own: it moves, sizes,
  minimizes, fades and keeps its place with the character's layout. Its pages are the bots there are (health, mana,
  what they're doing, where; a button for each command; Show offline lists those that aren't in the game too, and a click on
  a column's heading sorts by it, a second the other way round), which buffs each casts, saved groups, making a new bot, and the live log, of everyone or of one.
  The log page's Background slider makes only the window's background see-through, not its text (the window menu's
  Alpha fades both). `/bot group save NAME` keeps the bots in your group under a name (`[SinglePlayer] BotGroups`);
  `/bot group recall NAME` logs them in, brings them to you from wherever they are and invites each (you have to be able to
  invite: the group's leader, or in none); `/bot group delete NAME` forgets it, and `/bot group` lists them. The same server scripts put every
  spell of a character's class up to its level in its book as it comes into a zone and as it levels, your own
  character's too (`autoscribe.lua`), and raise its skills to the most for its level, but for trade skills, fishing, begging and
  alcohol tolerance (`autoskill.lua`). A spell the zone puts in the book by itself goes in quietly here
  (`ZoneSession::Event::asked`), where eqgame says "You have finished scribing" for each and clears the cursor.
- **Keep items on death** (`[SinglePlayer] KeepItemsOnDeath=1`, on by default; `sp::Launcher::SetDeathItemLoss`):
  no corpse runs. As the server starts, the rule `Character:DeathItemLossLevel` goes from 10 to 255
  (in each ruleset that has it, and the default one), so dying at any level does what it does under
  10: you get up at your bind point with your items and coin, and the corpse left behind is empty,
  still there to be resurrected for the experience (`LeaveNakedCorpses`). Experience is lost as
  before (`DeathExpLossLevel`). Only the server changes: the client drops its temporary items alone
  either way (`ClearOutRentables`) and gets the rest back with the inventory as it zones in. `0`
  puts the rule back to 10 (only where it's 255).
- **Automatic combat abilities** (`[SinglePlayer] AutoAbilities=1`, `frontend/auto_abilities.cpp`): the
  character you're playing, your own or a bot you've switched to, uses its combat abilities by itself
  while auto attack is on, chosen as the bots' are: the best of kick, bash, slam, backstab and the monk
  strikes, which share one timer, and Taunt as a warrior, paladin or shadow knight when your target is
  on somebody else. Not Mend. The buttons still work. `0` (OPTIONS, Automatic combat abilities) turns it
  off; eqgame uses them only when you do.
- **Enhanced item and spell info** (`[SinglePlayer] EnhancedItemInfo=1`, `frontend/item_info.*`), after Zeal's:
  the item display says more than eqgame's text. `0` puts eqgame's back, which is all any other server
  shows.
  - An item: its value ("Value: 1p 2g 3s 4c", none for a no drop one; a merchant's is its price), a
    weapon's ratio (damage / delay, at full damage and without the bonus; with its bane damage on
    that line), an instrument's percent, a food's or drink's duration, "Class", "Race" and "Deity"
    in green when we can use it and red when not, and each class's level for a scroll.
  - Its effect: a proc is "Combat Effect:" with the level it needs, an equipped click says its
    level, a worn haste its percent. Under it all, what a scroll's spell, the effect and the focus
    effect do.
  - A spell in the book or a gem: under eqgame's lines, its recast time, target, duration, resist,
    range, where it can be cast, its classes with their levels, and each effect. The buff window,
    where eqgame says nothing, shows the caster's level and the effects.
  - All the spell text is `frontend/spell_texts.cpp`, finished, and the client only looks it up by the
    spell's id. `tools/generate-spell-texts.py` writes it from the server's data alone: the spells
    table the zone casts from, its formulas, and the names of the items, pets, mounts, races and zones
    a spell mentions. Its comments explain each step. The database has no words for the effects, so
    the script has those (`WORDS`). Run it again when the server's dump changes.
  - So the text is the same for everyone: "5 (L1) to 10 (L6)" from the lowest level a class gets
    the spell to where it stops growing, with no instrument, a pet's level with no focus item. AC is
    what's added to ours (a quarter of the spell's, a third for the cloth casters), before the
    inventory window's 1000/847. A server with other data can do something else than is said.
- **Quest journal** (`[SinglePlayer] QuestJournal=1`, `frontend/quest_journal.*`): the item display's status line ends
  with QUEST ITEM for what somebody wants handed in, is part of a quest's own combine, or is an ingredient an NPC
  names for what's made with the kit, pattern or mold they give (a Grikbar Kobold Scalp), and with Quest reward for
  what's only given or is made so. One-word ingredients (Ale, Torch) aren't marked. Either is a link to its page in the journal's window, which `/journal` opens and closes too. `0`
  turns both off.
  - An item's page: who wants it and what for, who gives it, what drops or sells it, what it's made of, and the last
    rewards it leads to. An NPC's: where it is (as `/loc` says it), each phrase it answers, what it takes and gives, and
    on what conditions (standing, class, level). A zone's: its quest NPCs and what they give.
  - "See the item" puts an item in the item display, whoever has one: it asks the zone, as a click on an item link in
    the chat does (`OP_ItemLinkResponse`), so its stats are the server's own.
  - "All the steps to it" walks a reward back through every hand-in and combine before it, in order, with where each
    piece comes from: an epic on one page. The scripts have no names for quests, so the list of them is by the last reward.
  - What you carry shows beside each item wanted, and "What you carry for a quest" lists what you could hand in now.
  - Find searches the names of items, people and zones. Hide spoilers (`HideQuestSpoilers`) leaves out phrases and
    rewards until you ask for them, a page at a time.
  - It can't tell how far you are: the client isn't sent faction or the scripts' quest flags. They're said as conditions.
  - All of it is `frontend/quest_data.cpp`, which `tools/generate-quest-index.py` writes from the server's quest scripts,
    each run down every branch (`tools/lua_quests.py`), and its database dump. Run it again when either changes;
    with `--output DIR` it also writes a report of what it couldn't work out. NPCs whose script has no item, coin or flag
    in it aren't in the journal, though some of their talk may be about a quest.
- **Two more buttons on the Window Selector** (`frontend/selector_extras.*`): Bots (a robot's head) opens and closes the bots'
  window, as `/bot` does, and Quest Journal (an open book) the journal, as `/journal`; each stays down while its window is
  open. They go on after the skin's own buttons, at their size and spacing, and the window is that much wider (or
  taller, for a skin with its buttons in one column). No journal button with `QuestJournal=0`, and neither in a skin that hides the
  selector (QQ). The pictures are drawn in code, in the default skin's look, whatever the skin.

## Left out

eqgame features deliberately not ported: dead Windows plumbing, Miles settings or Sony services
with nothing to do against EQMacEmu, code eqgame never runs, and internals that cost something with
no difference in play. Typed, each command answers with our "isn't supported yet." line, as every
command without a handler does (`chat_commands.cpp`'s `Command::None`). Zeal's own features (its
map window, /showhelm, raid shownames) aren't eqgame's, so they stay out of the base client too.

- **eqgfx's rougher drawing:** masked texels cut at alpha 192 (far leaves and fences thin out; ours cuts at 128) and blended surfaces drawn in
  texture order rather than back to front.
- **A swing while kneeling:** `PlayAnimationTrack2` (@004d938f) plays a swing that comes while we kneel
  (looting right after a kill), standing up, and refuses the idle that would end it, so we'd freeze on
  its last frame. Ours drops the swing and stays kneeling.
- **The old UI** (`DAT_008092d8` 0, eqgame's UI before the SIDL windows: `EQ_Main` and its
  subclasses, `CDisplay::renderDoll`, the hit windows' `DrawHits`, /newui, /edit, /invwinlabels,
  /wincolor): Gnomebrew has only the new UI. TODO.md's Old UI section lists what's there.
- **`CListWnd` features nothing uses:** the list's own `Sort` (@0057cb00, vtable 0x11c, no caller
  direct or virtual), Shift and Ctrl selection (`ToggleSel`, `ExtendSel`, for style 0x20000, which
  only the music player's file picker could set, and never does) and editing a cell in place (`CloseAndUpdateEditWindow`, for a column
  with flag 1, which none has). See List columns under In-game windows and chat.
- **Other locales:** the Korean, French and German rules of `%R` strings
  (`GrammarRulesClass::Resolve` has English's four), and the regen another locale than English
  (`DAT_00799770` 1) gets under level 21 (6, 10 sitting).
- **`[VideoMode]` BitsPerPixel and RefreshRate:** not kept; a window has the desktop's.
- **The chat server's buddy status** (opcode 6): eqgame keeps a sorted list of them
  (`ChannelManager_UpdateChannelItem`) that nothing reads.

- **A held key's character looked up again each repeat:** eqgame's edit box types from the scan
  code (`DIMapLookupChar`) at every repeat, so Shift pressed or let go while a letter is held
  changes the case of the letters still coming. Ours repeats the character the press typed
  (`FrontEnd::RepeatKeys`, the press's WM_CHAR): the same text for anyone not changing Shift
  mid-hold, with no keymap lookup per repeat.
- **The Luclin models' memory and expansion checks:** `CDisplay::InitWorld` sets `AllLuclinPcModelsOff`
  itself under 129 MB of memory, and `CDisplay::ShouldLoadNewPcModel` (@004a4361) also wants the
  Luclin expansion flags (`DAT_007cf1f0`/`f4`), which TAKP always has on. Ours loads what the
  `UseLuclin*` and `AllLuclinPcModelsOff` keys say.
- **The mesh half of the dynamic LOD:** eqgfx's `s3dAdjustDMSpriteMeshDetail` (@100159b0, from
  `renderSpriteWithTransformation`) plays a mesh's 0x36 fragment ops forward or back by its
  distance: progressive-mesh edge collapses (swapped vertex indices, polygons hidden) that make a
  far model coarser and pop as it steps, for 2001's hardware. Ours draws every mesh whole; the
  actor culling half (`isSpriteOutsideViewingDistance`) is ported.
- **Coins dropped on the ground:** `CEverQuest_DropHeldMoneyOnGround` (@005313b3) sends the coins on the
  cursor as an `EQMoneyList` (0x4007), which EQMacEmu has no handler for. Ours keeps them on the cursor.
- **The IME:** `InitNewUI` makes a `CIMEManager` only for another locale than English (`DAT_00799770`),
  and `EverQuest_wndproc` hands it messages only then, so an English client has none.
- **The particles of a spell started by the zone:** MSG_SPELLACTIVATEPARTICLES and its array (0x4266,
  0x4267) go to `DoParticleEffectNew` (@004e8208), which starts a spell's "stage 3" emitters that never
  end. `SpellsNew.eff`'s records have stages 0 to 2, so it reads the next record's name for them, and no
  definition in `spellsnew.edd` lasts over 14 s: nothing can show. (MSG_SPELLWORNOFF, 0x4265 {i16 spawn,
  i16 spell}, is ours: `t3dParticleSystemDestroyTaggedEmitters` ends that spell's on that spawn at once.)
- **Particle textures made as they first draw:** eqgfx's `renderParticleEffects` (@100584b0)
  makes a `spellsnew.edd` definition's texture (`loadTextureAndCreateDirect3DTexture`, eqgfx's
  D3DXCreateTextureFromFileEx on `SpellEffects\<name>`) the first time one of its emitters draws, a
  hitch the first time each spell lands. Ours makes them all with the definitions
  (`SpellParticles::LoadTextures`), as the zone loads: the same effects, no hitch.
- **The offline game:** `CEverQuest::ProcessGame` (@00543cb9) takes a branch with no server when
  `DAT_00798560` is set: "Couldn't connect to network, creating solo player..." as the window's
  title, a blank `EQ_PC` named from `DAT_00798324` in zone 1, South Qeynos (or the zone
  `__ServerHost` names), and the game entered offline; with `DAT_00798620` also set, an `EQ_PC`
  named "Soandso" in zone 0xb7. eqgame.exe only ever writes 0 to either flag (the `CEverQuest`
  constructor, `DoLogin`, `EQPlayer::DoAttack`; every other use of their addresses in the exe is a
  read), so the shipped client never takes it. A failed `WorldAuthenticate` doesn't lead there.
  The same two flags keep `send_shout`, `send_private`, `send_broadcast`, `CastSpell`,
  `DropHeldItemOnGround`, `DoPassageOfTime` and others from sending to the server while offline;
  ours always sends.
- **The global files' textures made as they load:** eqgfx's `t3dLoadWorldFile` makes every
  bitmap of a file as it loads (`t3dDefineBMInfo`). Ours make a texture as the first model using it
  is built (`TextureCache`, the archives read lazily), rather than holding every texture of the
  global archives and its GPU copy from the start.
- **Mouse look's rates:** `procMouse` takes a frame's DirectInput count (`GetMouseInputData`, raw,
  past Windows' pointer speed and `/mousespeed`) as a heading speed that `process_physics` turns by
  for the frame's ticks (50 ms each), and pitches 1 of 512 a count. A count's turn grows with the
  frame's length: about 0.47° at 30 fps, 0.23° at 60 and 0.10° at 144, slow and uneven on today's
  frame rates. Ours turn 0.6 of a 512th (about 0.42°) and pitch 0.25° a pixel at any frame rate,
  with eqgame's caps (the sensitivity's, a horse's 8 and a rowboat's 3), and scaled by the
  sensitivity (Custom changes).
- **eqmain's splash, intro and pickers:** the splash screen (`displaySplashScreen` @10021820), the
  intro video (`playIntroVideo` @10025db0, Smacker frames through `processSmackVideoFrame`), the
  license agreements (`displayLicenseAgreements` @100267a0), and the adapter and language pickers
  (`displayAdapterSelectionScreen` @1001c8d0, `displayLanguageSelectionScreen` @1001cba0). The
  front end starts on its start screen.
- **eqmain's chat, at server select** (`handleChatInterface` @1001bc40): Sony's login service had
  chat channels of its own, for before a server is picked, apart from the in-game ones (UCS, which
  are ported). Server select's
  CHAT button (between EXIT and NEWS) opened it, but only when the server list ended with a chat
  server's address (`processServerInformation` @10028b50); EQMacEmu's login server leaves that
  empty, so eqmain doesn't draw the button there either.
  - `attemptChatLogin` (@1001bb30) drops the login server, says so on a status screen and logs in to
    the chat server with the same name and password; a failure says so and logs back in to the login
    server. Going back to server select logs back in too (`logoutAndResetStatus`
    @1001bbf0).
  - The screen (`chat.bmp`, `txchat.bmp`): the chat at (38, 76), 348x274, the channels at (471, 73)
    and who's in ours at (471, 210), a scrollbar each, a line to type in at (24, 395), five buttons
    along the bottom, and the banner server select has, on `chattop1.bmp`. A click on a channel joins
    it (`handleChatChannelSelection` @1002d260); a click on a name puts it in the line.
  - The packets (`processChatNetworkMessages` @1002e330, `sendChatMessage` @1002df80) are u16 opcodes
    on the login connection's protocol, among them 6 (the channels, answered with 7 for the first and
    0x52 for the banner), 7 and 0x10 (who's in the channel), 9 (a line of chat, both ways), 0xc (a
    channel joined, or not), 0xd and 0xe (someone in, someone gone).
  - The rest was for Sony's use: 0x27 and 0x86 sent details of the player's computer
    (`collectAndSendSystemInfo`), 0x61 ran a tracert (`executeTracertCommand`), 0x4c fetched a file
    (`processFileDownloadRequest`).
- **The music player** (`MusicPlayerWnd` @004285e3, `HandleMusicPlayerWndNotification` @0042898d,
  Toggle Music Player Window, ExecuteCmd 110, Alt+K) and its file picker (`CFileSelectionWnd`
  @0041af9a, only the music player's): a play-list of the player's own `.mp3`, `.wav` and `.m3u`
  files (the object at `EqSoundManager`+0, `loadMusicPlaylist` @005504da, `Mp3Manager_GiveTime`
  @00550234) on Miles' stream, the zone's music off while a song plays (`MusicManager`+0xc), the UI
  ini's `[MusicPlayerWnd]`, and **/mp3** (@004fa1cc, eqstr 7531..7550). A media player inside the
  game, nothing of the game's. The key stays on the Keyboard page and does nothing; /mp3 answers
  "isn't supported yet."; the labels and gauge it feeds (`GetLabelFromEQ` 75..79,
  `fn_GetGaugeLabelFromEQ` 22) show an empty play-list's: none, `0`, `00` and 0. /music, which only
  writes `[Defaults] PlayMusic`, is kept.
- **/mcicontrol** (@004ff739): passes the line to Windows' `mciSendStringA` (the Media Control
  Interface, e.g. `play cdaudio`) and prints "MCI Return: " with its answer and "MCI Error: " with
  `mciGetErrorStringA`'s text, both in color `0x111`. A CD player in the chat line; nothing of the
  game's.
- **/webupdate** (@004f3951): sends the world opcode `0x423c` with our name (not the line typed),
  `strlen + 1` bytes. A Sony web-profile hook; EQMacEmu has no `0x423c` in any patch file and drops
  it.
- **The petition queue and soulmark windows** (`CPetitionQWnd` @0042d1ca, `CSoulmarkWnd` @00433258):
  `CDisplay::InitGameUI` makes them only for a GM and only once `InitNewUI` has read an
  `EQUI_GUIDE.xml`, which TAKP's UI files don't have. Without the window /inquire (@004fa64b), /praise
  (@004fa686) and /warn (@004fa6c1) do nothing, as ours do, and `OP_SoulMarkUpdate` (0x41d0) and
  `OP_PetitionCheckout` (0x418e) are dropped.
- **Voice recognition** (`InitializeVoiceRecognition` @0055785c, from `InitializeDirectSound`): a
  Microsoft speech engine made through COM (`CoCreateInstance`), grammar "EverQuest" in US English,
  with 63 spoken phrases bound to ExecuteCmd commands ("Computer", "Slash", "Delete Line", "Auto
  Run", "Attack", "Consider", "Inventory"...). /voice (@004f6041: on, off or flipped for the next
  run, eqstr 13049 and 13050), /microphone (@004f60e0: window message `0x4c8`), /vrdelay
  (@004f6150, eqstr 13053..13058) and keymap command 77 (voice input) drive it. The speech API it
  needs is long gone.
- **The Miles commands:** eqgame plays sound through the Miles Sound System (`mss32.dll` and its
  `.m3d` providers in the game folder). Gnomebrew doesn't load Miles: it reimplements what the game
  uses of it on our own mix (see Sound: the XMI sequences, Fast 2D positional voices, the reverb,
  the MP3 stream). Three commands only set Miles or nothing at all:
  - /mixahead (@004fa100): 1..100 into `[Defaults] SoundMixAhead` and
    `EqSoundManager::SetMixAhead`, whose `SoundManager_SetMixAhead` (@0054ea8d) clamps it to 4..96
    for `AIL_set_preference(0x2a, n)` and `AIL_serve`, Miles' mixer setting; eqstr 7528 (usage)
    and 7529 (the value).
  - /reversesound (@004fb9a2): "normal" or "reverse" into `DAT_00799678`, saved in
    `eqOptions2.opt`, with eqstr 13214..13218. Nothing else in eqgame reads it.
  - /audiodebug (@004f60f6, only in the command table): on or off into the byte at `0x809484`,
    eqstr 13051 or 13052. Nothing else in eqgame reads it.

### Packets EQMacEmu never sends

What `CEverQuest::HandleWorldMessage` (@004e829f, and its second half @004ebe1c) handles that never
reaches a client on EQMacEmu, or never in a form eqgame can use. `ZoneSession` has no case for
them. Worth a look only if the server starts sending one.

With an `OP_` name in the server's `patch_Mac.conf`:

| Opcode | Packet | What eqgame does | EQMacEmu |
|---|---|---|---|
| 0x4008 | OP_MoneyUpdate | coins picked up off the ground | built for a trader's sale, never sent |
| 0x4014 | OP_MultiLineMsg | prints the text a line at a time | nothing asks the zone for one |
| 0x4037 | OP_ShopEnd | closes the merchant window | only receives it |
| 0x4044 | OP_GroupDisband | nothing (an empty case) | only receives it |
| 0x40ac | OP_FeignDeath | "%1 has fallen to the ground." or "%1 has been slain by %2!" (eqstr 1456, 12114) | only receives it |
| 0x40aa | OP_Disarm, status 0xff | us being disarmed, which the client rolls itself (`msg_disarm` @004dfc2a): their skill less ours with the weapon + 10, held to 5..20, against 1..100; then the primary, secondary or range item to a free slot or a bag it fits (0x41b2 with our name when the cursor's full), eqstr 12889, and the answer sent back | disarms on its own side and sends only the result |
| 0x40d4 | OP_SetTitle | copies a title into our profile | sent, in another layout |
| 0x4114 | OP_CorpseDrag | "%1 has permission to drag corpse %2." (eqstr 1405) | only receives it |
| 0x4134 | OP_LogoutWorld | writes a debug log line | only receives it |
| 0x426a | OP_ResetModulationTimer | sets when spell 236's 300 s recast began | only receives it |

With no name there, under Sony's (`server/utils/structs/opcodes.h` in the server repo, whose values
are byte-swapped; MSG_ left off):

**Items and coins**

| Opcode | Name | What eqgame does |
|---|---|---|
| 0x4007 | ADD_MLIST | puts coins on the ground (`EQMoneyList`) |
| 0x4030 | SND_ICON | gives us a container |
| 0x4034 | SND_INOTES | gives us a note or book |
| 0x403e | GIVE_ITEM | gives us an item |
| 0x403f | GIVE_MONEY | gives us coins |
| 0x405e | CREATE_ITEM | only ends a wait for the server (`DAT_007d0254`) |
| 0x407b | MOD_INVENTORY | sends our inventory back to whoever asked (0x407c) |
| 0x407d | DEL_INVENTORY | deletes our whole inventory |
| 0x407e | NPC_ITEM | only ends a wait |
| 0x407f | NPC_MONEY | only ends a wait |
| 0x40fc | SND_WNOTES | a note in an open world container |
| 0x413e | TRADEFINAL_IEQ | an item from a finished trade |
| 0x4152 | EQ_CLIENTUSECHARGE | sets hunger and thirst, and may use a charge |
| 0x4190 | EXPENDITEMCHARGE | uses an item's charge |
| 0x41ae | DELETE_IITEM | deletes an inventory item |
| 0x41b0 | DELETE_IMONEY | takes carried coins |
| 0x41b4 | DELETE_BITEM | deletes a bank item |
| 0x41b5 | DELETE_BMONEY | takes bank coins |
| 0x41f9 | RESET_PMONEY | sets the four carried coin counts |
| 0x4217 | SND_TRADER_EQ | a trader's item (the old UI's) |

**Corpses and limbo**

| Opcode | Name | What eqgame does |
|---|---|---|
| 0x4022 | RESURRECT_REJECT | "You were unable to restore the corpse to life..." (eqstr 1379) |
| 0x404c | DUST_CORPSE | removes a corpse, closing its loot window |
| 0x4053 | SND_CORPSE_CON | a container in a corpse's loot |
| 0x4056 | SND_CORPSE_NOTES | a note in a corpse's loot |
| 0x4179 | LIMBO_ICON | a container back from limbo |
| 0x417a | LIMBO_INOTES | a note back from limbo |
| 0x419a | LIMBOMONEY | adds to the limbo coin totals |

**Group, chat and HP**

| Opcode | Name | What eqgame does |
|---|---|---|
| 0x4017 | GSAY | "%1 tells the party,'%2'." (eqstr 1451) |
| 0x4043 | GROUP | nothing (an empty case) |
| 0x409a | PARTY_EXPERIENCE | "You gain party experience!!" (eqstr 1395) |
| 0x4183 | CURHP | sets a spawn's HP, and ours |
| 0x4243 | TOKEN_SOCIAL | a social's text built from the string table |
| 0x425e | NPC_SAY_TEXT | an NPC's say or shout in its language (`msg_npc_say_text` @004e07b9) |

**Doors, traps and objects**

| Opcode | Name | What eqgame does |
|---|---|---|
| 0x4095 | ADD_SWITCH | adds a door |
| 0x40f6 | ADD_OBJECT | adds an object |
| 0x4115 | REQ_KEYNUMBER | puts a key number on the matching item we carry |
| 0x4116 | REQ_SWITCHNAME | "The door says, '%1'." (eqstr 1459) |
| 0x4122 | SWITCHSPELLNUM | sets a door's spell |
| 0x414b | SUCCESSFUL_SKILL_USE | lock picked or trap disarmed (eqstr 1457, 1458) |
| 0x41f4 | TRAP_LOCATION | turns us to a trap: "You sense a trap in this direction." (eqstr 1369) |

**Player and world**

| Opcode | Name | What eqgame does |
|---|---|---|
| 0x402a | EQ_UPDATEPLAYER | replaces a spawn's data and redraws it |
| 0x4097 | CONTINUE_ROUTE | nothing (an empty case) |
| 0x40c1 | UNCONTROL_PLAYER | gives us back control (0x40be takes it) |
| 0x412b | CREATE_GUILD | guild created, or failed (eqstr 1396, 1397) |
| 0x4130 | REQ_TIME_PLAYED | answers with our time played |
| 0x41e2 | ZONE_SKY | changes the sky |
| 0x4222 | PC_MONSTER_OK | shows the old character select's "Monster" button (eqstr 1872) |
| 0x426d | (no name) | prints a character's expansion settings |

**GM**

| Opcode | Name | What eqgame does |
|---|---|---|
| 0x400f | PQ_UPDATE | updates the petition queue |
| 0x407a | SNOOP_SET | keeps the name being snooped, which the chat checks |
| 0x408c | NAME_APPROVE | asks a GM to approve a name |
| 0x4102 | SNOOP_CLEAR | clears the snooped name |
| 0x4144 | RELEASE_GM | nothing |
| 0x41c1 | GMEXPGIVE | nothing |
| 0x41c2 | GMEXPSET | "You are now level %1." (eqstr 4001) with the level we already have: the setter is a stub |
| 0x4247 | GMDEBUG_MESSAGE | prints debug text |

**Housing and message board**

| Opcode | Name | What eqgame does |
|---|---|---|
| 0x410a | SEND_HDR | one message's header |
| 0x410b | SEND_MSG | a message's text |
| 0x410e | HDRS_SENT | the headers are all in: shows the board |
| 0x4110 | HOUSE_LOCK | nothing |
| 0x4111 | HOUSE_MONEY | a house's coins |
| 0x4112 | HOUSE_ITEM | an item in a house |

**Connection**

| Opcode | Name | What eqgame does |
|---|---|---|
| 0x401d | REJECT_PC | no handling of its own found (the fallback @004e9eca) |
| 0x4025 | PROHIBITEXES | keeps a list of banned program names (`fillEvilProcessNames` @0055890c) |
| 0x40d9 | LOGOUT_PLAYER | disconnects and closes the game |
| 0x416d | CHEATER_NOTIFY | disconnects from the zone |
| 0x4181 | REJECT_ADDPLAYER | as REJECT_PC |

**What EQMacEmu does instead**, for those whose job still matters in play (the rest have no
replacement worth noting):

| Packet | EQMacEmu's way |
|---|---|
| OP_FeignDeath | a failed feign: eqstr 1456 to those within 200, as `OP_FormattedMessage`. One that works: the client's own `OP_SpawnAppearance` (lying), passed on to the others; no line. The "slain by" line isn't sent for a feign |
| OP_ShopEnd | `OP_ShopEndConfirm` (0x4146) |
| OP_GroupDisband | `OP_GroupUpdate` (0x2026): action 1 (left) to the rest, 5 (disbanded) to the one leaving |
| OP_CorpseDrag | the drag: `OP_CorpsePosition` (0x4021) as the corpse is pulled along, with eqstr 4061 to 4066, which TAKP's `eqstr_en.txt` does not have. Permission: `OP_ConsentResponse` (0x40d5) |
| OP_ResetModulationTimer | nothing as it's used; the profile has the last use as we zone in, and the zone refuses a cast inside the 300 s |
| OP_LogoutWorld | nothing; a kick is `OP_GMKick` (0x406d) |
| GSAY | `OP_ChannelMessage` (0x4107), group channel |
| NPC_SAY_TEXT | `OP_FormattedMessage` (0x4236); no language |
| PARTY_EXPERIENCE | eqstr 139, the same text, with `OP_ExpUpdate` |
| CURHP | `OP_HPUpdate` (0x40b2); a percentage for anyone but us |
| GIVE_ITEM, SND_ICON, SND_INOTES | `OP_SummonedItem` (0x4178) on the cursor, `OP_MerchantItemPacket` (0x4031) or the item, container and book packets into a slot |
| TRADEFINAL_IEQ | the same item packets, as the trade ends |
| GIVE_MONEY | `OP_TradeMoneyUpdate` (0x413d), or `OP_Reward` (0x4080) from a quest |
| DELETE_IITEM | `OP_MoveItem` (0x412c) to slot -1 |
| EXPENDITEMCHARGE | `OP_DeleteCharge` |
| DELETE_IMONEY, RESET_PMONEY | nothing: `TakeMoneyFromPP` changes the purse only on the server |
| EQ_CLIENTUSECHARGE | `OP_Stamina` (0x4157) for hunger and thirst |
| DUST_CORPSE | `OP_DeleteSpawn` (0x4029) |
| SND_CORPSE_CON, SND_CORPSE_NOTES | `OP_LootItemPacket` (0x4052) for every kind of item |
| RESURRECT_REJECT | eqstr 1379, the same text |
| ADD_SWITCH, ADD_OBJECT | `OP_SpawnDoor` (0x41f7), `OP_GroundSpawn` (0x402c) |
| SUCCESSFUL_SKILL_USE | eqstr 1457 for a lock, 305 ("You have disarmed the trap.") for a trap |
| TRAP_LOCATION | eqstr 12475, the same text, and `MovePC` to turn us |
| EQ_UPDATEPLAYER | the part that changed: `OP_SpawnAppearance`, `OP_WearChange`, `OP_Illusion` |
| UNCONTROL_PLAYER | `OP_UnfreezeClientControl` (0x406b), then `OP_ReturnClientControl` (0x40b0) |
| CREATE_GUILD | a plain "Your guild was created." |
| ZONE_SKY | `OP_NewZone` (0x405b) again with the new sky (quests' `set_sky`) |

## Console client

```
build/eqclient -u USER -p PASS [options]
  --login HOST[:PORT]   login server (default 127.0.0.1:6000)
  --world NAME|INDEX    world from the server list (default: first)
  --world-host HOST     override the world address from the server list
  --world-port PORT     world port (default 9000)
  --char NAME           enter world with this character and print the zone address
  --create NAME         create a Human Warrior with this name first (for testing)
  --create-class N      with --create, a Human of class N instead (2 cleric, 11 necromancer...)
  --idle SECONDS        without --char, stay at character select this long (default 0)
  --zone SECONDS        with --char, enter the zone, stay this long, then /camp (30s) and log out
  --say TEXT            with --zone, /say this once in the zone
  --chat TEXT           with --zone, connect to the chat server the world named (UCS) and send it this
                        chat command once logged in (";join foo", ";1 hello", ";list"); repeatable, 2 s
                        apart. Prints what the chat server sends
  --chat-host HOST      with --chat, connect here rather than to the host OP_SetChatServer names
  --click-door ID       with --zone, use door ID once in the zone and print the doors that move
  --pickup DROP|far     with --zone, once in, pick up ground item DROP ("far": the farthest one that can
                        be picked up) with no range check, and print the zone's answer and the cursor
  --click-link ID       with --zone, click a chat link to item (or say link) ID once in the zone and
                        print the item the zone sends back
  --zone-to ID          with --zone, once in, ask to zone to zone ID (the zone checks it against its
                        zone points), go there through world, then stay and camp there
  --move FROM:TO[:N]    with --zone, once in, move what's in slot FROM to TO as the inventory window
                        does (0 the cursor; N takes N of a stack onto the cursor); "auto" puts the
                        cursor's item away. Repeatable, done in order; the items print before and after
  --cast GEM[:SPELL]    with --zone, once in, cast the spell in gem GEM (1..8; SPELL memorized there first)
                        on ourselves and print
                        the zone's answers. Repeatable: each 3 s after the zone ends the one before
  --cast-move           with --cast: step 5 units as each cast is sent, so the zone interrupts it
  --attack NAME         with --zone, once in, target the nearest NPC whose name starts with NAME, turn
                        auto attack on and walk at it, printing the hits and the death
  --skill N             with --attack, use combat skill N on it too (OP_CombatAbility), every 9 s
  --group-invite NAME   with --zone, 15 s after coming in and NAME is here, invite NAME to a group
  --group-accept        with --zone, accept any group invitation 2 s after it comes (OP_GroupFollow);
                        every group packet prints
  --duel NAME           with --zone, 15 s after coming in and NAME is here, challenge NAME to a duel
  --duel-answer HOW     with --zone, answer any duel challenge 2 s after it comes: accept or decline;
                        every duel packet prints
  --buy-from NAME       with --zone, once NAME is a Bazaar trader here, open their shop
                        (OP_TraderShop), buy one of the first item (OP_TraderBuy) and leave (OP_Trader 4)
  --trader ID:PRICE,... with --zone, 15 s in (after --buy-from's purchase, with it), start Bazaar
                        trader mode selling those items at those prices (OP_Trader 1); every bazaar
                        packet prints
  --raid-invite NAME    with --zone, 15 s after coming in and NAME is here, invite NAME to a raid
  --raid-accept         with --zone, accept any raid invitation 2 s after it comes; every raid
                        packet prints
  --aa TEXT             with --zone, once in, send OP_AAAction TEXT ("buy 12", "on 50", "off",
                        "activate 12 0"), and print our AA ranks, points and timers as they change.
                        Repeatable, with --say-more: each 3 s after the one before, in order
  --say-more TEXT       with --zone, a /say in the --aa queue (a GM's #level 60)
  --pet N[:TARGET]      with --zone, OP_PetCommands N (1 back off .. 17 feign) in the --aa queue;
                        TARGET a spawn id
  --target-more WHO     in the --aa queue: target ourselves ("self"), the nearest NPC ("npc") or
                        the nearest spawn whose
                        name starts with WHO ("Replaytest's": our corpse)
  --corpse-more         in the --aa queue: /corpse, our nearest corpse dragged to us (OP_GMSummon)
  --home                in the --aa queue: go home dead (OP_ZoneChange to the bind zone, reason 10);
                        the queue carries on in the next zone
  --answer yes|no       answer the zone's resurrect, sacrifice and translocate questions 2 s on
  --record DIR          with --zone, write each zone session's packets to DIR/<char>-<time>.eqr
  --replay FILE         play a recorded zone session back (no server): stay --zone seconds
                        (default 10), print what's around, then camp out
  --no-retry            don't retry once after 'Invalid username or password'
                        (the first login of a new account creates it and is rejected)
  -v                    hex dump every packet
```

## Bots console

`gnomebrew-bots` (Linux and Windows) runs the `bots/` library without the game: headless characters that log in,
follow a leader through zone lines, fight as a group (tank, heal, mez, slow, nuke), buff each other, scribe and memorize their spells, rest, eat and
go home when they die. It's the first step of [HeadlessClientBots.md](HeadlessClientBots.md); the game runs the same
library for `/bot` (Single player only). Bots only log in to a server on this computer (127.0.0.1).

```
build/gnomebrew-bots --eqdir ../TAKP-Client/TAKPv2-1 --follow YOURNAME --bot USER:PASS:NAME:2
```

- **`--bot USER:PASS:NAME[:CLASS]`**: a bot, one account each. With a class it's made first when it isn't there (a Human;
  2 is a cleric). A new account is made by its first login.
- **`--maps DIR`**: the server's Maps folder (`../Maps`), for ways round the walls. Without it they walk straight.
- **`--follow NAME`**: whom they follow, someone playing with their own client. Bots accept a group invitation from them
  only. Or **`--leader USER:PASS:NAME`**, a character run here that does what **`--script FILE`** says (its steps are in
  the usage). Its `drill` and `measure` steps are the load test: CPU, the loop's time, cast answers and traffic;
  `walls` counts the steps that went through a wall or under the ground, and `blows` the swings from in front of an enemy, its side and behind, and the kicks, bashes and the like among them.
- **`--seconds S`**, **`--login HOST[:PORT]`**, **`--record DIR`** (a `.eqr` per zone session) and **`-v`**.

Ctrl-C camps everyone out. With a script, it exits 0 only if every step worked.

## Preview tools (Linux)

There's no GUI on Linux, so three headless tools drive the real code and write what it would show:
`frontend_preview` (the front end and the in-game windows, as PNG snapshots and printed text),
`scene_preview` (the 3D view, as a PNG) and `sound_preview` (the sound, as a WAV). Text is drawn with
Arial or Liberation Sans (same metrics) when `FontTextRenderer::FindArial` finds one
(`MYCLIENT_FONT_DIR`, then the usual font folders), else as outline boxes.

### frontend_preview

```
build/frontend_preview EQDIR OUTDIR
build/frontend_preview EQDIR OUTDIR --options
build/frontend_preview EQDIR OUTDIR --singleplayer BUNDLE_DIR|PINS.ini ROOT
build/frontend_preview EQDIR OUTDIR HOST:PORT USER PASSWORD [MODE]
build/frontend_preview EQDIR OUTDIR --replay FILE [SECONDS [MODE]]
```

It feeds the real front end scripted input and writes PNG snapshots to OUTDIR, printing what the
windows hold. It's for checking layout and flow without Windows.

- **No server:** snapshots the setup panel alone (`0-setup`), the start screen at 1920x1080 and
  1280x720 (CONNECT off), the panel's login server typed in (CONNECT on), then the login screen.
- **`--options`** writes a fresh `OUTDIR/Gnomebrew.ini`, opens the start screen's OPTIONS (snapshots
  `opt-*`, every page, and `opt-help*`, the help for a hovered key), checks that Esc drops a change,
  changes keys on most pages (a checkbox, drop-downs, a slider dragged, the resolution, two Luclin
  models, a bad and then a good login server), saves and checks the file, the front end's values
  and the mode asked of the host, then a restart key's note and Reset page. It prints `ok` or
  `FAIL` for each and ends non-zero on a failure.
- **`--singleplayer`** clicks SINGLE PLAYER with the real launcher, on a Linux test bundle (the
  server repo's `singleplayer/linux-test-bundle.sh`) or on releases (a singleplayer.ini whose
  `[source] releases_url` is the server repo's `linux-test-release.sh` list): waits for the list,
  picks the player's release or else the last row, snapshots the question (and scrolled), OKs it,
  snapshots the steps, prints and snapshots who to play (the characters' question), presses Play and
  stops at character select, printing its slot. `$GB_SP_PICK` picks a character by name first, or
  `new` for New character; `$GB_SP_ADD="NAME [CLASS [RACE]]"` then enters the world, sends `/bot add` with it and `/bot
  list`, and camps the bots. ROOT is as `sp_check` uses it (`sp_check.ini` its settings).

#### Against a server

With a login server it logs in, snapshots server select and character select, and presses Enter
World. Logging in, each run snapshots the startup loading screen (`6b-loading`) with its bar's
percent and line, and entering a zone prints the zone's bar as it goes. A MODE after the password
does something else instead:

- **`charselect`** stops at character select.
- **`create`** makes an Erudite wizard from the first empty slot, snapshots every creation screen
  and the face picker, submits it, and deletes it again (Yes in the confirmation dialog).
  **`createluclin`** does the same with every Luclin model on, as a dwarf warrior whose face picker
  steps through each feature, printing the rows shown and what the model takes, then what's sent
  and what the server lists.
- **`explore`** goes into explore mode, turns to the chase camera, prints the name tags, clicks the
  other character, walks forward, runs with both mouse buttons, works the wheel, then Autorun, Look up held, Center view and Zoom
  out held by their keys, and leaves with Escape.
- **`shop`** stands by the nearest merchant, opens its shop with the right button, sells the first
  thing worth anything and buys it back, then camps.
- **`train`**, as Replaytest, stands by our class's nearest guildmaster, opens its training window
  with the right button, prints the rows, sorts by value both ways and by name, picks the first
  skill we have, Train and Done.
- **`ground`** lists what's on the ground, drops an item and picks it back up, and opens a forge
  and closes it.
- **`commands`** types /random, /lootnodrop, /fastdrop and socials (alone and at the nearest
  spawn), prints the chat, and snapshots the compass as it turns.
- **`reports`** types /help with each kind (counting the normal and emote lists), /petition empty
  and with text, /report empty and twice, then opens /bugreport (printing its place, types and
  prompt), checks the target box with no target and Crash, types into it and Send, and does the
  same with /feedback, printing the server's answers (each sends a real petition, bug or feedback
  row).
- **`passage`** prints what the client tells the zone on its own: /tgb on, off and asked, walking
  and running (`OP_SetRunMode`), /anonymous (`OP_Save` after it), and a fall (`OP_EnvDamage` and
  `OP_Damage`; the HP the zone sends back).
- **`group`**, with Claudebot in the zone through `eqclient -u clauderobot -p testpass1 --char
  Claudebot --zone 200 --group-invite Replaycaster --group-accept`: stands by them, follows their
  invitation in the group window, clicks their gauge, types the /who lines, /follows them from 70
  away (printing the gap each second) until Move back ends it, /disband, then clicks them, /invites
  them, selects them with Target party member 1 and /disbands them, printing the group and the
  window's buttons at each step.
- **`duel`**, with Claudebot in the zone through `eqclient -u clauderobot -p testpass1 --char
  Claudebot --zone 110 --duel Replaycaster --duel-answer accept`: stands by them, turns their
  challenge down with /decline, types /decline and /duel's refusals, /duels them (taken up), /duel
  and /decline mid-duel, auto attacks them for 6 s and waits for them to camp out (the despawn's
  win), printing the chat and the duel's state.
- **`bazaar`**, in the Bazaar as Replaycaster (a Trader's Satchel with a Cloth Cap and Peridots in
  it), with Claudebot there through `eqclient -u clauderobot -p testpass1 --char Claudebot --zone
  200 --buy-from Replaycaster --trader 10028:50`: opens /trader, prices the cap and Set Price, Start
  under the trader stalls, watches Claudebot buy it, prices the Peridots and Add, /bazaar and Find
  "Peri", Welcome, End, Escape both windows, then opens Claudebot's shop with the right button, buys
  a Peridot (Ctrl: one) and Done, printing the bazaar window's text, its buttons, slots and the chat
  at each step.
- **`raid`**, with Claudebot in the zone through `eqclient -u clauderobot -p testpass1 --char
  Claudebot --zone 200 --raid-invite Replaycaster --raid-accept`: types the raid commands out of a
  raid, accepts their invitation with /raidaccept, /raidwindow, takes it with the window's Accept,
  types them as a member, leaves with Disband, then /targets them and Invite, types them as the
  leader, clicks their row, opens Options and picks Leader Selected, Add and Remove Looter, colors
  warriors through the color picker, Make Leader them and Disband, printing the raid, both lists
  with their colors, the labels and the buttons at each step; then forms it again, sets the default
  channel with /channel (rs, tell Claudebot, gsay, say, and the usage) typing plain text between,
  and camps out in the raid.
- **`guild`**, as Replaytest leading a guild (one made in the database: rows in `guilds` and
  `guild_members`, rank 2, an id under the server's `Guild:MaxGuilds`, then a server restart):
  types each guild command, sets and asks for the MOTD, answers /guilddelete's question yes (which
  deletes the guild) and camps.
- **`skills`**, as the account's Replayrogue: targets the nearest NPC and turns auto attack on for
  4.5 s (our swings' messages and fatigue), then uses bind wound, feign death, hide, sneak, pick
  pockets, tracking, fishing, begging, hide and sneak again from the abilities page (`UseSkill`),
  printing the chat and our stance, visibility, sneaking and hiding after each, then hides and
  steps forward.
- **`aa`**, as Replaytest (51 or more, with AA points: a GM's `#level 60` and `#set aa_points 30`):
  prints the stat, resist and max HP labels against the zone's max HP, opens the AA window from the
  inventory's Alt. Adv. button and prints its pages, labels and buttons, then "-" and "+", the
  class, archetype and general tabs, the general page's second row, Train, `/alternateadv buy 3` and
  an untrainable `buy 200`; then (with `#set aa_points 10`) buys Rampage, selects it, Hotkeys it
  onto the tenth hot button, presses that with no target (its timer and the button's state after),
  right-clicks it, and Done.
- **`verify`**, as `$GB_CHAR` (Replaytest by default; `$GB_LUCLIN` set turns on the human and horse
  Luclin models, for riding, `$GB_SINGLE_PLAYER` what only a SINGLE PLAYER game has, and `$GB_DEFAULT_UI` the window layout
  new characters start with), runs `$GB_STEPS`, steps between `|`. Each wait prints the chat and
  every change of our stance, fatigue (ours and the last `OP_Stamina`'s), HP, hiding, horse, held
  hand, auto attack and old spell effects; at the end it sits and camps. The steps:
  - `$GB_BOT` (`USER:PASS:NAME[:CLASS [RACE]]`) brings a bot in first, with `$GB_MAPS` as the server's Maps folder. `inzone NAME` waits for a player to be here, `me` prints
    who we are with the cast, gems and buffs and their times left, `gem N` clicks a gem (0 to 7), `until TEXT` waits for a chat line, and `say /bot
    switch NAME` switches
  - `press WINDOW CONTROL` clicks a window's control, `tab WINDOW TABBOX N` a tab, `pick WINDOW LIST TEXT` the row starting so,
    `mouse X Y` a point of the screen; `fill WINDOW BOX TEXT` types into a box, `rows WINDOW CONTROL` prints a list or a text,
    `size WINDOW W H` sizes the window, `heading WINDOW LIST N` clicks a column's heading
  - `raid`: what the raid module has, and the raid window's rows
  - `say TEXT`: the chat line (`quick TEXT` goes on after 50 ms) (a slash command, or a GM's `#level 30`, `#set skill_all_max`,
    `#summonitem 8009`, `#summon`, `#zone qeynos2`); `wait MS`; `state`; `snap NAME`
  - `skill N` (`UseSkill`), `attack`, `casts` (a gem's, an ability's and an item's cast tried:
    whether `CastSpell` lets each go)
  - `item SLOT` (the right button on it), `move FROM TO` (`Inventory::Move`), `items`, `range` (the
    Range button)
  - `target npc|self|merchant|banker|PREFIX` (the nearest, not a corpse, the zone told too), `goto D
    [n|s|e|w]` (that far from the target, facing it), `chase MS` (kept beside the target), `fwd MS`
    (W held), `lclick` (the left button on the target: what's in hand is offered), `rclick` (the right button on it), `close` (Escape), `group` (the members and
    their gauges), `zoneto ID` (`MoveToZone`)
  - `shore R` (the nearest spot within R a cast lands in water from), `hook` (FishingHook 16..32
    ahead)
  - `drop [MODEL]` (the cursor's item where we stand, or a model in our view alone) and `pickup` (the
    nearest within 20), printing what's on the ground and how much of it is solid
  - `where` (us, our horse and saddle, the boats and who they carry), `ship [NAME]` (onto the nearest
    ship), `aboard MS` (us against the boat under us, each half second)
  - `doors` (the zone's door models and its teleport table), `door TYPE PARAM [NAME]` (one under our
    feet, ours alone, and what touching it asks)

#### Replaying a packet log

`--replay FILE` plays a recorded zone session back with no server. With no MODE it snapshots the
zone once it's in, then every 3 seconds for SECONDS (default 10), then:

- drags, opens, minimizes, resizes and closes windows (the layout goes to OUTDIR/character-ini), types into the
  chat window (a say, commands, /target) and prints what it holds;
- stands near the target to snapshot the names over heads (from two distances and in first person)
  and prints what a player's name says at each `/shownames` level;
- opens a bag (a made-up backpack when the character has none) and moves an item in and out, stands
  by a banker, right clicks it and moves an item and coins into the bank, and gives an NPC coins and
  then an item through the give window (the replay answers as the zone does for an NPC), Give once
  and Cancel once;
- turns auto attack on and off with Q, /attack and /sit, printing whether it's on, the last chat
  line and how many frames draw the player window's lasso, and snapshots it on
  (`q1-auto-attack-lasso`);
- on the Actions window's combat page right clicks the first skill button, prints what
  SkillsSelectWindow lists, puts Kick on it (`s1-combat-skill-button`), targets the nearest NPC,
  stands in front of it and uses Kick twice and by `/doability 7`, then types `/filter` and
  `/serverfilter` lines.

A MODE after SECONDS does something else instead. `options`, `settings`, `mouse`, `alarm` and `keys`
read and write `OUTDIR/Gnomebrew.ini`.

- **Settings and keys:**
  - **`options`**: the Options window's Keyboard page, and keys through the keymap.
  - **`settings`**: reads `OUTDIR/Gnomebrew.ini` first, such as its `[Filters]`.
  - **`mouse`**: works the options' Mouse page, printing what it shows and keeps, and how far a move
    with the right button held turns and pitches us.
  - **`keys`**: runs the keymap's commands that only show in the view, the chat line or a file: Take
    a screenshot (its BMPs in OUTDIR); Toggle mouse look; Center view in each view; Use centerscreen
    on the first few spawns; `/debug` and F11; the netstat from made-up stats; the clip plane keys;
    the chat line's caret keys, the chat's page keys and Toggle help window on Ctrl+H; `/hitsmode`'s
    usage and what it keeps; `/shownpcnames`, with snapshots of an NPC's name.
  - **`videomodes`**: the Video Modes window with a made-up adapter, Accept, the host's switch
    (`TakeVideoModeRequest`, `VideoModeChanged`), No to the question and the old mode back; then
    Accept and Yes, and the window toggled by its command.
  - **`skin`**: opens the Load UI Skin window, picks a row and presses Load, then /loadskin's each
    skin in `uifiles` with Use INI and one that isn't there, printing the skin, the UI ini's `UISkin`
    and the windows' missing children each time, and moves the player window to show Use INI keeping
    it (`Default 1`) or not (`Default 0`).
  - **`reload`**: loads the zone twice without leaving the world, as a zone line does (the second
    time `InitWorld`'s global models are already there).
- **Windows and chat:**
  - **`help`**: opens the help window as we enter, prints its page, history and links, scrolls to
    the fourth link, hovers and clicks it, then presses Back and Contents, holds the box's down arrow
    and lets it go, and tries Shift+Page Down with the box and then the window itself having the
    keys.
  - **`alarm`**: prints the alarm window as we enter, types into its boxes, presses OK and /played,
    then arms a 0 minute alarm with Never show again checked, prints its dialog and presses OK, and
    prints `ShowAlarmWindow` as saved.
  - **`chatwindows`**: opens the main chat window's menu, makes a new window, filters tells there and
    injects one, sends Worn Off there, sets its channel to Group, locks it (Always Chat Here),
    renames it through the text entry, opens its input with Enter, injects our melee hits and misses
    on the nearest NPC and its on us before and after setting four of the Hit Modes (printing each
    line), prints `[ChatManager]` as saved, closes it and makes another, printing the windows (title,
    channel, language, lines) at each step.
  - **`multiline`**: makes the book's Page0 editable and prints its lines, selection and scroll after
    Shift+Home, Shift+Left, Shift+End, clicks on a row and right of one, a drag across rows and typing
    past the bottom.
  - **`friends`**: /friends and /ignore typed, the lists kept in the character's ini; a tell, an emote
    and a /random from someone ignored left out (and heard again once they're not); /who all friend;
    the friends window: its lists, a name typed into the ignore page's box and Enter, a row selected
    and Delete, the Who and Contact buttons.
  - **`inspect`**: injects someone's `OP_InspectRequest` (twice inside a second) and ours,
    `OP_InspectAnswer`s for a far spawn, a near one (put by us) and ourselves, clicks a slot and
    Done, types our text and presses Enter and Done, then `/note` alone and twice with text, printing
    the window, our text and the notes box at each step (it writes `notes.txt` in EQDIR).
  - **`itemdisplay`**: puts an item in a loot, trade, merchant and world container slot and a bag with
    an item in it in a general slot, Alt+clicks each slot (the bag shut and open) and prints the item
    display's title and text, then tries Shift+Page Up and Down before a press, after one on the
    description and after one on its title bar. Between them it shows and snapshots the enhanced text of
    made-up items (a sword with a proc, one past our level, a scroll, a worn haste with a focus, an
    instrument) and prints four spells' as the book and as the buff window show them.
  - **`questjournal [ADDRESS ...]`**: as in a SINGLE PLAYER game, shows an item somebody wants, clicks its QUEST
    ITEM, then links, Back, Hide spoilers, a search and Contents in the quest journal, puts the item in a bag while
    its page is up, and prints and snapshots each ADDRESS (`"steps 5532"`, `"zone qeynos"`: `frontend/quest_journal.h`
    lists them). `questjournal-off` leaves SINGLE PLAYER out: no label, no window.
  - **`tracking`**: opens the tracking window, tries /tracksort as a non-ranger, then as a ranger runs
    each sort, filter and /trackplayers choice and a filter button (printing the rows and their
    colors), tracks the first row for 6 s and presses Done.
  - **`pet`**: opens the pet window and prints its gauge and buttons as they change, types `/pet`
    lines, clicks Guard and Sit, holds Follow onto hot button 1 and presses it there, printing what
    goes to the zone.
  - **`gems`**: opens the gems game with /gems, presses Start and waits out the banner, moves the
    falling gem with Right, Right and Left (checking we don't turn), holds Back, makes three lines by
    hand (three of a good gem, four of one, three of a bad one on a diagonal), clicks the field to
    pause (Forward moving us then) and again, presses Start twice, fills the top for a game over into
    the high scores, prints the field and `chs.dat`, then Escape, Done and /gems twice.
  - **`timeleft`**: hands over a session of 90 s as eqmain's +0x9b4 and prints the time left window's
    text and color as it counts down (with a snapshot), then one of 3700 s and one run past its end.
- **Commands and packets:**
  - **`slash`**: types slash commands and prints what they say and send: `/discipline` as each class
    with nothing, a word it has and one it hasn't, under the level and without the expansions,
    `/surname`'s refusals, its question answered No and Yes and the zone's two answers, and
    `/safelock`'s lock tried with the forward and inventory keys, Escape and commands, unlocked, and
    locked again with the right button down, `/hotbutton`'s socials, `/mousespeed`,
    `/dynamiclights` with a torch's light taken in hand and put away, `/showspelleffects` with old
    effects landing on us, `/viewport` with snapshots, and `/showgrass`.
  - **`packets`**: sends any recording's zone the packets that change our state and prints what they
    did: `OP_LevelUpdate` up, the same and down, `OP_DeleteCharge` on a stack of five put in a free
    slot (one, three, its last, the empty slot), `OP_Reward`'s coins from an NPC and from nobody,
    `OP_ResetSkill` on a skill just used (0 seconds, then past its reuse), `OP_Disarm`'s two answers,
    and `OP_FreezeClientControl` (another's name, ours, the forward key held),
    `OP_UnfreezeClientControl` and `OP_ReturnClientControl`.
  - **`gm`**: injects what the zone answers or does to a GM, types /zone (each answer) and
    /becomenpc, and is kicked last.
  - **`pvp`**: puts another player beside us and prints what the PvP rules say by ruleset: swings,
    spells landing, a cast, a bandage and steals at them (20 s or so), our resists under Malaisement,
    the Book of Discord's question, and the arena flag over `arena.s3d`'s regions.
  - **`spells`**: lands spells on us (`OP_Action` 231) and prints our place, bind, blindness, what we
    steer and the view actor after each: Bind Affinity ours and an NPC's, a Shadow Step, Blinding
    Smog, a fear and a charm, an Eye of Zomm with an "Eye_of_<name>00" spawn put in (before and after
    the 6 s tick, then its despawn) and Succor, then the senses with and without an NPC of their body
    types, Identify and the cursor item's branches (38, 62; a sword and a book), sense traps, a
    corpse target's preserve and Resuscitate, Feign Death and Treeform with no palm tree near.
  - **`death`** and **`rez`**: print, for SECONDS, the chat, the camera view, our stance, HP, mana,
    buff slot 0 and place as they change and answer each question in the confirmation dialog Yes;
    `rez` goes on to packets of its own (a sacrifice asked and declined, a translocation asked twice,
    our HP to -5 and back, `OP_GMKill`, an NPC's death) and types /hidecorpses and /corpse, counting
    the corpses drawn.
- **The world and moving:**
  - **`cameras`**: snapshots the loading screen as it starts and part way (printing the bar's
    percent, its line and when), then each of F9's views in turn, user camera 1 after Raise camera
    and Tether-slide right held a second, and the lost connection's screen, printing whether the quit
    followed.
  - **`facepick`**: `/facepick` with the Luclin models, refused and then each button, Cancel, Accept
    and Escape.
  - **`mounts`**: prints each horse (its speeds, Rider, whether it's drawn), who rides what and the
    chat for SECONDS, and each second where another's rider and horse are and what they play, with
    the old models; **`mountsluclin`** with the human Luclin models and **`mountshorse`** with them
    and the horse models. On a horse of ours it snapshots it, rides forward 5 s and lets go (printing
    the speed each half second), looks in first person and dismounts.
  - **`boats`**: prints, every 2 s for SECONDS, the boat under us, where we and the boats within 300
    are, the profile's boat and our model (an illusion's). Off a boat, it first puts us on the
    nearest ship as zoning in with its name does; a ship is then sailed and turned by an injected
    update, printing us (and our horse, with `$GB_LUCLIN` set) against it, and on a race 141 boat it
    takes the helm, holds forward 3 s and turns left 2 s, printing the boat and us each half second.
  - **`vehicle`**: gives us a boat that isn't in the zone and finds it (`IFoundMyVehicle`: the loading
    screen held, no position updates), then injects 0x40a2 for another boat and for ours, printing
    what's sent.
  - **`switches`**: lists the zone's door models and types, then puts a pressure plate (a copy of the
    first door's model) under our feet and shows its `OP_ClickDoor`s.
  - **`breath`**: makes the zone no-air for 12 s, then nearly out of air for 4 s, printing the breath
    window, gauge, air and HP each step (the drowning's `OP_EnvDamage` and its line).
  - **`ladder`**: takes the zone's first ladder, tries GetOnActor from afar and 30 off, then from
    beside its top, printing where we are and whether we're climbing for 1.5 s.
  - **`fall`**: puts us 50 under the zone's underworld (back at the safe point with eqstr 1279 and
    `OP_SafePoint`), then sets a Sentinel (spell 299) down on us and walks forward 5 s, printing where
    we are and the chat.

### scene_preview

```
build/scene_preview EQDIR OUT.png --char RACE GENDER CLASS [--face F] [--equip M,M,...] [--velious 0|1] [--camera H] [--frames N] [--size WxH]
                    [--luclin all|RACE:GENDER,...] [--old-skeletons 0|1] [--hair STYLE COLOR] [--beard STYLE COLOR] [--eyes COLOR]
                    [--explore] [--idle MS] [--close-up CYCLING HAIR] [--sound OUT.wav] [--name TEXT]
build/scene_preview EQDIR OUT.png [--zone NAME] [--at X Y Z] [--heading H] [--pitch P] [--frames N] [--size WxH]
build/scene_preview EQDIR OUT.png --player RACE GENDER --zone NAME --at X Y Z [--heading H] [--face F] [--equip M,M,...]
                    [--orbit H] [--pitch P] [--first-person] [--view 0..4] [--zoom N] [--walk MS [--turn -1|1]] [--npc ...]
                    [--time HOUR MINUTE] [--time-type T] [--fog START END RRGGBB] [--sky N] [--frames N] [--size WxH]
                    [--debug-draw wireframe,nofog,walls,floor,noculling,noclip] [--door NAME TYPE X Y Z HEADING INCLINE SIZE PARAM]
                    [--door-open MS] [--click X Y] [--click-map] [--pick-count] [--jump MS] [--release MS] [--sit MS] [--stand] [--sound OUT.wav] [--weather rain|snow MS]
                    [--vision none|infra|ultra] [--spell-effect STAGE EFFECT CASTER TARGET MS [CAST_MS ANIM]]
                    [--missile SOURCE TARGET KIND OBJECT MODEL MS] [--blood TARGET MS] [--grass 0|1] [--details 0|1]
```

`scene_preview` renders the 3D view to a PNG, in one of three modes. `--frames N` times N renders.

- **`--char`: character select's scene** for any race, gender, class, face and armor.
  - `--luclin all` (or `RACE:GENDER,...`) draws those races with their Luclin models, as
    `UseLuclin*` would; `--old-skeletons 0` draws global6's skeleton; `--hair STYLE COLOR`,
    `--beard STYLE COLOR` and `--eyes COLOR` dress the character (or the `--npc` before them, in the
    zone).
  - `--explore` goes into explore mode and plays a script, printing each animation the character
    takes up: turning on the spot each way, a standing jump, a walk and a run, or for a rogue (class
    9) facing load2's door, walking up to it and clicking it (the image is then the door, open;
    `door-before.png` as it's clicked). `--sound OUT.wav` mixes and prints what it sounds like.
  - `--idle MS` stands MS in the room, then MS exploring, standing still, with three others (a
    warrior, a cleric and a rogue of the same look), printing every animation each takes up
    (`ProcessAnimation`'s fidgets, `DoClassRandomAnimation`'s picks); with `--sound`, their swings.
  - `--close-up CYCLING HAIR` draws character creation's face picker camera, on that feature (1 the
    face, 2 the hair, ...) with or without hair, `--spawn-ms` letting the hair's camera go round
    first (at character select `--spawn-ms` also runs its particle switches that long).
  - `--name "NAME|SECOND LINE"` puts that name sprite over the character's head (a white bar of a
    name's size when no Arial or Liberation Sans is found).
- **A free camera** anywhere in a zone (server coordinates, heading 0..512).
- **`--player`: the in-zone view** with a character standing at a server position. `--fog` and
  `--sky` stand in for the zone's `OP_NewZone`, and `--view` picks F9's view (the chase camera
  without it).
  - **Moving:** `--walk MS` runs forward first (and `--turn`; with `--stand` it only turns, printing
    each animation); `--jump MS` jumps that far into the walk, `--release MS` lets go of the keys and
    `--sit MS` sits down (stance 110) that far in.
  - **Spawns:** `--npc RACE GENDER SIZE X Y Z HEADING` stands spawns around, each followed by any of
    `--npc-look TEXTURE HELM`, `--npc-equip M,M,...` (the nine equipment slots as the server sends
    them), `--npc-move SPEED TURN`, `--npc-stance S`, `--npc-light L` and `--npc-fly F`.
    `--spawn-ms MS` runs them that long first and prints what they do.
  - **Doors:** `--door` puts a door there as `OP_SpawnDoor` would (copy a row of the server's `doors`
    table); `--door-open MS` opens them all and runs that long before any `--walk`.
  - **The world:** `--time HOUR MINUTE` sets the time of day; `--weather rain|snow MS` starts it
    raining or snowing and runs that long first, printing the weather's fog and particles each second
    (`--debug-draw noweather` draws none of it); `--vision` the race's vision; `--grass 0` and
    `--details 0` leave out the grass and the detail textures.
  - **Effects:** `--spell-effect` plays a `SpellsNew.eff` stage on the caster and target spawns.
    `--missile` lets an `OP_Projectile` go from one `--npc` at another as the server fills it for a
    bolt (`28 0 IT68` is its own; `9 SPELL MODEL` a spell's) and prints where it is every 96 ms.
  - **Checks:** `--debug-draw` turns on the debug menu's render toggles (`noculling` too).
    `--click X Y` reports what a left click there would do, `--click-map` prints
    that for a grid over the whole view (a door's id in base 36, `!` too far), and `--pick-count` how many of every 6th
    pixel pick each spawn (`ZoneView::PickSpawn`). `--sound OUT.wav` mixes what the doors, we and the
    spawns sound like as it runs (no zone music or ambience), printing each wave played.

### sound_preview

```
build/sound_preview EQDIR OUT.wav [--zone NAME] [--at X Y Z] [--heading H] [--walk X Y Z] [--seconds S]
                    [--music opening|charselect|combat|death|ID]... [--night] [--environment 1|2|3]
                    [--soundfont FILE] [--music-volume V] [--sound-volume V]
                    [--rain N | --snow N] [--weather-off S] [--covered]
                    [--realism N] [--room N] [--sound-at SLOT SECONDS DX DY]
build/sound_preview EQDIR --emitters ZONE
build/sound_preview EQDIR --xmi FILE INDEX OUT.mid
```

`sound_preview` runs the client's sound without a window or a sound card and writes the mix to a
WAV: standing at a server position in a zone (or walking from there to `--walk`'s over the time),
with the music selections given turned on, the XMI music through a SoundFont (default
`synthus2.sf2`). Each second it prints the music track and the voices playing, and at the end each
second's loudness.

- **What the emitters see:** `--night`, and `--environment` (1 outside, 2 a high ceiling, 3 a low
  one).
- **Weather:** `--rain N` or `--snow N` is an `OP_Weather` at the start (an outdoor zone),
  `--weather-off S` stops it at S seconds, and `--covered` puts a roof over us (no rain or wind
  loop); each second then prints the weather's state and what it sounds.
- **Reverb and one sound:** `--realism N` is the Sound Realism slider (0..20), `--room N` a special
  environment's room type, and `--sound-at SLOT SECONDS DX DY` plays wave SLOT at that time, that far
  from us.
- **`--emitters`** prints a zone's `.emt`, and **`--xmi`** writes one of an `.xmi`'s sequences out as
  a standard MIDI file.

## Thanks

Thank you to the following projects & their contributors
- [EQMacEmu](https://github.com/EQMacEmu)
- [Zeal](https://github.com/CoastalRedwood/Zeal)
- [TakpUnderthehood](https://github.com/adonislive/TAKP-Client-Underthehood)
- [eqgame_dll_takp](https://github.com/EQMacEmu/eqgame_dll_takp) (the client fixes TAKP's eqgame.dll makes)
- [eqw_takp](https://github.com/CoastalRedwood/eqw_takp) (eqgame's input globals and focus handling)
- [rdp](https://github.com/solar984/rdp) (rdplib, the RDP library vendored in `third_party/rdplib`)

## License

Gnomebrew is free software: you can redistribute it and/or modify it under the terms of the GNU
General Public License as published by the Free Software Foundation, either version 3 of the
License, or (at your option) any later version (`LICENSE`). It comes with no warranty.

The vendored libraries keep their own licenses: FreeType (the FreeType License, `third_party/freetype/FTL.TXT`;
GPLv3-compatible), TinySoundFont and rdplib (MIT), Detour (zlib), minimp3 (CC0). Release zips carry them in `LICENSES/`.
