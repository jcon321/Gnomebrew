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
audio/      portable sound: the mix (WAV, MP3, positional voices), XMI music and its synths, the client's sound manager
render/     portable 3D: renderer interface, software rasterizer, textures, zone scenes, sky, skeletons, race models,
            particle clouds and the spell particle system
frontend/   the front end: canvas, widgets, screens, SIDL UI engine, character select scene, character creation (portable)
            + win32_main.cpp / win32_strings.cpp / win32_d3d11.cpp / win32_audio.cpp (Windows host, Direct3D 11
            renderer, waveOut and MIDI out); font_text.cpp draws text with FreeType on both
tools/      frontend_preview, scene_preview and sound_preview (Linux), cross-check-windows.sh
third_party/rdplib/  vendored rdplib (MIT, by solar), unmodified
third_party/minimp3/  vendored minimp3.h (CC0, lieff/minimp3 @ea99364), unmodified: the MP3 music
third_party/tinysoundfont/  vendored tsf.h (MIT, schellingb/TinySoundFont @853a0a1), unmodified: the SoundFont synth
third_party/freetype/  vendored FreeType 2.14.2 (FTL), trimmed to the TrueType driver, SFNT and the smooth
            renderer, built with its own config (README.my-client): the text
cmake/      llvm-mingw.cmake (Linux -> Windows cross toolchain)
```

The core and the front-end logic are portable, so both compile and run on Linux too. Only the
window, input, Direct3D and sound output glue is Windows-specific. Text is FreeType on both.

## Building

### Windows (Visual Studio 2022)

Open the folder in Visual Studio (File > Open > Folder) and build `Gnomebrew.exe`, or:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

No dependencies beyond the Windows SDK.

### Linux (console client and preview tool)

```bash
sudo apt install -y build-essential cmake ninja-build
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build      # parser_tests; MYCLIENT_EQDIR=<EQ folder> adds checks on the real files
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

A crash (an unhandled exception on any thread, `std::terminate`, `abort`) writes a minidump to
`crashes\Gnomebrew-<date>-<time>.dmp` next to the exe (`frontend/win32_crash.*`, dbghelp's
`MiniDumpWriteDump`), says so in `Gnomebrew.log` and a message box, and ends the process. Open
it in Visual Studio or WinDbg with the exe and its `.pdb`.

All settings live in `Gnomebrew.ini` next to `Gnomebrew.exe`. The EQ folder is only read for
assets; its `eqclient.ini` is never used. The first run writes the file with a comment on every
setting: what each raw value does and its `Default:` (`frontend/settings_file.cpp` has them all).
Later runs add any missing keys the same way, and keep the rest of the file, your own `;` comments
too; a file from before keeps its old comments. Every setting is listed except the optional
`[TextColors]` and `[KeyMaps]`. The start screen's OPTIONS sets most of them, in the file's order
within each section (ours, see Custom changes). Without the comments, it looks like this:

```ini
[Paths]
EQDir=C:\TAKP

[Login]
Server=192.168.0.18:6000
User=

[Display]
Width=1920
Height=1080
Renderer=d3d11
VSync=1

[Sound]
Sound=1
MusicVolume=10
SoundVolume=10
Music=midi
SoundFont=synthus2.sf2

[Defaults]
UISkin=Default
LastCharSel=0
ShowNamesLevel=4
EnableExtendedNameplateDistance=1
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
LoadOldSkeletons=1
CharSelectAnimWindow=1
CharSelectEmotes=0
AttackOnAssist=0
CombatMusic=1
LootNoDrop=0
FastDrop=0
ShowDynamicLights=TRUE
ShowGrass=TRUE
ShowSpellEffects=1
PCNames=1
NPCNames=1
LevelOfDetail=0
Sky=2
ParticleDensity=3
SpellParticleDensity=1.000000
SpellParticleOpacity=1.000000
SpellParticleNearClipPlane=2.000000
Gamma=3.000000
ClipPlane=20
MouseLook=1
MouseSensitivity=4
InvertMouse=0
LookSpring=0
MousePointerSpeedMod=0
InspectOthers=TRUE
TrackPlayers=TRUE
TrackSortType=NORMAL
TrackFilterType=0
ShowInspectMessage=TRUE
ShowAlarmWindow=true
PlayMusic=TRUE
FastItemDestroy=0
GuildInvites=1
TargetGroupBuff=
PlayerTrade=2
Log=FALSE

[Filters]
DamageShields=0
NpcSpells=0
PcSpells=0
BardSongs=0
ServerFilter=0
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
CriticalSpells=0
CriticalMelee=0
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

- `EQDir` is the EverQuest folder. It needs `eqfeart*.pak` (the front-end art), `eqtext.txt`
  (the front-end strings), `uifiles/default` (the SIDL UI for character select),
  `eqstr_en.txt` (the server message strings), and for the 3D character select scene
  `load2.s3d`, `load2_obj.s3d`, `sky.s3d` and `global_chr.s3d` / `global4_chr.s3d` /
  `global7_chr.s3d`, and in the zone `<zone>.s3d` and `<zone>_obj.s3d`. Only assets are read from it; the client never loads or reads `eqgame.exe`.
  Nothing from the install is copied into this repo. It's required: with `EQDir` empty (or not
  holding `eqfeart1.pak` and `eqtext.txt`) the GUI opens on the setup panel alone (below, Custom
  changes) until a folder is picked; `--eqdir` sets it for the run and the panel can't change it.
- `Server` is the login server CONNECT logs in to (empty by default: CONNECT is off until it's
  set, in the ini or the setup panel). It isn't read from `eqhost.txt`, so you can't hit the live
  TAKP server by accident.
- `[SinglePlayer]`: SINGLE PLAYER's `Folder` (empty: `singleplayer-data` next to the exe; relative
  paths are from the exe's folder too, so the whole game stays in one folder),
  `Release` (the server release last started from SINGLE PLAYER's question, kept until another is
  picked there: Gnomebrew writes it, nobody has to), `BundleFile` / `BundleDir` (a server bundle on
  disk instead of a release, for testing), and the local `Account`, `Password` and `DbPassword` it
  makes the first time.
- `Width` and `Height` are the game resolution, which is the window's size (default 1920x1080);
  the monitor's own size is the whole monitor without a frame. The Video Modes window changes it
  in the game. `FullScreenMode=1` stretches it over the monitor (Alt+Enter toggles it in the game).
- `[EqwOffsets]`' `<width>by<height>X` and `Y` are where the window was at each resolution, as
  TAKP's eqw keeps them; Gnomebrew writes them as the window moves.
- `Renderer` is `d3d11` (the GPU draws the 3D views and presents the window) or `software` (the
  CPU rasterizer, with GDI presenting, capped near 60 fps). If Direct3D 11 or `d3dcompiler_47.dll`
  isn't available, the GUI uses the software renderer and says why in `Gnomebrew.log`.
  `--renderer software` overrides it for one run.
- `VSync=1` waits for the monitor's refresh with Direct3D; `0` runs as fast as it can (to measure).
  Character select is drawn at this size, like eqgame: the SIDL windows at their real pixel size, the
  3D scene filling the rest. A window that doesn't fit the screen's work area is shrunk to fit.
- eqmain's screens (start, login, server select) are 640x480 art. They're
  drawn at their native size in the middle of the window, black around them, not scaled.
- `Sound=0` turns all sound off (the real client's `Sound=FALSE`). `MusicVolume` and `SoundVolume` are
  the options' music and sound levels, 0 to 20 (10 by default, half volume, as the client starts),
  set by the General page's sliders. `SoundRealism` is that page's third slider, the reverb's share
  of the positional sounds (see Reverb under Sound).
- `[Defaults]` `FastItemDestroy`, `GuildInvites` and `PlayerTrade` are the General page's Fast Item
  Destroy (1: Destroy doesn't ask), Receive Guild Invites and Allow trading with (2 everyone, 1 party
  members only, 0 no one), kept as they change (eqgame keeps them in eqOptions1.opt).
  `Music` is where the XMI music (the zones before Luclin) goes: `midi`, Windows' MIDI synth (the
  Microsoft GS Wavetable Synth), which is where the real client's went (Miles' XMIDI driver on the MIDI
  mapper); or `sf2`, our own mix through `SoundFont`, one of the General MIDI banks EverQuest ships
  (`synthus2.sf2`, `synthusr.sf2`; in the EQ folder unless it's a full path). Without a MIDI out, `midi`
  falls back to the SoundFont. The MP3 music and the sounds always play through our mix (waveOut).
- `UISkin` is the skin character select is drawn with, a folder of the EQ folder's `uifiles`
  (eqclient.ini's `[Defaults] UISkin` in the real client, read and written back as it starts). In
  the game each character has its own, the UI ini's `[Main] UISkin`, which /loadskin and the
  options' Load UI Skin set.
- `LastCharSel` is the character select slot to start on. Like the real client's `[Defaults]
  LastCharSel`, it's saved as you select characters (written when the GUI exits).
- `ShowNamesLevel` is `/shownames`: 0 (off: no names over players or corpses), 1 first names,
  2 with surnames, 3 with guilds, 4 everything (AA titles too), and Zeal's 5 (title and first
  name), 6 (title, first and last) and 7 (first name and guild). `/shownames` changes it, and it's
  kept when the GUI exits.
- `EnableExtendedNameplateDistance=1` shows names as far out as the zone is drawn, as TAKP's
  eqgame.dll and Zeal do; `0` keeps eqgame's own 70 units.
- `VeliousTextures=1` dresses the Velious armor (materials 17..23) in its own textures from
  `global17_amr.s3d`..`global23_amr.s3d`, one switch for eqclient.ini's `LoadArmor17`..`LoadArmor23`;
  `0` shows it as the leather, chain or plate it stands in for, as eqgame does without them.
- `UseLuclin<Race>Male` / `UseLuclin<Race>Female` (`1` or `TRUE`) draw that race and sex with its
  Luclin model, `UseLuclinElementals` loads the Luclin elementals, `AllLuclinPcModelsOff` turns every
  Luclin player model but the Vah Shir's off, and `LoadVeliousArmorsWithLuclin=1` (the default) keeps
  the Velious armor files loaded with them: eqclient.ini's keys of the same names (see Luclin player
  models).
- `LoadOldSkeletons=1` (ours) draws skeletons (`SKE`, race 60 and those using it) with the old model
  from `global_chr.s3d`; `0` with the later one `global6_chr.s3d` defines first, as eqgame does.
- `CharSelectAnimWindow=1` shows our own Animations window at character select (not eqgame's):
  every animation the model has, by name, played by double clicking one. `CharSelectEmotes` picks
  what the character plays now and then: `0` eqgame's own picks for its class (combat moves,
  casting, the fidget), `1` half of them a social's instead (`S01`..`S29`, those its model has).
- `AttackOnAssist` is `/assist on|off`, kept as it changes. `CombatMusic` is `/combatmusic on|off`
  (eqclient.ini's `[Defaults] CombatMusic`, on unless set otherwise): whether auto attack plays the
  combat music. Kept as it changes.
- `LootNoDrop` is `/lootnodrop`: whether looting a NO DROP item asks first, `0` always, `1` only
  for what you can't use, `2` never (eqgame's `DAT_00799674`, kept in its `eqOptions2.opt`).
  `FastDrop` is `/fastdrop`: `1` drops an item clicked onto the ground at once, `0` asks first,
  `-1` never drops it (`DAT_0079966c`). Both are kept as they change.
  `ShowDynamicLights` is /dynamiclights (read as `InspectOthers` is, below).
  `ShowGrass` is /showgrass (read the same way).
  `DoProperTinting` is /dopropertinting's (@004fffdd: "on" or "off" writes TRUE or FALSE and says
  "Proper Tinting will be *ON*/*OFF* next time you zone.", nothing typed its two usage lines);
  nothing in eqgame or ours reads it.
  `ShowSpellEffects` is /showspelleffects (1 with no key or a value but 0 and 1).
  `PCNames`, `NPCNames`, `LevelOfDetail` (0 or 1), `Sky` (0 none, 1 single layer, 2 double
  layer), `ParticleDensity` (0 off to 3 high), `SpellParticleDensity` and `SpellParticleOpacity`
  (0 to 1), `SpellParticleNearClipPlane` (2, 4, 6 or 8), `Gamma` (1 to 8) and `ClipPlane` (0 to 20)
  are the options window's Display page (eqgame keeps them in eqOptions1.opt and eqOptions2.opt),
  kept as they change; the reals are written as `%f`. `Log` is /log's start (`T`, `t` or `1` on).
  `MouseLook`, `MouseSensitivity` (1 to 8), `InvertMouse` and `LookSpring` are the options' Mouse page
  (eqgame keeps them in eqOptions1.opt), kept as they change.
  `MousePointerSpeedMod` is /mousespeed's multiplier of the cursor's movement, 0 to 10 (0 and 1 as
  the mouse moves it), kept as it changes.
  `InspectOthers` is `/inspect on|off` (`DAT_007cf28c`): whether the right button on a player
  inspects them. eqgame reads it in `CEverQuest::CEverQuest`: on with no key (and `TRUE` written),
  or for a value starting `T`, `t` or `1`; /inspect writes `TRUE` or `FALSE` as it changes.
  `ShowInspectMessage` (`DAT_007cf208`, read the same way) says "%1 is looking at your
  equipment..." (eqstr 1404) when another player inspects us. `TrackPlayers` (`TRUE`, `FALSE`,
  `GROUP`) and `TrackSortType` (`NORMAL`, `DISTANCE`, `CONSIDER`, `RDISTANCE`, `RCONSIDER`) are
  /trackplayers' and /tracksort's, written as they change; `TrackFilterType` is the ranger's hidden
  NPC colors (1 green, 2 blue, 4 white, 8 yellow, 16 red, 32 light blue), read only (/trackfilter
  doesn't write it). `ShowAlarmWindow` (`true` with no key; shown for a value starting `t`, `T` or
  `1`) puts the alarm window up as we first enter the world; its Never show again box writes
  `false` on OK or Cancel. `PlayMusic` is /music's `TRUE` or `FALSE`, which nothing reads (eqgame's
  doesn't either).
- `[Filters]` are `/filter`'s switches and `/serverfilter`, kept as they change (eqgame keeps them in
  `eqOptions1.opt` and `eqOptions2.opt`): `DamageShields` and `NpcSpells` 0 shown, 1 hidden; `PcSpells`
  0 all, 1 off, 2 the group's; `BardSongs` 0 all, 1 ours, 2 the group's, 3 off; `GuildSay` through
  `AttackerMissesMe` 1 shown, 0 hidden; `CriticalSpells` and `CriticalMelee` 0 all, 1 ours, 2 off;
  `BadWords` 0 the bad word filter on.

- `RecordPackets=1` writes each zone session's packets to `replays\<char>-<time>.eqr` next to the exe.
  `--replay FILE` plays one back: the GUI goes straight into that zone with no server, the recorded
  packets arriving when they did (spawns, chat, doors, weather...). You can run around; what you send
  goes nowhere. When the log runs out you stay in the zone. Camping logs out when its timer runs, and
  zone lines are turned down. The console client and `frontend_preview` play the same files.
- The rest of `[Debug]` is the debug menu's (`/debug`): whether it's open, the stat card's folded
  sections, its RENDER toggles and vision, and its SOUND switches. They're saved as you change
  them in the menu.
- `[TextColors]` is optional: the chat's text colors, keyed as eqgame's (`User_<n>_Red`,
  `User_<n>_Green`, `User_<n>_Blue`, n 1..72; all three, 0..255, or the built-in color). For
  example `User_1_Red=255` with Green and Blue makes says red. The Options window's Colors page
  writes them as you pick colors, and its Reset Default Colors writes every built-in one.
- `[KeyMaps]` isn't written for you either: the keys you bind on the Options window's Keyboard page
  go there as you bind them, in eqclient.ini's format (`KEYMAP_FORWARD=w`,
  `KEYMAP_FORWARD_2=SHIFT+CONTROL+UP`, `NOKEY` for none; see Keymap below), and Reload defaults
  takes them out again. A command with no key there has its default.
- `[Camera]` isn't written until you use it: `User1` and `User2` are the user cameras' places (F9's
  views 3 and 4), saved whenever F9 leaves one (eqgame keeps them in `eqOptions1.opt`). Each is
  `CDisplay_default_camera`'s table entry for it, seven numbers: distance, heading (0..512),
  height, bearing, pitch, lens angle and 1 (the keys move it); 0.001 for the bearing or pitch
  looks at you. Both lens angles must be over 0 and under 500 (`CEverQuest_loadOptions`'s check)
  or the defaults are used.

In the zone, the game's own SIDL windows come up as eqgame's do on a first login (player, target,
group, buffs, spell gems, hotbuttons, chat and the selector, whose buttons run the commands that
open and close the others). You drag them (by the title bar, or anywhere on one that isn't sizable), resize sizable
ones (`Style_Sizable`, such as chat and target) from their border's pieces as eqgame does, the
corners both ways, with eqgame's resize cursors over them, and close and minimize them from their title bars.
The cursor is `CXWndManager::GetCursorToDisplay`'s (@005a0690): the window under the mouse's own
(vtable 0x30: a border that sizes, a list's column separator) or the one moving or sizing a window,
else the default, `A_DefaultCursor`, the first of the six cursor animations `CDisplay::InitNewUI`
loads. eqgame's UI screens (character select and creation too) all show it; eqmain's screens keep
its `cursor.bmp` (`FrontEnd::DrawDefaultCursor`, with `cursor.bmp` if the skin has no default).
Which sides and corners size a window is `CXWnd`'s 0x78, set in code rather than the SIDL: all
(0xff) by default; `CMerchantWnd`, `CLootWnd` and `COptionsWnd` set 0x11, the top and bottom only,
and `CSocialEditWnd` 0x44, the sides (bits: 1 top, 2 top right, 8 bottom right, 0x10 bottom, 0x20
bottom left, 0x40 left and right, 0x80 top left; `CXWndManager::HandleLeftMouseDown`). A border
piece that doesn't size the window moves it. They fade when the
mouse has been off them a while. A window's Alpha and fade only reach its textures and its
color-only background: `CXWnd::DoAllDrawing` scales the UI alpha (`DAT_0062a864`) by them, and only
textured quads (`adjustColorAlphaAndRender`, `CTextureAnimation::DrawTexturedQuadWithAlpha`) and
DoAllDrawing's own background rect read it. Text, list selections and the caret draw as they are,
and `CXWndManager::DrawWindows` draws a window at alpha 0 too, so its text still shows
(`Canvas::SetAlpha`). A window with style 0x800 draws at its own UnfadedAlpha in place of its
parent's alpha; of the child controls only gauges set it (`CGaugeWnd`'s constructor @005c1d40,
mislabeled `KeyBindButton_InitializeKeyBindButton`; the decompile's `CGaugeWnd::CaugeWnd` @005a5be0
is the spell gem's), so a gauge, bar and empty background, never fades. The main chat window is
titled Main Chat (eqstr 6623) and has no close or minimize box (`CChatManager::CChatManager` clears
style bits 0x28), whatever `EQUI_ChatWindow.xml` says. Their layout is kept in eqgame's own format, in
`UI_<character>_<server>.ini` next to the exe (the server part is the login server's address cut
to 7 characters, as eqgame names it).

Right-click a window off its buttons, slots, gems and edit boxes for eqgame's window menu
(`WindowManager`'s menus, `CContextMenuManager`):

- **Its items** (`CreateDefaultMenu`): Background > Texture (eqstr 15006) and Tint Color (15007),
  Alpha > Normal Level (15004) and Faded Level (15005), Lock (6649, checked when locked), Minimize
  (15001) and Close (15000), with `A_DividerMiddle` separators. `WarnDefaultMenu` greys Background
  on a transparent window, Minimize and Close on one without those boxes, and Lock on one whose
  `LockEnable` (CXWnd 0x13) is 0, which only the bag windows' constructor sets
  (`CContainerWnd::CContainerWnd`; `HandleWindowMenuCommands`' 0x10 then does nothing)
  (`EnableMenuItem`: `0xff808080`, else white; `WindowManager::SetLockable`).
  `CXWnd::HandleRButtonDown` opens it; `CSidlScreenWnd`'s init gives a top-level screen the default
  menu.
- **How a menu looks and works** (`CContextMenu`): a `CListWnd` in `WDT_RoundedNoTitle` and the
  system font (2), rows its font's height, columns Check ("*"), the text (its width + 4, 400 at
  most) and SubMenu (">"), from 3 left of the point and kept on the screen (`Activate`). The row
  under the mouse is yellow (`0x150`), and an item with a submenu opens it right of its row, or
  left of the menu at the screen's edge (`HandleContextMenuEvent`'s 0x14). A click on another item
  picks it and closes them all; a press anywhere else closes them.
- **What the items do** (`HandleContextMenuAction`): Texture switches the window's `BGType` between
  1, the template's background texture tiled and tinted by `BGTint` (`DrawClientBackground`), and
  2, the client area filled with the tint (`DoAllDrawing`'s `DrawColoredRect`; not kept in the ini).
  Tint Color opens the color picker with the window's tint. Normal and Faded Level open the
  quantity window from 0 to 100 at the alpha `x 100 / 255`, its answer `(n x 255 + 0x80) / 100` the
  window's `Alpha`, or its `FadeToAlpha` with fading turned on (`HandleContextMenuEvent`'s 0x1d).
  Lock, Minimize and Close do that. The tint multiplies the background texture, so white leaves it
  as it is (`wnd_bg_light_rock.tga` averages 29 of 255, `wnd_bg_dark_rock.tga` 6).
- **The color picker** (`CColorPickerWnd`, `frontend/color_picker.*`): fifteen swatches, each its
  button's `TextColor` in its `A_WhitePixel` decal (the constructor copies a button's 0x68 to its
  decal color 0x11c), the color so far in `CPW_TC15Button`, red, green and blue sliders of 256 ticks
  with three-character boxes (a slider moved writes its box; a box typed into moves its slider, over
  255 written back as 255), and Accept, which reads the boxes and gives the color to the window
  that asked (its BGTint) as the picker goes.

Edit boxes (`CEditWnd`, `frontend/edit_box.*`) keep a selection in the text as it shows (an item
tag counts as its name). `SelectableCharFromPoint` (@005a2660) puts a click before the first
character whose extent from its line's start passes the mouse, at its line's start left of the box,
and at a tag's start inside a tag. A multi-line box (Style_Multiline, style 0x10000; the SIDL sets
nothing else) is wrapped by `CTextureFont::WrapTextToWidth` (@005a4b00): characters go on until
one takes the line past the client width, and the line breaks after its last space (which stays on
it) or before that character; a `\n` ends a line. Its rows go down from the client's top less
`VScrollPos`; a click's row comes from y (below the last: the text's end; above: 0), and right of
the box it's the next line's start. Shift+Home and Shift+End go to the caret's line's start and
end (`SelectableCharFromPoint` at the client's left and right on the caret's row; the end is the
next line's start, a `\n` included). `GetCaretPt` (@005a3a00) shows a caret sitting at a wrapped
line's start at the end of the line before while uk1[1] is set: a click right of the left edge,
Right and End set it, Left and Home clear it. `CalculateScrollRange` (@005a4230) keeps
`VScrollPos` within the lines' height past the box's, and `EnsureCaretVisible` (@005a44a0), after
every key and click, scrolls the caret's row in. Up and Down go to the window (notification 0x15)
and so does Enter (6): the style that types a `\n` (0x40000) isn't set on any box in this eqgame.
`SetEditable(false)` (@005a4560, `CBookWnd`'s pages) leaves a box that only shows its text: no
focus, caret or keys.

Hot buttons work as eqgame's do: hold the left button on any button of the Actions window, on any
of its pages, for 3/4 of a second and a copy of it follows the cursor; click a hot button to put it
there (whatever was there goes onto the cursor instead). Hold a hot button to take it off onto the
cursor. Clicking the world or pressing Escape drops what's on the cursor. Clicking a hot button
does what its button does. Holding a spell gem or the gems' book button, or an inventory slot (worn,
general or the cursor's), puts that on the cursor too: a spell hot button shows the gem and casts
it, a book one opens the book, and an item one shows the slot's item and does what the right
button on it does (`CHotButtonWnd::DoHotButton` @004209bd: types 5 item, 6 action, 7 gem; the
cursor's 8 item, 5 action, 9 gem). An item one on the cursor shows its stack's count as it was
when it went on, (charges - 1) / stack size + 1 (`CInvSlot::HandleLButtonHeld`,
`CHotButtonWnd::WndNotification`; `CCursorAttachment`+0x140), drawn as a held item's. They're
kept in eqgame's format in `<character>_<server>.ini` next to the exe, under `[HotButtons]`
(`Page<p>Button<b>=<type letter><number>`).

Items move as they do in eqgame (`core/inventory.*`, mirroring its `CInvSlot`, `SwapCombine` and
`AutoInventory`): click an item in the inventory window to pick it up, and click a slot to put it
there, taking whatever was in it onto the cursor (or topping up the same stack). Worn slots only
take what can go there and what your class, race and deity can use. A stack shows its count; a
click on one opens the quantity window to say how many to take (Shift takes it all, Ctrl one).
Clicking the character picture with an item on the cursor puts it away: onto the same stack,
into an empty worn slot it fits, then a general slot, then a bag. Each move goes to the zone as
eqgame's `OP_MoveItem`.

- The player window's gauges show HP (with your name), mana (not for classes without any) and
  stamina; the experience and AA gauges (EQTypes 4 and 5) are the zone's `OP_ExpUpdate` and
  `OP_AAExpUpdate` values, each 0..330 of the way through the level or AA point, times 3.03031
  (eqgame reads them from `PCData+0x94` and `+0x1528`; no experience table is needed, and the
  profile's total experience is replaced by `OP_ExpUpdate`'s as we enter the zone); the pet gauge along the bottom of the HP bar, only while you have a pet (our ActorInfo's `PetID`, below under **Pets**). The target
  window shows the target's name, HP bar and percent. What the windows do for themselves each frame
  in eqgame is in `frontend/game_windows.cpp`: the group window's Invite, Disband, Follow and Decline buttons, the
  buff window's buttons in columns from the top right (empty slots draw nothing), and the hot
  buttons. Click someone to target them, or `/target name`; Escape clears the target (and, as in
  eqgame, closes the help, options or inventory window if one's open). Gauges are drawn the way
  `CGaugeWnd::Draw` does it, bars sliding to a new value at a full bar a second. A gauge with
  `DrawLinesFill` (the experience and AA bars) also draws its `LinesFill` piece over the lines in
  `LinesFillTint`, the thin blue line: `calculateGaugeBarWidth` @005c1ff0 makes it the bar's width
  * 0.005 * ((value - 1) % 200), how far into the current fifth of the bar the value is (the fill's
  own width, @005c1f70, is the bar's width * 0.001 * value + 1).
- The chat window keeps the last 400 lines in eqgame's colors (from `[TextColors]` in
  `Gnomebrew.ini`, or the built-in ones), with a scrollbar and the wheel. Enter or `/` opens its
  input line, and the keymap's History up and down (Shift+Up and Shift+Down) bring back the last 40
  lines sent; with the input closed they open the active window's (`ExecuteCmd` 0x4f/0x50:
  `GetActiveChatWindow`, the history step, then `SetFocus` on its edit). Commands are looked up in eqgame's own
  table, in its order, so abbreviations work as they do there (`/g` is /gsay, `/s` is /split).
  So far: /say (or `'`), /channel, /tell (/msg, /send), /reply, /gsay, /guildsay, /shout,
  /auction, /ooc, /emote (`:`, /me), /hail, /target, /assist, /consider, /location, /time,
  /played, /motd, /afk, /anonymous, /shownames, /sit, /stand, /book, /cast, /camp, /clearchat,
  /random, /lootnodrop, /fastdrop, /autosplit, /roleplay, /targetgroupbuff (/tgb), /split, /yell,
  /consent, /duel, /decline, /trader, /bazaar, /loot, /ttell, /charinfo, /movelog, /stopsong, /shield, /quit (/exit), /log, /keys, /dismount,
  /adriver, /sdriver, /attack, /combatmusic, /doability, /rtarget, /inspect, /particledensity,
  /help, /bugreport, /feedback, /petition, /report, /discipline, /surname, /safelock, /hotbutton, /mousespeed, /dynamiclights,
  /showspelleffects, /viewport, /showgrass, /dopropertinting, the
  guild commands (see Guilds under In the zone),
  the raid commands (see Raids), /filter, /serverfilter, the chat server's (/chat or a line
  starting `;`, /join, /leave, /leaveall, /list, /announce, /1 to /10, /autojoin; see Chat server)
  and the socials (/smile, /wave and the other 86).
- **The default channel:** text typed with no command goes where the chat window's default channel
  says (`CEverquest_InterpretCmd`, after `CChatWindow::WndNotification` puts the window's +0x140 in
  `DAT_00798598`): 0 /guildsay, 2 /gsay, 4 /auction, 5 /ooc, 7 a /tell to the name at +0x148 (`"%s
  %s"`), 15 `CRaid_SendRaidChat` (no expansion check, unlike /rsay), 19 /chat to a chat channel,
  anything else /say; a line starting `/` that isn't a command is 12380 in red. It starts as
  `DAT_00798598` (`SetDefaultGameValues`: 8, or eqclient.ini's `DefaultChannel` and
  `DefaultChannelTell`, ours in Gnomebrew.ini's [Defaults]) and `/channel` (@004f799f) changes it: the word matched whole and without case against eqstr
  13070 GuildSay, 13071 gsay, 5111 rsay, 13072 tell (the next word the name), 13074 Auction, 13075
  OOC, 13076 Say, 13077 chat (the next word the channel), or the short forms gu, g, rs, t and auc;
  13079 "Your default channel for typing is now %1." with the matched string (13073 "Tell to %1",
  13078 "Chat to Channel %1"); nothing or anything else prints the usage, 13080..13083. The new UI
  keeps it per chat window (`/channel` sets `GetActiveChatWindow`'s +0x140 and a tell's +0x148);
  the old UI wrote eqclient.ini instead. While a window's Enter interprets its line, `DAT_00798598`,
  the tell name (`DAT_0079859c`) and the language (`DAT_0079859a`) are that window's, then back as
  they were; anything else interpreted (a hot button, a social) goes by the main window's
  (`EQ_Character::DoPassageOfTime` copies them from it). For 19 `WndNotification` copies the name
  of the window's chat channel (+0x144, its number on the chat server's list) into `DAT_0079859c`
  (left as it was when there's no such channel), and `InterpretCmd` sends `"#%s %s"` with it to
  do_chat (see Chat server).
- **Chat windows (`CChatManager`, `frontend/chat_manager.*`, `chat_menus.cpp`):** up to 32, all on
  the ChatWindow SIDL screen. Window 0 is the main one (layout section [MainChat], font 3 from the
  constructor's `SetChatFont(3)`); `CreateChatWindow` (@00410c5a, @00410e84) takes the first free
  slot after it, or a new one (none past 32: eqstr 6648 into the main window in color 13), titles
  it "Chat <n>" (6624, a space, the number) and lays it out from [Chat<n>] (`EnableIniStorage`,
  the number in a CXStr two wide padded with spaces: [Chat 1], [Chat10]; mask 0xfffffeff keeps
  Show out of it: `CChatManager::Activate` shows them all). Its language is the main window's; its
  default channel 8. Closing one (its box or the window menu's Close) runs its `Deactivate`
  (@00413b17): `UpdateChannelReferences` (its kinds back to the main window), the active window
  back to 0, `FreeChatWindow` (the locked window unlocked if it was this one, the slot empty) and
  the window deleted; the main one has no close box. `CChatWindow::OnSetFocus` (@004147d3) makes a
  window the active one (`SetActiveChatChannel`); `GetActiveChatWindow` (@0041114a) is the locked
  one (+0x88, Always Chat Here) if any, else the active one (+0x84). Enter, `/`, the item display's
  icon link, Page up and down, /chatfontsize, /language and /clearchat (@004fdb05,
  `CChatWindow::Clear`) all go to it.
  - **The channel map** (+0x90, 41 windows): `ProcessChatMessage` (@0041115f) puts each printed
    line in the window its kind maps to, dropping it if that window's gone;
    `GetChatWindowIndexFromChannelID` (@00411425) turns a color type into the kind: 0x100/0x133
    say 0, 0x101/0x134 tell 1, 0x102/0x135 group 2, 0x147 raid 3, 0x103/0x136 guild 4,
    0x104/0x137 OOC 5, 0x105/0x138 auction 6, 0x106/0x139 shout 7, 0x107/0x13a emotes 8, 0x109
    your hits 9, 0x108 your spells 10, 0x10e skills 11, chat channels 0x123..0x12c (and
    0x13b..0x144) 12..21, 0x10b 23, 0x10a 24, 0x10c 25, 0x117 26, 0x118 27, 0x115 28, 0x116 29,
    0x12d 30, 0x10f 31, 0x12f 32, 0x130 33, 0x131 34, 0x132 35, 0x120 36, 0x121 37, 0x12e 38,
    0x11c 39, 0x11b 40, anything else 22 (Other). They all start on the main window.
  - **The menu** (`InitContextMenu` @0041179c, filled as it opens by `UpdateContextMenus`
    @00412f9b and `UpdateTellMenus` @00413439; picks in `CChatWindow::WndNotification` @00413be9's
    0x13): Window (6643, the window menu), New Chat Window (6644, id 0x2a), Rename Window (3140,
    0x2c: `CTextEntryWnd::Activate` with 3141, the title selected, 1 to 15 characters; its OK sets
    the title), Always Chat Here (15009, 0x2b, checked when locked here: locks it with 15011 into
    the window, or unlocks with 15010, color 10), Reply to... (3147: `__LastTell`'s names, ids
    500+), Tell a friend... (3148: the friends list, 0x28a + the slot), Tell a raidmember... (3149:
    the raid, 0x226 + the member), each disabled when empty and opening the active window's input
    on `"/tell <name> "` (13974); Filters (6645: Say..Emotes 0x64..0x6c, Chat Channel, Melee 15014..
    15027 and Spells 15028..15033 submenus, Skills 0x6f, Other 0x7a; the id less 100 is the kind,
    checked when it maps here; a pick maps it here with "<item> " + 3135, or back to the main
    window with 3136 when it's here already); Channel (6646: Say 0xc8 8, Tell 0xc9 7 with the tell
    name "a", Group 0xca 2, Raid 0xd9 15, Guild 0xcb 0, OOC 0xcc 5, Auction 0xcd 4, Chat Channel
    0xcf.. 19; the window's checked; "<item>" + 3138); Language (6647: the languages we know, id 300
    + its place in that list, which is what the window keeps, checked; 3133 "Language set to %1";
    the main window's also writes `DefaultLanguage`, ours in Gnomebrew.ini's [Defaults]); Hit Modes
    (15038: Your Hits, Your Misses, You Being Hit, You Being Missed, Others Hits, Others MIsses,
    15014..15019, each with Normal 15034, Abbreviated 15035, and Number Only 15036 for a hit or
    Miss Only 15037 for a miss, ids 400 + 10 * the mode + 0..2; nothing checked; a pick sets the
    chat manager's mode, +0x1d8.., and says "<mode> <value>" in 0x111). The two Chat Channel
    submenus list the chat server's channels we're on, by name: Filters' 0x70 + n (checked when
    kind 12 + n maps here), Channel's 0xcf + n (checked when the window types to chat channel n);
    both are disabled without a chat server connection or with no channels
    (`EQ_Overlay::IsActive` @0049cdab is mislabeled: it's the channel count).
  - **[ChatManager]** in the UI ini (`CChatManager::Deactivate` @00410871 writes it; the
    constructor reads it, a value starting `*` meaning none): NumWindows (the slots past the main
    one), LockedActiveWindow, ChatWindow<n>_Language (`@42` for a freed slot, which the
    constructor makes and frees again so the rest keep their numbers), _DefaultChannel,
    _ChatChannel, _TellTarget for n from 1; _FontStyle and _Name for every window;
    ChannelMap0..40 (a window's number); HitMode0..7 (0..2). A missing key takes the main
    window's value. We write it whenever the layout's saved.
  The rest say they aren't supported yet. `CEverquest_InterpretCmd` stops at the first command a
  word starts: for anyone but a GM (`IsGameMaster`) a GM's command there is "That is not a valid
  command." (12380), though a later one starts the same ("/hide" is /hideme's, not /hidecorpses').
- `/consider` sends `OP_Consider` (`OP_ConsiderCorpse` on a corpse) and prints the answer as
  `PrintConsiderAssessment` does: the faction, the assessment by our level in the con color, and
  the PvP and deity-team rules. `EQPlayer::NotOnSameDeity(this, other, flag)` (@005097d2) is 0
  when `this` has no team (`EQPlayer_WhatDeityAlliance`), when `other` is a GM (EQPlayer+0x109,
  `IsGameMaster`: `CEverQuest::Who`'s GM filter reads the same byte, @0052fd05) and `flag` is 0,
  or when their teams match; /consider calls it with the target as `this` and us as `other`, so
  our GM flag lets anyone off, and /invite, the guild and raid invites with us as `this`.
  `/time` is `CEverQuest_WhatTimeIsIt`: Norrath's date carried on
  from `OP_TimeOfDay` (nothing in the Plane of Time or on Luclin), then Earth's. `/afk` and
  `/anonymous` are SpawnAppearance 24 and 21. While we're AFK, `msg_new_text` answers a tell
  (channel 7 or 14) with a tell back: "AFK Message: " (eqstr 1418) and /afk's message, or eqstr
  1419 without one, but not a tell starting with eqstr 1417 ("Sorry, I am A.F.K.") or 1418, so two
  AFK players don't answer each other for ever. It isn't echoed in our chat. The answer goes in
  `CEverQuest_GetCurrentLanguage`'s language with our skill in it whole (a GM's 100), where
  `SendNewText`'s lines take Drunkness / 4 off it (`ZoneSession::SendChannel`'s `drunk`).
  `/assist` sends
  `OP_Assist`, and the zone's answer becomes the target.
- `/random` (@004f62aa) takes `high` or `low high` either way round, each under 7 characters, not
  below 0 (eqstr 13061) nor over 32000 (13062), and sends `OP_RandomReq {u32 low, u32 high}`. The
  zone rolls (0 to 100 for nothing typed) and sends everyone near `OP_RandomReply {low, high,
  result, name[64]}`, printed as eqstr 1086 and 1087 in color `0x11f` (eqgame leaves out the rolls
  of anyone it ignores).
- `/lootnodrop` (@004f5c8b) matches `never`, `sometimes`, `always` by their first four letters (or
  2, 1, 0) and says "New Setting:"; with nothing typed it prints its usage and the current setting.
  `/fastdrop` (@004f9222) takes `on`, `off` or `never` as whole words, case aside.
- **Socials** (`CEverQuest_send_social` @00532ddd): 88 of them, numbered in its switch from /smile
  (0) to /flex (87); /gesture, /flipoff, /bird and /finger are /rude's handler. `/smile [name]
  [text]`: the first word picks who it's at (`EQPlayer_get_player_partial_name`; nothing, or eqstr
  12295, the target), not ourselves, and not past 60 across the ground ("I don't see anyone by that
  name around here...", 12296 or 12321). Each social has an eqstr pair for what's sent (12500 on:
  with no target, then with one) and another 200 on for our own echo, with its own arguments: our
  name (sent as "", since the zone puts our name in front), the target's name, and our or the
  target's he/him/his (12209..12211, 12297..12301 by gender; "You", "you", "your" in the echo).
  Anything typed after the name replaces the text: sent as `" text."`, echoed as "You emote 'text'".
  A full stop goes after a final letter or digit, the text goes out as `OP_Emote` (its first u16
  0xffff, where `/emote` sends 0; the zone ignores it), and the echo is
  printed in the emote color (`0x107`). A social with an animation (`PlayAnimationTrack` id, e.g.
  77 for /smile) plays it on us and sends `OP_Animation {u16 us, pad, i32 id, float 1}`, but only
  standing still. A social with only a lone text (/fidget) does nothing with a target; /nudge has
  only a targeted one. The table (`Socials` in `frontend/chat_commands.cpp`) was read out of the
  exe's two switches: the sent one Ghidra recovers; the echo's jump table (0x535d63) it doesn't.
  `DoPercentConvert` runs on the built text after the full stop, before it's sent; the name
  typed after the social is looked up first, so `/smile %t` finds no one.
- **Silenced** (`DAT_007985f1`, `ZoneSession::Silenced`): a GM's MSG_SILENCE_SET (0x4079, a name) that
  names us, until MSG_SILENCE_CLEAR (0x40c7) or the game's entered again (`SetDefaultGameValues`).
  `send_social`, `CEverQuest::Emote`, `send_chat`, `send_shout`, `send_ooc`, `send_auction`,
  `send_gsay`, `GuildSay`, `CRaid_SendRaidChat` and `send_tell` do nothing, with nothing said.
  `do_say` (@004f8172) to an NPC in sight goes to `SendNewText` itself, so that's still heard.
  EQMacEmu never sends either.
- **Harmless** (`DAT_007985f0`, `ZoneSession::Harmless`): MSG_HARMLESS_SET and MSG_HARMLESS_CLEAR (0x4078,
  0x40c9) naming us, the same way: `DoAttack` does nothing meanwhile, with nothing said. EQMacEmu never
  sends either.
- **/say and /hail** (`do_say` @004f8172, `do_hail` @004f7ddd) look for the target with `CastRay`, from
  us to it, each end 1 higher for races 8, 11 and 12 (`FrontEnd::SeesTarget`). An NPC (`Type` 1) in
  sight is named in `/say`'s `OP_ChannelMessage`, and the line isn't echoed while SPA 0x4b (Voice
  Graft) has a total. With our own pet targeted and a Voice Graft buff, `SendNewText` (@00538a4f)
  gives the pet's name as the sender (EQMacEmu goes by the buff, not the name). Anyone else's `/say`, and every `/hail`, goes through `send_chat`, which names
  nobody: the zone goes by our target. `/hail` is "Hail, %1" (13085) for a target in sight, ours
  included, NPC or not, else "Hail" (13084). Checked live: an NPC at 8, 60 and 150, and ourselves.
- **Names** (`core/spawn_names.*`): `trimName` (@00537d39) drops a name's digits and '#' and makes '_' a
  space; `stripName` (@00537e4b) does the same up to an apostrophe, and drops '+' and '-' too. Both end
  in `ConvertNameToLocal` (@00537b23), which puts "`s familer", "`s Mount", "`s warder", " pet's
  corpse", "'s corpse", " pet" and "Eye of " through eqstr 1220 to 1225, the same words in English but
  for 1221's "`s familiar".
- **DoPercentConvert** (@00538110, `FrontEnd::PercentConvert`): a `%` at a line's first or second
  character, or after a space or an apostrophe, followed by t, m, s, o, p or r (either case) is
  replaced: `%t` the target's `stripName` (@00537e4b: up to an apostrophe, no digits or '#',
  underscores as spaces) or `Target`; `%m` the first spawn whose `PetOwnerSpawnId` is ours
  (temporary or not) or `Pet`; `%s`, `%o`, `%p` the target's he/she/it, him/her/it, his/her/its by
  gender (literals, not eqstr; no target: it, it, its); `%r` a player target's race
  (`CEverQuest_GetRaceDesc2`), `Corpse` for a player's corpse (Type 2), `NPC` for an NPC or its
  corpse, nothing with no target. After eleven, a qualifying `%` becomes `@`. The position test
  measures from where the last `%x` ended in the old text, not the new. `print_chat_dsp_chat` runs
  it on every line it prints (anyone's chat included), and `SendNewText` (say, tell, group, shout,
  auction, OOC, guild, raid), `CEverQuest::Emote` and `send_social` on what they send.
- The Actions window's tabs (Main, Abilities, Combat, Socials) switch pages, drawn as `CTabWnd`
  draws them (`DrawTab` @00593f80: the label centered across the tab inside its border, at the top
  of it, not centered down it: `DrawWrappedText`'s flags 0x15 lack eqgfx's 0x20, so a tall
  letter's tail is cut off by the tab's bottom), and its Camp, Run and Walk buttons work; Run or Walk, Sit or Stand and Invite or
  Follow show as eqgame picks them. The socials page and the hot button window page through ten
  sets with their arrows, round from the last to the first.
- Socials work as eqgame's do: the first page starts with its twelve (Afk, Anon, ... Wave), a
  right click on a social (on the Actions window or a hot button) opens the Edit Social window
  (a name, its color and five lines), and clicking one does its lines a step apart, with
  `/pause N[, command]` waiting about N tenths of a second. They're kept in `[Socials]` in
  `<char>_<server>.ini`, eqgame's format.
- Names over heads are eqgame's name sprites (`CDisplay::SetNameSpriteState`): a player's first
  name and surname, LFG, AFK and LD, and `<guild>` on a second line (the world's guild list, asked
  for as you enter the world, and the zone's changes to it); an NPC's or corpse's name alone. Their colors are eqgame's: blue
  players, teal NPCs and corpses, green GMs, red PvP, purple roleplayers. They're a world unit tall
  (smaller further off, the size they'd be at 20 units when closer; a 20 pixel bold Arial stretched, as
  eqgfx draws them), shown as far out as the zone is drawn (eqgame's own cutoff is 70 units; see
  `EnableExtendedNameplateDistance`). A name hangs on the actor's head point
  (`CDisplay_UpdateDAGPointers`' `DagHeadPoint`: `<tag>HEAD_POINT_DAG`, else `<tag>HE_DAG`; a Luclin
  model's `<tag>HEHEAD_DAG`; none, no name, as for horses), posed with the animation each frame:
  `renderSceneHierarchy` lifts it up the screen by 0.55 of the actor's scale (1.1 on a DAG whose sixth
  letter is H, 1.2 an ogre's) and `renderNameTag` by 1 more, and the first line is centered there
  (closer than 20 units, its bottom stays where the full-size line's would be). eqgfx queues the
  text (`t3dDeferCachedNameTagTextW`) and `t3dProcessRenderQueue` draws it with `D3DRS_ZENABLE` on
  and z writes off, at the head point's depth, so walls, trees and models in front cover it pixel by
  pixel. Ours (`ZoneView::DrawNameSprites`) draws each line as a camera-facing quad of its text's
  coverage (`TextRenderer::Coverage`) in the 3D pass the same way: translucent, depth tested, not
  written. `SetNameSpriteState` hides a few NPCs' and corpses' names (not players'): a skeleton
  (race 60) with no owner lying dead (16, D05), and it, a gargoyle (29), a mimic (52) or race 280
  in their 33 or 38 (P02, P07), the poses they lie about in as scenery; race 244's always.
  `UpdatePlayerVisibility` runs it for every spawn each frame (`RealRender_World`), so it goes by
  the animation playing now (`ZoneView::SpawnAnimation`). Your target's name flashes from white
  back to its color, as eqgame shows
  the target (no ring: the client of this era had none). Name sprites are lit as `renderNameTag`
  lights them: the world's ambient plus 0.4, each channel at most full. F1, or clicking our own
  model in the chase view, targets ourselves.
- **List columns** (`CListWnd`, `SidlWindow::Press`): a list whose window sets +0x13c (the AA
  window's `List1`..`List4`, `CAAWnd::CAAWnd`; the raid window's two player lists, `CRaidWnd::CRaidWnd`)
  lets its column separators be dragged. `HandleMouseMove` (vtable 0x5c, @0057bef0) finds the one
  under the mouse (+0x148: `GetSeparatorRect` @0057c7d0, the column's right edge in the header,
  3 each side) and, while one's dragged (+0x144), with the mouse in the list,
  `ShiftColumnSeparator` (@00579170) widens it by the mouse's distance from the separator's
  middle, if that leaves it no narrower than its least (10, as `CreateXWndFromTemplate` adds the
  XML's columns); the next column keeps its width. `HandleLButtonDown` (vtable 0x34, @0057bff0)
  on a separator starts the drag and isn't a click; `HandleLButtonUp` (@0057c440) ends it;
  `GetCursorToDisplay` (@0057d070) shows the resize cursor meanwhile. Only these draw their
  separators (`DrawColumnSeparators` @0057abd0): `A_DividerVertical`, 2 pixels down the middle of each,
  as tall as the header. Every list with columns has
  style 0x200000, its header and separators. `LoadIniListWnd` and `StoreIniListWnd` (@00570440,
  @00570500: `%s_ColWidth_%d` in the window's section, for a list with +0x13c, and not while
  `DAT_0062a78c` is 0) only run for the Bazaar search window's ItemList, whose constructor sets
  +0x13c (`movb $1, 0x13c` at 0x4054a9), as it's activated and as it goes: its widths are kept as
  `[BazaarSearchWnd] ItemList_ColWidth_0..3` in the UI ini (`BazaarSearch::LoadColumnWidths`,
  `StoreColumnWidths`). Its constructor also gives the list `SetColors(white, yellow, gray)` and
  the heading color 0x8aa3ff (+0x14c). Three of `CListWnd`'s features never run in eqgame, so
  ours doesn't have them (Left out in TODO.md). The list's own `Sort` (@0057cb00, vtable 0x11c)
  has no caller, direct or virtual: each window sorts its own rows (`CBazaarSearchWnd::SortItemList`
  @0040581e with `quicksort`, `CTrainWnd::SortNames`, `CTrackingWnd::DoTrackSort`,
  `CRaidWnd::ResortRaidGroupList`), as ours do. Shift and Ctrl selection (`ToggleSel`, `ExtendSel`)
  needs style 0x20000, which only `showFileSelectionDialog` sets (@0041b2d3), for an owner's 0x100
  that no owner passes. Editing a cell in place (`CloseAndUpdateEditWindow` @0057c530) needs a
  column with flag 1 (+0x10 of the column, `AddColumn`'s third argument), and every column is made
  with 0. `SortItemList` sorts names upper-cased, sellers with `strcmp`, price and stat as integers,
  each way, and puts the sorted values back on the rows in their first order, so ties keep it
  (`BazaarSearch::Sort`'s `stable_sort`).
- **Tooltips** (`WindowManager::DrawTooltip`, eqgame's `DrawWindows` and `DrawTooltipAtPoint`):
  once the mouse has rested 500 ms, the control under it shows its tooltip, white on a
  `0xc8000080` box 16 pixels right of the mouse (left of it at the screen's edge). `DrawWindows`
  uses the system font (2), but the TAKP client shows an item's or a gem's in font 3. Controls
  start with their `TooltipReference`. `FindWnd`'s other hit codes have help texts instead, in the
  system font: the close box (5) eqstr 6612 "Close this window" (`GetHelpTextString`), the
  minimize box (3) 6614 "Minimize this window" (`GetHelpTextFromStringTable`), or 6613 "Restore
  this window" while it's minimized (`GetNoHelpTextString`). An inventory slot shows its item's
  name or the empty worn
  slot's (eqstr 558-576), a gem `1) Spell`. Alt held shows every gem's at once
  (`DrawSpellButtonTooltips`). `CXWnd::SetKeyTooltip` (@005756f0) ends a button's with its
  command's key: the `TooltipReference`, a space when there is one, then `<` and
  `GetKeypressDescription` and `>` (the alternate key when the key is unbound; with neither, the
  tooltip stays as it was). `CDisplay_KeyMapUpdated` (@004a7ca5, after any keyboard page change)
  and each window's `Activate` set them (`FrontEnd::KeyMapUpdated`): the selector's nine buttons
  (`CSelectorWnd`'s constructor pairs them with ExecuteCmd 93, 97, 12, 102, 101, 103, 95, 94, 104,
  and a click on one runs that command as its key does, `ExecuteCmd(id, 1, 0)`, then brings the
  selector to the top: `WndNotification` @00432245), the gems' `CSPW_SpellBook` (64), the group
  window's Invite and Follow (70), Disband and Decline (71: `CGroupWnd::KeyMapUpdated` @0041f29c,
  which TAKP's list calls `CXWnd::SetKeyTooltip`), and the Actions window's pages (68, 65, 66, 67, shown over the page's empty space), Who
  (69), Invite and Follow (70), Disband (71), Camp (72), Sit and Stand (73), Run and Walk (74) and
  `ACP_MeleeAttackButton` (8). A gauge's `CXWnd::UpdateTooltipText` (@005c2d80, its
  `OnProcessFrame`) would add ` <NN%>`, but only with the byte at 0x62c12c set, which is 0 in the
  exe and written nowhere.
- **In-game text** goes through eqgfx's glyph cache, not whole GDI strings: each glyph is
  `ExtTextOutW`'d alone white on black, cut to its `GetTextExtentPoint32W` width
  (`createGlyphCacheEntry`), its alpha the blue channel's top four bits (`updateGlyphTexture`),
  and a string is those glyphs side by side. So there are no ClearType fringes and no overhang
  into the next letter. SIDL fonts 0..4 ask weight 100 and 5..6 weight 700. eqmain's front-end
  screens stay whole-string GDI.
- **The compass** (`frontend/compass.*`, eqgame's `CCompassWnd`): two `A_CompassStrip`s (180
  pixels for the 512 heading units) slide under `A_CompassOverlay`
  (`UpdateCompassAndBuffWindows` @0041564d): CompassStrip1 at
  `ftol(((heading + needle) % 512) * 0.3515625 - 145) + 47`, less a multiple of 180 to bring it
  into (-180, 0] when it's past 0, and CompassStrip2 180 to its right, both cut to the window. With
  Sense Heading (skill 40) under 200 the needle wanders: it swings toward a variation
  (`CalculateCompassNeedleVariation`: `rand() % span - span / 2`, span `(200 - skill) * 512 / 200`,
  at least `51 - skill / 5` either way) at 80 heading units a second, 160 when it's more than 50
  off, and on reaching it from below picks another; it's kept within -256..256. Using the skill
  (`SenseHeading`) points it true for 5 s. It's up when the layout last had it up, and Toggle
  Compass (`TOGGLE_COMPASSWIN`, Alt+D) opens and closes it.
- The inventory, skills, item display, spellbook, casting, buff, quantity and compass windows are
  filled in (below, under Spells and Items and stats). Others are still empty frames.

Command-line flags override the ini: `--eqdir`, `--login`, `--size WxH`, `--replay FILE`. The GUI saves the last
username as `[Login] User=` and the selected character as `[Defaults] LastCharSel=`, and writes a log to `Gnomebrew.log` next to the exe.

Like the real client on an EQMacEmu server with `auto_create_accounts`, the first login of a new
name creates the account but is still rejected. Click CONNECT again. (SINGLE PLAYER's own login
tries again by itself.)

## Custom changes

Everything else in this README follows the original client. These are deliberate changes and
additions of ours, or ones taken from TAKP's eqgame.dll or Zeal rather than stock eqgame:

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
  Luclin and All classic). Then Gnomebrew (ours: the TAKP folder, login server, Single Player's
  folder, renderer, VSync, extended nameplate distance, the music synth and SoundFont, character select's Animations window,
  old skeletons) and Debug. Each key's control, page, label and heading come from the table, so a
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
- **SINGLE PLAYER** (`singleplayer/`, its README): a private server on this PC. Clicked, it asks,
  every time: a list of the server releases (Gnomebrew-SinglePlayer-Server's GitHub releases, the
  newest first, read as the question opens, with what's already downloaded even offline), the
  player's own release picked and marked, and under it everything starting the picked one does:
  each download with its size and source, each file and folder made, changed or deleted with sizes
  (the release's folders from its `bundle-info.ini`), the database, the settings written, the
  programs started and their ports, and the totals. OK is off until a release is picked and its
  SHA-256 is known. The one started becomes `[SinglePlayer] Release` and stays picked, whatever
  comes out later, until another is picked there. Then it shows each step with Cancel, and
  once the server's up logs in by itself (`127.0.0.1:6000`, the local account; again if the first
  try only made the account), picks its world from the server list when it's up and goes on as
  PLAY does. Closing the GUI stops the server.
  Its messages are our own panel (`frontend/notice_panel.*`, centered, as tall as the text up to the
  window, then scrolled with the wheel or the arrow keys; 20 px type; a list to pick from), not
  eqmain's dialog, whose `dialogmedium.bmp` holds far less. The setup panel, the OPTIONS screen and
  it share `frontend/panel_style.*` (26/20/17 px type, wrapping that breaks long paths, and the
  checkbox, text field, drop-down and slider).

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
- **Renderer:** Direct3D 11 by default, or our software rasterizer (`Renderer=d3d11|software`, with a
  fallback when D3D11 isn't there), `VSync` on or off, and any `Width`x`Height`. The real client
  draws through eqgfx_dx8 (Direct3D 8).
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

### Left out

eqgame features deliberately not ported: dead Windows plumbing, Miles settings or Sony services
with nothing to do against EQMacEmu. Typed, each command answers with our "isn't supported yet."
line, as every command without a handler does (`chat_commands.cpp`'s `Command::None`).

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

## Console client

```
build/eqclient -u USER -p PASS [options]
  --login HOST[:PORT]   login server (default 127.0.0.1:6000)
  --world NAME|INDEX    world from the server list (default: first)
  --world-host HOST     override the world address from the server list
  --world-port PORT     world port (default 9000)
  --char NAME           enter world with this character and print the zone address
  --create NAME         create a Human Warrior with this name first (for testing)
  --zone SECONDS        with --char: enter the zone, stay this long, then /camp (30 s) and log out
  --say TEXT            with --zone: /say this once in the zone
  --chat TEXT           with --zone: connect to the chat server the world names (UCS) and send it this
                        chat command once logged in (";join foo", ";1 hello", ";list"); repeatable,
                        2 s apart. Prints what the chat server sends
  --chat-host HOST      with --chat: connect here instead of the host OP_SetChatServer names (the
                        mail key is checked against the address world saw us at)
  --click-door ID       with --zone: use door ID once in, and print the doors that move (OP_MoveDoor)
  --zone-to ID          with --zone: once in, zone to zone ID (OP_ZoneChange; the zone checks it against
                        its zone points), through world to the next zone, then stay and camp there
  --create-class N      with --create: a Human of class N instead (2 cleric, 11 necromancer...)
  --click-link ID       with --zone: click a chat link to item (or say link) ID and print the item sent back
  --pickup DROP|far     with --zone: list the ground items, then OP_ClickObject drop DROP ("far": the
                        farthest that isn't a tradeskill container) with no 20-unit range check, and
                        print the zone's answer and the cursor. Tests the zone's own range check
  --move FROM:TO[:N]    with --zone: move what's in slot FROM to TO as the inventory window does (0 the
                        cursor; N takes N of a stack; "auto" puts the cursor's item away). Repeatable
  --cast GEM[:SPELL]    with --zone: cast gem GEM (1..8; SPELL memorized there first) on ourselves and
                        print the zone's answers and our buffs. Repeatable, 3 s after each cast ends
  --cast-move           with --cast: step 5 units as each cast is sent, so the zone interrupts it
  --attack NAME         with --zone: target the nearest NPC whose name starts with NAME, turn auto attack
                        on and walk at it (facing it, 30 units a second), printing the OP_Damage and
                        OP_Death packets and our own swings
  --skill N             with --attack: use combat skill N on it too (OP_CombatAbility), every 9 s in reach
  --group-invite NAME   with --zone: 15 s in, once NAME is in the zone, invite them (OP_GroupInvite)
  --group-accept        with --zone: accept any group invitation 2 s after it comes (OP_GroupFollow);
                        every group packet prints
  --raid-invite NAME    with --zone: 15 s in, once NAME is in the zone, invite them to a raid
                        (OP_RaidInvite 3)
  --raid-accept         with --zone: accept any raid invitation 2 s after it comes (OP_RaidInvite 4);
                        every raid packet prints
  --buy-from NAME       with --zone: once NAME is a Bazaar trader here, open their shop
                        (OP_TraderShop), buy one of the first item (OP_TraderBuy) and leave (OP_Trader 4)
  --trader ID:PRICE,... with --zone: 15 s in (after --buy-from's purchase, with it), start Bazaar
                        trader mode selling those items at those prices (OP_Trader 1); every bazaar
                        packet prints
  --duel NAME           with --zone: 15 s in, once NAME is in the zone, challenge them to a duel
                        (OP_RequestDuel)
  --duel-answer HOW     with --zone: answer any duel challenge 2 s after it comes, accept
                        (OP_RequestDuel, OP_DuelAccept) or decline (OP_DuelResponse 0); every duel
                        packet prints
  --aa TEXT             with --zone: send OP_AAAction TEXT ("buy 12", "on 50", "off", "activate 12 0")
                        and print our AA ranks, points and timers as they change. Repeatable, with
                        --say-more: each 3 s after the one before, in order
  --say-more TEXT       with --zone: a /say in the --aa queue (a GM's "#level 60")
  --pet N[:TARGET]      with --zone: OP_PetCommands N (1 back off .. 17 feign) in the --aa queue;
                        TARGET a spawn id
  --target-more WHO     in the --aa queue: target ourselves ("self"), the nearest NPC ("npc") or the
                        nearest spawn whose name starts with WHO ("Replaytest's": our corpse)
  --corpse-more         in the --aa queue: /corpse, our nearest corpse dragged to us (OP_GMSummon)
  --home                in the --aa queue: go home dead (OP_ZoneChange to the bind zone, reason 10);
                        the queue carries on in the next zone
  --answer yes|no       answer the zone's resurrect, sacrifice and translocate questions 2 s on
  --idle SECONDS        without --char, stay at character select this long (default 0)
  --record DIR          with --zone: write each zone session's packets to DIR/<char>-<time>.eqr
  --replay FILE         play a recorded zone session back (no server): stay --zone seconds (default
                        10), print what's around, then camp out
  --no-retry            don't retry once after "Invalid username or password"
  -v                    hex dump every packet
```

## Preview tool (Linux)

```
build/frontend_preview EQDIR OUTDIR [HOST:PORT USER PASSWORD [charselect|create|createluclin|explore|shop|train|ground|commands|group|duel|bazaar|raid|guild|skills|aa|verify]]
build/frontend_preview EQDIR OUTDIR --replay FILE [SECONDS [options|settings|mounts|mountsluclin|mountshorse|pet|boats|death|rez|cameras|packets|gm|pvp|spells|switches|itemdisplay|slash|mouse|friends|chatwindows|multiline|inspect|tracking|breath|ladder|fall|vehicle|videomodes|music|gems|timeleft|reload]]
build/frontend_preview EQDIR OUTDIR --singleplayer BUNDLE_DIR|PINS.ini ROOT
build/frontend_preview EQDIR OUTDIR --options
```

Without a server it snapshots the setup panel alone (`0-setup`), the start screen at 1920x1080 and
1280x720 (CONNECT off), the panel's login server typed in (CONNECT on), then the login screen.
`--options` writes a fresh `OUTDIR/Gnomebrew.ini`, opens the start screen's OPTIONS (snapshots
`opt-*`, every page, and `opt-help*`, the help for a hovered key), checks that Esc drops a change, changes keys on most pages (a checkbox, drop-
downs, a slider dragged, the resolution, two Luclin models, a bad and then a good login server),
saves and checks the file, the front end's values and the mode asked of the host, then a restart
key's note and Reset page; it prints `ok` or `FAIL` for each and ends non-zero on a failure.
`--singleplayer` clicks SINGLE PLAYER with the real launcher, on a Linux test bundle (the server
repo's `singleplayer/linux-test-bundle.sh`) or on releases (a singleplayer.ini whose `[source]
releases_url` is the server repo's `linux-test-release.sh` list): waits for the list, picks the
player's release or else the last row, snapshots the question (and scrolled), OKs it, snapshots
the steps, and stops at character select. ROOT is as `sp_check` uses it (`sp_check.ini` its
settings).

This drives the real front-end code with scripted input and writes PNG snapshots. Text is drawn
with Arial or Liberation Sans (same metrics) when `FontTextRenderer::FindArial` finds one
(`MYCLIENT_FONT_DIR`, then the usual font folders), else as outline boxes. With a login server it logs in, snapshots server
select and character select, and presses Enter World (add `charselect` after the password to stop
at character select instead, or `shop` to stand by the nearest merchant, open its shop with the
right button, sell the first thing worth anything and buy it back, then camp; or `train`, as
Replaytest, to stand by our class's nearest guildmaster, open its training window with the right
button, print the rows, sort by value both ways and by name, pick the first skill we have, Train
and Done; or `ground` to list
what's on the ground, drop an item and pick it back up, and open a forge and close it; or
`commands` to type /random, /lootnodrop, /fastdrop and socials (alone and at the nearest spawn),
print the chat, and snapshot the compass as it turns; or `reports` to type /help with each kind
(counting the normal and emote lists), /petition empty and with text, /report empty and twice,
then open /bugreport (printing its place, types and prompt), check the target box with no target
and Crash, type into it and Send, and do the same with /feedback, printing the server's answers
(each sends a real petition, bug or feedback row); or `group`, with Claudebot in the zone through
`eqclient -u clauderobot -p testpass1 --char Claudebot --zone 200 --group-invite Replaycaster
--group-accept`, to stand by them, follow their invitation in the group window, click their gauge,
type the /who lines, /follow them from 70 away (printing the gap each second) until Move back ends
it, /disband, then click them, /invite them, select them with Target party member 1 and /disband them,
printing the group and the window's buttons at each step); or `duel`, with Claudebot in the zone
through `eqclient -u clauderobot -p testpass1 --char Claudebot --zone 110 --duel Replaycaster
--duel-answer accept`, to stand by them, turn their challenge down with /decline, type /decline
and /duel's refusals, /duel them (taken up), /duel and /decline mid-duel, auto attack them for
6 s and wait for them to camp out (the despawn's win), printing the chat and the duel's state; or `bazaar`, in the Bazaar as Replaycaster (a Trader's
Satchel with a Cloth Cap and Peridots in it), with Claudebot there through `eqclient -u clauderobot
-p testpass1 --char Claudebot --zone 200 --buy-from Replaycaster --trader 10028:50`, to open
/trader, price the cap and Set Price, Start under the trader stalls, watch Claudebot buy it, price
the Peridots and Add, /bazaar and Find "Peri", Welcome, End, Escape both windows, then open
Claudebot's shop with the right button, buy a Peridot (Ctrl: one) and Done, printing the bazaar
window's text, its buttons, slots and the chat at each step; or `raid`, with Claudebot in the zone
through `eqclient -u clauderobot -p testpass1 --char Claudebot --zone 200 --raid-invite Replaycaster
--raid-accept`, to type the raid commands out of a raid, accept their invitation with /raidaccept,
/raidwindow, take it with the window's Accept, type them as a member, leave with Disband, then
/target them and Invite, type them as the leader, click their row, open Options and pick Leader
Selected, Add and Remove Looter, color warriors through the color picker, Make Leader them and
Disband, printing the raid, both lists with their colors, the labels and the buttons at each step,
then form it again, set the default channel with /channel (rs, tell Claudebot, gsay, say, and
the usage) typing plain text between, and camp out in the raid; or `guild`, as Replaytest leading a
guild (one made in the database: rows in `guilds` and `guild_members`, rank 2, an id under the
server's `Guild:MaxGuilds`, then a server restart), to type each guild command, set and ask for
the MOTD, answer /guilddelete's question yes (which deletes the guild) and camp; or `skills`, as the account's
Replayrogue, to target the nearest NPC and turn auto attack on for 4.5 s (our swings' messages and
fatigue), then use bind wound, feign death, hide, sneak, pick pockets, tracking, fishing, begging,
hide and sneak again from the abilities page (`UseSkill`), printing the chat and our stance,
visibility, sneaking and hiding after each, then hide and step forward; or `aa`, as Replaytest (51
or more, with AA points: a GM's `#level 60` and `#set aa_points 30`), to print the stat, resist and
max HP labels against the zone's max HP, open the AA window from the
inventory's Alt. Adv. button and print its pages, labels and buttons, then "-" and "+", the class,
archetype and general tabs, the general page's second row, Train, `/alternateadv buy 3` and an
untrainable `buy 200`, then (with `#set aa_points 10`) buy Rampage, select it, Hotkey it onto the
tenth hot button, press that with no target (its timer and the button's state after), right-click it,
and Done; or `verify`, as `$GB_CHAR` (Replaytest by default; `$GB_LUCLIN` set turns on the human and
horse Luclin models, for riding), to run `$GB_STEPS`, steps between `|`: `say TEXT` (the chat line: a
slash command or a GM's `#level 30`, `#set skill_all_max`, `#summonitem 8009`, `#summon`, `#zone
qeynos2`), `wait MS`, `skill N` (`UseSkill`), `item SLOT` (the right button on it), `move FROM TO`
(`Inventory::Move`), `items`, `range` (the Range button), `target npc|self|PREFIX` (the nearest, not a
corpse, the zone told too), `goto D [n|s|e|w]` (that far from the target, facing it), `chase MS`
(kept beside the target), `fwd MS` (W held), `attack`, `shore R` (the nearest spot within R a cast
lands in water from), `hook` (FishingHook 16..32 ahead), `zoneto ID` (`MoveToZone`), `group` (the
members and their gauges), `rclick` (the right button on the target), `close` (Escape),
`casts` (a gem's, an ability's and an item's cast tried: whether `CastSpell` lets each go), `drop
[MODEL]` (the cursor's item where we stand, or a model in our view alone) and `pickup` (the nearest within 20), printing what's on the
ground and how much of it is solid, `where` (us,
our horse and saddle, the boats and who they carry), `ship [NAME]` (onto the nearest ship), `aboard
MS` (us against the boat under us, each half second), `doors` (the zone's door models and its
teleport table), `door TYPE PARAM [NAME]` (one under our feet, ours alone, and what touching it
asks), `state` and `snap NAME`; `target` also takes `merchant` and `banker`; each wait prints the
chat and every change of our stance, fatigue (ours and the last `OP_Stamina`'s), HP, hiding, horse,
held hand, auto attack and old spell effects, then it sits and camps. `create` instead makes an
Erudite wizard from the first empty slot, snapshots every creation screen and the face picker,
submits it, and deletes it again (Yes in the confirmation dialog). `createluclin` does the same with
every Luclin model on, as a dwarf warrior whose face picker steps through each feature, printing the
rows shown and what the model takes, then what's sent and what the server lists. `explore` goes into
explore mode, turns to the chase camera, prints the name tags, clicks the other character, walks
forward, works the wheel, then Autorun, Look up held, Center view and Zoom out held by their keys,
and leaves with Escape. Logging in, each run snapshots the startup loading screen (`6b-loading`)
with its bar's percent and line, and entering a zone prints the zone's bar as it goes. It's for
checking layout and flow without Windows. `--replay` plays a packet log back instead (no server;
`settings` after SECONDS reads `OUTDIR/Gnomebrew.ini` first, such as its `[Filters]`;
`help` opens the help window as we entered, prints its page, history and links, scrolls to the
fourth link, hovers and clicks it, then presses Back and Contents, holds the box's down arrow and
lets it go, and tries Shift+Page Down with the box and then the window itself having the keys;
`skin` opens the Load UI Skin
window, picks a row and presses Load, then /loadskin's each skin in `uifiles` with Use INI and one
that isn't there, printing the skin, the UI ini's `UISkin` and the windows' missing children each
time, and moves the player window to show Use INI keeping it (`Default 1`) or not (`Default 0`);
`alarm` (with
`OUTDIR/Gnomebrew.ini`) prints the alarm window as we enter, types into its boxes,
presses OK and /played, then arms a 0 minute alarm with Never show again checked, prints its
dialog and presses OK, and prints `ShowAlarmWindow` as saved;
`gems` opens the gems game with /gems, presses Start and waits out the banner, moves the falling
gem with Right, Right and Left (checking we don't turn), holds Back, makes three lines by hand
(three of a good gem, four of one, three of a bad one on a diagonal), clicks the field to pause
(Forward moving us then) and again, presses Start twice, fills the top for a game over into the
high scores, prints the field and `chs.dat`, then Escape, Done and /gems twice;
`timeleft` hands over a session of 90 s as eqmain's +0x9b4 and prints the time left window's text
and color as it counts down (with a snapshot), then one of 3700 s and one run past its end;
`chatwindows` opens the main chat window's menu, makes a new window, filters tells there and
injects one, sends Worn Off there, sets its channel to Group, locks it (Always Chat Here), renames
it through the text entry, opens its input with Enter, injects our melee hits and misses on the
nearest NPC and its on us before and after setting four of the Hit Modes (printing each line),
prints [ChatManager] as saved, closes it
and makes another, printing the windows (title, channel, language, lines) at each step;
`multiline` makes the book's Page0 editable and prints its lines, selection and scroll after
Shift+Home, Shift+Left, Shift+End, clicks on a row and right of one, a drag across rows and typing
past the bottom; `inspect` injects someone's `OP_InspectRequest` (twice inside a second) and
ours, `OP_InspectAnswer`s for a far spawn, a near one (put by us) and ourselves, clicks a slot and
Done, types our text and presses Enter and Done, then `/note` alone and twice with text, printing
the window, our text and the notes box at each step (it writes `notes.txt` in EQDIR); `tracking`
opens the tracking window, tries /tracksort as a non-ranger, then as a ranger runs each sort,
filter and /trackplayers choice and a filter button (printing the rows and their colors), tracks the
first row for 6 s and presses Done; `breath` makes the zone no-air for 12 s, then nearly out of air
for 4 s, printing the breath window, gauge, air and HP each step (the drowning's OP_EnvDamage
and its line); `ladder` takes the zone's first ladder, tries GetOnActor from afar and 30 off,
then from beside its top, printing where we are and whether we're climbing for 1.5 s; `fall` puts
us 50 under the zone's underworld (back at the safe point with eqstr 1279 and `OP_SafePoint`),
then sets a Sentinel (spell 299) down on us and walks forward 5 s, printing where we are and the
chat; `vehicle` gives us a boat that isn't in the zone and finds it (`IFoundMyVehicle`: the
loading screen held, no position updates), then injects 0x40a2 for another boat and for ours,
printing what's sent; `mounts`
prints each horse (its speeds, Rider, whether it's drawn), who rides what and the chat for SECONDS,
and each second where another's rider and horse are and what they play, with the old models,
`mountsluclin` with the human Luclin models and `mountshorse` with them and the horse models; on
a horse of ours it snapshots it, rides forward 5 s and lets go (printing the speed each half
second), looks in first person and dismounts; `pet` opens the pet window and prints its gauge and
buttons as they change, types `/pet` lines, clicks Guard and Sit, holds Follow onto hot button 1
and presses it there, printing what goes to the zone; `death` and `rez` print, for SECONDS, the
chat, the camera view, our stance, HP, mana, buff slot 0 and place as they change and answer
each question in the confirmation dialog Yes, and `rez` goes on to packets of its own (a
sacrifice asked and declined, a translocation asked twice, our HP to -5 and back, OP_GMKill, an
NPC's death) and types /hidecorpses and /corpse, counting the corpses drawn; `gm` injects what the
zone answers or does to a GM, types /zone (each answer) and /becomenpc, and is kicked last; `boats` prints, every 2 s for SECONDS, the
boat under us, where we and the boats within 300 are, the profile's boat and our model (an
illusion's); off a boat, it first
puts us on the nearest ship as zoning in with its name does, a ship is then sailed and turned by an
injected update, printing us (and our horse, with `$GB_LUCLIN` set) against it, and on a race 141
boat it takes the helm, holds forward 3 s and turns left 2 s, printing the boat and us each half
second; `cameras` snapshots the loading screen as it starts and part way (printing the bar's
percent, its line and when), then each of F9's views in turn, user camera 1 after Raise camera and
Tether-slide right held a second, and the lost connection's screen, printing whether the quit
followed; `packets` sends any recording's zone the packets that change our state and prints what
they did: `OP_LevelUpdate` up, the same and down, `OP_DeleteCharge` on a stack of five put in a free
slot (one, three, its last, the empty slot), `OP_Reward`'s coins from an NPC and from nobody,
`OP_ResetSkill` on a skill just used (0 seconds, then past its reuse), `OP_Disarm`'s two answers,
and `OP_FreezeClientControl` (another's name, ours, the forward key held), `OP_UnfreezeClientControl`
and `OP_ReturnClientControl`; `pvp` puts another player beside us and prints what the PvP rules say
by ruleset: swings, spells landing, a cast, a bandage and steals at them (20 s or so), our resists
under Malaisement, the Book of Discord's question, and the arena flag over `arena.s3d`'s regions;
`spells` lands spells on us (`OP_Action` 231) and prints our place,
bind, blindness, what we steer and the view actor after each: Bind Affinity ours and an NPC's, a
Shadow Step, Blinding Smog, a fear and a charm, an Eye of Zomm with an "Eye_of_<name>00" spawn
put in (before and after the 6 s tick, then its despawn) and Succor, then the senses with and
without an NPC of their body types, Identify and the cursor item's branches (38, 62; a sword and a
book), sense traps, a corpse target's preserve and Resuscitate, Feign Death and Treeform with no
palm tree near; `switches` lists the zone's door
models and types, then puts a pressure plate (a copy of the first door's model) under our feet and
shows its `OP_ClickDoor`s; `itemdisplay` puts an item in a loot, trade, merchant and world container
slot and a bag with an item in it in a general slot, Alt+clicks each slot (the bag shut and open)
and prints the item display's title and text, then tries Shift+Page Up and Down before a press,
after one on the description and after one on its title bar; `slash` types slash commands and prints what they say
and send: `/discipline` as each class with nothing, a word it has and one it hasn't, under the
level and without the expansions, `/surname`'s refusals, its question answered No and Yes and the
zone's two answers, and `/safelock`'s lock tried with the forward and inventory keys, Escape and
commands, unlocked, and locked again with the right button down, `/hotbutton`'s socials,
`/mousespeed`, `/dynamiclights` with a torch's light taken in hand and put away, `/showspelleffects` with old
effects landing on us, `/viewport` with snapshots, and `/showgrass`; `keys` runs the keymap's
commands that only show in the view, the chat line or a file (Take a screenshot, its BMPs in
OUTDIR; Toggle mouse look; Center view in each view; Use centerscreen on the first few spawns; `/debug` and
F11; the netstat from made-up stats; the clip plane keys; the chat line's caret keys, the chat's page keys and
Toggle help window on Ctrl+H, put in OUTDIR/Gnomebrew.ini; `/hitsmode`'s usage and what it keeps;
`/shownpcnames`, snapshots of an NPC's name); `facepick` is `/facepick` with the Luclin models, refused and
then each button, Cancel, Accept and Escape; `mouse` works the options' Mouse page,
printing what it shows and keeps, and how far a move with the right button held turns and pitches us)
and snapshots the zone once it's in, then every 3 seconds for SECONDS (default 10), then drags,
opens, minimizes, resizes and closes windows (the layout goes to OUTDIR), types into the chat window
(a say, commands, /target) and prints what the chat window holds, then stands near the target to
snapshot the names over heads (from two distances and in first person) and prints what a player's
name says at each `/shownames` level. Along the way it opens a bag (a made-up backpack when the
character has none) and moves an item in and out, stands by a banker, right clicks it and
moves an item and coins into the bank, and gives an NPC coins and then an item through the give
window (the replay answers as the zone does for an NPC), Give once and Cancel once. It also turns
auto attack on and off with Q, /attack and /sit, printing whether it's on, the last chat line and
how many frames draw the player window's lasso, and snapshots it on (`q1-auto-attack-lasso`). On the
Actions window's combat page it right clicks the first skill button, prints what SkillsSelectWindow
lists, puts Kick on it (`s1-combat-skill-button`), targets the nearest NPC, stands in front of it
and uses Kick twice and by `/doability 7`, then types `/filter` and `/serverfilter` lines.

```
build/scene_preview EQDIR OUT.png --char RACE GENDER CLASS [--face F] [--equip M,M,...] [--velious 0|1] [--camera H] [--frames N] [--size WxH]
                    [--luclin all|RACE:GENDER,...] [--old-skeletons 0|1] [--hair STYLE COLOR] [--beard STYLE COLOR] [--eyes COLOR]
                    [--explore] [--idle MS] [--close-up CYCLING HAIR] [--sound OUT.wav] [--name TEXT]
build/scene_preview EQDIR OUT.png [--zone NAME] [--at X Y Z] [--heading H] [--pitch P] [--frames N] [--size WxH]
build/scene_preview EQDIR OUT.png --player RACE GENDER --zone NAME --at X Y Z [--heading H] [--face F] [--equip M,M,...]
                    [--orbit H] [--pitch P] [--first-person] [--view 0..4] [--zoom N] [--walk MS [--turn -1|1]] [--npc ...]
                    [--time HOUR MINUTE] [--time-type T] [--fog START END RRGGBB] [--sky N] [--frames N] [--size WxH]
                    [--debug-draw wireframe,nofog,walls,floor,noculling,noclip] [--door NAME TYPE X Y Z HEADING INCLINE SIZE PARAM]
                    [--door-open MS] [--click X Y] [--pick-count] [--jump MS] [--stand] [--sound OUT.wav] [--weather rain|snow MS]
                    [--vision none|infra|ultra] [--spell-effect STAGE EFFECT CASTER TARGET MS [CAST_MS ANIM]]
                    [--missile SOURCE TARGET KIND OBJECT MODEL MS] [--blood TARGET MS]
```

`scene_preview` renders the 3D view to a PNG: the character select scene for any race, gender,
class, face and armor, a free camera anywhere in a zone (server coordinates, heading 0..512), or
the in-zone view with a character standing at a server position (`--fog` and `--sky` stand in for
the zone's `OP_NewZone`, and `--view` picks F9's view, the chase camera without it). In that mode `--walk MS` runs forward first (and `--turn`; with `--stand` it only turns, printing each animation), `--npc RACE
GENDER SIZE X Y Z HEADING` stands spawns around (each followed by any of `--npc-look TEXTURE HELM`,
`--npc-equip M,M,...` (the nine equipment slots as the server sends them), `--npc-move SPEED TURN`, `--npc-stance S` and `--npc-fly F`), `--spawn-ms MS` runs them that long first
and prints what they do (at character select, runs its particle switches that long), `--time HOUR MINUTE` sets the time of day, and `--debug-draw` turns on the
debug menu's render toggles (`noculling` too), `--vision` the race's vision, and `--spell-effect`
plays a `SpellsNew.eff` stage on the caster and target spawns. `--missile` lets an `OP_Projectile` go from
one `--npc` at another as the server fills it for a bolt (`28 0 IT68` is its own; `9 SPELL MODEL` a
spell's) and prints where it is every 96 ms. `--door` puts a door there as `OP_SpawnDoor` would (copy a row of the
server's `doors` table), `--door-open MS` opens them all and runs that long before any `--walk`, and
`--click X Y` reports what a left click there would do, and `--pick-count` how many of every 6th pixel
pick each spawn (`ZoneView::PickSpawn`). `--jump MS` jumps that far into the walk, and
`--sound OUT.wav` mixes what the doors, we and the spawns sound like as it runs (no zone music or
ambience), printing each wave played. `--weather rain|snow MS` starts it raining or snowing and runs
that long first, printing the weather's fog and particles each second (`--debug-draw noweather` draws
none of it). `--luclin all` (or `RACE:GENDER,...`) draws those races with their Luclin models, as
`UseLuclin*` would, `--old-skeletons 0` draws global6's skeleton, and `--hair STYLE COLOR`,
`--beard STYLE COLOR` and `--eyes COLOR` dress the character, or the `--npc` before them. `--frames N` times N renders.
With `--char`, `--explore` goes into explore mode and plays a script, printing each animation the
character takes up: turning on the spot each way, a standing jump, a walk and a run, or for a rogue
(class 9) facing load2's door, walking up to it and clicking it (the image is then the door, open;
`door-before.png` as it's clicked); `--sound OUT.wav` mixes and prints what it sounds like.
`--idle MS` stands MS in the room, then MS exploring, standing still, with three others (a warrior,
a cleric and a rogue of the same look), printing every animation each takes up (`ProcessAnimation`'s
fidgets, `DoClassRandomAnimation`'s picks); with `--sound`, their swings.
`--close-up CYCLING HAIR` draws character creation's face picker camera, on that feature (1 the
face, 2 the hair, ...) with or without hair, `--spawn-ms` letting the hair's camera go round first.
`--name "NAME|SECOND LINE"` puts that name sprite over the character's head (a white bar of a name's
size when no Arial or Liberation Sans is found).

```
build/sound_preview EQDIR OUT.wav [--zone NAME] [--at X Y Z] [--heading H] [--walk X Y Z] [--seconds S]
                    [--music opening|charselect|combat|death|ID]... [--night] [--environment 1|2|3]
                    [--soundfont FILE] [--music-volume V] [--sound-volume V]
                    [--rain N | --snow N] [--weather-off S] [--covered]
build/sound_preview EQDIR --emitters ZONE
build/sound_preview EQDIR --xmi FILE INDEX OUT.mid
```

`sound_preview` runs the client's sound without a window or a sound card and writes the mix to a WAV:
standing at a server position in a zone (or walking from there to `--walk`'s over the time), with the
music selections given turned on, the XMI music through a SoundFont (default `synthus2.sf2`). Each second
it prints the music track and the voices playing, and at the end each second's loudness. `--night` and
`--environment` (1 outside, 2 a high ceiling, 3 a low one) set what the emitters see. `--rain N` or
`--snow N` is an `OP_Weather` at the start (an outdoor zone), `--weather-off S` stops it at S seconds, and
`--covered` puts a roof over us (no rain or wind loop); each second then prints the weather's state and
what it sounds. `--emitters` prints
a zone's `.emt`, and `--xmi` writes one of an `.xmi`'s sequences out as a standard MIDI file.

## How the front end was recovered

Layouts, art names, fonts and colors come from the `eqmain.dll` decompile (TAKP-Client-Underthehood):

| Screen | eqmain function | Art |
|--------|-----------------|-----|
| Start | `displayLuclinOptionsScreen` @10021a50 | `eqlstart.bmp`, `eqlstart_overlay.bmp`, five `button*.bmp` at x=400 |
| Login | `displayLoginScreen` @100226b0 | `eqklogin.bmp`, fields at (295,260) and (295,365), buttons at x=10 |
| Server select | `displayServerSelectionScreen` @100275d0 | `selserver.bmp`, lists at (130,100) and (410,100), `eqbutton*.bmp` PLAY at (421,389) |
| Dialogs | `showConfirmationDialog` @10002680 | `dialog.bmp` / `dialogmedium.bmp`, screen darkened by half |

- **State machine:** `new_dll_main` @10025300. States are 7 = start, 0 = login, 0x15 = server
  select.
- **Art:** `eqfeart1.pak` to `eqfeart17.pak`, searched in load order. Each is a PFS archive of
  24-bit BMPs, with magenta (`#FF00FF`) as the transparent color key.
- **Buttons:** the `createStandardButton` styles at 0x100550e8 are `sbutton`, `mbutton`,
  `button`, `eqbutton` and `lsb`. Each has three images: normal, hover, pressed.
- **Strings:** `eqtext.txt`, loaded by `loadLocalizedTextStrings` @10032ff0. Every quoted
  string goes into a table in file order (at 0x1007ff60 in eqmain), and the UI reads it by
  index. This code looks strings up by their `KEY` names instead.
- **Fonts:** GDI Arial, from `CreateFontA` in `initializeGraphicsAndFonts`. Heights are 25
  (buttons and fields), 14 (labels and lists) and 12. Button labels in a group shrink together
  until all fit (`drawTextWithVerticalAdjustment`). Ours draw through FreeType
  (`frontend/font_text.*`) from Arial's own files (`arial.ttf`, `arialbd.ttf` for weight 600 and
  up) as GDI lays them out: a positive lfHeight is the cell, the biggest ppem whose VDMX yMax - yMin
  fits it (else usWinAscent + usWinDescent scaled), glyphs hinted by the TrueType bytecode (v35)
  and advanced by their hdmx widths. Coverage is greyscale, not ClearType's per channel.

## Character select (SIDL)

eqgame.exe builds its UI from `uifiles/<skin>/EQUI.xml` and the files it includes. `frontend/sidl.cpp`
loads the same files:

- `Ui2DAnimation`: frames cut from TGA textures, drawn stretched into a control's rectangle.
- `ButtonDrawTemplate`: Normal, Pressed, Flyby, Disabled and PressedFlyby animations.
- `WindowDrawTemplate`: a background texture tiled over the client area, plus 12 border pieces
  with corners at natural size and edges stretched between them.
- `Screen` (nested too), `Button`, `Label`, `StaticAnimation`, `Editbox` and `STMLbox` pieces. A
  child's `Location` is relative to its parent's client area (`RelativePosition` false: to the
  screen). `AutoStretch` pieces sit at anchor offsets from the parent's edges, so they follow it
  when it's moved or resized. Static animations draw under the other pieces; otherwise pieces
  stack in the order they're listed.
- Title bars (`Style_Titlebar`) use the template's `Titlebar` pieces, between the side borders.
- **STML** (`CStmlWnd::ParseSTML` @005826a0, `frontend/stml.*`), the HTML of an `STMLbox`:
  - A run of whitespace is one space, and none starts a line. `<BR>` and `<P>` break the line. Lines are
    2 pixels apart (+0x154), each as tall as its tallest font, the text on its bottom; a line that has
    only a break is the box's font tall.
  - A line breaks once a character's width would reach the box's, back after its last whitespace or tag,
    or, with neither on the line, right there. Widths are the glyphs' advances.
  - `<C "color">` to `</C>`, `<F "1".."7">` to `</F>` (one of the seven fonts) and `<FONT COLOR="" FACE="">`
    to `</FONT>` share one stack. A color (`CStmlWnd_ParseTagColor` @00581650) is `#RRGGBB` or BLACK,
    SILVER, GRAY, GREY, WHITE, MAROON, RED, PURPLE, FUCHSIA, GREEN, LIME, OLIVE, YELLOW, NAVY, BLUE, TEAL
    or AQUA; another name keeps the style's own, black with none round it. Any face is Arial.
  - `&LT;`, `&GT;`, `&AMP;`, `&NBSP;` (a space not run together with others), `&QUOT;` and `&PCT;` (%), in
    either case; another is shown as it's written.
  - `<B>`, `<U>` and any closing tag draw nothing. Any other tag is shown as it's written ("<i>").
  - `<BODY>` clears what came before it. Its `TEXT`, `LINK`, `VLINK`, `ALINK`, `MLINK` and `BGCOLOR` set
    +0x164..+0x174 and +0x160, which `ResetStmlWindowState` (@00582450) starts as white, cyan, magenta,
    navy, blue and black: a link draws in LINK's color, MLINK's under the mouse, ALINK's while pressed
    there. `VLINK` and `BGCOLOR` are kept and never used, so no link shows as visited. `BACKGROUND`
    names a texture the skin lists (a `TextureInfo`, its name in the same case; any other does nothing) and
    puts it in the box's `DrawTemplate` (`SidlDefinitions::SetBackground`): every window and box with that
    template draws it, on later pages too, until the skin is next loaded.
  - `<HEAD>` is skipped but for `<TITLE>`, the box's window text (`ParseHtmlTitle` @00584220).
  - `<TABLE>` (`ParseSTMLTable` @00584540) has a line to itself. `<TR>`, `<TD>` and `<TH>` (the same) with
    `ROWSPAN` and `COLSPAN`; a cell is laid out on its own, never wrapped, its column as wide as its widest
    and 8, its row as tall as its tallest and 2. `WIDTH`, `HEIGHT`, `ALIGN`, `BORDER`, `CELLSPACING`,
    `CELLPADDING` and `BGCOLOR` are read and never used; `THEAD`, `TBODY`, `TFOOT`, `COL`, `COLGROUP` and
    `CAPTION` are dropped.
  - `<A>` to `</A>` is a link: `HREF="FILE:///page"` (any case), `WNDNOTIFY="id,text"` or `SOVREPORT=""`,
    with `TARGET="_SELF"` or `"_BLANK"`. `HandleStmlAction` (@00588410, `frontend/stml_window.*`) on a
    click: a page is loaded into the box (`CStmlWnd_LoadPage` @005889b0) or, `_BLANK`, a window of its
    own, 200 square at (100, 100); a SOVREPORT empties the box or opens an empty window (the page it asks
    `processSTMLPageReference` @005abac0 for never comes); a WNDNOTIFY goes to the box's window
    (`WndNotification`), which only the chat's does anything with (item links, in color 0x146); any other
    link does nothing.
  - The box scrolls by pixels: `DrawInRect` (@005862d0) draws each line at its place less `VScrollPos`, cut
    at the box, and `UpdateVerticalScrollPosition` (@005869c0) makes `VScrollMax` the text's height past
    the box's (0, and the place 0, when it fits); `SetVScrollPos` keeps a place in 0..`VScrollMax`. The
    same across (`UpdateHorizontalScrollPosition` @00586a20, `HScrollPos`, `HScrollMax`, `OnHScroll`'s
    @005745c0) for a table wider than the box. The bar, the template's `HSBTemplate` along the bottom, is
    there only with the box's `Style_HScroll` (none of the skins here sets it, so a table is cut at the box),
    with the corner between the two bars in the background (`DrawNC` @005723b0). The wheel only scrolls
    down and up.
  - An `STMLbox`'s `Text` in the XML ("Test text") is only its window text, which it doesn't draw.
- **Scrolling** is in pixels for every kind of control (`VScrollPos`, ours `scroll_pos`).
  `adjustScrollPosition` (@005744d0) is `OnVScroll`'s: codes 0 and 1 step up 2, 2 and 3 down 2,
  5 and 6 a page of the client area's height, 4 sets the place (the thumb), all kept in
  0..`VScrollMax`. A press on an arrow is 0 or 2, on the gutter 5 or 6; while the button stays down
  `CXWndManager::ProcessWindowTransitions` (@005a07d0) calls it again every frame (1, 3, 5, 6) as
  long as the mouse is still on that part (`HitTest` codes 7, 8, 10, 11), so the gutter stops when
  the thumb comes under the cursor. A wheel notch (`CXWnd::HandleWheelMove` @00574ec0) is twelve
  calls of 0 or 2, 24 pixels, on a window with a vertical scrollbar, else its parent's. A list's
  range (`CListWnd::CalculateVerticalScrollBarRange` @0057b8f0) is its rows' heights past the
  client area under the header; `GetItemRect` puts a row at the top less `VScrollPos` plus the
  rows above it, and `CalculateFirstVisibleLine` starts drawing at the first not wholly above the
  place. Ours: `SidlWindow::ScrollBy`, `ScrollHeld` (from `WindowManager::Update`), `OnWheel`,
  `UpdateListScroll`, `DrawListbox`; the chat output (an STML box in eqgame) the same in
  `ChatWindow`.
- SIDL `Font` numbers index the seven fonts `CDisplay::InitNewUI` makes, 0 to 6: Arial 10, 12, 14,
  15, 16, 20 and 24 (the heights Zeal's font hook sees for each), with 3 (15px) as the schema
  default.
- Every piece is clipped to its parent's client area, as `CXWnd::GetClientClipRect` does, and can't
  be clicked outside it: the frame and title bar to the piece's own rect, everything else to its
  client area.

**UI skins** (`LoadSidlSkin` in `frontend/sidl.*`; `FrontEnd::UseSkin`, `LoadSkin`, `ReloadUI`;
`frontend/loadskin_window.*`):

- **Which skin.** `CDisplay::InitNewUI` (@004a5866) reads `UISkin`, "Default" unless it's set,
  and writes it back: with no character yet (`pinstPCData` null, at start-up) from eqclient.ini's
  `[Defaults]` (ours: Gnomebrew.ini's), else from the UI ini's `[Main]`
  (`LoadStringFromUIIniFile`). The folder is `UIFiles\<skin>\` (`DAT_0063d3c0`). It's called as
  eqgame starts (`InitDDraw`) and by `ReloadUI`, which `ProcessGameLoop` runs as the main loop
  begins (`ReloadUI(1)`, unless a merchant window's up), so a character's own skin takes over as
  the world's entered; camping back to character select keeps it. Ours loads the character's as
  the world's entered when it differs.
- **A file the skin hasn't** comes from the default skin, one at a time: `_XMLRead` (@0058da10) for
  `EQUI.xml` and each `<Include>` (`processXmlIncludes`), `getTextureRenderContext` (@00419941) for
  each texture, both logging "Warning: file %s not found in directory %s. Attempting to use file
  from Default". A skin of a few files is only those files over the default's (most of the
  bundled skins have no `EQUI.xml` of their own), and a name that isn't a folder is the default
  skin.
- **A skin that doesn't load** (`LoadUIXMLData` fails: a file in neither folder, or XML that
  doesn't parse) and isn't `Default` (stricmp) is "Error loading skin "%s", attempting to load
  default." into `DAT_0063b3c4` and the default skin loaded instead; the default failing too is a
  message box, "Error in your GUI XML files.  Check UIErrors.txt.", and exit (ours names its own log;
  at the start screen, ours says so as a server's picked and goes back to it).
- **A GM's** (`IsGameMaster`) skin is read from its folder's `EQUI_GUIDE.xml` in place of `EQUI.xml`
  when it has one (`SidlDefinitions::ReadMain`).
  `CDisplay_ActivateMainUI` puts `DAT_0063b3c4` in the chat in red (0xd) each time the game's UI
  goes up; only the next `InitNewUI` clears it.
- **/loadskin** (@004f8655), with the new UI: no word opens the Load UI Skin window; otherwise
  the first word (`CEverQuest_GrabFirstWord`) is the skin, saved as the UI ini's `[Main] UISkin`,
  eqstr 3125 "Reading UI data from UIFiles\%1 directory..." said, and `DAT_008092d9` set for
  `DoPassageOfTime`, `DAT_008092da` from the second word (Use INI: starting 't', 'T' or '1'). An
  empty first word is eqstr 3124's usage.
- **`CDisplay::ReloadUI`** (@004a1465), from `DoPassageOfTime` with `DAT_008092da`: `DAT_0062a78c`
  (whether `CSidlScreenWnd::LoadIniInfo`, `StoreIniInfo`, `LoadIniListWnd` and `StoreIniListWnd`
  touch the UI ini) set to Use INI; `CDisplay_DeactivateMainUI` (each window's Deactivate, vtable
  0x88: the trade, give, merchant, bank, spellbook, trainer and bazaar windows end their sessions,
  the loot window `DoorLoading_(1)`, and the windows' places stored only with Use INI;
  `CChatManager::Deactivate`'s `[ChatManager]` always); the textures unloaded; `CleanUpNewUI`
  (every window and the chat manager gone, the chat's lines with them); `InitNewUI`;
  `InitializeGameUserInterface`; `CXWndManager::IsAllValid`; `CDisplay_ActivateMainUI`; and
  `DAT_0062a78c` back to 1. Without Use INI the windows come up where the XML puts them, and where
  they were isn't kept. `resize_window/resetwindows` (@0043777e), which it also calls, is empty.
- **`IsAllValid`** (@005a1390) asks every window's vtable 0 (`ValidCXWnd`, +0xf8), which
  `CSidlScreenWnd::GetChildItem` (@00570320) clears when a window's constructor asks for a child its
  screen hasn't ("Error: Could not find child %s in %s"). Any such window is eqstr 3146 into
  `DAT_0063b3c4`. A screen that isn't there at all makes no children and asks for none, so it's
  valid, and a bag's window isn't made yet. Ours has every constructor's list of children
  (`frontend/window_children.*`, read from the exe) and tries the skin for them
  (`FrontEnd::LoadSkin`); every skin in TAKP v2.1's `uifiles` passes.
- `ProcessGameLoop` runs `ReloadUI(1)` as the main loop begins only when there's no game UI yet
  (`pinstCMerchantWnd` null: from character select), else `CDisplay_ActivateMainUI`.
- **The Load UI Skin window** (`CLoadskinWnd`, screen `LoadskinWnd`): the constructor (@00425e1d)
  disables `LoadButton`, checks `INIButton` (Use INI) and gives `SkinList` `SetColors(white,
  yellow, gray)`, left-justified. `Activate` (@0042600d, the options' General page button and a
  bare /loadskin) is `UpdateSkinList` (@00425f6a: the rows cleared, one per folder
  `FindFirstFileA(".\UIFiles\*.*")` finds not starting with '.', `LoadButton` disabled) and Show.
  A click on `SkinList` enables `LoadButton`; `LoadButton` is /loadskin of `"%s %c"`, the selected
  row and '1' or '0' for Use INI (`HandleWindowNotification` @00426032). Checked in the preview's
  `skin` replay test.

Character select uses `CharacterSelectWindow`. Its buttons do what
`CEverQuest::DoCharacterSelection` (@0053b9cf) and `CCharacterSelect::WndNotification` (@0040f278)
do:

- **Enter World** (`CCharacterSelect::EnterWorld`, Enter, a double click): with a character
  selected, the user light goes and `0x8001` goes out with the name.
- **Delete** asks eqstr 10019 "Are you absolutely sure you want to delete %1?" in the confirmation
  dialog (category 0x1b, 10 s) and turns the character, Explore, Enter World and Delete buttons off
  (`SetButtonsEnabledState(0)`). Yes (`ProcessYes`, `CCharacterSelect::DeleteCharacter` @0040f93e)
  deletes the character's option file (`CEverQuest_RemoveCharacterOptionFile` @0053b149:
  `<name>_<server>.ini`, ours the hot buttons and socials) and sends `0x405a` with the name. The
  window's per-frame function (vtable +0xac, @0040f23b, which the decompile misses) turns them back
  on: when the confirmation dialog isn't up and the first character button is off, it calls
  `SetButtonsEnabledState(1)`. So they're off only while the dialog is.
- **Quit** (`ActivateBackButton`, Escape) sends `0x4023`. **Rotate** turns the camera's turning on
  and off; off, it follows the character's heading.
- **Explore** (`EnterExplorationMode` @0040f3f2) hides the window for `ExploreModeWindow`, whose
  `EXW_CharInfoLabel` is eqstr 6681 "%1 [%2 %3] in %4" (`CExploreModeWnd::Activate` @00419d5d).
  `Activate` also runs `CXWnd::Bottom` (@00574a40) on `EXW_ExploreModeWindow3`, the hint box
  ("Click on a character..."). That box is in screen coordinates (`RelativePosition` false, at
  0, 420 in the XML), and `Bottom` moves it to x 0 and the screen's height (`CXWndManager`+0xc0;
  +0xbc is the width) less its own, the bottom left corner. Only `Activate` does this, so a resize
  while exploring leaves the box where it is (`FrontEnd::EnterExplorationMode`). Explore switches to
  the default camera (`CDisplay_SwitchToDefaultCameraMode`: `DAT_0063b8ec`, first person until F9's
  `CDisplay_ToggleView` changes it). `CreateExplorationModePlayers` stands the account's other
  characters round ours (`SetRoomLocationByIndex`: our class's room spot 4 up, then by index 20 out
  in y and x, 15 for a magician, 12 for a necromancer's first, facing us), each standing as in a
  zone and playing `DoClassRandomAnimation`'s picks, with their sounds (see Animations); ours plays
  no picks (`Render_MinWorld`) and walks under `ProcessControls`. Ours is
  `ProcessAnimation`'s, as in a zone (`SpawnActor`, driven by our movement): shuffling (`P03`,
  backwards turning the other way) while the keys turn it on the spot (the mouse's turn, with no
  turn speed, leaves what plays), crouching (`L08`) as a standing jump winds up (`ChangeStance`
  111), the jump held in the air till it lands or falls, walking and running at `1 + velocity / 2`,
  backwards backing up, swimming and treading water, and a fidget one time in four each second
  standing. Its `PlayAnimationTrack2` sounds go with it (`CDisplay_PlayAnimationSound`: footsteps
  at most every 500 ms, the jump's), and `CheckForUnderFloor`'s landing thump and the feet's and
  head's water sounds, heard from the camera (`SetListenerLocation`). The duck key needs a chat
  window (`ExecuteCmd` 10), so it does nothing here. Keys go to `ProcessNewUICharacterSelectKeys` (@00525a91): Escape leaves
  (`LeaveExplorationMode`), Enter (or the keypad's) enters the world, any other goes to
  `ProcessMovementKeys` and so `ExecuteCmd` for every command bound to it. Before `InitGameUI`
  there's no window, target or chat line for most of them; what works is the moves, Autorun,
  Jump, Run/walk, Look up and down (to 128), Center view, the zoom keys, F9's view, Toggle mouse
  look, the clip plane and a screenshot (`FrontEnd::ExploreCommand`). A left click
  on another character selects it (`CEverQuest::LeftClickedOnPlayer` by name), which leaves and comes
  back into explore mode with it (`SelectCharacter`); with nobody there, on a door,
  `CEverQuest_ClickedSwitch` uses it. `EQSwitch::UseSwitch` checks the reach as in a zone
  (`EQPlayer`'s constructor gives character select's players ids, `GenerateUniqueSpawnId`), and with
  `GameState` 1 there's no zone to ask: `SwitchWasOpened` (nothing held: a switch with no key, `+0x5e`
  -1, or one already open) and `ChangeState` at once, a shut one opening and any other closing
  (`ZoneDoors::UseHere`). load2's one door, `LOADDOOR300` (type 27), is a slab in the rogue's floor
  that slides open over a pit. Every character has its name sprite, drawn in the scene as the
  zone's are (`DrawNameLines`: depth tested, lit by the room's ambient + 0.4, `CharacterSelectView::SetNameSprites`).
- **The character buttons** select (`SelectCharacter`), or on an empty slot open character creation;
  `UpdateButtonNames` names the empty ones eqstr 1947 "Create a New Character". Up and Down are
  `SelectCharacter(1001)` and `(1000)`: the one before (from the first, the last filled slot) and
  the one after (past the last or onto an empty one, the first); none if the first slot is empty.
  On entering it's `SelectCharacter(1002)`: `[Defaults] LastCharSel`, else the first.
- **Nobody selected** (`SelectCharacter` with no valid character): the player stays as it looked
  (at first `initializeNetworkGame`'s human man) and is named eqstr 4000 "Newbie", a level 1
  warrior, in the warrior's room.
- **A zone that's unavailable** (`0x8005`) sets `DAT_0079831c`, and character select puts up eqstr
  1954 "That zone is unavailable." in the confirmation dialog (category 0x1d, 4 s).

The confirmation dialog is `CConfirmationDialog` (`ConfirmationDialogBox`, @00415a80): category 0x1d
shows OK alone, the rest Yes and No; it's centered, and its timeout answers No (unless category
0x20). Another one coming up answers the first No: ours with `FrontEnd::TellInGame`, over
`AskInGame`'s questions, Destroy's, the spellbook's, the loot window's NO DROP one and dropping's.

## 3D character select

`CEverQuest::DoCharacterSelection` renders a real zone behind the window. `frontend/charselect_view.cpp`
does the same, from these decompiled functions:

- **Zone:** 185 (`load2`) if `load2.s3d` exists, else 184 (`load`)
  (`CCharacterSelect::AlternateBackgroundAvailable` @0040f068).
- **Placement:** in `load2` each class has its own room (`CCharacterSelect_SetLocationByClass`
  @0040fa3a: warrior at /loc 600, 1475, -180, and so on). The character is dropped onto the floor
  below (`EQPlayer::PositionOnFloor`), facing north (heading 0).
- **Camera:** view 5 (`CEverQuest_SetupCharacterSelectCamera` @0053c7cd, `CDisplay_SetCCreateCamera`
  @0049fa4e, `CDisplay::DoCamAi`): 6 units out (7 for trolls, ogres and Iksar), at two thirds of
  eye height, looking level at the character, with a 90° view angle and the far plane at 5000. With
  Rotate checked (the default) the heading starts at 456 and turns 3 units every 50 ms.
- **Model:** the classic race models (`global_chr.s3d`, plus `global4_chr` for Iksar and `global7_chr`
  for Vah Shir), or the Luclin ones `UseLuclin*` picks (see Luclin player models), play their `P01` standing idle; races without one borrow another model's (the human
  female plays the wood elf female's). Face and armor materials from the character list swap the
  body textures (`HUMCH0201.BMP` is the chest in material 2, chain), and tints multiply them. A robe
  (chest 10 to 16, `CDisplay_SwapMaterial`) swaps in the robed body mesh (`HUM01_DMSPRITEDEF`) and its
  cloth (`CLK04` to `CLK10`, `ReplaceCloakMaterials`), an Erudite's hood (`CLKERM06` on `ERMHE00`)
  too: a CLK material whose fifth letter isn't a digit becomes `CLK<robe - 6>` and what follows its
  tag (`CLK0406`). An NPC of a player race wears its body texture from the chest to the feet
  (`EQPlayer::EQPlayer`), which is how a priest in texture 11 gets his robe. The primary and secondary
  are IT model numbers (`gequip*.s3d`): the primary hangs from the right hand's `R_POINT` bone, and the
  secondary from `L_POINT`, or from `SHIELD_POINT` on the forearm when it's a shield
  (`CDisplay_UpdateItemSlot2`, `IsShieldModel`). Models are scaled to their race's default height / 5 (`EQPlayer::SetHeights`), standing 3.125 x that over the floor.
- **Fog:** `DoCharacterSelection` sets the load zone's fog to 150..250 in grey 200, pushed out by
  `SetLocationByClass`'s clip plane (1.2; a druid's room 2.2), and darker in the rooms set at 23:00.
  The yon is the fog's end, so the other class rooms don't show through the sky.
- **Animations:** `CDisplay::Render_MinWorld` (@004abe54), every frame of character select and
  creation, runs `process_physics` and `MovePlayer` on every player in `pinstSpawnList` (out of
  explore mode only ours; exploring, the others too), so `CDisplay::ProcessAnimation` picks as in
  a zone: the idle, and standing still a fidget (`O01`) one time in four each second. Then
  `DoClassRandomAnimation` (@004abc6d) runs on everyone but an exploring us. When the spawn's
  actor+100 time is due it sets the next 5 to 15 seconds on (`RandNbr() % 11 + 5` seconds) and
  plays one of the class's picks once (`number_from_set`, `PlayAnimationTrack(pick, 1, 0, 1.0,
  1)`), unless it's already playing. While the face picker is up (`CFacePick`+0x19c) the pick
  is the idle, as is the old UI's creation close-up flag (`DAT_007f95a0`+0x19a2, 46). Not due,
  it asks for the idle with no restart, the same request `ProcessAnimation` makes. Every
  `PlayAnimationTrack2` plays `CDisplay_PlayAnimationSound`, so the picks' swings (`swing.wav`,
  `kick1.wav`, `impale.wav`...) are heard from the camera. Ours gives every character a
  `SpawnActor` and an `ActorSound` and hands the picks to the actor as the server's
  `OP_Animation` would be (`CharacterSelectView::Animate`, `AnimateOthers`,
  `ClassRandomAnimation`). Mixing in emotes is ours (see Custom changes). The old models' social
  animations (`S05`..`S28`) are in `global3_chr.s3d`, not `global_chr`, so character select
  loads it too.
- **Light:** `CEverQuest`'s constructor starts the zone's time type at 1, so the time of day passes:
  `SetLocationByClass` sets the hour (16, or 23 in the bard's, monk's, necromancer's, rogue's and
  wizard's rooms; `SetLoadZoneWeather` and the old load zone 24) and `SetSunLight`, which give the
  ambient light, the sun and the sky's brightness as in a zone (`frontend/day_light.cpp`). The zone is
  its baked light plus the ambient over its vertices' exposure; the character is lit as in a zone
  (its floor's exposure, the zone's lights). `SetAmbientLight` gives it its race's vision too:
  `SwitchModel`'s `SetHeights` runs `EQ_Character::InitInnates` on the PC for the selected race, and
  `DoCharacterSelection`'s `SetDefaultGameValues` sets the infravision and ultravision colors, so as in
  a zone the ambient rises to the vision's color and the world gets it as special ambient times
  1 - the exposure (the first call takes the exposure as it is, each later one moves it 0.01;
  ours: the character's floor), and infravision's glow is on in the 23:00 rooms and the old load zone's
  midnight (`CreatePlayerActor` gives it the explore mode characters too). `SelectCharacter` gives it a light
  (`CDisplay::CreateUserLight`: smlantern's color, radius 75), which `MovePlayer`'s `MoveLight`
  keeps 2 in front of it and 4 over its center and `EnterWorld` takes away.
- **Switches:** `CCharacterSelect::Activate` in load2 loads `load2_switches.dat`
  (`CEverQuest_LoadSwitchesNonAvatar` @005472a3), 0x90-byte records as `EQSwitch_DoorLoadingCode`
  reads them: the id at 0xc, the name at 0xd, the type at 0x1c and state at 0x1d, y, x, z, heading
  and incline (floats) at 0x34, inverted at 0x48, size at 0x60 and parameter at 0x62. It keeps those
  with a model and the particle effects (type 53): load2 has one door (`LOADDOOR300`, type 27, in
  the rogue's room) and eight `CRATEG` effects: smoke in the magician's pavilions
  (spells.eff records 101 and 102) and over the shaman's cauldron (103), faint as `tsmoke.bmp` is
  nearly black, and sparks (120, 122) in the enchanter's room.
  All rest open (inverted 1), so each starts within a few frames, by the same rules as a zone's (In
  the zone, the particle switches). Ours are drawn by the view's own `SpellEffects`
  (`CharacterSelectView::UpdateSwitches`).
- **The old load zone** (`SetCharacterPositionInSelectScreen`, without load2): `IsSpecialLocationRequired`
  (@0040f511: Dark Elves, Trolls, Ogres, Iksar, shadow knights, necromancers, deities 1, 3, 4, 201,
  203, 206) stand at y 0, x -315, z 6 with the yon at 400; the rest at 0, 0, 7 with it at 140.
- **Name:** `CDisplay::SetNameSpriteState` with the character select window up is
  `"%s [%d %s]\n%s"` (name, level, `GetClassDesc`, `GetFullZoneName`), tinted yellow and lit as in a
  zone (the ambient + 0.4), on the animated head point with the zone's lift, its first line's
  middle there (`NameSpriteHeadPoint`, `CharacterSelectView::AddNameTag`). Ours is drawn over the
  scene on the 2D canvas (`FrontEnd::DrawNameSprite`), not depth tested as the zone's.
  `GetFullZoneName` is the eqstr string, else `EQWorldData`'s long name (its `AddZone` calls, the
  first of an id kept; `core/zone_names.cpp`), else "Unknown Zone".
- **Field of view:** eqgfx reads `SetViewAngle(90)` in 512ths of a turn, so 63.3 degrees across.
  As a custom change, Zeal's `SetCameraLens` hook widens it in character select by the aspect ratio (88 degrees at
  16:9); character creation keeps that.

The renderer (`render/`) is a portable software rasterizer drawing into the same surface as the
front end, standing in for `eqgfx_dx8.dll`: perspective-correct textures with mipmaps and bilinear
filtering where they're magnified, masked and blended materials, vertex lighting, and strips
rasterized on worker threads. The sky is a background layer: it's drawn after the solid geometry,
only on pixels the zone left empty, and before translucent surfaces, so a hidden sky costs nothing.
At 1920x1080 a character select frame takes about 24-31 ms on a 4-core VM.

On Windows the views draw through Direct3D 11 instead (`frontend/win32_d3d11.cpp`, behind the same
`render::Renderer` interface). It keeps the software rasterizer's rules: the same lit vertex colors
and fog, masked texels under half alpha dropped, the sky only where nothing was drawn, and
translucent triangles sorted back to front. Depth is reversed (1 near, 0 far) for precision across a
zone. Textures are uploaded the first time they're drawn and freed with them, and so are a zone's
vertices (all its meshes in one buffer); each frame only sends the visible meshes' indices, grouped
by material into a draw call each. The vertex light is applied in the shader, so models and the sky
send their vertices once per frame rather than once per material, with tints as each batch's light. The 2D front end is
still drawn on the CPU into the canvas, which is blended over the 3D view each frame. The canvas's
top byte is how much of the view shows through: a GPU view sets its block to `0xff000000`, drawing
writes 0, and alpha blends and darkening scale it, so the chat backdrop and the SIDL windows
look the same as before. Text blends its coverage into the colors and takes as much off that byte. Name tags behind walls read the
depth buffer back a few frames late (the newest copy the GPU has finished, without waiting).
Only what was drawn on goes up: every draw marks the 64x16 tiles it touches in a `CanvasDirty`
(the text renderer each string's box), Finish clears only the tiles drawn on last frame (all
of its block when the block moved or the last frame didn't clear it), and Present uploads each run
of tiles drawn on this frame or the last (`UpdateSubresource`).
In the zone the 2D drawing is kept on the canvas from frame to frame (`frontend/retained_ui.cpp`):
nothing on it depends on the view, so what was drawn last frame is still right wherever nothing
would draw differently. Every piece (each window, the menus and tooltip, the Alt tooltips, the stat
card, the cursor) is first drawn into a `CanvasRecording`, which draws nothing but hashes every call
and its arguments; where a piece's hash or box changed (or it came or went), its old and new boxes
are cleared to the view and everything over them drawn again in order, clipped to them. Finish
leaves the block alone then. Not with the software renderer, under a dialog, or with the debug
menu's wireframe, wall or floor lines.

Things learned about the files:

- WLD x/y are the server's y/x (z is up; +x is north), checked against the EQEmu map `load2.map`.
- Bone tracks are 8 int16s a frame, as EQGfx's `processTransformationNode` reads them: a quaternion
  `{w, x, y, z}` / 16384, a shift / 256, and the bone's scale / 256 (unsigned), which multiplies down to
  its children's shifts, scales and meshes. It isn't the shift's denominator: the halfling, dwarf and
  gnome males' pelvis is 1.6 (410), without which they're two thirds the size of their females.
- BMP textures are used bottom-up (v = 0 is the bottom row); the zones' DDS textures (DXT1/3/5) are
  stored that way already.
- A bitmap (0x03) can carry two names. A second `<file>_LAYER` one (`t3dDefineBMInfoMIPMapped`) is
  drawn over the first by its alpha (see Luclin player models); `WldMaterial::layer` keeps it.
- **Render methods** (a material's (0x30) second word, `render::DescribeRenderMethod`): eqgfx reads
  them in `renderStaticMesh` and `renderPrimitive` as bits. 0 isn't drawn; the low two bits are 3 in
  every one drawn (`t3dRenderPartialScene` turns the scene to wireframe when user method 0's are
  2); 0x80 masked; 0x1000000 translucent at the 16ths in bits 16..19
  (`(n * 255) >> 4`: 4, 8 and 12 are 25, 50 and 75%), additive with 0x100000 (one to one, so the
  alpha doesn't count); 0x1c the lighting (4 a constant full intensity, 8 the material's constant,
  0x10 and 0x14 the lights); bits 8..15 0 untextured; 0x40000000 the vertices' colors, which
  `renderStaticMesh` and `renderMeshTriangles` set for any mesh that has them, whatever its
  lighting. A user-defined one (0x80000000 | n) goes through the render context's table of 0x2a,
  which `CDisplay::SetUserRender(0)` (@004afb6e) fills from `InitDDraw` and `StartWorldDisplay`
  (`t3dSetRenderContextUserDefinedRenderMethod`): 0x01 0x200557 (lit), 0x05 50%, 0x07 masked, 0x09
  25%, 0x0a 75%, 0x0b additive (fire, glass), 0x0d the sky dome, 0x0f the 50% cloud layers, 0x10
  the additive sun and moons, 0x12 full bright, 0x13 masked, 0x14 0x200473 (most of the models'),
  0x17 additive and full bright, 0x18 50% full bright (Justice's water, the blood sprite), 0x19
  masked full bright; 0x03 and 0x04 untextured; 0x1a..0x1e nothing; 0x1f..0x29 the 0x01..0x0b
  with the vertices' colors. `s3dSetMaterialDefRenderMethod` refuses one past the table, but the
  WLD loader (`createMaterialDefinitionFromFileContext`) sets it as it is (gequip's PIPE-MOUTH,
  0x80000031). The non-user methods are read as the same bits: the files use 0x553 and 0x54b, 0x4b
  and 0x53, and 0 (not drawn).
- **What draws a mesh:** with eqclient.ini's defaults (`UseTnL` and `UseUmbra` on) the zone's
  regions, placed objects and characters all go through eqgfx's TnL path (`renderVisibleEntities`
  @1007dea0: `renderStaticMesh` @10051cf0 and `renderDynamicMeshSprite` @10052320, each material
  through `renderMeshElement` @1006c7f0). It reads only the method's 0 (not drawn), 0x80 (masked),
  0x1000000 with bits 16..19 (50%, 25%, 75% as 0x80, 0x40, 0xc0 alpha) and 0x100000 (additive); a
  material with no bitmap isn't drawn, and one with a bitmap is drawn with it whatever bits 8..15
  say. Every vertex is lit by `calculateMeshLighting` (@1004cca0, @1004da40: the ambient, the
  lights, the mesh's own colors), never by the material's 0x1c. The untextured and constant
  intensity branches of `renderPrimitive` are its software path's (`renderMeshTriangles`,
  `renderStaticMesh` @10050e20 from the region-list `t3dRenderPartialScene` without Umbra). Ours
  follows the TnL path (`render::MaterialInfo`): `powar`'s eight 0x53 materials (its tunnels' walls
  and roof, `NTUNN01`..`03`, `ZEKWALL502*`) and `poinnovation`'s 0x80000004 `POITMMCHN05` are
  drawn textured, and the 16 materials with an untextured method and no bitmap (0x4b on gequip5's
  items, `hateplane_obj`'s statue and well, `soldungb`'s 0x80000003 `M0009`/`M0010`) aren't drawn.
  Full bright is ours (see Custom changes).
- **Two-sided materials:** the 0x30 fragment's first word (its flags), bit 1, is
  `s3dSetMaterialDefTwoSided` (`createMaterialDefinitionFromFileContext` @1002fc90; the material's
  +0x20). eqgfx culls back faces itself, a triangle at a time (`processDynamicMeshBackfaceCulling`
  @100498d0, `processMeshBackfaceCulling` @100490a0 and @100495c0, on the regions, objects and
  characters alike): a material without it draws only the faces toward the camera, blended,
  masked or not; one with it both (the back ones marked 2). Few have it (7 of pojustice_chr's 919:
  the Sentry of Justice's cloak and hood, `GOJHE0002_MDF`, is opaque and seen only from behind
  without it). What should show from both sides comes as two faces back to back: about a sixth of
  the blended and masked faces of Qeynos, Freeport, Kaladim, Faydark and Skyshrine have a reversed
  twin (the water's `W1`, `OW1`, `AGUA1`, `VEWATER1`; Faydark's bridge railings, `BRAILING1`, 2026
  of 2334), which drawn both sides blend twice and fight for depth. Ours: `WldMaterial::two_sided`
  alone.
- A masked texel is drawn at alpha 192 and over (`initializeRenderDeviceState`'s alpha reference), but
  16 and over for the textures of a file whose name has `_chr` or `equip` in it (`t3dLoadWorldFile`
  flags its bitmaps 0x80, and `flushSpecialEffects` uses 0x10 for them): the Luclin skirts' DXT5
  alpha is mostly 96..127. We draw at 128 and over, and load those files' masked textures as alpha
  0 or 255 by 16 (`TextureCache::SetMaskReference`).
- Our mipmaps average a masked texture's color over its opaque texels only. A texture with no opaque
  texel at all (vequip's DXT5 plate, alpha 0 throughout, on an opaque material) averages them all.
- Zone lighting is the `lights.wld` point lights (linear falloff) over a flat ambient, plus the meshes'
  small additive vertex colors. It's an approximation of the real client's lighting.
- TAKP's repacked `sky.s3d` names its filename table with CRC `0xFFFFFFFF` instead of `0x61580AC9`.

## Luclin player models

Each player race has a Luclin model besides its old one, chosen per race and sex
(`render/character_model.cpp`, from `CDisplay::InitWorld` @004a44f4 and the `CDisplay` appearance
functions):

- **Which:** `[Defaults] UseLuclin%sMale` / `%sFemale`, the race as `CDisplay_GetIniRaceName` names
  it (Human, Barbarian, Erudite, WoodElf, HighElf, DarkElf, HalfElf, Dwarf, Troll, Ogre, Halfling,
  Gnome, Iksar, VahShir). `CDisplay::GetNewPCIniFlag` (@004a42a3) takes T, t or 1 as on.
  `CDisplay::ShouldLoadNewPcModel` (@004a4361) loads the Vah Shir by its own key; anyone else only
  without `AllLuclinPcModelsOff` (which InitWorld sets itself under 129 MB of memory) and with the
  expansion flags (`DAT_007cf1f0`/`f4`, on with TAKP); ours goes by the keys alone (Left out). The
  Human's model loads for the Erudite's,
  the Wood Elf's for the High, Dark and Half Elf's of that sex: their Luclin models have no tracks of
  their own. So an Erudite's makes the Human of that sex Luclin too.
- **Loading order** (InitWorld): GEquip, GEquip8, GEquip2, GEquip5, GEquip4, GEquip3; for races 1..12,
  128 and 130 and each sex that loads, `global<tag>_chr2.s3d` then `global<tag>_chr.s3d`, and VEquip with
  a Luclin Vah Shir; Global5_chr2 and Global5_chr (the Luclin elementals, races 209..212) with
  `UseLuclinElementals`; LGEquip_amr2, LGEquip_amr, LGEquip2 and LGEquip with any other Luclin model;
  GEquip6 and Global7_chr (the low-poly Vah Shir) unless both Vah Shir keys are on; Global6_chr2,
  Global6_chr, Global4_chr, Global_chr; the `Global<n>_amr` Velious armor only with no other Luclin
  model or `LoadVeliousArmorsWithLuclin`; Global2_chr, Global3_chr. The world keeps the first
  definition of a name, so a loaded `globalhum_chr`'s `HUM_ACTORDEF` is the human, global4's
  barbarians beat global_chr's, and global6's skeleton (`SKE`, unless our `LoadOldSkeletons`) and
  `WOE` do too.
- **Recognized** by a `<tag>TUNIC_POINT_DAG` bone (`initializeHierarchicalSprite` @004d8cab sets the
  flag at `+0x3b0` of the model's animation info).
- **Animations:** tracks come in variants A..H, `<anim><variant><tag><bone>_TRACK`
  (`C01AHUMPEPELVIS_TRACK`). `mapCharacterPrefixToRaceCode` with the flag sends HU and ER to the
  Human of that sex, keeps BA's own, and sends BGM, TRI, ENA and SKE to HUM; the rest borrow as the old
  models do (DA, HI, HA... the Wood Elf's). `initializeHierarchicalSprite` loads each bone's A..H
  (and a plain track as A when there's no H). `PlayAnimationTrack` plays the variant in the player's
  byte at `+0x150`, which `EQPlayer::SetAnimVariation` (@005098d8) sets from what it holds, by
  `CDisplay_GetItemType` (@004aa22c: 0 nothing, 3 a shield IT200..300, 4 IT4, 5 IT61, 2 IT1, 2, 3, 5,
  7, 9, 16, 17... 62, 1 anything else): a secondary with a primary D, a secondary of type 4 H, a
  shield alone C, another secondary F; a primary alone of type 1 E, else B; nothing A. Without that
  variant `toggleAnimationState` tries B (A for B), then A. The Vah Shir male's A tracks of some
  combat moves (`C02A`, `C03A`...) hold the shield point turned round; with a shield it plays B.
  `PlayAnimationTrack2` swaps 50 (`S08`) and 62 (`S20`) on these models, and asked for the normal
  speed (1.0) plays their idles (`isStandingAnimation`: 32, 38, 71, 74), sitting down and getting
  up (`isAnimationSitOrStand`: 26, 72, 73) and a woman's walk (17) at half speed, and the socials
  at three quarters (the decompile's `isAnimationTypeRunning` is whether the animation's name in
  CDisplay's table starts with 'S'). Asked for another speed, a woman's walk goes at three
  quarters of it, and a skeleton's (race 60) walk and run at half in variant A. The old models'
  own: the horse (216) runs at 0.4 of the speed asked and plays the rest at half, and races 42
  and 120 of gender 2 all but their walk at half. Ours: `render::AnimationRate`, for the spawns
  (`SpawnActor::Play`) and our own model (`ZoneView::ChooseAnimation`, `PlayAnimation`).
- **Two textures:** a Luclin material's bitmap is its skin and a `<file>_LAYER` (`HUMCHSK01.DDS`,
  `HUMCH0101.DDS_LAYER`: the armor). `setRenderEffectState` mode 2 binds the layer in stage 1 and
  `t3dRenderSpecialEffects` draws the skin, then the layer modulated by the same vertex color and
  blended by its alpha (SRCALPHA, INVSRCALPHA). The light being the same, we blend the two once
  (`TextureCache::GetLayered`). The low-poly Vah Shir's materials are made that way too (its shirt,
  sash and trousers).
- **Materials:** the face byte is variant x 10 + face (`EQPlayer::GetBaseFaceNbr`), its materials
  `<tag>HE<variant><face><piece>_MDF` (`CDisplay_SwapFace`). Body parts are `<tag><part><material>`
  + pieces as before (the chest three, the hands and feet up to five). A Vah Shir's fur is its face, on
  every part, `<tag><part><material><face><piece>_MDF` (`CDisplay_SwapMaterial`'s `%02d%01d1_MDF`), and
  its tail (`TA`) goes with the legs, else `TA00`; both its models. A robe (10..16) on a Luclin model
  is its chest material, and `CDisplay::HandleMaterialEx` puts it on the arms and wrists too, in the
  chest's color; there's no robed body or `CLK` cloth. A material of 200 and up (`HandleMaterialEx`
  @004a2a7a) is plate's (3) on either kind of model, and on a Luclin one `CDisplay_UpdateItemSlot2`
  hangs `IT<material>` too, with no race's offset and no tint; but that returns before `ChangeDag`
  for every slot over 1 but the hands', so only the chest's shows (`CHEST_POINT_DAG`).
  `CDisplay_SetDefaultITAttachments` has no tunic, shoulders, gauntlets or boots for one.
- **Eyes** (`CDisplay_SetEyeMaterial`, `FindDefaultEyeMaterialIndexes`): `<tag>L_EYE_MDF` and
  `R_EYE` (a halfling man's `R_01`) become `CHR_EYE%03d_MDF` (lgequip), the color + 20 for a Dark Elf,
  100 Troll, 80 Ogre, 40 Iksar, 60 Vah Shir. `SwapFace` makes the right eye the left's (1 for 0 or
  0xFF), but 0xD1 for a human man's face 3 or a barbarian man's 6 and 0xCF for a dwarf man's 5 or a
  barbarian man's 4.
- **Armor pieces** (`CDisplay_SetDefaultITAttachments` @004a02e8): item models `IT<n + offset>` on the
  point bones `CDisplay_GetDagPointerByITS` names, tinted in the slot's color (`SetDagSpriteTint`, 0 is
  white). The offset (`CDisplay_GetRaceOffsetForAttachmentITs`): Human 360, Barbarian 540, Erudite 480,
  Wood Elf 240, High Elf 300, Dark Elf 180, Half Elf 60, Dwarf 120, Troll 660, Ogre 720, Halfling 780,
  Gnome 0, Iksar 420, Vah Shir 600, and 30 more for a woman. By material m:
  - head (`HEAD_POINT`): 5000 + m; 3 and 240 are 5028 (an Iksar's or Vah Shir's 5003), 241 is 5029, and a
    barbarian's anything over 2 is 5029. None on an Erudite in a robe (its hood).
  - chest: m 0..3 a tunic, 4010 + m on `TUNIC_POINT` (not a gnome woman's leather), and plate 6000 on
    `CHEST_POINT` too; a robe 4000..4006 on `TUNIC_POINT`.
  - arms (`SHOULDR`, `SHOULDL`) 7000 + 2m and the next; wrists (`GAUNTR`, `GAUNTL`) 8000 + 2m; feet
    (`LEGL`, `LEGR`) 9000 + 2m; legs a belt, 4020 + m on `PELVIS_POINT`. Under a robe, none of these.
  - Many numbers have no model (a human woman's chain tunic); `ChangeDag` then hangs nothing.
- **Hair and beard** (`CDisplay::SetFHEB`, `SetHairOrBeard`, `UpdateAppearance`): IT1000 + style on
  `HAIR_POINT`, IT2000 + style on `BEARD_POINT`, in the hair colors at 00602850 (24, B G R) when the color
  is one the race may have (`EQPlayer::GetAllowedHairColorIndexRange`: High Elf 4..17, Dark Elf 11..19,
  Troll and Ogre 0..23, Gnome 0..22, Iksar and Vah Shir 0, the rest 0..18). The hair goes when a helm
  hangs on `HEAD_POINT` (`SetDefaultITAttachments_DagColor`). A Vah Shir has them only with face 7 (its
  mane, helm or not); the low-poly Vah Shir with face 7 and no helm wears helm 1 (IT661, IT666) instead
  (`SwapFace` -> `SwapHead`).
- **Default hair** (`CDisplay::CreatePlayerActor` -> `EQPlayer::SetDefaultFacialFeaturesByFace(-1, 0, 0)`
  @005204ee): a Luclin model of a `LegalPlayerRace` (0..12, 128, 130) whose first eye color is 0xff (a
  character made with the old models, which leave the Luclin fields 0xff, and most NPCs) has its hair
  and beard reset to none (a Vah Shir with face 7: hair style 0). With `HasAttachedHair` 1 (all but
  the Erudite, Iksar, Vah Shir, and troll and ogre men) it gets hair style 0 in the race's first
  allowed color; a dwarf man also beard 0 in that color. The face stays. With the third argument 1
  (character creation, the face picker) it picks them at random instead.
- **How the pieces move:** each is a hierarchical sprite whose skeleton mirrors the body's (a tunic's
  `NULL` -> `PEPELVIS` -> `CHCHEST`, thighs and `ROBEPOINT` bones; hair's `HEHAIR1`, `HEHAIR2`).
  `CDisplay::UpdateAttachmentAnimations` plays on each of its bones but the root the body's current
  track for the bone of the same name (the body track's first seven characters, `C01AHUM`, + the bone's
  name after the item's tag). We add those bones to the model's skeleton under the point, each playing
  the body bone's frames (`WldSkeleton::Bone::animation_bone`).
- **Bones** (`CDisplay_UpdateDAGPointers`): the head is `<tag>HEHEAD_DAG` and `DagHead` its
  `HEAD_POINT_DAG`; then the `TUNIC`, `HAIR`, `BEARD`, `CHEST`, `GAUNTL`/`R`, `SHOULDL`/`R`, `LEGL`/`R`
  and `PELVIS` points and `CHCHEST1`, `CHCHEST2`.
- **Packets:** `Spawn_Struct` bytes 21..26 are haircolor, beardcolor, eyecolor1, eyecolor2, hairstyle
  and beard, `ServerZoneEntry_Struct` 341..346, and `CharacterSelect_Struct` has them [10] each at
  1560..1610.

## Horses

A summoned horse is an NPC of its own: the zone's `Client::SummonHorse` spawns race 216 named
`<rider>`s_Mount00` where the rider stands (the `horses` table's race, gender, texture and
`mountspeed`, sent as its run speed: 0.75..1.75; its walk speed comes as 0.68), and never moves
it; the client puts the rider on it. Ported in `frontend/mounts.*` (who's on what) and
`frontend/zone_view.cpp` (riding), checked through replays of a horse summoned with the GM's
`#castspell 2866` (Summon Horse, `SumHorseBrFast`): ours, and another player's walking on one.

- **Getting on** (`EQPlayer::MakeRiderMountUp` @0051fcf5, from `EQPlayer::EQPlayer` for every new
  NPC and `CEverQuest_CreateInitialActors` as the zone loads): a horse with no Rider, its name
  over 8 letters with `` `s_Mount `` in it, is the mount of the spawn named as it is less its last
  10 letters (`EQPlayer_get_player`, `stricmp`, us too). `EQ_Character::ProcessAffects` tries
  again for us each 6 s with a buff of SPA 113 (0x71) and no Mount: `%s`s_Mount` through
  `EQPlayer_get_player_partial_name` (both `trimName`d, the shortest name that starts so).
- **`EQPlayer::MountEQPlayer`** (@0051fd83): off any other horse first. Then, without a Luclin
  player model loaded (CDisplay+0xa0, set by `InitWorld` for any but the Vah Shir's), the horse
  only takes the rider as its `Rider`. With one, a horse takes a rider whose model is an old one
  (`EQPlayer::HasInvalidRiderTexture` @0051fca6: the model's +0x3b0, 1 for a Luclin model) as its
  `Rider` too, and `ChangeHeight`s to the rider's height; then `CDisplay_AttachPlayerToPlayerDag`
  (@004b079f) hangs the rider's model on the horse's `<tag>RIDER_DAG` (`HSMRIDER_DAG`,
  `HSNRIDER_DAG`), which fails for an old model or an untextured horse
  (`EQPlayer::IsUntexturedHorse` @0051fc6d: drawn as `HUM_ACTORDEF`, the horse models in
  `global5_chr` not loaded: they come only with `UseLuclinElementals`). Failing, for us: "You must
  have both the Horse Models and your current Luclin Character Model enabled to ride a horse."
  (eqstr 5524, color 13) and the SPA 113 buff off, which tells the zone (it takes the horse away).
  Done, the rider's `Mount` and the horse's `Rider` are set, and for us `pinstCharSpawn` is the
  horse, both speeds 0, and `CameraHeightOffset` x 0.85. A rider on a boat (`AttachedEntity`) has the
  horse brought to where they are, as the zone put it where they were in the world
  (`ZoneView::StartRiding`, and `UpdateSpawns` for others'). Something that isn't race 216 would be
  hung from its `DagRightPoint` with no change of `pinstCharSpawn`; nothing is: every mount a TAKP
  spell summons is a 216.
- **Unseen horses** (`CDisplay::UpdatePlayerVisibility` @004af894, `msg_eq_netplayer`'s
  `ForceInvisible`): an untextured horse, and a horse whose `Rider` has an old model. Ours aren't
  drawn (`ZoneView::SetHiddenSpawns`), so they have no name, take no click and aren't in view for
  targeting.
- **Invisible spawns** (`UpdatePlayerVisibility`, each frame from `RealRender_World`): every spawn
  of body type 0x40 or under (`TargetType`) that `CDisplay_IsInvisible` says is invisible to us
  isn't drawn, ourselves included (no exception for the local player: invisible without seeing
  invisible, our model goes in the chase views too), and a rider's pass sets its `Mount`'s actor
  to the rider's visibility. A horse is newer than its rider and new spawns go at the head of
  `pinstSpawnList`, so the rider's pass comes after the horse's own and the horse follows its
  rider. Ours: `FrontEnd`'s frame puts them in `ZoneView::SetHiddenSpawns` (the horse by
  `Mounts::MountOf`) and `SetSelfHidden`. The same pass hides a spawn gone quiet: a living (HP
  over 0) player, or an NPC on the move, but races 72, 73 and 141, whose last word is over 12 s old
  (`ActorInfo`+0x19c+0xc: stamped by its spawn packet, `msg_eq_netplayer`, by each position update,
  `ProcessUpdateStats`, which stamps a rider's `Mount` too, and by `SetupEQPlayers` as the zone
  loads; a rider goes by its `Mount`'s). A standing NPC is stamped every frame, so never, and our own
  horse (`pinstCharSpawn`) is stamped by `RealRender_World`. A spawn whose last update carried
  `ProcessUpdateStats`' vehicle marker ('B' at +2 and +4, `0x12345678` at +11: `IsMovingTimer` 1)
  is never hidden; EQMacEmu never sends it. EQMacEmu sends each player's position to the others
  every 9 s for this (`Client::Process`' `position_timer`: "if not done, other clients see this
  char disappear after 10-12 seconds"). The same 12 s keep a quiet spawn from being clicked
  (`EQ_3DView_MouseUp`), targeted by Tab (`GetNearestPlayerInView`) or moved (`RealRender_World`
  skips its `process_physics` and `MovePlayer` but for a standing NPC and race 72). Ours:
  `ZoneSpawn::updated_ms` (and the horse's) in `FrontEnd`'s frame, the spawn and its horse into
  `SetHiddenSpawns`, which takes them out of clicks and Tab too, and `SpawnActor::Step` (see How
  they move).
- **A rider's height** (`EQPlayer::ChangeHeight` @0050c160): the height, `SetHeights` and the
  actor's scale, then the same for its `Mount`, and on down. `MountEQPlayer` and a `/height` or
  size change (`msg_stat_change` 0x1d) both go through it, so a horse is always as tall as its
  rider. Ours sizes a ridden horse by its rider each frame and builds its model again when that
  changes the size (`ZoneView::UpdateSpawns`, `DriveHorse`).
- **The old models' horse** follows from that: no horse is seen, the buff stays (unless some
  Luclin model is on and the rider's isn't), the rider has no Mount and goes on as before (own
  speeds, no acceleration, speed buffs counting: `eqspa_movement_rate` leaves out the positive ones
  only with a Mount), and /dismount says 13285. The zone counts a client with a horse id as
  meditating while it's still and not attacking (`client_mods.cpp`), whatever the model; its horse
  NPC stays unseen where it was summoned. The zone's own comments call this `AllLuclinPcModelsOff`'s
  horse bug (the levitated rider's z then right, and the buff not taken off under water: that's
  `headEnvironmentChange` on a `pinstCharSpawn` with a Rider, which an old model never has).
- **Riding ourselves** (`pinstCharSpawn` the horse): `CEverQuest::ProcessControls` drives it with
  its walk and run speeds (`MovementBackward/ForwardSpeedMultiplier`) through
  `EQPlayer::SetAccel` (@00520074), which with a `Rider` gets to the speed asked 0.02 a tick
  faster or 0.03 slower (0 to 1.75 in about 4.4 s, back down in 3), turns at most 8 a tick (12
  on foot), strafes standing still at a quarter (`Zeal_strafe_speed` x 0.25 with a Rider), takes
  no encumbrance; `DoMainLoop` and `ExecuteCmd`'s jump do nothing on race 216; `process_physics`
  gives the horse only our snares (its `MovementSpeedModifier` ours under 0, else 0). Our
  `OP_ClientUpdate` is the horse's (every 300 ms, under our id) with z its floor plus our
  `ModelHeightOffset`: the same as ours on foot, the horse being as tall as we are.
  `EQPlayer::headEnvironmentChange` (@0050bcac) on it, its head going into or out of water, takes
  the SPA 113 buff off. Ours in `PlayerMovement::SetMounted` and `ZoneView::StartRiding`,
  `DriveHorse`, `StopRiding`.
- **Riders** (`process_physics`): on the horse's `RIDER_DAG` (its world place, or the horse's
  position plus its `ModelHeightOffset` + 1 without one) with the horse's heading and no motion.
  `CDisplay::PlayAnimationTrack2` plays P09 (74) in place of any standing animation, L10 (78)
  while the horse goes its run speed or faster (`MovementForwardSpeedMultiplier <= MovementSpeed`);
  others (casting, attacks) still play. On a horse itself it sets `StandingState` 100 and `Pitch`
  64, and an actor pitched down past -25 (its `ViewActor` pitch 256..487) back to -25, the rider's
  too (we never pitch a horse's actor). `process_physics` zeroes an NPC's `Pitch` each tick (not
  race 108), so our horse swims level whatever we look at; `ProcessControls` sees the 64 left by
  the last frame's animation, so swimming forward the horse `DoSwimJump`s as if looking up
  (`PlayerMovement::Step`). Its riding skill's `EQ_PC_CheckSkillImprove` is the empty one. Another's horse goes where its rider's updates put it
  (`ProcessUpdateStats` @004dbcf5 moves a spawn's Mount, and a spawn with a Rider and no Mount takes
  no update of its own). Ours in `ZoneView::UpdateSpawns` and `SpawnActor::Ride` and `Drive`.
- **Getting off** (`EQPlayer::Dismount` @0051ff5f): the horse stops, `pinstCharSpawn` is us,
  `SetHeights`; we're where the saddle was (we put the feet on the floor under it). Its callers:
  /dismount, `EQPlayer::ChangeStance` (@0050be3c: sitting refused on a Mount; lying down, feign
  death, gets off and takes our buff off), `EQPlayer::Dismount2` (@00508152, from `~EQPlayer`: a
  spawn going takes its rider off, and gets off what it rides) and `do_change_form` (an illusion:
  off before the new form, then the horse's `MakeRiderMountUp` puts the rider back, which
  `MountEQPlayer` refuses a form with an old model, with 5524 and our buff off).
  `Mounts::ChangeFormOff` and `ChangeFormOn`.
- **On a horse** otherwise: hunger and thirst say "You and your mount are hungry." / "thirsty."
  (12486, 12484); `TakeFallDamage` takes none under 200; the spell book opens without sitting
  (`ChangeStance` 110 refused) and scribes and memorizes from it (`CSpellBookWnd::WndNotification`),
  forgetting only with the horse still (`HandleRightClickOnSpell`); Target nearest NPC passes over a
  horse with a Rider (`GetNearestPlayerInView`'s third argument) and `ExecuteCmd` 29 hands a horse's
  target to its Rider; `UseSkill` allows only its few skills (see Skills and abilities);
  `IsCharacterMeditating` is a Mount standing still and not attacking.

## Boats

The zone's boats are NPCs of races 72 (ship), 73 (launch), 114 (ghost ship) and 141 (a rowboat),
`isSpecialRace_allBoatTypes` (@004f30be). Ships and launches sail their grids (the quests flip spawn
conditions as they arrive) and `MovePC` whoever is on board to the next zone at the end; rowboats
sit still until someone takes the helm. Ported in `frontend/vehicle.h`, `frontend/zone_view.cpp`
(`UpdateSpawns`, `UpdateBoatShapes`, `PlaceOnVehicle`, `SteerStep`), `frontend/player_movement.*`,
`frontend/spawn_actor.*` and `FrontEnd::VehiclePassageOfTime`; checked through replays (`boats`)
of a Lake Rathetear rowboat and a Stormbreaker spawned with `#npctypespawn 770`.

- **Models:** a boat's `<tag>_ACTORDEF` is a mesh, not a skeleton: `SHIP` and `LAUNCH` in the
  zones' own `_chr.s3d` (butcher, erudnext, erudsxing, freporte, qeynos, oot, timorous...), `GSP`
  (the ghost ship) in `oot_chr`, `BOAT` in `global_chr`. `CreatePlayerActor` makes any actor of it
  (`r3dCreateActorEx`), scaled by `SetHeights` as any spawn (size / 5) with its origin at the
  spawn's position. `EQPlayer::GetActorTag` gives race 72 no gender letter but race 73's men an
  `M` (`LAUNCHM`, which no file has: a gender 0 launch falls back, as in eqgame). We build them in
  `CharacterModels::BuildStatic`: the `_DMSPRITEDEF` on one bone, and its polygons without the
  passable flag (0x10) as its solid triangles.
- **Solid, and attached** (`CDisplay_IsCollisionValid` @004b36ba): eqgfx's collision calls it for
  each actor met; an `EQPlayer` actor of a boat race is solid, and the one colliding takes it as
  its ActorInfo `AttachedEntity` (+0x190). `DoFloorCheck` clears that before each floor check
  (`GetPlayerFloorHeight`'s drop), so `AttachedEntity` is the boat under our feet. Our sweep and
  floor drop meet the boats' triangles (`ZoneScene::SetActor`, posed each frame for the boats
  within their bounding radius + 100 of us, and for those farther off with a spawn by them that's
  near enough the camera to be moved); a boat's own floor check leaves them out. A rider's floor
  check goes down past the horse to the deck, so it has the boat too, as its horse has.
- **Carried** (`vehicle_premove` @0054d664, `vehicle_postmove` @0054d7a9): around every move of a
  boat (`process_physics`, `ProcessUpdateStats`' `unpack_physics` of its update, `MovePlayer`),
  whatever has it as `AttachedEntity` goes into the boat's frame (minus its position, turned back
  by its heading and pitch) and out again from where it is after: position, heading, pitch and
  `MovementSpeedX/Y/Z` all go along. We move the boats first each frame and carry us and the
  spawns standing on them by the heading alone: a boat's `ViewActorPitch` is always 0
  (`UnPackNetPlayer` zeroes it, and only a rider's, `process_physics`, and our death's set it).
  `CDisplay::RealRender_World` moves `pinstCharSpawn`'s `AttachedEntity` (the boat we're on) first, every frame, and but for
  race 141 holds its z where the frame found it through `process_physics` and `MovePlayer`
  (`MovementSpeedZ` and `Pitch` 0), then leaves it out of the other spawns' pass
  (`SpawnActor::HoldAsOurBoat`).
- **`SavePC` and `SavePCForce` on a boat**: with the profile's boat set (and
  `CEverQuest_IHaveTicket` @00535ec3, which always says 1), the spawn
  `EQPlayer_get_player_partial_name` finds for its stripped name: `vehicle_premove` of it,
  `ZoneEnter` and the heading from our `Position` (so the boat's frame), `vehicle_postmove`; no such
  spawn clears the boat ("Unable to find EQPlayer for vehicle"). During `IFoundMyVehicle`'s wait
  (`DAT_007ce44d`) neither touches `ZoneEnter` (`ZoneSession::PrepareSave`, `vehicle_frame`,
  `ZoneView::ToVehicleFrame`).
- **Boarding** (`EQ_Character::DoPassageOfTime`, each 1000 ms of ActorInfo's `LastTick`): on a
  boat, its name goes into `EQ_Character`+0xcb4 (the profile's `boat` @3256) and, the first time,
  `OP_BoardBoat` (0x41bb) with the name, `strlen + 4` bytes (the zone takes 8 to 32: it sets
  `BoatID` and `m_pp.boat`, and fades levitation). Off one, a counter (`DAT_0063db20`) counts the
  seconds; at its second the name is cleared and, if we'd boarded (`DAT_0063db2c`), `OP_LeaveBoat`
  (0x41bc, no body). Both statics outlive zoning.
- **Zoning in on one** (`CEverQuest::DoMainLoop` @0053df6e, with the profile's boat set):
  `CEverQuest_StripShipName` (digits and `#` out) and `EQPlayer_get_player_partial_name` find it;
  then `ZoneEnter` (the profile's position, our center) and heading are taken in the boat's frame
  (`vehicle_postmove`, `SavePC` keeping it so on a boat), and `GetPlayerFloorHeight` from 1 over
  that must land on the boat; else "Bad vehicle coords: CENTER", the boat's center 25 up; else
  "Still can't set vehicle", `MoveLocalPlayerToSafeCoords` (@004b459c: the zone's safe point, the
  boat name cleared). EQMacEmu sends the world position `MovePC` gave, which misses, so the
  boat's center + 25 is where we come in. No such boat: `IFoundMyVehicle` sends
  `MSG_LOCATE_VEHICLE` (0x200e) with the name and waits up to 60 s for 0x40a2, inside
  `DoMainLoop` before it asks for the zone's spawns: nothing but `ProcessMBox` runs, so the
  loading screen stays. 0x40a2 is {char boat[64], u32 zone @0x40}: the boat's stripped name the
  same as ours (any case), `MoveToZone(zone, "vehicle_xfr", 0, 2)`. EQMacEmu answers neither (its
  `SendToBoat` already sends us to the safe point when the boat isn't up), and after 60 s it's the
  safe point. Ours waits in the zone with the loading screen up (`ZoneLoading`), no movement, no
  position updates and no `DoPassageOfTime` boat check, the zone's messages handled.
- **`msg_vehicle_reset`** (0x414a, `MSG_VEHICLE_RESET`, no body; @004de593,
  `ZoneView::VehicleReset`): us when we're on a boat (`AttachedEntity`), and `pinstCharSpawn` when
  it's something else on one (the Eye of Zomm we walk), each to the zone's safe point on the floor
  there (`Position.z` the floor's + `MHO`). EQMacEmu doesn't send it.
- **The helm** of a race 141 boat that's an NPC (`CEverQuest::RightClickedOnPlayer` and
  `EQ_3DView_MouseUp`): the right button on the boat we stand on sends `OP_ControlBoat` (0x4126,
  {u16 boat, u8 1, u8}); on the one we steer, {boat, 0} and `pinstCharSpawn` is us again, the boat
  stopped. The zone answers yes with the same packet (`Client::Handle_OP_ControlBoat`: the boat's
  target is who has it; "In use" otherwise); `HandleWorldMessage`'s 0x4126 with 1 makes the boat
  `pinstCharSpawn` and, for race 141, says 1407 ("You have the helm captain."). `ProcessControls`
  lets go the same way once we're off the boat we steer. Steering, the keys move the boat
  (`ProcessControls` on `pinstCharSpawn`: its run or walk speed forward, its walk speed back,
  turning up to 3 a tick, race 141's cap where ours is 12 and a horse's 8; with mouse look,
  `procMouse` turns the boat too, a frame's count held to 3, and doesn't pitch) through `process_physics` without gravity (0.625, halved moving, and
  0.8 of the speed), and `MovePlayer`'s race 141 branch checks 6 ahead (11 behind backing up):
  the floor there (`GetPlayerFloorHeight`, its own height with none), nothing solid on the way from
  where it was (a sphere of 2), and `GetEnvironment` over that floor not dry; else the move and turn
  are undone and the boat stops. `DoMainLoop` sends its `OP_ClientUpdate` with its own id (300 ms
  apart, flagged by a turn of 2 or a speed change of 0.2 and every second); EQMacEmu moves the boat
  when the id is the client's `BoatID`. `SetHeights` gives race 141 levitation (`SetNoGrav(2)`,
  `LevitationSize` 4, `LevitationMovementModifier` 0.005); the ships no gravity. `process_physics`'
  levitating branch for it (`BoatLevitation`, in `SpawnActor::Physics` and `ZoneView::SteerStep`):
  across and up kept 0.625 a frame with 0.8 of the push; `CDisplay::FindZoneTopZ` (@004b3e35:
  from `ActorInfo`'s Z up a tenth at a time while the environment stays the same, the water's top;
  dry or past 3000, the floor) under it, and `Position.z` past 15 over that sinks 0.1 a tick (past
  30 0.2 and past 60 0.3, those two 0.05 more moving), down to 0.4 over it 0.1 a tick; then each frame
  `Position.z` goes `sin(LevitationMovementCounter) * 0.005` a tick and the counter 4 more (from
  1, back to 0 past 0x200). A Lake Rathetear rowboat's spawn (z -44) is 0.24 over the lake and
  stays. The chase camera goes through boats as eqgame's does: `DoCamAi`'s
  `s3dCollideSphereWithWorld` (mode 3, `LAB_004b3926`) passes over every actor whose user data is
  an `EQPlayer` (3) or 1, and takes only meshes (definition 0x2e).

## Character creation

Clicking an empty slot ("Create New Character") opens `CharacterCreation` from
`EQUI_CharacterCreate.xml` over the character select scene, as `CEverQuest::DoNewCharacterCreation`
(@0053ae99) does. `frontend/charcreate.cpp` ports `CCharacterCreation`:

- Four screens behind Back and Next: race, class, abilities, name, face and gender; deity; starting
  city; and the welcome text. `ActivateScreen` lays them out for the screen size. The first screen
  puts race and class at the left edge, the name panel at the top center and the abilities at the
  right edge; the others are 640x440 and centered.
- Opening the screen picks a random race, gender, face and class, like `Activate`. A race picks a new
  random face and class; a class resets the stats, deity and city to the first allowed ones (humans
  and half elves get a random city among the allowed ones, as the real client does).
- Abilities start at the race's base plus the class's bonus (green), which comes out of 50 points;
  each can go 25 over that, 150 at most. The stat's name button puts everything left into it. Next
  insists the points are spent and the name is 4 to 15 letters.
- Get Name is the client's own `CreateName`: syllables by race plus a feminine ending for women. The
  name is sent as a capital followed by lower case, the only form world approves.
- Set Face opens `FacePickWindow` (`CFacePick`) with the camera close on the face: camera view 3,
  `CDisplay_SetCCreateCamera(100)`'s distance and height (`FacePick::CloseUpCamera`) and
  `CFacePick::Activate`'s 1.5 more, at our heading, level at the eye plus the height, facing us, the
  lens left at 90. The table is a Luclin model's when the Luclin models are on (CDisplay+0x94) and
  the actor is one (its +0x3b0): 1.8 out at the eye, a human man 1.4, a barbarian 2.1, an Erudite
  woman 2.0, a dark elf 1.6, a half elf 1.7, a dwarf woman 1.6 and a dwarf man 0.25 lower, a troll
  0.5 lower (a woman 2.2 out, 0.3 lower), an ogre 3.5 (a woman 3.8), a gnome 1.5 at 0.1 lower, an
  Iksar 2.35 at 0.1 up (a woman 2.1), a Vah Shir 2.5 (a man 0.1 lower). An old model's: 1.5 for a
  man, an Erudite or a high elf, else 1.3; a dwarf, halfling or gnome 2.5 for a man, else 1.5; a
  troll or ogre 4 (a troll woman 3) and 1 lower; an Iksar 2.5 at 0.5 up; a Vah Shir 2.4; the
  rest 0.5 lower but a man. In character creation (`GameState` 2) `DoCamAi` keeps the height as it
  is (the game's 0..30 is `GameState` 5's). While the picker is on the hair (`+0x19c` 2),
  `DoNewCharacterCreation`'s 50 ms step calls `SetCCreateCamera(2)`: the lens at 70
  (`SetViewAngle(0x46)`, back to 90 as the picker closes, `SetCCreateCamera(0)`), the table's
  distance without Activate's 1.5, and with hair of the model's own (`HasAttachedHair` 1) 1.2 more
  for a human man or an ogre woman (else 0.5) and the camera going round the head 1.5 a step;
  without, facing us. Its rows show for
  what the model has (TAKP's `SetDefaultFacialFeaturesByFace__` @0041a1bf, `ShowFacialFeatureUI`):
  the face always; on a Luclin model the eyes, the hair and its color (`HasAttachedHair`), the beard
  and its color (`HasAttachedBeard`) and a Barbarian's woad. The old models show the face alone.
  Each row's buttons step its feature (`CycleThroughFHEB` @0041a8d0) on until the model takes one
  (`CDisplay::SetFHEB`, `SetFHEB_Color`): hair and beard styles are IT1000 + n and IT2000 + n plus the
  race's offset on the hair and beard points, eye colors CHR_EYE<n + the race's>_MDF, hair colors
  `GetAllowedHairColorIndexRange`'s, and an Erudite's hair, an elf's or dwarf woman's beard and the
  woad are the face's variant (its tens). Random is `SetDefaultFacialFeaturesByFace(-1, 1, 1)`;
  Accept keeps the model's features, Cancel puts the new character's back.
- `RandomizeFacialFeatures` (on a race, gender or opening) rolls a face 0..7 and the features on the
  model before it changes race, so they're the old race's; `SetLoadZonePlayerLocation` then gives
  the new model the new character's. `FinalizeNewPCAndSendToWorld` sends a Luclin model's features
  (`CharCreate_Struct` 5422..5427: hair color, beard color, eye colors, hair style, beard) and the
  model's face (5428).
- Next on the last screen sends `OP_ApproveName` and, once it's approved, `OP_CharacterCreate` with
  what `EQ_PC::InitPlayerStart` fills in: the start zone, the spawn y/x/z and heading, and all five
  bind points (`CreationRules::Start`). World copies them as sent, so a client that sends only the
  zone starts new characters at 0, 0, 0, bound there. Character select then opens on the new
  character.

The rules are built into `core/creation_rules.cpp`: which classes a race can be, race base stats,
class bonus points, allowed deities and cities, and `CreateName`'s syllables. The tables were taken
once from TAKP's eqgame.exe and checked to give the same answer as the exe's for every race, class,
deity, city and server type. As in the exe, Erudite shadow knights, necromancers and Cazic Thule
need `paineel.s3d` in the EQ folder. `GetCharCreateText`, which picks the welcome text's strings by
race, class, deity and city through about a thousand lines of branches, is a table of string ids
instead. It was generated by compiling the decompiled function and running it for every allowed
combination. Every race, class, deity and start zone combination the client allows matches world's
`char_create_combinations` table (all 317; the server's extra rows are Berserkers, which this client
doesn't know).

Its messages are the confirmation dialog's with OK (category 0x1d): 5 s, and 45 s for the name's
(`HandleNameApprovalResponse`: "Name is not valid." back on the first screen, the wait for approval,
the rejection).

## In the zone

`frontend/zone_view.cpp` is the world display `CDisplay::StartWorldDisplay` (@004a849e) sets up once
`OP_NewZone` is in, loaded on a background thread while the zone handshake carries on:

- **Zone:** `<zone>.s3d`, the objects `objects.wld` places from `<zone>_obj.s3d`, and the `lights.wld`
  point lights, the same loader as character select.
- **Fog and far plane:** `CEverQuest::HandleWorldMessage` copies `OP_NewZone` into `instEQZoneInfo`. A
  zone without fog gets grey fog from 500 to 600, and the clip range is at least 50.
  `CEverQuest::SetTimedFog` and `CDisplay::SetFog` use `fog_minclip[0]` to `fog_maxclip[0]` in the zone's
  fog color, and the yon (far plane) is the fog's end. Past it you see the sky, or the fog color.
- **The fog in water, lava and slime** (`FogInLiquid` in `frontend/day_light.*`, `ZoneView::SetCameraFog`):
  `DoCamAi` keeps the environment of the camera's region (`GetEnvironment`, `DAT_0063b7c8`; the camera's,
  not our head's), and in one `SetTimedFog` puts its own range in place of the zone's and the weather's,
  with no Clip Plane in it: water (5) 0 to 100, slime (6), lava (7) and VWater (8) 0 to 50, W2 (9) 90 to
  100, W3 (10) 0 to 400. `SetAmbientLight` (@004b234b) makes the color: the liquid's, each channel times
  the ambient's, the exposure of the floor under us (followed, as vision's) and the ambient's average,
  held to 1..254. Water is (24, 57, 0), slime (57, 57, 0), lava (255, 0, 0), VWater (0, 0, 125), W2 (200, 0,
  0) and W3 (179, 193, 227); with infravision or ultravision water is (24, 57, 37) and W2 (49, 52, 62), and
  no channel is under the same made of the world's special ambient. So it's dark green in water by day,
  and all but black at night, under a roof or in a zone with no time of day. The ambient light itself
  doesn't change. There's no sky when it ends within 101 (all but W3). A thunder clap's flash takes
  water's end to 90 and W2's and W3's range to the zone's, and is passed over in lava and VWater.
- **Sky:** only when the zone's `sky` isn't 0 and the yon is at least 101, as `RealRender_World` checks
  (`sky.s3d` `LAYER<sky>1` / `LAYER<sky>3`). It dims with the time of day (below).
- **Our character:** dressed from `OP_ZoneEntry` (`ServerZoneEntry_Struct`, 356 bytes, not encrypted):
  race, gender, face, the nine equipment materials and tints, the hair, beard and eye colors (for a
  Luclin model), and the size the model is scaled to. The
  server's z is the model's center, `size / 5 * 3.125` over the feet (`Mob::CalcZOffset`). The feet go there
  and then settle onto the floor right below. Headings in the profile and `OP_ZoneEntry` are 0..512;
  spawn packets send them as a byte (0..256).
- **Camera views:** eqgame has five (`Zeal_camera_view`), which F9 (`CDisplay_ToggleView`
  @004adc80) steps through, 4 going back to 0: 0 first person, 1 overhead, 2 the chase camera, 3 and
  4 the user cameras. `CDisplay_default_camera` (@004a3b4b) fills their table, 7 floats a view from
  0x799688 (`ZoneView::CameraSetup`): distance, heading (0..512), height, bearing (0 faces our
  heading, else looks at us), pitch (512ths; 0.001 looks at us), the lens angle F9 gives it, and a
  user flag (the zoom, slide and mouse move it). English (`DAT_00799770` 0): view 0 {0, 0, 0, 0, 0,
  110, 0}, 1 {0, 0, 25, 0, -100, 90, 0}, 2 {0, 0, 0, 0, 0, 90, 1}, 3 {30, 192, 15, 0.001, 0.001, 90,
  1}, 4 {82, 277, 18, 0.001, 0.001, 90, 1}; other locales give view 2 8.44, 3.06 and -17.52.
  `CEverQuest_loadOptions` reads views 3 and 4 from `eqOptions1.opt` (ours: `[Camera]`), and
  `CEverQuest_saveOptions` writes them, which F9 does as it leaves either. The view, F9's last
  (`DAT_0063b8ec`, which `CDisplay_SwitchToDefaultCameraMode` puts back) and the lens are globals,
  kept from zone to zone; both views start at 0. The wheel doesn't change F9's last, so coming to,
  going home dead and closing `/facepick` go back to F9's view, not the wheel's.
- **Field of view:** `CDisplay::SetViewAngle` sets the lens (CDisplay+0x2890), which
  `t3dSetCameraLens` halves and eqgfx's `setupCameraTransformations` reads in 512ths of a turn, the
  tangent across the screen's width: 90 is 63.3 degrees across, 110 is 77.3 (widened past 4:3,
  ours, see Custom changes; `render::LensFov`). F9 sets the new view's angle from the table; coming
  round to 0 with SPA 87 (magnification) on us, that total is the angle. With `Drunkness` 70 and
  over, F9 and `EQ_Character::DoPassageOfTime` keep us in first person at 110 + the drunkenness -
  70. `EQ_PC::PrepareForRepop` (going home dead) sets the angle of the view we're in, the overhead
  one. Nothing else does: entering the world keeps character select's 90 until F9 changes it, and
  the wheel's switches between 0 and 2 keep whatever's set.
- **Camera:** a chase camera behind and above the character, looking at their head. It comes in when a
  wall or the floor is in the way (tested over a box around the camera, so surfaces it backs into at a
  shallow angle don't cut into the view), and hides the model once it's inside them. The wheel (ours,
  see Custom changes) zooms from first person out to 200 units, `DoCamAi`'s limit: out of first person into the chase camera, and
  back in past 3 units. Holding the right button turns the character with the mouse and tilts the view
  (the character first turns to where the camera looks); holding the left button in the chase view
  circles the camera around them, and running brings it back behind. Both buttons run forward. While a
  drag holds the mouse the cursor is hidden and kept where the drag started. Page Up/Down tilt it.
  This chase camera is ours: eqgame's view 2 (`DoCamAi`) sits the distance plus `ModelHeightOffset`
  behind us along our heading at the eye plus its height, pitched by its pitch (0, level), the
  mouse's up and down moving its height and turning its pitch to look at us (`procMouse`).
  Knocked out or dead, eqgame puts the camera in
  its view 1 (`EQPlayer::KnockedOut`, `CEverQuest_ReportDeath_ClearOutRentables`), and
  `CDisplay_SwitchToDefaultCameraMode` puts F9's view back after.
- **Overhead and user cameras** (`CDisplay::DoCamAi_handle_mouselook` @004db384, views 1, 3 and 4):
  in the game (GameState 5) it first keeps the view's distance 2..200 (0 stays 0) and its height
  0..30. The camera goes the distance out from our center along the view's heading (a world heading:
  turning doesn't move it), at our eye (`Position.z - ModelHeightOffset + CameraHeightOffset`) plus
  the height, as far as `s3dCollideSphereWithWorld` lets it come from our center (ours: five lines side
  by side, the middle and the corners of a box 1.6 by 1.2, `ZoneView::CameraReach`). It faces our
  heading (bearing 0) or us (`get_bearing`), pitched by the view's pitch, or at our center for 0.001.
  View 1, distance 0 and height 25, is 25 straight up from the eye, facing our heading and 70°
  down. `ProcessControls` moves the view's table with the keys held, in frame units
  (`_DAT_007d01dc`): Zoom in and out (0x12, 0x13) 2 a unit, a view with the user flag, no nearer
  than our `ModelHeightOffset` and no farther than 400; Raise and Lower camera (0x6f, 0x70) the
  height 1 a unit, any view but 0; Tether-slide camera right and left (0x71, 0x72) the heading 12 a
  unit, a user-flag view; Pitch camera up and down (0x73, 0x74) the pitch 8 a unit, any view but 0,
  to 128 either way. `CEverQuest_procMouse` with mouse look (the right button held), the sensitivity
  `_DAT_0079858a` (4 by default): in views 3 and 4 the mouse's left and right move the heading (at
  most twice the sensitivity a move) and don't turn us, and up and down the distance (half the
  sensitivity, no nearer than 3; in water type 5, the pitch instead); in view 1 left and right turn
  us and up and down the pitch (0.3 of the sensitivity). In first person it turns us by the mouse's
  move, at most 10 times the sensitivity (a speed: `MovementSpeedHeading`), and pitches by it, at most
  4 times (512ths of a turn); so the sensitivity is only how fast a move may go. On a horse (race
  216) the turn's held to 8 and the rider's `Pitch` kept to -64 (45° down; the keys still reach
  -128); at a race 141's helm the boat turns, held to 3, and the mouse doesn't pitch. Invert Y Axis
  (`DAT_007985e8`) turns up and down over in every view. Ours hold a move to those limits
  (`FrontEnd::MouseLook`, the chase view too), but how far a pixel goes under them is ours (0.6 of a
  512th turned, 0.25 degrees pitched, at the sensitivity's 4 and scaled by it: Custom changes),
  and a move is a mouse message rather than a frame's (see Left out). On a horse and at a helm the turn waits for the frame and is held to 8 or 3 times its
  ticks (`ZoneView::Turn`, `MouseLookPitch`), the top speed of the keys there. Ours leave our chase camera (view 2) out
  of the camera keys. The wheel (`HandleMouseWheelZoom` @00546f3f, from `ProcessMouseEvent` once a
  frame the wheel moved) does nothing in views 1, 3 and 4. Out of first person it goes to view 2 at
  distance 0, then 3 farther each time to 100; in, 3 nearer to 0 (and 2 off view 2's bearing), and
  at 0 back to first person, each step at once. Ours is Zeal's camera zoom instead (`camera_mods`:
  `handle_mouse_wheel`, `update_desired_zoom`, `interpolate_zoom`): a notch moves where the chase
  camera is headed 5, from 5 to 100; out of first person it comes back where it was headed last;
  in under 5 is first person; out of a level first person it looks from a little above, as F9 starts
  it; and the camera glides there, 0.3 of the way a 60th of a second
  (`ZoneView::Zoom`, `GlideZoom`).
- **The options' Mouse page** (`InitKeyboardAssignments` @0042a82e, `MousePageWndNotification`
  @0042c2d6, `OptionsWindow::SyncMousePage`): Invert Y Axis (`DAT_00798b10`), Look Spring
  (`DAT_00798b14`) and Mouse Look (`DAT_00798b18`, on by default) check boxes, and the sensitivity
  (`DAT_00798b0c`, 4; `loadOptions` makes it 4 outside 1..8) less 1 on an 8 tick slider, its label
  the slider's value * 100 / 7. Set as the window's made and the page picked; anything on it runs
  saveOptions. Mouse Look off, `CEverQuest_RMouseDown` (@0054699d) doesn't start mouse look; the
  right button still clicks. Look Spring (`ProcessControls`): in first person out of mouse look, with
  neither look key held, the pitch goes 10 (of 512) a frame back to level.
- **First person** (view 0) puts the camera at the head bone
  (`ActorInfo::DagHeadPoint`) only for a combat swing (animations 1..11), riding (`Mount`),
  sitting (P02, 0x21) or kneeling (P05, 0x24); otherwise, dead (D05) included, at
  `Position.z - ModelHeightOffset + CameraHeightOffset`, the standing eye.
- **Moving** (`frontend/player_movement.cpp`), ported from `CEverQuest::ProcessControls` (@0053f337) and
  `process_physics` (@0054d964): Up/W runs (or walks: Ctrl+R, `/walk`, `/run`) at the zone entry's
  `runspeed` (0.7) or `walkspeed` (0.46), Down/S backs up at the walk speed, Left/A and Right/D turn,
  speeding up by one a frame to 12 heading units a tick. Holding the right button, left and right strafe
  instead: half the run (or walk) speed to the side on top of the forward push, so running and strafing
  is about 12% faster, or the full speed standing still. Time runs in 50 ms ticks: on the ground the
  velocity is `v * 0.625 + push * 0.8` (`MovementFriction1/2`), in the air there's no push and it keeps
  0.99, and gravity is `OP_NewZone`'s. The real client damps once a frame, so it stops quicker the
  faster it draws; we play like it does at 60 frames a second. That's about 30 units a second running,
  and the walk and run animations play at `1 + velocity / 2` (`ProcessAnimation`). Space jumps
  (`1.65 * JumpHeightModifier`, 1.35, plus a push of 1 along the heading) and sends `OP_Jump`. A
  press on the ground arms a jump 1.5 s after the last one, for half a second: moving forward jumps
  at once (`L03`); standing still crouches first (`ChangeStance` 111, `L08`, sent as
  `OP_SpawnAppearance`), then jumps straight up (`L04`); backing up calls it off and leaves us
  crouched (`DAT_007985f8` cleared in stance 111). Duck (ExecuteCmd 10, in control of ourselves,
  not as races 142, 143 or a ridden horse 216, nor while a jump winds up) changes standing to
  ducking (111) and back (`ZoneView::Duck`, `StandUp`). Crouched, `ProcessControls` moves us at
  half the walk speed forward and back, as sneaking does, and a jump stands us up. A press must
  never be read on a frame where no time passed. The Windows loop timed frames with
  `GetTickCount64`, whose 16 ms steps did that at vsync rates, so it uses `steady_clock`.
  Sitting, `ProcessControls` takes no movement keys or Space and the right button doesn't turn us
  (nor in any stance but standing, 100, and crouching, 111).
- **Flying and levitating** (our `LevitationState`, `ZoneSpawn::fly_mode` of `Self()`, applied by
  `PlayerMovement::SetLevitation` as `EQPlayer::SetNoGrav` @0052094c does): the zone entry's
  `flymode` (byte 270: a GM's `#flymode`, or 2 under a levitation), `msg_stat_change`'s
  `OP_SpawnAppearance` 0x13 on us (id 0 or ours; our horse too), `EQ_Character::Levitate` (2) and
  `RemovePCAffectex` (0, no levitation left), and `IDied` (0). Any state but 0 takes gravity away
  (3 only in water, `bodyEnvironmentChange`) and the jumps, and `process_physics` then keeps 0.625
  of the motion a frame with 0.8 of the push, up and down too, so looking up or down while moving
  flies that way. Levitating (2), looking up doesn't take us up out of water (down it does); in
  water it has water's damping; past 15 over the top of what's under us (`FindZoneTopZ`) we sink
  toward it (0.1 a tick, past 30 0.2, past 60 0.3, 0.05 more moving); and it bobs:
  `Position.z` goes `sin(LevitationMovementCounter) * 0.1` a tick, the counter (1 from `SetNoGrav(2)`)
  16 more a frame (`EQPMInfo`'s `LevitationSize` and `LevitationMovementModifier`). Ours keeps the
  bob's pace at 60 frames a second, as the drunken stagger's, and our own step down onto slopes
  only with gravity.
  Forward stands us up from sitting, closing the spellbook, and we move off at once while getting
  up (`P02` backwards) plays out. In first person the view follows the head bone down and up.
  `EQPlayer::ChangeStance` (@0050be3c) plays animation 36 (`P05`) kneeling (105), 16 (`D05`, held)
  lying (115, feign death), 33 (`P02`) sitting; to 100 it plays 36 backwards from kneeling, 24
  (`L08`) backwards from crouching, nothing from 102, else 33 backwards.
- **Collision** (`frontend/player_movement.cpp`, `render/zone_scene.cpp`), as `CDisplay::MovePlayer`
  (@00504765) does it: the body (`ModelHeightOffset`, `MHO`, 5/8 of the height, over the feet) is
  lifted by a step height (`MHO * 0.75`, 5.4375 at most; barbarians, trolls and ogres `MHO * 0.5`;
  none ducking, which a standing jump's wind-up is), and the actor's sphere there sweeps from where we
  were to where the velocity takes us (`s3dCollideActorWithWorld` into eqgfx's
  `s3dCollideSphereWithWorld`), then once more along the surface it met with what was left
  (`...AlongUnitDirection`). `CreatePlayerActor` makes a player's sphere `MHO * 0.5` across, times
  1.5 for dwarves and halflings, 0.9 trolls, 0.8 ogres, 2 gnomes (a human: 1.875, its bottom 4.7 over
  the feet). `DoFloorCheck` then drops a sphere `MHO * 0.25` across from half a unit over the lifted
  center (`GetPlayerFloorHeight`), the lift comes off, and `PutPlayerOnFloor` raises the feet onto
  that floor. `GetPlayerFloorHeight` finding nothing (-1e27: no surface down to -32767, or the
  start outside every region) leaves `ActorInfo` Z, the last floor, as it was: the feet are held up
  at it, or fall to it from above (`PlayerMovement::m_floor_z`). So anything lower than the sphere's bottom is walked onto in a step, and a swimmer
  whose body is at the surface comes out onto a bank up to about a unit over the water. The walls
  never touch the velocity (`MovementSpeedX/Y`): pressed against a ledge we run in place, and a jump
  or `DoSwimJump` carries us over once the sphere clears it. Ours: up to three slides in a corner
  (eqgame does one), and keeping the feet on the floor walking down slopes and steps.
  `CDisplay::CanIFitHere` (@0050453a) then checks where the move took us, or it's undone and
  `MovementSpeedX/Y/Z` go to 0: the floor (`GetPlayerFloorHeight` from 0.5 under `Position.z`,
  the body's center) and the ceiling (`GetCeilingHeight` @004b3b8a: a 0.5 sphere swept up from
  the center to 32767, kept as `ZCeiling`) must leave the body room plus 0.5: the `MHO` ducking
  (`StandingState` 111), three times it for a horse with a `Rider`, EQPlayer+0xf8 when it's over 0
  (`SetHeights` makes it 0.75 of the `MHO` for races 36 and 91, 0 for the rest), else twice the
  `MHO`. It looks only at `pinstCharSpawn`; anything else always fits. No room sets `DAT_00798572` with `DAT_00798574` 2 s on; with it set and past
  then, room to stand stands a duck up (`ChangeStance(100)`). `EQPlayer::ChangeStance` from 111
  to 100 checks it standing and also wants `ZCeiling` an `MHO` over the center, else stays
  ducking. As the floor check is its first step, a move to where there's no floor at all is undone.
  Before it, a move whose lifted center is outside every region (`s3dGetRegionNumberFromWorldAndXYZ`
  0) is undone the same way. After the floor, a move that left our height as it was (within 0.001)
  holds `MovementSpeedZ` to -1 if it was falling faster. A horse with a `Rider` takes
  `LAB_004b3848` for its collision callback in place of `LAB_004b37d9`: both pass over a corpse
  (Type over 1), an actor not drawn and a spawn quiet for 12 s, and the horse's also over its own
  `Rider`; only the solid spawns (the boats) are in our collision, so nothing changes for us. A
  rider itself (`ActorInfo`'s `Mount`), races 72, 73, 114 and 141, and body types over 0x40 take no
  collision in `MovePlayer` at all.
- **Under the world** (`CDisplay::CheckForUnderFloor` @004b479e, from `process_physics` after the
  landing; `FrontEnd::UnderTheWorld`): our feet (our horse's, riding) under the zone's underworld,
  `NewZone_Struct`'s `underworld` at 504 (`instEQZoneInfo`+0x1f8, `DAT_0079897c`; -40000 from
  `CEverQuest::CEverQuest` until a zone's, -3000 at character select). EQMacEmu's zone table has
  real ones (North Qeynos -404, the Plane of Sky -2030). In the Plane of Sky (zone 71)
  `CDisplay_DoTeleport(player, " ", 11)` first: the teleport table's index 11 (a horse is turned
  down). Else `OP_SafePoint` (0x4024, 0x10 bytes: u16 spawn id, 2 unset, f32 y, x, z of its
  center; EQMacEmu's `Handle_OP_SafePoint` does nothing), "Player is beneath the world in %1 at
  %2, %3, %4, moving to safe point." (eqstr 1279: the zone's full name, `%.3f` each, y first;
  `CEverQuest_dsp_chat`) and `CDisplay_MoveLocalPlayerToSafeCoords`. Checked on a replay
  (`frontend_preview ... fall`).
- **`CDisplay_MoveLocalPlayerToSafeCoords`** (@004b459c; `ZoneView::MoveToSafePoint`): `Position`
  the safe point (our center), `MovementSpeed`, `X/Y/Z` and `Heading` 0, the climb
  (`ActorInfo`+0x189) and `AttachedEntity` and the touched switch cleared, the profile's boat
  (+0xcb4) and `ZoneEnter` there, and Z from `GetPlayerFloorHeight` 1 over it. Then
  `pinstCharSpawn` too when it's something else on a boat or with a Rider: our horse (ours is our
  movement already) or the Eye of Zomm we walk (`m_drive_walker`). `Position.z` stays at the safe
  point's and the next frames fall to that floor (`PlayerMovement::PutAt`).
- **Tilt** (`CDisplay_SetPlayerPitchType` @004a2cdd, from `CreatePlayerActor` and every
  `EQPlayer::ChangeStance`; `SurfacePitchType`, `SurfaceTilt` in `frontend/spawn_actor.cpp`): it
  sets the actor's `t3dSetActorSurfacePitchType` (actor +0x10c), which eqgfx's
  `updateActorOrientationAfterCollision` (@10001b60) applies after each floor collision from the
  floor's normal `n`: 1 upright, 2 pitched by `asin` of the rise along the heading (side
  `s = n x (cos h, sin h, 0)` normalized; pitch `asin(s.x * n.y - s.y * n.x)`), 3 also rolled by
  `asin(s.z)`; with no floor met, upright. `t3dCalculateCoefficientsFromHeadingPitchRoll` makes it
  the heading about z, the pitch about y negated, then the roll about x. Lying (115) and dead
  (120) are type 3; by race, 3 for 22, 31, 36-38, 57, 80, 84, 91, 129, 145, 149, 201, 203, 223,
  233, 244, 246, 259, 276, 281, 302, 316, 326, 327, and 2 for 14, 16, 41-43, 48-50, 63, 76, 83,
  87, 107, 119-122, 124, 135, 158, 196, 199, 200, 206, 216, 217, 221, 232, 241, 245, 273, 280,
  282, 287, 297, 304, 305, 314, 319, 321; the rest 1. Our floor normal is the floor drop's
  sphere contact; a spawn's is the floor triangle's under it.
- **Water** (`render/zone_regions.cpp`): `<zone>.wld`'s BSP tree (0x21) finds the region (0x22) a point
  is in (`t3dGetRegionNumberFromWorldAndXYZ`: back when `n . p < -d`), and the region groups (0x29) say
  what regions are. A group's type is its name, or its user data when the name is under 20 characters
  (classic zones: `Z0002_ZONE` with `WTN__01258...`). `CDisplay::GetEnvironment` reads the first known
  prefix: `DR` dry, `WT` water, `SL` slime, `LA` lava, `VW`, `W2`, `W3` (types 0, 5..10). `MovePlayer`
  samples the feet (+0.25), the body (`ModelHeightOffset`, the server's z) and the eyes when their
  region changes. The body's is `SwimmingWaterType`, which `process_physics` swims in: gravity still
  pulls, but across `v * 0.95 + push * 0.025` and up and down `v * 0.2 + speed * sin(pitch) * 0.8`
  (lava, slime and `VW`: 0.94, 0.02, 0.15), so you swim where you look at about half the push, and
  sink slowly when you stop. `ProcessControls` adds a hundredth of the swimming skill (the profile's
  skills at 2988) to the forward speed and gives none backwards; swimming forward looking up does
  `DoSwimJump` (at most every 1.5 s, where it isn't water ahead: `MovementSpeedZ += 3 x 2.5 x 1.35` and
  a push of 0.5) to climb out. The look pitch is the view's tilt from where each camera starts. In water
  we play `P06` swimming (at `1 + velocity / 2`) or `L09` treading water, and so do other spawns whose
  body is in water.
- **A region's sphere and PVS** (0x22, as eqgfx's `createSphereListObject` @1002ea60 reads it;
  `WldFile::ReadRegionMap`, `ZoneRegions::VisibleRegions`): after the name and flags, nine words
  (all 0 in TAKP's zones but the one at +32, a count of 28-byte entries that follow), a u16 count
  and the PVS (that many words, or bytes when flags & 0x80), then with flags & 1 the bounding
  sphere {x, y, z, radius}. `s3dDecodePVSForRegion` (@100283b0) gives the regions it can see:
  flags & 0x20 a word list (top bits 0 skip the low 14; 0x4000 skip bits 7..13 then take 0..6;
  0x8000 take 7..13 then skip 0..6; 0xc000 take the low 14), flags & 0x80 a byte list (0x3f and
  0xff followed by a word: skip, take; else by the top bits, 0x00 skip the low 6, 0x40 skip bits
  3..5 then take 0..2, 0x80 take 3..5 then skip 0..2, 0xc0 take the low 6), else the regions
  themselves in order with the region put in among them. All of Oasis's 1718 regions decode in
  order, within the zone, each seeing itself (`parser_tests`).
- **Teleports from the zone** (`OP_RequestClientZoneChange`, 0x414d, MSG_TELEPORT_PC: {u32 zone, float
  y, x, z, heading, u32 type}; EQMacEmu's `MovePC`, so `#goto`, `#zone`, `#summon`, a boat's
  arrival): `HandleWorldMessage` goes on only if `<short name>.s3d` is there
  (`GetZoneNameFromIndex`, `DoesFileExist`), then `CDisplay::DoTeleportB` (@004b43e1): nothing when
  we've no control of ourselves (`StandingState` 0x66) or are linkdead (`EQPlayer`+0x108, Zeal's and
  MQ2's `IsLinkDead`), else in this zone we're put there (999999
  and a heading of 513 keep ours), off any boat, onto the floor; another zone is `MoveToZone(zone,
  "MSG_TELEPORT_PC", 0, type)`, the type going as `OP_ZoneChange`'s reason, which EQMacEmu needs
  non-zero to send us where it saved (zone points use 0). `FrontEnd::DoTeleportB`; the console
  client follows one to another zone the same way.
- **Zone lines:** a feet region with `TP` at 3 (`DRNTP...`) is one; `MovePlayer` calls
  `CDisplay_DoTeleport` as the feet step into it. The type holds the zone (5 digits), then y, x, z (6
  each) and the heading (3); zone 255 makes the y an index into `OP_SendZonepoints` (Rivervale's lines
  are 98 and 99). A line into the same zone moves us (999999 and a heading of 513 keep ours), with the
  client's adjustments between Freeport East and the Ocean of Tears and two Qeynos lines. Otherwise
  `CEverQuest::MoveToZone_2`: `OP_ZoneChange` (name, zone, reason 0; 10 going home dead, see Combat)
  and wait for its answer
  (`IsZoneAvailable`); on success "LOADING, PLEASE WAIT..." (12387, chat color 13, red),
  `OP_DeleteSpawn` with our id, and the zone
  answers `OP_LogoutReply` and drops us. Then world again with the zoning flag at 192 in
  `OP_SendLoginInfo`: it answers `OP_EnterWorld` with the character in the game, we enter as it, and it
  sends the next zone's address. The chat carries over. `FrontEnd::MoveToZone` and `ZoneRefused`:
  `MoveToZone_2` asks nothing in stance 102; `IsZoneAvailable` (@00545e59) turns down Paineel (75)
  without `paineel.s3d` in the folder itself ("You may not zone there, you do not have the required
  files.", 12384, color 13) before asking; a deity 20000 character is turned down whatever the
  zone answers. Turned down, dead (StunnedState 4) or with an apostrophe in our name (the function
  at @00546057, mislabeled `strlen`: 1 for a null name or one with a `'`) logs out (Combat, below);
  else the answer's message in color 13: -7 252, -2 5049, -3 5050, -6 5052, -1 5051; any other,
  the zone we're in decides: one the zone table doesn't know 12386 (color 13), one whose
  `GetMinLevel` (@00523f42: `AddZone`'s last argument for a zone with flag 0x100000, 46 for the
  planes and PoP, 65 for the Plane of Time; `ZoneMinLevel`) is over our level 12385 (in
  `dsp_chat`'s color), else nothing. Then off any boat (+0xcb4), to the zone's safe point
  (`CDisplay_MoveLocalPlayerToSafeCoords`, `ZoneEnter` there too) and `SavePC(0, 1, 0x20)`.
- **Doors and switches** (`frontend/zone_doors.cpp`, the client's `EQSwitch`): levers, lifts, traps and
  the like are all "doors". `OP_SpawnDoor` is a u16 count and the 44-byte `Door_Struct`s deflated; each
  is the actor `<name>_ACTORDEF` from `<zone>_obj.s3d`, scaled to its size / 100, turned to its heading and
  tilted by its incline (eqgfx takes these as a placement's heading and pitch, `createActorFromFileContext`).
  Types 50 (pressure plates), 54, and 57 with an incline of 1 (teleporters) are invisible, and 53 has no
  model. `EQSwitch_UpdateDoorStates` moves them each frame in 50 ms ticks by type: 0-8 swing a quarter
  turn at 8 a tick (5-7 the other way), 10-27 slide sideways, 30/35/40/130 tip over, 59-81 and the traps
  rise or sink (lifts go their parameter's distance at 0.45 a tick), 100-107 spin, and one left open
  closes by itself after `GetSwitchStateChangeTime` (10 s for types 0 and 5, 20 s for most). A left
  click on one (the first door the ray from the camera hits before the zone) is `EQSwitch::UseSwitch`:
  nothing while it moves, "You can't reach that, get closer." (1462) beyond a quarter of its radius +
  our height + 20, else `OP_ClickDoor` (8 bytes: id, a byte, skill i16, item u16, our spawn id). What
  goes with the click is `CEverQuest_ClickedSwitch`'s (@00547034): a trap (`GetSwitchDamage` over 0)
  sends our Disarm Traps skill (`HasSkill(17)`) and item 0xffff whatever we hold, and does nothing
  with a skill under 1 or 254 (`EQSwitch_GetSwitchDamage2`); otherwise the cursor's item id (0xffff
  for none), with our Pick Lock skill (`HasSkill(35)`) for lockpicks (common, item type 12), the
  item's `HouseLockID` (Item_Struct @284) for item type 39, and 0 for a key (33), a container, a
  book or anything else. `UseSwitch` caps the skill at 0xfe. Type 39 on a door of type 56 also sends
  0x410f (MSG_REQ_HOUSELOCK), Sony's housing, which isn't ours. The lock's answer is the zone's.
  The zone answers everyone with `OP_MoveDoor {id, state}` (2 opening, 3 closing), which is
  `ChangeState`. A door is solid where it stands, so closed doors block, lifts carry, and the camera
  stops at them. Our own floor drop (`GetPlayerFloorHeight`) goes by `CDisplay_IsCollisionValid`,
  which takes only switches of 8..59 and 78..114 (70 only in zone 59) but the plates (50, 51) for
  floors: a swinging door (0..7) opening onto us passes through rather than lifting us, as do the
  portcullises and gates (60..77); the lifts are 54 and 59. The sideways sweep's callback (@0050418b)
  takes every switch, and the spawns' `GetFloorHeight` (no player) every door
  (`frontend/zone_doors.cpp`, `ZoneDoors::PlayerFloor`, `FrontEnd::WorldClick`). The invisible ones
  are in the scene too (not drawn, not clicked, nothing to walk into); `CDisplay_IsCollisionValid` (@004b36ba,
  the floor checks' callback) makes 54 and 57 floors and the plates (50, 51) and traps (115 up)
  not.
  - **Walking onto one:** `GetPlayerFloorHeight`'s sweep calls `CDisplay_IsCollisionValid` for what
    it meets; a switch of type 8..59 or 78 and up (70 only in zone 59) whose contact is under our
    Height + 2 goes in ActorInfo+0x1c4, the last one met. What's compared is how far the sphere's
    center goes before it touches (`detectSphereCollision`'s length times the fraction), so a floor
    can be the sphere's radius (`ModelHeightOffset` / 4) farther down than that.
    `CDisplay::MovePlayer` then calls `EQPlayer::TouchingSwitch` (@0050b7ac) for us alone, riding
    too: `RealRender_World` moves the horse (whose touched switch is dropped) and then us, from the
    saddle (`process_physics` puts a rider's `Position` on the horse's RIDER_DAG), which that radius
    just brings within reach of the ground. It has
    ActorInfo+0x164+8 as the last touch's time: a trap that's gone off (state 4) does nothing; type
    35 a second after the last, 49 times in 100, `UseSwitch(0, 0, 0)` (no spawn, so no reach
    check, item 0); a teleporter (57) two seconds after the last, as a player, `UseSwitch(us, the
    cursor's item)` if `GetTeleportTableEntryByID` of its parameter names a zone whose `.s3d` we
    have; a plate (50), as a player, shut `UseSwitch(us, 0xffff)` (each frame until the zone's
    `OP_MoveDoor` opens it), open longer than its close time since the last touch shut on the spot;
    a trap (115 and up) a second after touching the same trap (0.4 s for one that closes in under
    1 s), `IWasHit` with `GetSwitchDamage` and type 0xfd, which for us only ends invisibility (SPA
    12, 28, 29), hiding and sneaking: the zone does the damage. Ours: `ZoneScene::DoorsUnder` from
    half a unit over our sphere, the lowest qualifying surface at or over our floor
    (`ZoneDoors::TouchedSwitch`, `Touching`, `FrontEnd::SwitchTouched`).
  - **The teleport table** (`DAT_007f7c80`, `ZoneDoors::Teleport`) is one for the zone lines of zone
    255 (`GetTPCoordsFromIndex` @0052459f) and the teleporters (`GetTeleportTableEntryByID`
    @004f2afa), each taking the first entry of an index (a signed 16 bits). `OP_SendZonepoints` of
    1 to 127 entries replaces it (@00524560), so a teleporter whose parameter is one of the zone's
    points goes by touch. Before that, `msg_teleport_index` (@004f1e5b, from `StartWorldDisplay`)
    reads `<zone>_tp.txt` from the EQ folder: a header line, then `id^y^x^z^heading^zone` lines
    (fields split by `^`, `copyStringUntilDelimiter`) to the first empty one. Missing, it sleeps a
    second and keeps the last table (ours keeps it without the sleep); empty, eqgame exits. TAKP's
    folder has no `_tp.txt` file: its table is the zone's. Character select's own two entries
    (`CCharacterSelect::Activate`) aren't ours.
  - **The particle switches** (53, no actor): `EQSwitch_UpdateDoorStates` first sets the state by
    the hour (`UpdateDoorStateBasedOnWorldTime` @004a3023, from the incline, EQSwitch+0x30: 1 open
    from 5 to 18, 2 shut then and open otherwise; its +0xcf check on the 2's isn't known), then an
    open one with a parameter of 1..255 and nothing made yet gets `DoParticleEffect(2, spells.eff
    record param, pinstLocalPlayer, 0, 0, at the switch, 0, 43200000)` (emitters only, no sprites;
    kind 0 still goes on our hands, as `DoParticleEffect` binds those to the actor whatever the
    place), and a shut one's are destroyed (1000 ms; ours stop making particles,
    `SpellEffects::StopTagged`). It tries again each frame until our actor is in. Then, as any switch
    (`CDisplay_ProcessSwitches`), one out of its resting state goes back after
    `GetSwitchStateChangeTime`, 1 ms here, or never with EQSwitch+0x4a set; on its way open or shut
    (2, 3) it's there at once. It keeps the state it comes with (no `ResetSwitchPosition`).
  - `EQSwitch::InitializeSwitchColors` (@005214f2) runs only for a switch made from nothing (neither
    a record nor a packet), which nothing in eqgame does: not for the zone's or a `_switches.dat`'s.
- **Position updates:** `OP_ClientUpdate` as `pack_physics` packs it (the speed * 10, the heading in
  256ths, its change per tick, y/x/z*10, and the velocities in 16ths per tick). `ProcessControls` flags an
  update when the heading moves 2 or the speed 0.2, `DoPassageOfTime` every second, and `DoMainLoop` sends
  at most every 150 ms and stops repeating an unchanged update after 6.
- **Other spawns:** each race's model is `EQPlayer::GetActorTag`'s (`render/actor_tags.cpp`, the client's
  race table): `<tag>_ACTORDEF` from `global*_chr.s3d`, `<zone>_chr.s3d` or `<zone>_chr2.s3d`, else
  `HUF_ACTORDEF` for a woman and `HUM_ACTORDEF` for anyone else (`CreatePlayerActor`; race 75 is
  only the Luclin elementals' own fallback), so a gender 0 launch (`LAUNCHM`) is a human. In Grieg's
  End (zone 163) a race 20 spawn is given a race at random as its
  model's made (`EQPlayer::SetToRandomRace` @005200da, as it arrives or an illusion makes it 20):
  `RandNbr % 46`, 0..11 the player race one more, 12 Iksar and 13 Vah Shir (those three at their
  race's height, a gender of `RandNbr % 2`), the rest from a table of 32 creature races (mostly
  neuter, keeping their size); it changes the spawn's race, not only its look
  (`core/zone_session.cpp`). Every model, player races included, is sized by `EQPlayer::SetHeights`: size / 5,
  with the model's origin `ModelHeightOffset` (3.125 x size / 5) over the feet. The models are built for
  that, ~6.5 units tall with their feet ~3.125 under the origin, once their bones' scales are applied:
  a halfling (3.5) is 4.7 tall, a human (6) 8. Races 63, and 42 and 120 neuter, are shrunk to 0.45 of
  that, for global6's larger `WOL` and `WOE`. The world keeps the first definition of a name and
  `StartWorldDisplay` loads a zone's `_chr` files after `InitWorld`'s globals, so a name both have
  is the global's (`CharacterModels::AddZone` puts the zone's last): Misty Thicket's wolves are
  global6's `WOL`, not `misty_chr`'s old one. Their names float over them within 120 units,
  hidden by anything in front.
- **How they look:** the spawn's `bodytexture` (byte 101) is the client's `EQPlayer::Texture`. 0xFF (players)
  dresses each slot from the equipment list; anything else is an NPC's texture for every part
  (`CDisplay::SwapNPCMaterials`: every `<tag>PPTTVV_MDF` material becomes `<tag>PP<texture>VV_MDF` where the
  model has one, untinted), so a Qeynos guard is race 71 (`QCM`) with texture 1. The head is a mesh of its
  own: `SwapHead` puts `<tag>HE<nn>_DMSPRITEDEF` in place of `HE00`, chosen by the NPC's `helm` (byte 102)
  or the helm material (chain is 2), and the helm's tint goes only on its `HELM*` / `CHAIN*` materials, not
  the face. `OP_WearChange` changes a slot's material and tint. A skeleton's meshes are its
  `_HS_DEF`'s list (flag 0x200) and any mesh a DAG carries itself (its 0x2d), drawn whole on that
  bone as eqgfx draws a DAG's sprite: the Eye of Zomm's `EYE_HS_DEF` has only that, and CCD, GOM,
  PRE and TRT add a piece so (`CharacterModels`, `render/character_model.cpp`).
- **Animations:** the client plays animations by number; the table at 004d7a21 (TAKP calls it
  `initializeHotkeyLabels`) names their tracks: 1..11 `C01`..`C11` combat, 16 `D05` death, 17..25
  `L01`..`L09` walking to treading water, 26 `O01` fidget, 32..38 `P01`..`P07` idle to sitting, 39..47
  `T01`..`T09` casting. Each bone plays its own track, else the one of the model
  `mapCharacterPrefixToRaceCode` names (`HUM` and `QCM` play `ELM`'s, `GNM` `DWM`'s, a minotaur the gnoll's), from
  any loaded archive (the elves' sitting idle is in `global3_chr.s3d`), and a missing animation falls back
  as `getFallbackAnimationId` says, then to the idle.
- **How they move:** `unpack_physics` puts a spawn where its update says, with its speed (the update's
  animation byte / 10), turn and velocity. The server sends a walking NPC with no velocity at all, so
  `process_physics` moves it: each frame the speed pushes along the heading against friction (0.625, halved
  while an NPC moves), which settles at 1.16 x speed a tick, the 23.3 x speed units a second the server
  moves it. Gravity pulls unless the spawn flies or levitates (`flymode`, byte 100: 3, the NPC default, floats
  only in water), and the feet stay on the floor (`MovePlayer`, `CheckForUnderFloor`). `RealRender_World`
  runs `process_physics` and `MovePlayer` only for a spawn heard from in the last 12 s (under `0x2ee1` ms
  since `ActorInfo`+0x19c+0xc), a spawn not a player (Type 0) standing still (`MovementSpeed` 0), race 72,
  and `pinstCharSpawn`; any other stays where it is, as it was, till its next update (and
  `UpdatePlayerVisibility` hides it, see Invisible spawns). The server updates a moving NPC only for
  clients in its range, so one that walks out of range walks on for 12 s and stops there. Ours:
  `SpawnActor::Step`, timed from when we took the update.
- **What they play** (`CDisplay::ProcessAnimation`, for us too): idle, with a fidget one time in
  four each second (pets one in a hundred; none for anyone while our auto attack, `__Attack`, is
  on; sitting, the sitting idle `P07` and fidget `O03` once sat down); shuffling (`P03`, backwards for a positive turn speed; ducked, `L06`) while turning on the spot, the mouse's turn alone (no turn speed) leaving what plays (ours: `ZoneView::ChooseAnimation`); walking, or running once faster than the
  walk speed, at `1 + velocity / 2`; swimming or treading water; jumping and falling. Stances play
  `EQPlayer::ChangeStance`'s transitions (sitting down is `P02`, standing up the same backwards, `L08`
  ducks, `D05` lies down), corpses lie dead, and `OP_Animation` plays the server's attacks, casting and
  emotes once (its ids are the same numbers).
- **Time of day:** `OP_TimeOfDay`'s hour (1..24, 1 is midnight) carried on at 20 game seconds a second
  (`EQWorldData::AdvanceTime`). Zones of time type 1, 2 and 5 take their ambient light from the client's
  hourly red, green and blue tables (`SetAmbientLight`); other zones get 0.1. No channel goes under 0.18,
  `CDisplay`'s minimum ambient (set by its constructor, which TAKP's function list calls `CEverQuest::loadOptions`). As eqgfx's
  `calculateMeshLighting` does, a zone vertex is its baked color plus its alpha times the ambient light,
  so nights outdoors go dark blue but lamp-lit corners stay lit. Placed objects are lit the same way by
  their own colors: each `objects.wld` placement (0x15, flag 0x100) points through a 0x33 to a 0x32 with
  one color per vertex of its actor's meshes in turn, baked with the torches near it. Materials whose
  render method's lighting is 4 (user methods 0x12, 0x17, 0x18, 0x19) we draw full bright (ours, see
  Custom changes); 0x0B's fire is additive and lit. A light reaches what's drawn when
  its flags share a bit with EQGfx's mask (`processPhysicsEffects`): 0x30000000 for characters, 0x20000000
  for meshes with baked colors. The zone's own lights (`lights.wld`, flags 0x100) get 0x10000000 from
  `createPointLightFromFileContext`: they light characters (a lamp-lit room lights the people in it) but not
  the zone, whose colors they're baked into. The light a spawn carries (`LightType`, Spawn_Struct byte 94
  and SpawnAppearance type 5: a torch, lantern or lightstone) gets both from `CDisplay::CreateLight`, 2
  units in front of it and 4 over its center, its color and radius from `InitCommonLights` (a torch
  flickers yellow through 10 colors at 200 ms, radius 100). A character's 3 brightest lights (0.05
  radius^2 / (distance^2 + 1), among those whose sphere reaches its BSP region) add color x 0.05 radius^2
  x cos / distance^2 to each vertex; carried lights do the same to the zone's and objects' vertices (up
  to 8, nearest the camera, each on the meshes it reaches). `SetSunLight` adds the sun: a directional
  light colored like the ambient (outdoors only), its angle 320 at 3:00, 0 (overhead) at noon, turning 128
  every 6 hours, shining along (0, sin(512 - angle), -cos(512 - angle)); on the zone it's times the vertex's
  exposure, like the ambient. A character's ambient and sun are times the exposure of the floor under it
  (`s3dGetActorScaledAmbient`: its triangle's vertex alphas, straight down 400), so indoors it's the room's
  lamps that light it. The world's constant ambient (fragment 0x35, 0 in most zones) is added to what has no
  baked colors. Everything stops at
  full light (the DLL clamps each
  channel to 255). Infravision and ultravision (`EQ_Character` Vision1/Vision2: the dark elf has
  ultravision, the human, barbarian and erudite neither, everyone else infravision) raise the ambient to
  their color, (82, 55, 164) or (75, 38, 38), and add it times (1 - our floor's exposure, followed 0.01 a
  frame) to everything as the world's special ambient; infravision also gives every warm-blooded spawn
  (body type not 3, 5, 8 or 12) a constant red of 100 while the sky's light is under 0.53 (until it's over
  0.7: `SetPlayerConstantAmbient2`, the color `CDisplay` keeps at 0x2e10). The debug menu's RENDER section
  picks the vision to try (ours stands in for spells and items to come). The sky dims along `SetSkyBackground`'s
  60 day periods (night until 3:00, dawn to 9:00, day to 15:00, dusk to 20:48), and the fog darkens with
  the light. The sun and moon aren't drawn yet.

- **Occlusion culling** (`render/occlusion.cpp`): with `UseUmbra` on (eqclient.ini's default) eqgfx
  culls with dPVS, not the regions' stored PVS. `initializeWorldGraphics` makes one cell for the
  whole zone with no portals; `createDPVSObjectForRendering` makes an object for each region's mesh
  and each actor, whose occluders are its solid (not 0x10), opaque, unmasked triangles; and
  `resolveVisibility` goes nearest first, drawing each object unless what was written before hides
  it, then writing its own. We do the same with a 256-wide depth buffer of the view, spawns
  included. Against unculled renders from 80 views per zone under 0.002% of pixels differ; Qeynos
  hides 777 of the 974 meshes in view.
- **Our look** (`ZoneSession::UpdateAppearance`): after our items move, `CEverQuest_UpdatePlayerAppearance`
  and `CDisplay::HandleMaterial` per armor slot (the worn item's material and tint, a custom helm's IT
  number), `UpdateEquipmentDisplay`'s weapons (the ranged item in the left hand when both hands are
  empty) and `UpdateLight` (@004f0c7b: the brightest worn light, a lightstone in a general slot
  over it, and a flame, light types 1, 2, 4 and 6, out while ActorInfo+0xa1, SwimmingWaterType,
  says our body's in water; `DoMainLoop` runs it every frame, so the light comes back as we leave
  the water: `ZoneSession::SetBodyInWater`). The slots that changed go to the zone as
  `OP_WearChange` and the light as `OP_SpawnAppearance`. `CanItemEquipInSlot` (@004f0db4) lets a
  weapon into the secondary hand by `EQ_Character::HasSkill(0x16)`, the class table's Dual Wield
  (`Skills::HasSkill`), not the profile's value alone. `CInvSlot::HandleLButtonUp` does nothing at
  all (no pick up, put down, merchant pick) while we cast anything but a bard's own song
  (ActorInfo's CastingSpellId, `EQ_Character_BardCastBard`), after the Bazaar search's slots and the
  wait for the zone's answer. /showhelm isn't eqgame's: it's Zeal's (`helm_manager`).
  Velious materials 17..23 come from `global17_amr.s3d`..`global23_amr.s3d`, or stand in as leather,
  chain or plate without them (`CDisplay_SwapMaterial`; 4 and 23 are leather on all but a monk).
  Helms 240 and 241 are each race's Velious helm by gender (IT530..IT656), anything from 240 its IT
  model, and they hang on `<tag>HE_DAG` (`ActorInfo`'s DagHead), not `HEAD_POINT_DAG`. A held
  item's particle clouds (a torch's flame and smoke) are kept by item and bone, so a model rebuilt
  for a look change carries them on (`CDisplay::ChangeDag` makes them for a new item alone).
- **Loading screen** (`frontend/loading_screen.*`, `EQ_LoadingS` @00452912): a 640x480 picture,
  the newest expansion's that `CDisplay::LoadBMPFile` found an archive for: `eqpload.bmp`
  (`bmpwad8.s3d`), `eqlload.bmp` (`bmpwad7`, else `bmpwad6`), `eqvload.bmp` (`bmpwad5`),
  `eqkload.bmp` (`bmpwad4`), else `logo03.bmp` (`bmpwad.s3d`), drawn in the middle of the screen
  (`EQ_LoadingS_draw`), black round it. With progress 1..100 a bar goes under it, at (179, 465) to
  (471, 479) on the picture: a frame lit (200, 200, 0) along the top and left and (100, 100, 0)
  along the bottom and right, filled (50, 50, 200) from 180 for `progress * 290 / 100` with a (50,
  50, 100) line where the fill ends, and black to 470. Over it at (210, 465), in English only,
  Arial 14 in (240, 240, 0) over a black shadow 1 down and right (`EQ_LoadingS_WriteTextHD`'s color
  15), the line `EQ_LoadingS::SetProgressBar` gave: `"%s..."` of what's loading, or one time in
  twenty (no sooner than 3 s after the last) one of 56 jokes (`EQ_LoadingS_SetProgressBar2`, the
  table at 0x005ff6a0: "Attaching Beards to Dwarves...", "Looking For Graphics <LFG>...") that
  stays 3 s. `CDisplay::InitWorld` (@004a44f4) calls `CEverQuest_DoLoadScreenProgressBar` as the
  global files load: "Loading Character Equipment Files" at 2, 4, 4, 7, 10, 12 and 14 (the gequip
  files and the sky's), "Loading Player Character Models" from 14, 2 a Luclin model (34 with
  none), "Loading Global NPC Models" +2 (the Luclin elementals), "Loading Armor and Equipment" +5
  (+2, +2 with the Luclin armor), +3 (global6 and the low-poly Vah Shir), +3 (global4), +3
  (global_chr), "Loading Velious Textures" +5 and +5 an armor file, "Loading Global Items and
  Equipment" +5, +2, +3, and "Finished Loading World" at 100. `CEverQuest::DoLogin` runs
  `CDisplay::InitDDraw` (its `DoLoadScreen(0)`: a new `EQ_LoadingS`, no bar yet) and then InitWorld
  right after server select, before character select, once a session: camping back to character
  select and zoning keep the files. Ours the same (`FrontEnd::EnterWorldLoading`,
  `Screen::Loading`): `render::CharacterModels::Open` on a thread of its own with its progress on
  the bar, then character select; the global models (`FrontEnd`'s `m_world_models`,
  `ZoneView::SetWorldModels`) stay until the start screen, and each zone swaps only its own
  `<zone>_chr` files (`CharacterModels::AddZone`). A zone's bar is then its own files ("Loading
  <zone>", `ZoneScene::Load`'s meshes and objects) from the start to the end (ours, see Custom
  changes); a replay, which skips server select, loads the global files across the first quarter
  first. Nothing takes input meanwhile (`DoMainLoop`'s `FlushMouse` and `FlushKey`). Entering the
  world, `CEverQuest::DoCharacterSelection` sends the name (0x8001, GameState 3) and
  `StartNetworkGame` waits for the zone's address with character select as last drawn (0x8005
  takes it back to GameState 1); once it's in, `ProcessGame` runs `DoLoadScreen(1)` (the picture,
  then the object goes, the picture staying on the screen) and connects to the zone. Ours puts the
  loading screen up as the address arrives (`WorldSession`'s `ZoneServer` event). A joke's 3 s
  hold is global (`DAT_0063b334`, `DAT_0063b338`), so it carries over to the next loading screen.
- **When models and textures are made:** eqgame makes a spawn's actor as the spawn arrives
  (`CDisplay::CreatePlayerActor` from `EQPlayer::EQPlayer`, and `CEverQuest_CreateInitialActors` for
  everyone there as the zone's entered), wherever it is, not as it comes into view. EQMac sends the
  whole zone's spawns on entering (`OP_ZoneSpawns`), so they're all made behind the loading screen.
  eqgfx makes each bitmap's texture as `t3dLoadWorldFile` reads the file (`loadGameObjectFromFile` ->
  `t3dDefineBMInfo` -> `createTextureResource`), not when it's first drawn. Ours: `ZoneView::ResolveModel`
  builds a spawn's model the first frame it's tracked, and `ZoneView::PrepareTextures` has the
  renderer make the GPU copies (`Renderer::Prepare`) of everything loaded by the first frame in the
  zone. A model's textures are decoded as it's built (`TextureCache`), not every one of a file's as it
  loads: making all the global files' (about 13,500 textures, some 800 MB decoded) would cost far more
  memory than eqgame's, which keeps them as the files have them. The spell effects' are all made as
  they load, once for the world (`SpellEffects::Load` from the first zone, kept by `FrontEnd`'s
  `m_world_effects` through `ZoneView::SetWorldEffects` until the start screen): every blit sprite in
  `gequip.wld` and the actors that are one (337 textures; the weather's `rainring.bmp` and
  `snowflake.bmp` among them), and every `spellsnew.edd` definition's `SpellEffects\` texture (87
  of them, 562 definitions), about 150 ms and 31 MB decoded; `sky.s3d` is read once too
  (`render::SkyFiles`, `m_world_sky`), each zone building only its sky type's two layers. eqgfx's
  particle textures are made as they first draw instead (see Left out).
- **How textures are kept:** TAKP's DDS textures are DXT1 or DXT5 with no mips (eqgfx's D3DX makes
  them). Under Direct3D (`render::SetGpuTextures`) one that came as DXT is kept block compressed:
  our box-filtered mips, each level compressed again (`core/block_compress.*`: BC1 when it's opaque,
  else BC3, so a DXT1's one-bit alpha keeps its mips' soft edges; along the colors' principal axis,
  refined by least squares, about 59 dB from the original on average), and uploaded as BC1 or BC3.
  The rest stay B8G8R8A8. Once the GPU's copy is made ours goes (`Texture::Release`); the software
  Rasterizer keeps the decoded levels. The `.s3d` and `.pak` archives are read as they're asked
  for (`PfsArchive`'s lazy mode), not held whole (South Qeynos settled at 385 MB rather than 514).
- **Losing the connection** (`FrontEnd::ShowLostConnection`): eqgame checks `connection_connected`
  on the zone and world connections wherever it waits for them (`DoMainLoop`,
  `GetZoneInfoFromNetwork`, `initializeNetworkGame`, `DoCharacterSelection`,
  `DoCharacterCreation`, `ProcessGameLoop`, `IsZoneAvailable`); the transport's own timeouts end a
  silent one (rdplib's inactivity). On a disconnect it calls `CEverQuest_DisplayScreen`
  ("Discon.bmp", @00538ce6): the screen cleared and eqstr 12353 "YOU HAVE BEEN DISCONNECTED." in
  font 6 (Arial 24 bold) white, centered both ways (`DrawWrappedText`'s 0x30), then `Sleep(3000)`,
  then `ProcessGameLoop` ends (0xca) and `MainThread` posts `WM_QUIT`: the game closes. A wait that
  runs out is "Respond.bmp", eqstr 12354 "THE SERVER IS NOT RESPONDING.", and `Sleep(2000)`: 180 s
  for the zone's address after Enter World (`initializeNetworkGame`), 120 s for it zoning
  (`ProcessGameLoop`), 180 s for the profile and our spawn (`GetZoneInfoFromNetwork`); `DoMainLoop`'s
  own waits have no limit. Zoning, `WorldAuthenticate` failing ("World not ready") is a disconnect.
  `CEverQuest::ProcessGame`'s "Couldn't connect to network, creating solo player..." is an offline
  game the shipped client never enters, not an answer to a failed `WorldAuthenticate` (Left out).
  Ours does the same on the zone's and the world's errors past server select (from server select
  it's eqmain's dialog, then the start screen).

The zone screen fills the window: the 3D view under the SIDL windows; with the debug menu open, our
details and the nearest spawns at the top left and the radar at the top right.

## Keymap

`frontend/key_map.*` and `frontend/options_window.*`, from eqgame's keyboard handling:

- **Commands** are `CEverquest_ExecuteCmd`'s numbers, 1 (`AUTORUN`) to 116 (`PITCHDOWN_CAM`) in the
  Options window (more past them are dev keys). Each has a key and an alternate:
  `instKeypressHandler` @007cd84c and the alternate map @007cdc4c, 256 entries each; a third array
  @007ce04c holds what's held down (zoom, camera moves). A key is DirectInput's code (the scan code,
  0x80 more when extended) plus 0x10000000 Shift, 0x20000000 Ctrl, 0x40000000 Alt; `0xffffffff` is
  none. The ini names are `__BindList` (@00611220, `*NULL*` first).
- **Defaults** (`default_key_bindings` @0055a83b, ours on W A S D, see Custom changes): Space jumps,
  F9 toggles the camera, F1 targets yourself and F2..F6 the group, F7 and F8 the nearest PC and
  NPC, 1..0 the hot buttons, Shift+1..0 their pages, Alt+1..8 the gems, Ctrl+B the book, Ctrl+A,
  C, O and M the Actions pages, Ctrl+S sit, Ctrl+R run, Ctrl+X camp, I inventory, C consider, H
  hail, Tab both Cycle reply and Toggle last two targets (ours Cycle reply and our Cycle nearest
  target, see Custom changes), Alt+letters the windows (Alt+O options,
  Alt+D compass). The chat line's history and cursor take Shift with a numpad key or an arrow, the
  camera moves Alt; Page Up and Down look up and down. A flag (`DAT_008092d8`) adds dev keys past 116.
- **A key down** (`ProcessKeyDown` @00525b04): Escape is `ExecuteCmd(200)`, Enter `ExecuteCmd(0xce)`
  (the chat line), neither bindable. The rest goes to `ProcessMovementKeys` (@005257fa): Move
  right, left, back and forward match the key without Ctrl (`& 0xd00000ff`), Zoom in and out without
  Alt (`& 0xb00000ff`); then every command 0..0x82 with exactly that key or alternate runs, unless
  the key is Cursor left's or right's. While the chat line has the keys, a key that types a
  character (`ConvertScanCodeToChar`, the US table @006253e8: digits, letters, punctuation, Space)
  runs nothing. And `ExecuteCmd` itself runs nothing, down or up, whose own key (the first map's,
  whichever key was pressed) types one while the chat line is open. Ctrl+W runs Move forward and
  Who both. With an edit box other than the chat's focused, only Escape, Delete and the arrows
  (no Shift) get past it (`ProcessKeyboardInput` @0055afe2). The right Shift, Ctrl and Alt count as
  the left ones.
- **A key up** (`ProcessKeyUp` @0052462a): the moves, zooms and camera moves stop when their key
  comes up whatever's held; then every command with that key and the modifiers held now gets
  `ExecuteCmd(n, 0)`.
- **What a command does** is `ExecuteCmd`'s switch. Hot button n is `CHotButtonWnd::DoHotButton(n)`
  on the page showing (whatever's on the cursor), a page `Activate_HotkeyPage`, a gem
  `CCastSpellWnd::HandleSpellLeftClick`, the window commands toggle their windows, Toggle inventory
  waits while a mouse button's down on the world or a transaction is, and the spellbook toggles.
  Autorun (Num Lock) flips `DAT_00798600` on its key down when we can move (not stunned, not
  frozen), and turned on it lets go of Move back; Move forward's or back's key down turns it off,
  as do `EQPlayer::ChangeStance` of ourselves (sitting, ducking, any stance the server gives us)
  and `EnterZone`. `ProcessControls` runs us forward while Move forward's held, autorun's on or
  both mouse buttons are down.
  Of the 111, Gnomebrew does the movement, Autorun, Jump, Look up and down, Toggle camera view, Zoom in
  and out, the six camera moves (Raise and Lower camera, Tether-slide camera right and left, Pitch
  camera up and down), Consider,
  Say hail, Camp, Sit/stand, Run/walk, Target myself, Target party member 1..5, Invite/follow,
  Disband, Who, Target nearest PC and NPC, Toggle last two
  targets, Cycle reply forward and back, Send tell, Reply, Send tell to target, Command mode say
  and emote, the hot buttons and pages, the gems, Take a screenshot,
  the cursor keys (below), Page up and down, Toggle mouse look, Use centerscreen, Center view, Toggle netstat, Clip plane in and out,
  History up and down, the spellbook, inventory, Actions pages and the window toggles it has
  windows for: every command on the Keyboard page but Toggle voice input (77) and Toggle Music Player
  Window (110), both left out.
- **The numbers no key reaches:** `__BindList` stops at 126 and `default_key_bindings` binds none
  past 0x82, so 198 and 199 (the strafe keys' state, `DAT_007ce364` and `DAT_007ce368`, which
  `ProcessControls` strafes by), 205 (Backspace held in the old UI's chat line) and 209 (the
  target's name, `"%s %s"`, onto the old UI's chat buffer) are reached only from
  `handleKeyCommand`, the voice commands. 117..126 (`TOGGLE_FPS`, `TOGGLE_AVATAR`,
  `TOGGLE_PETITION`, `FLY_UP`...) have new-UI defaults (F, Z, G, Alt+X, the keypad's /, + and 0)
  but no `ExecuteCmd` case except 119, Toggle petition: for a GM, `CPetitionQWnd` up
  (`Activate`: the queue, then `OP_PetitionRefresh` 0x4011) or down (`UndoCheckout`, 0x419f, and
  eqstr 0x428a). `InitGameUI` makes that window only for a GM, and TAKP's UI files have no
  `PetitionQWindow`, so neither it nor Send tell's petitioner branch is ours.
- **Take a screenshot** (`ExecuteCmd` 78, NPAD -): in control of ourselves, eqstr 12374 (color 15)
  and `DAT_00798ac4`, for which `RealRender_World` calls `CaptureScreenshot` (@004aa6d1) after
  the scene and before `ShowDisplay`: the first `EQ%06d.bmp` from 0 that doesn't open (`rb`, in
  the working folder; ours next to our exe), and eqgfx's `t3dScreenCapture` (@1006beb0),
  `D3DXSaveSurfaceToFile` of the back buffer as a BMP. The windows and the cursor are in it:
  `t3dRenderPartialScene` draws the deferred 2D, queued by `DrawWindows` before it. D3DX
  (`saveBitmapToFile` @1008fce5) writes 24 bits bottom up, 0xb12 pixels a meter, biSizeImage 0,
  and pads the file to a multiple of 4. Nothing says whether it was written. Ours in
  `frontend/screenshot.*`, the frame handed over by the host before it's shown.
- **Toggle mouse look** (`ExecuteCmd` 7, F12): in control of ourselves, the Mouse page's Mouse Look
  (`DAT_00798571`, kept as `DAT_00798b18`) flipped, with eqstr 12373 on and 12372 off (0x111). eqgame
  keeps it when `saveOptions` next runs; ours at once.
- **Use centerscreen** (`ExecuteCmd` 14, U, the new UI's branch): in control and the chat line shut,
  the middle of the 3D view (`(__ScreenX + DAT_0079854c) >> 1` and the y's). Whoever
  `CEverQuest_ClickedPlayer` finds there gets `LeftClickedOnPlayer` and, with no target or a Type 1
  (NPC) one after that, `RightClickedOnPlayer`; a ridden horse stays the horse (only `LMouseUp` gives
  its rider). Nobody there: `CEverQuest_ClickedSwitch` and nothing else, so no ground item, ladder
  or dropping. `LeftClickedOnPlayer` (@0053271e) leaves the target as it was for body types 11, 60,
  65 and 67 below race 2253, and what's on the cursor still goes to them.
- **Center view** (`ExecuteCmd` 17, NPAD 5 and Home): in first person the pitch of `pinstCharSpawn`
  (ours, when that's a horse, race 216, or a boat, 141) to 0; in view 1 its pitch to -100; in the
  others theirs to 0.001, looking at us. Look up and down and Pitch camera up and down are let go
  (`DAT_007ce088`, `8c`, `218`, `21c`) and the look speeds go to 0. Our chase camera isn't view 2: it
  goes back to its own level.
- **Toggle netstat** (`ExecuteCmd` 30, F11): in control, `__NetStatusToggle`, which
  `SetDefaultGameValues` turns on. While it's on `RealRender_World` calls `DrawNetStatus` (@0054d3ae) when `connection_get_perf_stats`' last arrival
  has changed since the last time (CDisplay+0x2878) or is over 1 s old, and puts its 128x32 overlay up
  every frame, 5 in from the 3D view's corner, over the windows; not in `__ScreenMode` 3. The texts
  (Arial 14, `WriteTextHD2`) are deferred, so they show only in the frames it runs:
  - the last round trip, `%3d`: green (0x00f000) under 600 ms, yellow (0xf0f000) under 900, red
    (0xf00000);
  - 32 to the right, `%2.1f%%` of the last 64 packets lost, (1 - bits / 64) * 100 of the received
    sequence history, after shifting it on one for each 500 ms past the last round trip once nothing
    has come for that and 500 ms: green under 35, yellow under 45, else red;
  - 32 on, within 15 s of the last arrival, the same of the history as it is;
  - 32 on, `%3d` of `rdp_get_input_rate` (bytes a second), in the color before it.
  `DrawPacketLossBar` (@0054d1a8) draws each history under its text, 14 down, a pixel a packet (the
  first the newest on the right, the other on the left), in A1R5G5B5: ticks every 8 pixels, (highest
  sequence number) % 8 in (7 less that in the first), and three rows of the packets that came: full
  color (255, or 200 for green) between 3/4 rows in a run, 3/4 between halves at its ends, half all
  over for one alone. Ours in `frontend/net_status.*`, from `RdpSession::Stats`; its texts stay up
  every frame as the overlay does (the last ones `DrawNetStatus` would have written), rather than
  blinking out between packets.
- **Clip plane in and out** (`ExecuteCmd` 75 and 76, Shift+- and Shift+=): with the chat line shut,
  in control or not, the Display page's slider (`DAT_00798b28`) one down or up in 0..20, the far
  clip (`_DAT_00799660`) that * 0.2 held to 0.1..4, and `saveOptions`.
- **The chat line's cursor** (`ExecuteCmd` 81..84: left, right, beginning, end): with the chat line
  open (`UI_ChatInputCheck` 2) they move `EQ_TextIO`'s cursor (`CEverQuest_ui_something` @00536bae),
  which `InitOverlays` (@00544b75) makes only for the old UI, so here they do nothing but keep their
  keys from other commands. The new UI's caret goes by `CEditWnd::HandleKeyboardMsg`: Shift with
  Left, Right, Home and End, whatever the commands are bound to, and never the keypad.
- **Toggle help window** (`ExecuteCmd` 104) isn't on the Keyboard page and has no default key; only
  `KEYMAP_TOGGLE_HELPWIN` in `[KeyMaps]` gives it one.
- **Target nearest PC and NPC** (`ExecuteCmd` 28 and 29, `CDisplay::GetNearestPlayerInView`
  @004ac17f with 500 and 0 or 1): of the actors `s3dGetWorldVisibleActorList` (flags 0x11) gives
  in the camera's view, not us, players (0) or NPCs (1) but not a player's pet, heard from in the
  last 12 s or moving or an NPC standing still, not invisible to us (`CDisplay_IsInvisible`: alive
  and body type over 0x40, or `VisibilityState` 1 unless `CanISeeInvis`, a GM to all but GMs), an
  NPC without a rider: the nearest to the camera within 500 with nothing of the zone's from 1
  over the camera to 2.5 over it (`s3dCollideSphereWithWorld`). For an NPC, one of body type 11,
  60, 65 or 67 below race 2253 leaves the target as it was, and a horse (race 216) gives its rider.
  The target is set locally; `DoPassageOfTime` tells the zone. Ours in `FrontEnd::NearestInView`
  over `ZoneView::SpawnsInView` (the spawns drawn last frame), the riders from `Mounts` (see
  Horses); we don't know whether we see invisible.
- **Toggle last two targets** (`ExecuteCmd` 63, not while the chat line has the keys:
  `UI_ChatInputCheck() == 2`): targeting ourselves, back to the target kept in `DAT_00799788` (if
  it's still there); targeting anyone else (or no one), that one is kept and we target ourselves.
  Nothing else sets it, and `EnterZone` clears it, so it swaps between us and one other target.
- **Cycle reply forward and back** (`ExecuteCmd` 60 and 61, the new UI's branch: only while the
  chat line has the keys): when the line starts with eqstr 13974 `/tell`, eqstr 14202 `/rtarget`
  or `;tell`, `CycleNamesInTellList` (@004f8531) steps through `__LastTell`'s 50 names (forward
  to the next filled one or back to the first; back from the first to the last filled), and the
  line becomes `/rtarget <name> `, `/tell <name> ` or `;tell <name> ` for a name with a dot.
  Any other line is left alone; with no tells, eqstr 12364 (12365 for `/rtarget`).
  `AddNameToTellList` (@004f847d) puts a tell's sender first, once, and sets the cycle back to
  it; `/reply` goes to the first.
- **Send tell, Reply, Send tell to target, Command mode say and emote** (`ExecuteCmd` 13, 59, 100,
  87, 88, the new UI's branches; 0x81 and 0x82, bound by default to the ; and / keys and on no
  page or ini name, are `;` and `/` the same way): only while the chat
  line doesn't have the keys (`__InChatMode`), the active chat window's input box gets `"%s "`
  of eqstr 13974 (`/tell `; a GM with a petitioner checked out gets `/tell <petitioner> `), `'`,
  `:`, or for Reply and Send tell to target the name at Cycle reply's place in `__LastTell`
  (`DAT_007cf0dc`): `/tell <name> ` (`;tell <name> ` for a name with a dot) or eqstr 14202's
  `/rtarget <name> `; with none, eqstr 12364 or 12365. The box then takes the focus. eqgame's
  DirectInput key reaches `CXWndManager::HandleKeyboardMsg` before `ProcessKeyDown` runs the
  command (`ProcessKeyboardInput` @0055afe2), so the key isn't typed into the line it opens; ours
  drops the `WM_CHAR` that follows the key (`m_chat_opened_by_key`).
- **The window with the keys** (`CXWndManager::HandleKeyboardMsg` @0059e780): a key goes to
  `Focused`'s `HandleKeyboardMsg` (vtbl 0x68) with the scan code, `GetKeyboardFlags` (1 Shift, 2
  Ctrl, 4 Alt, 8 right Alt) and whether it's down; a result other than 0 sends it to the parent's
  too. `ProcessKeyboardInput` (@0055afe2) doesn't look at the result: `ProcessKeyDown` runs the
  key's command after the window has seen it, unless a shown, editable edit box has the focus with
  `__InChatMode` set (its keys but the arrows, Escape and Delete, and its Enter). A left press
  makes what `FindWnd` (@005a0530) finds `Focused` (`HandleLButtonDown` @0059f270: `ActivateWnd`,
  then `SetFocusWnd`, which calls the old one's `OnKillFocus` and the new one's `OnSetFocus`, and
  follows CXWnd+0x18 to the end of its chain, which only `CSocialEditWnd`'s constructor sets: on
  its twenty `SEW_TC<n>Button` swatches, to the window, whose `OnSetFocus` (@00432e61, TAKP's
  `SetFocusOnMatchingControl`) gives the focus back to the line or name box that had it, so
  picking a color doesn't take the keys from the box): the window on its title bar or border, else the
  deepest child under the press (`CXWnd::GetChildWndAt` @00573c80, skipping style 0x8000). A press
  off every window leaves it, and hiding the window or one it's in clears it (`OnWindowShown`'s
  `ClrFocus`). Showing a window doesn't give it the keys, but some windows' `Activate` takes them
  (`CXWnd::SetFocus`: the book's, the spellbook's). A plain control's `HandleKeyboardMsg`
  (@00574ea0, through vtbl 0x64, `TranslateKeyboardMsg` @00574e80) returns 0, as do the STML box's,
  the list's, the button's, the slider's and (but for the arrows' notifications) the edit box's,
  so the parent's second call never runs in the stock UI: a window's own keys (the item
  display's, the help window's, the note window's, the book's) work only while the window itself
  has the focus, after a press on its title bar or border or its own `SetFocus`. Ours:
  `WindowManager::Focused`, `FocusedControl`, `HasKeys`, `SetFocus`; the edit boxes keep their own
  focus group, and a press on anything else in an edit box's window takes the keys from it
  (`CEditWnd::OnKillFocus`; `WindowManager::OnMouse` clears the window's `SidlWindow::Focus`), but
  for the social editor's swatches, whose `OnSetFocus` (@00432e61) hands them back. A press on
  another window leaves them (Custom changes, Shift+click linking). Key repeat: `HandleKeyboardMsg` keeps the last key down as `LastKey` (its code, the
  time, a count of 1), a modifier too (Shift, Ctrl, Alt, right Alt, Caps Lock), and any other key
  down sets the manager's state 0x14, which any key up clears. `ProcessWindowTransitions` then,
  each frame past 250 ms, sends `LastKey` to `Focused`'s `HandleKeyboardMsg` with the flags of the
  moment while the count is under (elapsed - 250) / 50, at most 10 a frame: the first at 350 ms,
  then every 50 ms. Nothing else sees it (not `ProcessKeyDown`), and without an IME manager
  (`DAT_00809dc0`, only for the Asian locales) it always runs. DirectInput has no repeats of its
  own, and the edit box types from the scan code, so letters repeat this way too. Ours:
  `FrontEnd::TrackKeyRepeat`, `RepeatKeys` (the press stamped at the next frame; the edit boxes
  get the character the press typed again, not the scan code looked up again: see Left out), the
  host's repeats dropped in the zone.
- **ExecuteCmd's typed keys:** it does nothing, and says it took the command, when the key bound
  to it (`[0x7cd84c + cmd * 4]`'s low byte) is a character `isCharacterAllowed` passes and
  `UI_ChatInputCheck` says the chat line has the keys. A window's button that runs a command
  (the selector's) goes through the same check.
- **Target myself** (`ExecuteCmd` 22): not stunned or without control (stance 102), nor while
  `DAT_007d0258` or `DAT_007d0254` waits. Targeting anyone else, ourselves; already ourselves,
  the first spawn in `pinstSpawnList` with our `PetOwnerSpawnId` and EQPlayer+0x15c clear (set by
  `UnPackNetPlayer` from Spawn_Struct's `temporaryPet` byte at 126 being 1), else unchanged.
  `EQPlayer::EQPlayer` puts each new spawn at the list's head, so that's our newest pet (ours by
  `ZoneSpawn::created`).
- **Look up and down** (`ExecuteCmd` 15 and 16) held: `ProcessControls` pitches the player
  (`DAT_0079974c`, `DAT_0079974e`, a speed up by one a frame to 12, times the frame units) and holds
  its Pitch to 128 either way, a quarter turn; `procMouse` holds mouse look to the same. Ours
  (`ZoneView::ClampPitch`) keeps the camera's own look no further than straight up or down, the
  chase view starting 12 degrees under level.
- **The Keyboard page** (`COptionsWnd`): `initkeyboardassignments` (@0042a9d7) names each command
  (eqstr 6500..6697, 3144, 3150, 3153, 5107) and gives its categories (1 Movement, 2 Commands, 4
  Spell casting, 8 Target, 0x10 Camera, 0x20 Chat, 0x40 UI, 0x80 Macros). The combo box picks
  them (`UpdateKeyboardCategoryList`: choice n is bit n, All is 0xff) and the list (its headings
  light blue, `0xff8aa3ff`, as `COptionsWnd::COptionsWnd` sets them) shows those commands in number
  order with `GetKeypressDescription`'s text: `Shift `, `Ctrl `, `Alt `,
  `ShCtl `, `ShAlt `, `CtlAlt `, `ShCtlAlt ` then the key's character in capitals or its name
  (`NPAD 8`, `PGUP`, `F12`), `-------` for none. A click on a Keypress or Alternate cell shows eqstr
  6598 ("Press a key") there (`KeyboardPageWndNotification`); the next key binds it
  (`KeyboardPageHandleKeyboardMsg`): Shift, Ctrl and Alt alone are waited past, Escape unbinds, and
  Enter, `/` and the Windows keys can't be bound (`CEverQuest_IsValidKeyMap`: eqstr 12092
  in chat color 15, the key stays). The key goes ahead of everything else. Clicking another cell,
  changing page or closing the window puts the old text back. Reload defaults asks eqstr 6602 for
  20 s (`CConfirmationDialog::Activate(0x1c, 20000)`), then `ResetKeysToDefault` takes every
  command's keys out of the ini.
- **The ini** (`_writeKeyMapToIni` @0052505a, `readKeyMapFromIni` @00525520): `[KeyMaps]`
  `KEYMAP_<name>` and `KEYMAP_<name>_2`, the value `SHIFT+`, `CONTROL+`, `ALT+` in that order, then
  the key's lowercase character or its name (`NUMPAD8`, `LCONTROL`, `SPACE`, `PGUP`), `NOKEY` for
  none. Reading takes the prefixes in any order, a single character only from the 47 the table
  @00611420 has, and anything it doesn't know as no key; a missing key keeps the default.
- **The Colors page** (`COptionsWnd`, `frontend/options_window.*`): UserColor0..71 (the page's
  `OCP_UserColor<n>`) each draw their label in the text color they stand for, black as white
  (`COptionsWnd_GetUserDefinedColor` @0042a953 into the button's text color, +0x68), set when the
  window's made and each time the tab is picked (`ProcessUserDefinedColorTab`), not when a color
  changes: a button keeps its old color until the tab's picked again. A click opens the color
  picker with the button's color (`ColorPageWndNotification` @0042c85b), and its Accept
  (notification 0x1e) is `SaveColors` (@0042c92b): `CDisplay_SetUserDefinedColor` and `[TextColors]`
  `User_<n+1>_Red`, `_Green`, `_Blue` (eqclient.ini in eqgame, Gnomebrew.ini here). Lines already in
  the chat keep their color. Reset Default Colors asks eqstr 6602 for 20 s (`CConfirmationDialog`
  0x21), then `RestoreDefaultColors` (@0042ca2a) saves each `GetDefaultUserDefinedColor`. The page
  scrolls (Style_VScroll): a scrolling Page moves its pieces as a scrolling Screen does.
- **The Display page** (`COptionsWnd`'s `OptionsDisplayPage`, `frontend/options_window.*`):
  `SyncDisplayPage` (@0042a5e5) sets it when the window's made and, from
  `DisplayPageOnProcessFrame`, every frame the page is up; `DisplayPageWndNotification` (@0042bba3)
  takes a click, a pick or a slider's move, then `saveOptions`. The value labels change only when
  their slider does (`"%d %c"` or `"%.1f"`). Kept in Gnomebrew.ini's `[Defaults]` (eqgame:
  eqOptions1.opt, eqOptions2.opt, eqclient.ini) and, for the windows, the layout's `[Main]`.
  - Show PC Names (`__PCNames`, `TurnCharacterNameSpritesOn`/`Off`) and Show NPC Names
    (`DAT_00798af8`; TAKP's names for the two NPC functions are swapped): `SetNameSpriteState` shows
    a name only when its kind's switch is on, players' (ours too) by the first, NPCs' and corpses'
    by the second. Both on by default.
  - Level of Detail (`DAT_00798ae8`, on in eqgame, off to start with in ours): `setLOD` says 6650 or 6651 and calls eqgfx's
    `s3dSetDynamicLOD(on, 1, 100)`. With it on, `renderSprite` leaves out an actor that
    `isSpriteOutsideViewingDistance` (@10047c70) finds far and small: 400 or more along the view
    and (that distance - 100) / (the lens's cotangent of half its angle * its scaled bounding radius)
    over 25; a radius of 0 (a spawn whose skeleton has none) divides to infinity, so it's never
    drawn that far out. Ours: `render::OutsideLodDistance` on the placed objects, doors and spawns.
    The other half, `s3dAdjustDMSpriteMeshDetail`'s mesh detail steps (the 0x36 mesh ops), is left
    out (Left out).
  - Video Modes: `CVideoModesWnd::Activate` (`frontend/video_modes_window.*`). Init lists the
    adapter's modes of 640x480 and up, 32-bit (A8R8G8B8, X8R8G8B8) or 16-bit (R5G6B5, X1R5G5B5),
    a row a resolution with its refresh rates ("%1Hz" 6628, 0 "Default" 6629) and formats ("32bit"
    6627, "16bit(565)" 6626, "16bit(555)" 6625) in the combo boxes (ours lists them again each
    time the window opens, see Custom changes). Accept keeps the mode we're in,
    runs `DeactivateMainUI`, has eqw switch (`SendMessageA` 0x4644), sets the window manager's
    screen size (windows aren't moved), reads the viewport for the new size, writes `[VideoMode]`,
    redoes the camera's aspect, `ActivateMainUI`, then asks 6682 for 15 s; No or no answer is
    `CVideoModesWnd_RestoreOldMode`, the same with the old mode and no question. Ours: the host
    switches between frames (`FrontEnd::TakeVideoModeRequest`, `VideoModeChanged`), keeps it as
    `[Display]` Width and Height, and places the window as TAKP's eqw does (`SetClientSize`): framed
    where `[EqwOffsets] <width>by<height>X` and `Y` kept it (on the monitor under its middle, past
    eqw's sanity check: x over -width / 2, y over -20; else centered), held 256 pixels on the
    monitor and the title bar reachable, the whole monitor without a frame when the mode is the
    monitor's size, or stretched over it in full screen mode (`[Display] FullScreenMode`, Alt+Enter
    in the game: eqgame.dll's `ProcessKeyDown` detour, scan 0x1c with Alt and not Shift or Ctrl, in
    game state 5). eqw's `StoreWindowOffsets` writes the place back on every `WM_WINDOWPOSCHANGED`
    in the game (not in full screen mode or minimized); the front end's 640x480 window has its own
    `LoginX` and `LoginY`. Ours has one window from the start screen on, at the game's resolution,
    so it keeps the per-resolution pair throughout (`frontend/win32_main.cpp`'s `PlaceWindow`,
    `StoreWindowOffsets`).
  - Sky (`DAT_00798ae0`, 1 by default): 0 sets `CDisplay`+0x12, the sky type, to 0 (no 3D sky; also at
    `SetFog`), 1 the zone's with `t3dSetSkyDualLayer(0)`, 2 with `(1)`: `t3dPaintSky` draws the
    LAYERn1 dome always and the LAYERn3 cloud layer only with the dual layer.
  - Other Particles density (`DAT_00798ae4`, 3): `SetPCloudDensity`'s 0, 0.33, 0.66 or 1 into
    eqgfx's multiplier, which `t3dCreateParticleCloud` gives each cloud as it's made (the
    weather's, the old spell effects', models'); `...AndRecalc` redoes the zone's own cloud actors.
  - Spell Particles: Near Clip Plane (`_DAT_007f6f74`, 2: Near 2, Medium 4, Far 6, Farthest 8;
    `RealRender_World` gives it to `t3dParticleSystemSetNearClipPlane` every frame, and
    `renderParticleSystem` leaves out particles nearer than it, less their depth bias), Density
    (`_DAT_007f6f6c`, Off 0, Low 0.25, Medium 0.5, High 1) and Opacity (`_DAT_007f6f70`, 101 ticks of
    hundredths), eqclient.ini's `SpellParticle*` (1, 1, 2 there).
  - Gamma (`_DAT_00798acc`, 8 ticks: the gamma - 1; eqclient.ini's `Gamma`, 3.0 without one):
    `t3dSetGammaLevel` sets a ramp only full screen with the device's gamma caps, which the windowed
    TAKP client never is, so it does nothing.
  - Far Clip Plane (`DAT_00798b28`, 21 ticks): `_DAT_00799660` = value * 0.2, at least 0.1, which
    `SetFog` moves the fog's end by (see Far Clip Plane above for ours).
  - Fade Delay (21 ticks, value * 500 ms), Fade Duration (20, value * 500 + 500), Window Transparency
    (230, alpha value + 26) and Fade-to Transparency (256, the alpha): `CXWndManager`'s
    `SetGlobalFadeDelay`, `SetGlobalFadeDuration`, `SetGlobalAlphaForAllWindows` and
    `SetGlobalFadeAlpha` (that one also turns fading on and refades), each only when it differs
    from the UI ini's `[Main]` `GlobalFadeDelay` (2000), `GlobalFadeDuration` (500), `GlobalAlpha`
    (255), `GlobalFadeToAlpha` (128), put on every window and kept there. `SetBagOptions` writes the
    bag windows' sections too (ours are all built, so they get it as the rest do).
- **The General page** (`COptionsWnd`'s `OptionsGeneralPage`, `frontend/options_window.*`):
  `SyncGeneralPage` (@0042a4b2) sets it when the window's made and when the tab's picked
  (`ProcessGeneralOptionsTab`); `GeneralPageWndNotification` (@0042b532) takes a click (1), a
  combo's pick or a slider's move (0xd), then `saveOptions`.
  - Fast Item Destroy: `DAT_00798b1c` (1 checked); a click says 12032 "Fast Item Destroy is ON." or
    12031 in color 15.
  - Receive Guild Invites: `DAT_00798adc` (1 checked, by default); `msg_invite_guild` reads it.
  - Autosplit: `IsAutoSplitEnabled` (the profile's byte at 3348); a click says 12036 or 12037 in
    0x111 and `CEverQuest_ToggleAutoSplit` (@005376af) sends `OP_SpawnAppearance` 28 (0x1c) with it.
  - Anonymous and Roleplaying: one state, `DAT_00798ad0` (our spawn's `AnonymousState`): 1
    anonymous, 2 roleplaying, 3 both. Anonymous checked at 1 or 3, Roleplaying at 2 or 3; a click
    adds or takes 1 (Anonymous) or 2 (Roleplaying), says 12034/12035 or 13233/13234 in 0x111, sends
    `OP_SpawnAppearance` 21 with the state, and `SavePC`; Roleplaying also retints our name
    (`CDisplay_SetNameSpriteTint`). Unlike /anonymous, the page doesn't stop Anonymous while
    roleplaying. `/roleplay` (@004fc433) on the same state: "off" (3 letters) sets 0 from 2 and 1
    from anything else (0 included: /roleplay off makes you anonymous), "on" (2) sets 2 from 0 and
    3 from anything else (2 included), anything else steps 0 -> 2, 1 -> 3, 2 -> 0, 3 -> 1; it says
    13233 or 13234 (by the state under 2) and sends it as the page does.
  - `/autosplit` (@004fb3cd): "off" (3), "on" (2) or toggled, says 13197 or 13198, and
    `CEverQuest_ToggleAutoSplit`. Coins from a corpse say 12071 "You receive %1 as your split." with
    it on, 12072 off (`EQ_Main::DoLoot`).
  - Allow trading with: `DAT_00798ad8`, 2 everyone (by default), 1 party members only, 0 no one, on
    the combo box's choices the other way round. `msg_req_trade` (@004e7231) turns a request down
    with `OP_TradeRefused` reason 'b' at 0 and 'c' at 1 unless the trader's in our group, then says
    1447.
  - Fast Drop: `/fastdrop`'s setting (`DAT_0079966c`): -1 never is the third choice, 1 the second
    (without confirmation), anything else the first. A pick runs `_fastdrop` with eqstr 12946 "off",
    12947 "on" or 12989 "never", which says so.
  - Load UI Skin: `CLoadskinWnd::Activate` (see UI skins, under Character select).
  - The sliders, 21 ticks (`SetNumTicks(0x15)`): Sound Realism (`DAT_00798b04`,
    `EqSoundManager::SetEffectsLevel`), Music Volume (`DAT_00798afc`) and Sound Volume
    (`DAT_00798b00`), each at value * 100 / 20 hundredths, and the value label beside each "%d %c"
    (the same percentage, a space and '%'). `CSliderWnd::SetValue` notifies only when the value changes, so
    a label keeps the XML's "0 %" until its slider first moves off 0.
- **The Filters page** (`COptionsWnd`'s `OptionsChatPage`, `frontend/options_window.*`): `Chat0`..`Chat9`
  are guild chat, socials, group chat, shouts, auctions, OOC, my misses, others' misses, others'
  hits and attacker missing me (`ChatArray`, DAT_00798bf4..c18), checked when shown; `DamageShields`
  and `NPCSpells` are checked when their switch is 0 (DAT_00799670, DAT_00799658, 1 hidden); the
  `PCSpellsComboBox` (all, off, group), `BardSongsComboBox` (all, me, group, off),
  `CriticalSpellsComboBox` and `CriticalMeleeComboBox` (all, me, off) show their switch as the
  choice. `SyncChatPage` (@0042a897) sets them when the window's made and when the tab's picked
  (`ProcessChatOptionsTab`), so a `/filter` while the page is up shows on the next pick.
  `ChatPageWndNotification` (@0042c747) takes a click's check or a combo's choice (in range) into
  the switch, then `CEverQuest_send_update_filters`, `saveOptions` and `saveOptions2` (eqOptions1.opt
  and eqOptions2.opt in eqgame; Gnomebrew.ini's `[Filters]` here). The constructor also gives every
  page's combo boxes (the General, Display, Keyboard and Filters pages' eleven)
  `CComboWnd::SetColors(0xffffffff, 0xffffff00, 0xff808080)`: their lists' text, hover and choice
  colors.
- **Combo boxes** (`CComboWnd`): the choice in its text color (+0x68: white from the constructor,
  `SetColors`' first color, the list's text color too; grey disabled) down the middle of the client
  area left of the button, which is as wide as its `Button` template's Normal and drawn Pressed
  while the list is down. The list hangs from the box's bottom, as wide as the box left of the
  button and half a line plus a line a choice tall, `ListHeight` at most (`GetListRect`,
  `InsertChoice`). A press on the box drops it; a press on a choice picks it. The list is a
  `CListWnd` of style 0x110000 (`CComboWnd::CComboWnd`), so it draws the choice on its select
  color (`DrawLine`) and the row under the mouse in its hover color (`DrawItem`): `CListWnd`'s red
  and yellow on white text, unless `CComboWnd::SetColors` (@005a1720, `CListWnd::SetColors` on the
  list) changes them. `InsertChoice` (@005a1750) adds a line's height to the list's
  (`CComboWnd+0x104`, half a line to start) and past `ListHeight` (+0x100) holds it there and gives
  the list style 1, a
  scrollbar from the box's `DrawTemplate` (`SidlWindow::ComboScrolls`, `ComboListView`): arrows,
  gutter, thumb, held and wheel as any scrollbar's, the list staying down, its range the choices'
  lines past its client's height. `HandleLButtonDown` only shows and hides the same `CListWnd`, so
  it keeps its scroll position while it's put away (`Control::list_scroll`).
- **List rows** (`CListWnd`): only `CContextMenu::AddMenuItem` and `EnableMenuItem` call
  `EnableLine`, so only a context menu has disabled lines (`IsLineEnabled`); no list is given style
  0x20000, so `HandleListItemClick`'s multiselect (`ToggleSel`, `ExtendSel`, `ClearAllSel`) never
  runs; and `DrawItem`'s mouse-over notification to the parent (0x14, the row, sent drawing column
  0 under the cursor) is acted on only by `CContextMenuManager::WndNotification`, which opens the
  submenu of the item under the mouse.

## Spells

- **Spell data:** `spells_en.txt` (`core/spell_file.*`): names, the casting texts, range, cast time,
  recast, the first SPA, target type, `goodEffect`, `AEDuration`, `CastingAnim` / `TargetAnim`,
  both effect indexes, `new_icon` and `deleteable`.
- **Spellbook** (`frontend/spell_book.*`, `CSpellBookWnd` and `CCastSpellWnd`): the gems' book
  button or `/book` opens it for casters and sits us down; standing up closes it.
  `CSpellBookWnd::Activate` (@0043441f), when we weren't sitting, turns auto attack off (12371,
  0xd) after `ChangeStance(0x6e)`, whether the sit took or not (on a horse it doesn't). Left and Right
  turn two pages. Slots show the spell's `A_SpellIcons` cell on `Red`/`BlueIconBackground`.
  Scribing is a scroll on the cursor clicked onto an empty slot: `StartSpellScribe`'s checks, 92
  ticks, then `OP_MemorizeSpell` 0. Memorizing is a book spell onto the cursor (`CCursorAttachment`
  type 1) clicked onto an empty gem, `OP_MemorizeSpell` 1; a gem's right click forgets it (2). Two
  slots right clicked swap (`OP_SwapSpell`); Delete asks, then sends `OP_DeleteSpell`.
  Memorizing counts down 92 ticks (`GetSpellMemTicksLeft`, @00434c05), a step each
  `(class level - level + 5) * 100` ms (100 at least): 1, a bard's `(INT + DEX) / 30 + 1`; with
  Meditate (`HasSkill(0x1f)`), a bard with AA 0x7b (`AAAbilities[0x7b]`) doubles it, anyone else
  adds `2 + Meditate / 10`. Nothing starts while any window waits on the zone: memorizing
  (`BeginMemorize`, `StartSpellMemorizationDrag`), scribing (`StartSpellScribe`) and forgetting
  (`HandleSpellRightClick_MemorizeSpellFromGem`) need `DAT_007d0254` at 0, a gem's cast
  (`HandleSpellLeftClick`, @0040a4f5) `DAT_007d0258` too.
- **Gems:** the spell's `A_SpellGems` icon on the background ring in its target type's color,
  dimmed until it can be cast (`RefreshSpellGemButtons`, `setGaugeColor`).
- **Casting** (`frontend/spell_cast.*`, `CastSpell`): nothing is cast unless
  `CEverQuest_IsOkToTransact` (with the new UI): "You are too distracted to cast a spell now!"
  (12440), an item's click without a word. So never on a ship, a launch or the ghost ship, always on
  a rowboat, and elsewhere not with a merchant, bank, trade, loot, trainer, bazaar, spellbook or
  world container window up, nor while camping or waiting on the zone. The old UI asked only its own
  `CanTransact`, and let bards by. Then standing (12441), divine aura (SPA 40, 174) and stunned
  (175). Past those our invisibility ends, whether or not the cast gets any further and whatever is
  cast: the first buff with each of SPA 94, 12, 28 and 29 goes, and if VisibilityState still isn't 0
  (hidden, a second buff, a GM's) it's set, the next ones go too and the zone is told
  (`OP_SpawnAppearance {us, 3, 0}`), then `CEverQuest_CancelSneakHide` (12337, 12338;
  `Abilities::CastEndsInvisibility`).
  Modulation (1502) and Mystical Transvergance (2716), from a gem or an item, are checked before the
  line of sight: "Your spell did not take hold." (263) when the first effect's base (-225, -450) would
  take all our HpMax (not our HP), then "Spell recast time not yet met." (236) within 300 s of the last,
  by `time()`. Passing sets the last to now, though a later check may still refuse the cast. It's
  EQ_Character+0x1a3c, the profile's `LastModulated` (@6720), one for both spells; EQMacEmu keeps it
  for 1502 alone, so a relog clears 2716's (`SpellCast::Modulated`, `ZoneProfile::last_modulated`).
  Checked live with both rods.
  A gem click or `/cast 1-8` then runs eqgame's checks
  and messages (standing, level, line of sight, mana, target type, range, body type, pet spells),
  sends `OP_CastSpell` and shows the casting window's gauge. The zone answers with
  `OP_MemorizeSpell` 3 for the recast and recovery, `OP_ManaChange` to end the cast, and
  `OP_TokenText` for why one failed. A gem click stops a bard's song. The cast time is the
  spell's plus `GetAACastingTimeModifier` and `GetFocusCastingTimeModifier`, no less than half of
  it, with "Your %1 shimmers briefly." (12444, color 0x108) when a focus item changed it; the
  range is the spell's plus `GetFocusRangeModifier`, at most five times it (a player's; an NPC's
  is 1.2 times, at least 500).
- **Focus effects** (`frontend/spell_focus.*`): an item's focus spell (`FocusEffect`, +0x166) on a
  worn item (slots 1..20) or a buff whose first effect (SPA) is the focus's kind: 127 cast time
  (a base percent of it off), 129 range (a base percent of it more, truncated), 130..133 the
  others' kinds. `GetFocusItem` (@004c41b5) takes the matching worn item with the highest base,
  `GetFocusEffect` (@004c42cb) the matching buff with the most negative base if any is negative,
  else the highest; warriors, monks, bards and rogues get none. `DoesSpellMatchFocusFilters`
  (@004c4432) checks the focus spell's later effects in order until a 0xfe: 134 the spell's level
  for our class at most the base, 135 its resist type (`+0x89`, spells_en.txt field 73), 136 its
  target type (a negative base excludes it), 137 an effect it has (negative: hasn't; its table at
  @00606c64 counts 0 and 79, 33 and 71 as each other, and every other effect as 0), 138 beneficial
  or not (`goodEffect`), 139 the spell id (negative: not it), 140 the least duration
  (`CalculateSpellDuration` at our level), 141 no duration at all, 142 the least level, 143 and
  144 the least and most cast time.
- **Lay on Hands and Harm Touch** (`UseSkill`'s 'k', 107, and 'i', 105, for which `InitInnates`
  sets +0xc7e for a paladin and +0xc7a for a shadow knight; `CSkillsSelectWnd::SetTypesToDisplay`
  lists Slam, 111, +0xc86 for races 2, 9, 10, 90, 92 and 93 by the spawn's race (SetHeights runs
  InitInnates again for an illusion), then them, after the skills; Slam takes the combat timer
  and is `DoAttack(100, 10)`, a bash without UseSkill's shield check):
  with nothing waiting on the zone and `RecastTimeout[9]` past, `CastSpell(9, 87 or 88)`; else
  "You haven't recovered yet..." (12029, 0x10e). `CastSpell` sets that timer 10 s on for the
  zone's answer, and `OP_MemorizeSpell` 3 for gem 9 the spell's recast less 720000 ms a rank of
  the class's AA (`AltAdvManager_AdjustSpellRecastTimeByClassAbility`: a paladin's 200, a shadow
  knight's 201). The skill names past 100 are `InitializeSkillData`'s: Slam 6604, Lay Hands 6605,
  Harm Touch 6606.
- **Fizzles and channeling are the zone's.** eqgame's own rolls, `SpellFizzled` (@004c712b, from
  `CastSpell`) and `CastingRequirementsMet` (@004c5a5d, from `DoPassageOfTime` at the cast's end),
  only run while `DAT_00798560` or `DAT_00798620` is set, and nothing in the exe ever sets them
  (only `CEverQuest`'s constructor, `DoLogin` and `DoAttack` clear them): they are the offline
  build's leftovers. Online the zone rolls both (`Client::CheckFizzle`,
  `Mob::CastedSpellFinished`) and answers: `OP_TokenText` 173 "Your spell fizzles!", 439 "Your
  spell is interrupted.", 213 to stand still, `OP_FormattedMessage` 270 "You regain your
  concentration and continue your casting.", then `OP_ManaChange`. EQMacEmu's formulas follow the
  offline code: the fizzle chance is 95 when the spell's difficulty (`+0x97`) is 0 and SPA 112
  isn't negative; otherwise the casting skill plus SPA 112, plus `5 * (18 - min(level - 1, 50))`,
  plus the prime stat / 10 (WIS, INT, or a bard's (DEX + CHA) / 2), less 0..10 and the
  difficulty (none over level 55, over 40 for paladins, rangers and shadow knights, none on
  Superior Healing (9) but a cleric's, a bard's at most 15), kept to 5..95 (a bard's 1..95);
  then with a specialization the skill / 10 + 1 (under 252) and Spell Casting Mastery (0x14:
  2, 5, 10), at most 98; silenced (SPA 96), it fails. A fizzle costs the spell's mana * 4 / 10,
  at most an eighth of max mana. Channeling: not standing fails; hit or moved more than 0.1, a
  move of more than 1 (or an animation) fails, otherwise one roll of 1..390, by Channeling Focus
  (0x18) 95, 90 or 85%, against `min(370, Channeling + level + (3 * (level - spell level) + 35
  over spell level + 5))` for each of `hits * 3 / 4 + 1`, fails over it from 39 up. A magician
  with Elemental Pact (0x43) needs no reagents for a pet spell (SPA 33).
- **Others' fizzles and interrupts** (`frontend/spell_casting.*`, `frontend/frontend.cpp`):
  `OP_SpellTextMessage` (0x41d3: spawn id, text) and `OP_SpellTextMessageStringID` (0x4241: spawn
  id, u32 eqstr id, NUL-separated arguments from 6, at most 9, `CEverQuest_HandleWorldMessag2`)
  are `HandleWorldMessage`'s lines about someone's spell: "%1's spell fizzles!" (1218), "%1's
  casting is interrupted!" (12478), "%1 regains concentration and continues casting." (1033), "A
  missed note brings %1's song to a close!" (1219). Only for a spawn in the zone, in color 0x108,
  as the filters say (StartCasting's rule above).
  The zone sends these to all but the caster, within 200 units. Checked against the live zone:
  one character fizzling and one stepping away while casting (`--cast-move`) told the other.
- **Our own interrupt** (`frontend/spell_cast.*`, `StopSpellCast` 1 by way of `StopSpellCast2`):
  only msg_stat_change's SpawnAppearance 0x12 (link dead) of 0 on us (@004df6eb) calls it live; the
  zone sends that as a charm or fear ends (`Client::AI_Stop`). A spell, not a bard's song, prints
  "Your spell is interrupted." (439, color 0x121) and sends `OP_SpellTextMessage` (our spawn id,
  "%1's casting is interrupted!" (12478) with our name, strlen + 6 bytes) for the zone to pass on
  within 200; there's no `OP_ManaChange` (only how 0 sends one). A song ends "Your song ends
  abruptly." (12686). `ApplyDamage`'s stun (type 10 or 30 from an attacker, a 2..10 roll, not
  spells 859..1023) and `DoPassageOfTime`'s calls with 1 never run online: `ApplyDamage` is only
  called by `TakeFallDamage`, `ProcessEnvironment` and `ProcessAirSupply` (types -4, -10, -5, no
  attacker), and the others are in the offline cast's end. `OP_Stun` is `StunMe`, which leaves the
  cast alone; the zone interrupts a stunned cast itself.
- **Ladders** (`PlayerMovement::GetOnLadder`, `ZoneView::ClickLadder`). A left click on the world
  with no spawn and no switch under it is `CEverQuest_ClickedObject`, whose
  `CDisplay::GetClickedActor(..., 1)` (@004b008a) calls `CDisplay::GetOnActor` (@00504202) on the
  actor hit (`t3dGetClickedActor`: the nearest actor triangle under the cursor, so a ladder's rungs
  and rails, not the gaps between them). Only a zone object `SpriteCallBack` typed 6
  (`t3dGetActorUserData`: its name starts `LADDER`) counts. Its `t3dGetActorLocation` (y, x, z, heading: the placement's, heading its
  rotation about z) and `t3dGetScaledActorBoundingRadius` r (what GetOnActor uses as its height)
  give: already climbing (ActorInfo+0x189 6), our heading snapped to the ladder's (`HeadingDiff`
  of 256 to its opposite); else farther than 25 across the ground (`TrueDistance` with 0, no
  height) from (y, x, z + r) says eqstr 12008; else, with our Position.z (feet +
  ModelHeightOffset) over `z + r * 0.7`, our center goes to `z + r - ModelHeightOffset` (1.5 when
  that offset is 1.5 or less) at our collision sphere's radius (`t3dGetSphereRadius`, 2 at least)
  + 0.5 from the ladder toward its heading + 256, facing its heading, or failing `CanIFitHere`
  toward its heading facing the other way (neither: nothing); then `UpdatePlayerActor`,
  MovementSpeedY and X along our heading times that reach + 2, MovementSpeedZ and MovementSpeed 0,
  Pitch -75 (of 512), 0x189 = 6, ActorInfo+0x190 and +0x1c4 0, and the floor height under us. A
  click lower down does nothing. While 0x189 is 6, `process_physics` (@0054d964) skips gravity and
  damps as on the ground (0.625 kept, the push 0.8) but keeps the pitch's rise (0.8).
  `CDisplay::MovePlayer` clears it, before its collision, as soon as `process_physics` has moved us
  0.001 or more on any axis from the actor's location (`t3dGetActorLocation`: where the last frame
  left us); `DoTeleportB` and `MoveLocalPlayerToSafeCoords` clear it too, and nothing else sets
  it. So it holds only while we hold still: GetOnActor's own push moves us the next frame, the
  climb is over and gravity takes us down the ladder (`CDisplay_IsCollisionValid` takes a zone
  object's actor, user data under 0x11, as solid, so the ladder's mesh stops the push). The climb
  animation `ProcessAnimation` (@004dad79) has for it (23, by MovementSpeedZ, while it's 6) is never
  reached: standing still goes to the idle branch first, and moving has cleared it. Ours:
  `PlayerMovement`'s `m_climbing` cleared by any move, and `ZoneView::ClickLadder` against the
  ladder's triangles (`ZoneObject::triangles`, `RayHit`). Checked with South Qeynos' LADDER14 (66
  triangles, 1.5 thick and 7 wide, rungs about 4 apart): from beside its top, 22 units down to
  the ground in about a second.
- **Breath and drowning** (`FrontEnd::BreathPassageOfTime`, `CanIBreathe`, `MaxAirSupply`).
  `EQ_Character::CanIBreathe` (@004c0dab): yes with the head's environment (ActorInfo's
  `IsSwimmingUnderwater`) under 5 outside a no-air zone (`EQWorldData::IsNoAirZone` @00523f31,
  `IsSpecialZone` flag 0x4000, which `EQWorldData::EQWorldData`'s AddZone gives The Grey, 171,
  alone), for deity 20000, for races 74, 24 and 35, and otherwise only with SPA 14 (water
  breathing) over 0. `EQ_PC::MaxAirSupply` (@004d064f): `(STA - 30) * percent / 100` as a short,
  10 at least and `percent` at most, `percent` 100 or Innate Lung Capacity's (AA 0x10) 110, 125,
  150; an Iksar (race 128) 127. `EQ_PC::ProcessAirSupply` (@004d0568) runs on `DoPassageOfTime`'s
  tick (ActorInfo's `LastTick`, over 1000 ms) for a living player: breathing, `AirSupply`
  (+0x1708) to the max; else one off a tick, and at 0 `Max_HP * 0.125` (the double at 0x5e8c78)
  as `ApplyDamage` of type 0xfb (-5), which reports `OP_EnvDamage` and our death past -10 HP.
  The breath gauge (EQType 8, `fn_GetGaugeLabelFromEQ`) is `AirSupply * 1000 / MaxAirSupply`.
  `CBreathWnd` (@00408bee, "BreathWindow"), activated by `CDisplay_ActivateMainUI`:
  `UpdateBreathIndicator` (@00408c7d), past 500 ms since last, shows it while `CanIBreathe` says no
  and hides it once it says yes. `AirSupply` comes in with each zone's profile (byte 5900,
  `air_remaining`; EQMacEmu sets it to the lung capacity on zone-in unless
  `AlKabor:RememberAir`), copied into `pinstPCData` with the rest; full until one has come.
  Checked in the preview's `breath` test (The Grey's flag faked).
- **Anyone's casts** (`frontend/spell_casting.*`): `OP_BeginCast`, `OP_Action` and `OP_Damage`.
  `CEverQuest_StartCasting` prints "%1 begins to cast a spell." (ours is 12205; a bard's is
  `other_casts`; rogue poisons are silent). `TriggerSpellEffect` plays the caster's `CastingAnim`,
  except for a bard without an instrument. `ReportSuccessfulHit` prints `cast_on_you`,
  "You have taken %2 points of damage." or `cast_on_other` (within 75 units of the target), and
  plays the target's `TargetAnim` (`D02` for detrimental damage).
- **Stuns** (`FrontEnd::StunMe`, `StunPassageOfTime`): `OP_Stun` (0x415b, `Stun_Struct` {u32 ms})
  is `EQ_Character::StunMe` (@004c0001). Under divine aura (SPA 40) nothing happens. Under 1000 ms
  is 1000 for a player, so the zone's 0 (`Client::UnStun`) stuns us for a second unless we're
  stunned already. With the ActorInfo stun timer (+0xc4) clear it's set to now plus the duration,
  StunnedState goes to 1, the reverb takes the drugged room (`CDisplay::SetSpecialEnvironment`
  0x17), our speed goes to 0 and "You are stunned!" (12479) prints in 0x111; a stun while stunned
  does nothing (the zone doesn't chain a player's either). `DoPassageOfTime` clears it once the
  timer passes: StunnedState 0, "You are unstunned." (12498, 0x111), `SetGenericEnvironment`.
  Stunned (`ProcessControls`' `local_10` 0) we've no control: no movement, turning, jumping, auto
  attack swings or auto-follow, as sitting. `CastSpell` refuses under divine aura ("You can't cast
  spells while invulnerable!", 174) then stunned ("You can't cast spells while stunned!", 175),
  both in 0x121 right after the standing check, for gems and clicked items alike. `DoAttack`
  (melee, the Range button, combat skills) says "You can't attack while stunned!" (125, color 0xd)
  after its casting check, and refuses without a word at StunnedState 2 (frozen), 3 (knocked
  out), 4 (dead) or 7 (set by nothing), with `DAT_007985f0` set (MSG_HARMLESS_SET 0x4078 naming
  us, cleared by MSG_HARMLESS_CLEAR 0x40c9; EQMacEmu sends neither) or with the character's +0xd00
  set (profile int 3332, which EQMacEmu leaves 0; the character info is the profile 4 bytes on);
  pick pockets says "You can't try to steal while STUNNED!" (12407) after
  the corpse check. A new zone starts unstunned (`StartWorldDisplay`'s `SetGenericEnvironment`).
  The zone interrupts a stunned cast itself (`Mob::Stun`).
- **Lifetaps** (`SpellCasting::TapReply`, `FrontEnd::SpellDamaged`): after our tap (target type
  13) lands, the zone sends us a second `OP_Damage` of type 231 from us and on us, its damage the
  negative of the tap's (`Mob::CommonDamage`'s lifetap packet). `ReportSuccessfulHit` gives it no
  line. With damage under 1 (a tap that took HP) and us under level 35, eqgame runs
  `CEverQuest_send_social(0, "", "")` (/smile at our target, or alone) and `_say` "Ahhh, I feel
  much better now..." (12117), putting back the text we last said afterwards. With 1 or more it
  sends `OP_SpellTextMessage` (0x202 bytes: our spawn id, then "%1 groans and looks a little
  weaker." (13301) with eqstr 12185 "You" as %1, so others read "You groans...") and prints "You
  groan and feel a bit weaker." (12116) in 0x108.
- **Spell filters** (`SpellCasting::SpellTextShown`, `DamageShown`): the client also hides
  lines by /filter's PC Spells (`DAT_00799654`: 0 all, 1 off, 2 the group's), NPC Spells
  (`DAT_00799658`: 0 shown) and Bard Songs (`DAT_0079965c`: 0 all, 1 ours, 2 the group's, 3 off),
  with `pinstGroup` (our group's spawns in the zone) as the group. `CEverQuest_StartCasting`'s
  line about the caster and the zone's lines about someone's spell (below) go by one rule: a
  bard's (class 8, NPC or not) by Bard Songs, ours unless 3, a group member's at 0 or 2, anyone
  else's at 0; anyone else's always ours, a group member's at PC Spells 0 or 2, another player's
  at PC Spells 0, an NPC's or a corpse's at NPC Spells 0. `ReportSuccessfulHit`'s spell branch
  (type 231, after the 75-unit rule) goes by the caster, or the victim when there's none: a bard's
  ours unless 3 and anyone else's at 0 or 2, whether in our group or not (the asm at @0052ac2a
  searches the group and then reads `DAT_0079965c` either way); anyone else's is shown when it's
  ours or lands on us, by PC Spells 0 or 2 when the caster or the victim is in our group, and
  otherwise by PC Spells 0 for a player or NPC Spells 0 for anything else. Its first print (the
  `local_454` line) never runs for a spell, as that string stays empty.
- **Buffs** (`frontend/buffs.*`): the profile's, a spell landing on us (`HitBySpell`, with
  `FindAffectSlot`'s stacking, blocking and overwriting), `OP_Buff` both ways, the 6 s tick and
  expiry, and a click taking a beneficial one off. The buff window shows the icons on red or blue
  and blinks their last ticks. With Alt down and the mouse over it, `CBuffWindow::PostDraw`
  (@004095fe) draws every button's tooltip at the button's right less 5, less its column's number
  times the button's width (plus 1) over the columns, and at its top plus 15 times the column's
  number mod 3. Buffs count in the stats, resists, AC, max mana and speed (SoW,
  snares, roots), and max HP is `Max_HP`'s, not the zone's HP updates.
- **What a buff does as it lands and fades** (`FrontEnd::BuffEffect`, `HitBySpell`'s loop over the
  effects and `RemovePCAffectex` @004cb0e2): levitation (57) is `EQ_Character::Levitate`
  (@004cac0d: `SetNoGrav(2)` on us and our horse, `OP_SpawnAppearance` 0x13 of `LevitationState`
  2), levitating (see Flying and levitating) until it fades; `MountEQPlayer` (@0051fd83) passes a
  `LevitationState` of 2 to the horse as we get on, and fading lets only us down
  (`EQPlayer::Levitating` 0: our `LevitationState` 0, gravity, `LevitationMovementCounter`
  0xffff), so the horse floats until we're off it; invisibility (12, to animals 28, to the undead 29)
  is `UpdateMyVisibleStatus`; seeing invisible (13) is `CanISeeInvis` (@004c0d02,
  `TotalSpellAffects(13, 1)` over 0), which `CDisplay_IsInvisible` asks of a spawn with
  `VisibilityState` 1 (a GM's stays unseen by all but GMs), and fading it drops a target now
  unseen; infravision and ultravision (65, 66) set Vision1 and Vision2 (0 is on), which
  `InitInnates` puts back to the race's as they fade (ultravision first), then
  `TurnInfravisionEffectOff` (@004b1559: the glow's flag, the decompile's
  `this[1].field_0x164`, off and every spawn's constant ambient black), which `SetAmbientLight`
  turns back on only under 0.53 of sky light, so a race's own infravision has no glow from then
  until the sky's light falls under 0.53; the lens (87) is
  `SetViewAngle` of its value (CDisplay+0x2890, `ChangeVideoMode`), back to the view's as it
  fades; Bind Sight (73) needs a target (214, the buff cleared) and is `SetViewActorByName`
  (@004b3527) of its name: the camera sees from that spawn's eyes, "Successful change to %1's
  perspective." (1277) or "I can't find a player named %1!" (1276), color 13, and quietly from
  our own; fading it (or the Eye of Zomm, 67) is our own name again, "Returning to your own
  perspective." (1275); Locate Corpse (77) is `eqspa_locate_corpse` (@004cac8a): with no target
  the nearest corpse (`FindClosest(0)`, 10000 at most), with one "Finding Target Player
  corpse..." (12445) and the first corpse whose name starts with the target's; found, our target
  and faced, "You sense a corpse in this direction." (1563, 0x108), else 12447 or 12446 (0x121).
  `HandleSpecialPCAffects(1)` (@004c62bd, from `EQPlayer::EQPlayer` as we're made in a zone)
  takes the zone-only buffs off (67, 31, 58, 22, 23, 73, 64; an enchanter's illusion stays with
  Permanent Illusion, AA 0x37) and does the rest's as they land (blindness again); `do_change_form`
  calls it with 0, which keeps them all. Blindness (20 and 34) sets ActorInfo+0x18d, and
  `RealRender_World` then clears the world it drew to black (`CDisplay::ClearScreen`'s eqgfx call
  with 0), the windows drawn over it; only 20's fading clears it, so 34's lasts to the next zone's
  new ActorInfo (`ZoneView::SetBlind`). Charm by another (22) and fear (23) are
  `EQPlayer::HandoverControlToZoneserver` (@0050b783): for us only "You lose control of
  yourself!" (1461); the zone's `OP_FreezeClientControl` does the rest. The Eye of Zomm (67) does
  nothing as it lands: `ProcessAffects`' 6 s tick looks for "Eye_of_<our name>" each time
  (`EQPlayer_get_player_partial_name` @0050820e: both trimName'd, a case-blind prefix, the
  shortest name and the first of equal ones; `ZoneSession::PlayerByPartialName`), stops what
  pinstCharSpawn was, makes the eye pinstCharSpawn and `SetViewActorByName` it. The keys then
  drive the eye with our own ProcessControls and process_physics (`ZoneView::Steer`: a
  `PlayerMovement` with its size, race and speeds; mouse look turns it), and its
  `OP_ClientUpdate` goes with its id, which EQMacEmu takes while `has_zomm` and sends on to
  everyone else, never back to us. While we walk it, `MovePlayer` runs on it, not us, so the
  eye's head gives the underwater sound (`headEnvironmentChange`). Fading, `RemovePCAffectex`
  calls `headEnvironmentChange` on pinstCharSpawn with our head's water, makes our horse or us
  pinstCharSpawn whatever it was (a boat's helm let go, the zone not told) and, off a horse only,
  `SetViewActorByName`s us;
  `~EQPlayer` of a pinstCharSpawn not us takes the SPA 67 buff off (`RemovePCAffect`) and makes us
  pinstCharSpawn.
- **A spell with no duration landing on us** (`FrontEnd::SpellBind`, `SpellGate`,
  `SpellShadowStep`, `SpellTeleport`): `HitBySpell`'s loop over its effects for a spell whose
  duration formula is 0, on us as a player. EQMacEmu leaves gate and the teleports to the client
  (its `SE_Gate` gates only NPCs; for the teleports the client sends the zone request itself).
  - Bind Affinity (25): in a no-bind zone (`EQWorldData::IsNoBindZone` @00523f23,
    `IsSpecialZone` flag 0x20, which `AddZone` gives The Grey, ponightmare, poinnovation and
    nightmareb) eqstr 105, color 0x121. Cast by us or a GM (Entity+0x109): with FV's rules
    (`OP_LogServer` at 0) every zone counts as an expansion's, else a time type 1 zone counts as
    the original world's and the rest by `EQWorldData::ExpansionZone` (every one an expansion's on
    a server of type 4); a GM's, one of the original world, time types 2..4 or
    `EQ_Character::InSpecialBindSpot` (@004cadbc: boxes by the server's y, x and z in zones 13, 78,
    84, 92, 93, 110, 113 and 114) bind us here (ZoneBoundId, ZoneBoundY/X/Z from our position)
    and `SavePC(0, 1, 0xe)`; otherwise 259. Cast by someone else, time types 2..4 or the special
    spot bind us here (no save), otherwise 259. EQMacEmu binds us by its own rules too.
  - Gate (26): under 98 in 100 (`RandNbr % 100 + 1`), off any boat (AttachedEntity, EQ_Character
    +0xcb4), at our bind (ZoneEnter too), the wave 0x89; in this zone onto the floor there
    (`GetPlayerFloorHeight`, `UpdatePlayerActor`), else `MoveToZone(ZoneBoundId, "gate spell", 0,
    6)`; otherwise "Your gate is too unstable, and collapses." (260, 0x121).
  - Shadow Step (42): up to 10001 tries of a random heading (0..511) and distance (4, or `4 +
    RandNbr % (value + 2)`), from our place at our height; the first that
    `CDisplay::IsValidTeleport` (@004af646) takes is ours, the wave 0x89, onto the floor. It takes
    a place `s3dCollideSphereWithWorld` reaches from us unblocked (CDisplay+0x2cc0's sphere,
    `t3dCreateSphere(1.0)` in `StartWorldDisplay`: radius 1) that isn't a zone line, nor is each
    2 back toward us along the heading while more than 2 of the distance is left. Only
    `GetEnvironment`'s out flag counts (a type looked at, up to the first known prefix, with TP
    at 3 and 4); its return isn't read, so water, lava and slime are fine. None: "Nothing
    happens." (12399, 0x111).
  - The teleports (83, 88 and 145): Succor's kind (88) does nothing 1 time in 100; Decession (2558)
    and Greater Decession (3244) only from a member of our group (`EQ_PC::IsAGroupMember`). With
    a zone named (spells_en field 3, EQ_Spell+0xd8), off any boat, at the spell's base values (y,
    x, z, the heading) in that zone (`GetIndexFromZoneName` of the name); the evacuations named
    "same" (2558, 1567, 1626, 1627, 1628, 2771, 2183, 1566, 2184, 3244, 3073) go to this zone's
    safe point, heading 0, and `MoveToZone(this zone, "portal spell", 0, 7)`. Then the wave 0x89,
    and in this zone onto the floor there (not for spell 1476), else `MoveToZone(that zone,
    "portal spell", 0, 7)`. Another spell to "same" (3921, Guide Evacuation) gets zone 0 from
    `GetIndexFromZoneName` and asks for it.
  - The senses (52 undead, 53 summoned, 54 animal; Sense the Dead, Sense Summoned, Sense
    Animals): `EQ_Character::FindClosest(1, ...)` (@004bfb72) of TargetType 3, 8 or 12; 27, 8 or
    28; or 21: the nearest NPC (3D, under 10000) that isn't a horse with a rider, our pet or a
    player's pet becomes `pinstTarget` (not through the target command) and we face it, our horse
    too; 12471, 12473 or 12472 in color 0x108, or none 12474 (0x121). `FrontEnd::SpellSense`.
  - Sense traps (51): the first switch in `pinstSwitchManager`'s list (each new one goes at its
    head) that `GetSwitchDamage` says hurts, faced; 12475, or 12476 (both 0x10e). Not the nearest.
  - The cursor item (all through `CEverQuest_dsp_chat`, color 0x111, unless said): 38 says 12452
    with nothing there, 12451 for a common item with its magic flag, else 1562. 61 (Identify) says
    "Item Lore: %s." (the exe's own text, 0x108) with the lore past its first mark (`~ * # & !`) and
    a second one (checked against `!` by the first character, a slip), and for a book first 12450
    with `GetLangDesc` of its language (the item's union byte 2, packet offset 230); with nothing
    there it says nothing (it fills "You are not holding an item!" and never prints it). 62 says
    12452 with nothing there; else dashes, and for a common item its name, dashes, "Skill: %1"
    (12453, `EQPlayer_SkillUsed`, unless 28), DMG and AC (12454; 12455 without AC; 12456 without
    DMG, AC even at 0), the non-zero stats run together (STR, DEX, STA, CHA, WIS, INT, AGI, HP,
    MANA, SV FIRE, SV DISEASE, SV COLD, SV MAGIC, SV POISON: 12457..12470) with a line said each
    time more than three are in it (the count isn't restarted after SV MAGIC), and dashes again.
    No TAKP spell has 38, 51, 62 or 72.
  - Corpses: 72 on a corpse target (Type 2 or 3) sends MSG_PRESERVE_CORPSE (0x4106, the corpse's
    spawn id) and says 12449 with its name, else 12399 (both 0x111). 81 (Resuscitate and the
    other rezzes), on us as a player with a corpse target, sends `OP_RezzRequest` (0x412a,
    `Resurrect_Struct`: the corpse's id, our zone, its y, x and z, the effect's value, our name as
    the rezzer, the spell, its name; the rest 0), which EQMacEmu doesn't handle from a client.
  - Feign death (74): `ChangeStance(0x73)`.
  - An illusion landing as a buff (58, `eqspa_change_form` @004ca8b2) builds an Illusion_Struct it
    never sends and puts the form on only offline (SpawnId 0); online OP_Illusion brings it. Into
    race 142 or 143 without a zone object of its kind near (`GetNearestActorTag` type 7 or 8) the
    buff's slot is emptied and HitBySpell stops. As an NPC to fight it stops too, the slot kept.
- **A GM's /becomenpc on us** (`OP_GMBecomeNPC` 0x418c, which EQMacEmu hands on to its target):
  HandleWorldMessage says "You are now able to kill anyone (or be killed) as if you were an NPC."
  (1382, color 0xd) and sets PCData+0xd14. The profile copy (0x2104 bytes from `OP_PlayerProfile`
  byte 4 into PCData) covers it: profile byte 3352, in a block EQMacEmu leaves 0, so it lasts until
  the next zone. Read by `eqspa_change_form` (no form, above), `CastSpell`'s mana check (only with
  deity 20000, item or not; else not for an item's), `encum_factor` (the slow below a third of our
  HP from level 1, not 4), `SpellFizzled` (offline) and `EQ_PC::PrepareForRepop` and
  `RefitNewbieEQ` (a level under 10 treated as 10, offline or the next profile's). Ours:
  `ZoneProfile::become_npc`.
- **Luclin effects** (`frontend/spell_effects.*`, `render/spell_particles.*`): a spell's
  `SpellsNew.eff` record plays stage 0 while casting and stage 2 on landing, each emitter chosen by
  the caster's level (NPCs count as 1). The emitters sit on the caster, the target or a summoning's
  spot and follow their bones (`CH_DAG`, `HEAD_POINT_DAG`, `L`/`R_POINT_DAG`, `BO_L`/`R_DAG`).
  They're eqgfx's `CParticleSystem` (`createParticleEmitter`, `renderParticleSystem`): `spellsnew.edd`
  v105 emitter definitions and `SpellEffects\` textures, a burst and then emissions at the density,
  with a distance level of detail. There are ten spawn shapes, velocities and accelerations in the
  bone's frame, fades, a color lerp, 2x2/4x4 cell sheets, streaks and spin. Texel alpha blends,
  alpha tested at 8.
- **Old effects:** a spell without a `SpellsNew.eff` record draws its `spells.eff` record instead
  (all 256 are read, as `loadSpellEffectsFromFile` insists). These are the `PCLOUD` particle clouds
  on bones and floors, and `EQEffect` sprite flashes and rings that light like lanterns. The debug
  menu's Luclin spell effects switch forces them for every spell. Each stage's sound plays from the
  caster or the target.
- **Blood** (`SpellEffects::SpurtBlood`, `CDisplay::SpurtBloodOnDag` @004b166d): our own hit for
  damage of type 0..3, 8, 10 or 36 (the skills whose "you" line sets `ReportSuccessfulHit`'s
  `local_24`) on anyone not a corpse makes a cloud of the once-defined `BSPURT_PCD`
  (`t3dDefineParticleCloud(world, name, 3 sprites, flags 0x401, 100, gravity 1, {0, 0, 1}, -, -, 1
  sphere, 500 ms duration, -, -, normal {0, 0, 0}, radius 0, angle 128, 500 ms life, speed 5, every 5
  ms, size 0.25, white, I_BLOODSPRITE)`: gequip's BLOOD.BMP) bound to the victim's
  `ActorInfo+0x2a0`, `UpdateDAGPointers`' `"%s_BLD_DAG"`. Only IVM (race 127, chequip and
  potorment_chr) has that bone among TAKP's 3524 skeletons, so no other model bleeds; global_chr's
  IVM, the one eqgame keeps (the first loaded) and ours too, hasn't it either. IVM has no meshes:
  eqgfx makes its actor from the skeleton alone, and so does `CharacterModels` (its extents, for
  our culling and name height, the idle pose's bones).
  `scene_preview --blood TARGET MS` makes one on an `--npc` spawn.
- **Missiles** (`frontend/missiles.*`, `EQMissile` @00502540): `OP_Projectile` (`0x4045`,
  `Arrow_Struct`, the missile's own first 0x70 bytes) is an arrow, a thrown weapon or a bolt in
  flight, only to look at: the zone says what it hit. The caster plays `GetAnimationIdForAttack`'s
  animation (44 for a spell). `ProcessMissile` makes it the first frame: `CreateActor` of the packet's
  model (else `IT63`, else none and it's gone) with its light and a collision sphere (`t3dCreateSphere`)
  of 1 when aimed, else 1.5, or 20.5 when the source (`__EQP_IDArray` of packet +0x40) is race 49,
  158 or 196, out 2 minutes; a spell's (kind 9) is out
  its `AEDuration`, or 30 s for a bolt (travel type 3, which also keeps it level), and gets the
  effect's stage 1 on the missile (on whom 2). For an old (`spells.eff`) effect that's
  `DoSpellEffect(1, ..., the missile)`: `DoSpriteEffect`'s sprite at the missile, going with it
  until `EQMissile::CleanupMissileEffects`, and `DoParticleEffect` with the missile as its seventh
  argument: kind 0 on the caster's hands as ever, kind 1 bound to the missile's actor, kind 2 on
  the caster's bone, kinds 3 and 4 on the floor under the missile (10 over it with the normal
  down), kind 5 there once. A model that's a gequip blit-sprite actor (`GENC00`, `GENW00`:
  `<name>_ACTORDEF` -> 0x27 -> 0x26) is drawn as that sprite (`SpellEffects::DrawActorSprite`):
  eqgfx's `renderVisibleEntities` gives an actor whose sprite is a blit sprite (type 8) to
  `renderPointLight`, which draws it facing the camera with its corners out the actor's scale
  factor (actor+0x34, `t3dGetActorScaleFactor`) at 45 degrees. That's `CreateActor`'s scale
  (`t3dCreateActorEx` param 7): 1 but for the tradeskill containers and bulletin boards. Our own shots come back
  from the zone like anyone's: `Mob::ProjectileAnimation` and `SendItemAnimation` queue
  OP_Projectile to the shooter too (`ignore_sender` false), and DoAttack makes its own EQMissile
  only for a shot with no target (13, 14, 0x65), which `CanIHitTarget` turns down online. Then once 32 ms have gone by each frame: `MissileAI`
  turns it at its target's center plus half its `ModelHeightOffset`, 16 a step at most, asking where
  that is every 125 ms to a second by flat distance (every step under 60, hit under 2, pointed
  straight at it under 32; not at all once it's dead); `process_physics` pushes it along its heading
  at its speed x 0.8 onto 0.625 of the last push (0.85 when not aimed, as the server's bolts are), in
  50 ms steps; `MoveMissile` ends it on a spawn in its way (not the caster) or when its time's up, and
  holds it at the zone's walls. A spell's set down still (kind 9, its velocity under 0.001) has
  its checks before its time: with a Sentinel (SPA 76, which sets `EQPMInfo`+0x300), every 2 s
  (+0x68) each spawn in `pinstSpawnList` moving (`MovementSpeed` not 0) within 2.5 times its AE
  range (`EQ_Spell`+0x8, field 10 of `spells_en.txt`: Sentinel's 40, so 100) in a straight line
  (`CDisplay_TrueDistance(..., 1)`) that can see it (`CastRay` from the spawn, 1 higher for races 8,
  11 and 12) is `EQMissile::HitActor` (@00503057): "You have triggered your sentinel." for us,
  "%s has triggered your sentinel." (`trimName`) for anyone else (a horse's rider), chat 0x108
  (`Missiles::SetDown`, `FrontEnd`'s frame). Any other spell checks us every 3 s (within its AE
  range, the caster seeing us), but `HitActor` does nothing for a missile the zone sent (+0x300
  is only set on `DoAttack`'s own). Upstream EQMacEmu never sends one: its `SE_Sentinel` does
  nothing and no spell calls `ProjectileAnimation`. Ours (`../my-eqmac-server`,
  `Client::SendSentinelProjectile`) sends the caster one as the spell is cast: kind 9, the spell,
  source the caster, target the spell's, no speed, model IT68 (the original's isn't known; none
  draws IT63, a bag). Checked on a replay with an injected Sentinel (`... fall`), and live that
  `#cast 299` sends it.
  Two things differ from eqgame so it glides onto its target: it's
  drawn on along its push between the 32 ms steps (eqgame's sits still between them), and a climb
  off by under 16 is stepped too (eqgame leaves it until the last 32 units, then snaps).
  - **This server's bolts** (`Mob::ProjectileAnimation`): kind 28 rather than 9, object 0 rather than
    the spell, model `IT68` (a small orb) with light 8, speed 1, not aimed, level. So no spell
    effect rides on them, and the caster swings (animation 5, skill 0's) rather than casting.
    Speed 1 not aimed settles at 5.33 units a 50 ms step, 107 a second, against the zone's own bolt
    (`Beacon::BoltSpell`) at 100. `SpellsNew.eff` has no missile stage for any bolt (only the
    fireworks); `spells.eff`'s bolts name `GENC10`/`GENU00` sprite actors, and the server's comment
    says the model should be `GENC00` or `GENW00`, gequip's blit-sprite actors.

## Combat

- **Auto attack** (`FrontEnd::ToggleAutoAttack`, `SetAutoAttack`): eqgame's `__Attack`
  (`_EverQuestinfo_SetAutoAttack` @005493b5, which also turns the combat music, track 2, on or off
  when `/combatmusic` is on). `CEverquest_ExecuteCmd` 8 toggles it: the Autoattack key, the Actions
  window's Attack button (`CActionsWnd::CombatPageWndNotification`) and its hot button. With the
  book open and auto attack off it says eqstr 9027; with a merchant or bank up it does nothing;
  standing (100) or already attacking it toggles and says 12370 "Auto attack is on." or 12371 "Auto
  attack is off."; otherwise 12368 (stance 102) or 12369 "You must be standing to attack!", all in
  color 13. `/attack` (@004fd3da) takes `off` (3 letters), `on` (2) or nothing (toggle) and says
  nothing. `EQ_Character::DoPassageOfTime` runs ExecuteCmd 8 whenever we're attacking and not
  standing, so sitting, the book sitting us down and a standing jump's crouch all turn it off with
  12371, and sends `OP_AutoAttack2` (0x4161) then `OP_AutoAttack` (0x4151), `{u32 on}` each, as it
  changes. It goes off silently entering a zone, when our target dies (ReportDeath) or despawns
  (HandleWorldMessage), and when we die (`ReportDeath_ClearOutRentables`); with eqstr 1466 "Auto
  attack off." asking a merchant for its shop or a guildmaster to train, or opening a bank (`RightClickedOnPlayer`,
  `CBankWnd::Activate`). The assist's answer turns it on with AttackOnAssist (the TAKP exe reads
  Zeal's `_Zeal_attack_on_assist` there). While it's on, a trade asked of us is busy
  (`msg_req_trade`), and the player window draws a red one-pixel lasso round its client area every
  other frame (`CPlayerWnd::UpdatePlayerWindowState`, `DrawSelectionLasso`).
- **Melee is the zone's:** the client says auto attack's on, and swings for itself only to check
  and tell (below). EQMacEmu swings on its own
  attack timers (`Client::Process`: in `CombatRange`, in line of sight and facing the target),
  sends the attacker's swing as `OP_Animation` to everyone near, the attacker too (`Mob::DoAnim`),
  and each hit or miss as `OP_Damage` (`Damage_Struct`: target, source, type, spell, damage,
  force, heading, pitch). The type is `SkillDamageTypes[skill]`: 0 blunt, 1 slashing, 4 hand to
  hand, 7 archery, 8 backstab, 10 bash, 21 dragon punch, 23 eagle strike and tiger claw, 30 the
  kicks and intimidation, 36 piercing, 51 throwing; 231 a spell. Our own swing animation comes
  back to us and plays on our model with its sound (`CDisplay_PlayAnimationSound`).
- **Our own swings** (`frontend/melee_attack.cpp`, `CEverQuest::ProcessControls` @0053f337,
  `EQPlayer::DoAttack` @0050a0f8): with auto attack on and control (standing or crouching, not
  stunned, not stance 102), ProcessControls takes `__RangeAttackReady` for `DoAttack(13)` and
  `DAT_007cd845` for `DoAttack(14)`. DoPassageOfTime readies the secondary hand when its weapon's
  delay (hand to hand's reuse with the hand empty; the primary's delay with anything there but a
  weapon) has passed since ActorInfo +0xd0; a ready swing that wasn't taken (no control) restarts
  both hands' timers. Every DoAttack first takes off the invisibility buffs (SPA 12, 28, 29, 94) and
  ends hiding (`DAT_00798780`; eqstr 12682 in 0x111). For 13 and 14: from shooting, the weapons go
  back in hand; the hand's item must be a weapon (else nothing: a shield doesn't swing; empty is
  the hand to hand dummy, type 22 skill 28); its delay (Delay * 100, or the skill's reuse for type
  22: a monk past 26 takes 100 ms off per 4 levels over 24, an Iksar per 6, 1 s at most, over 60
  2400, 2200, 2000 (an Iksar's 100 more), 1600 over 50 with item 10652 on the hands; a beastlord
  100 per 5 levels over 24) hastened must have passed since the hand's timer, which restarts;
  then standing (12368 at 102, else 12369, in red), `CanIHitTarget` (its messages, so a target out
  of reach says 124 each hand's swing), and the fatigue: hand to hand or a weapon under 2.6 lb one
  point a third of the time, under 5.1 half the time, under 10.1 always, heavier 2
  (`EQ_PC::SetFatigue`, 0..100; shooting too). `EQ_PC::ProcessFatigue` (@004d0424,
  `FrontEnd::ProcessFatigue`) on `DoPassageOfTime`'s 6 s tick adds 1 starving or parched (hunger or
  thirst 0), 1 running (`DAT_0079856d`) while moving, 1 with `SwimmingWaterType` 5..10, then with
  hunger and thirst over 0 and the fatigue what the last tick left (`DAT_0063dea4`, 0 at start,
  never reset) takes 10 off (to 0 under 11); the zone's OP_Stamina sets it too. What follows (`DoMissileHit`'s to-hit and damage,
  `CheckArcherySuccess` and `CheckThrowingSkill`, which are the double attack and dual wield rolls
  despite their names) sends nothing for 13 and 14. EQMacEmu says 124 itself too, for its primary
  swing out of range.
- **Hits** (`frontend/combat.*`, `msg_successful_hit` @004e0907 ->
  `CEverQuest_ReportSuccessfulHit` @005297d2): someone else's hit on someone else is told within 75
  units of the victim. A hit is "%1 %2 %3 %4" (12162): the attacker ("You", 12185, when it's us),
  the verb, the victim ("YOU" 12187 on us, "yourself" 12186, someone's own "himself", "herself" or
  "itself" by gender) and "for %1 points of damage." (12160; 12161 for one). A miss (damage under
  1) is "%1 try to %2 %3, but %4!" (12158; 12159 "tries" for anyone else), %4 by the damage: -1
  block, -2 parry, -3 riposte, -4 dodge (12144..12151, "%1 blocks" and so on said of the victim),
  -5 INVULNERABLE, -6 magical skin (12152..12155), else "miss" or "misses". The verb is singular
  for us and for misses: by type, 0 and 2 crush, 1 and 3 slash, 7 and 51 hit, 8 backstab, 10 bash,
  21, 23 and 52 strike, 26, 30, 38 and 71 kick, 36 pierce; anything else, hand to hand included, is
  the attacker's race's (`CEverQuest_SetDefaultDamageDescByRace` @0052948c: maul, bite, claw,
  gore, sting, slice, smash, rend, slash, else punch for the player races and hit for the rest;
  `Combat::RaceVerb` has the table). Colors: `0x109` our hits, `0x10a` hits on us, `0x117`
  others', `0x10b` our misses, `0x10c` misses of us, `0x118` others'. The line's first letter is
  made upper case; an NPC's hit on itself isn't told. The new UI prints them through the hit modes
  (`HandleMyHitsMode` @00500f86, `HandleOtherHitsMeMode` @00501077, `HandleOtherHitsOtherMode`
  @00501168, `HandleMyMissesMode` @0050125b, `HandleOtherMissesMeMode` @005012f8,
  `HandleOtherMissesOtherMode` @00501395; the chat manager's modes 0..5, set from the chat window's
  Hit Modes menu): 0 the whole line, 1 abbreviated, 2 the damage alone or "miss" (12156), anything
  else nothing. Abbreviated: our hits 2130 "%1 %2 for %3" (verb, victim, damage), hits on us 2108
  "%1 %2 for %3" (attacker, verb, damage), others' 2128 "%1 %2 %3 for %4"; our misses 15039 "missed
  %1" (victim), misses of us 15040 "%1 missed" (attacker), others' 15041 "%1 missed %2". The
  shortened line isn't logged; the whole one is (eqlog) whatever the mode. The environment's and
  spells' damage lines don't go through them.
- **/split** (`CEverQuest_DoSplit` @00537476): only in a group (else 12328) and not while the
  zone's answer to something is waited on; four numbers (`GrabFirstWord` three times, `atol` the
  rest), all under 1 the usage (12329..12331), each no more than we have (12332..12335); then
  `OP_Split` (0x4131, {i32 platinum, gold, silver, copper}) with them taken off ours.
- **/yell** (@004f82ea): "You yell for help." (13087) in red, then `OP_YellForHelp` (0x41da, no
  body). The zone sends {u32 the yeller} to everyone within 100 but them, and `msg_yell`
  (@004e17cc) says where from by `get_bearing` to them against our heading (`CDisplay_HeadingDiff`,
  0..256): 0..32 straight ahead (12907), past 224 behind (12908), else ahead (to 96), off (to 160)
  or behind (to 224) to the right (12909..12911) or the left (12912..12914), in color 0x11a.
- **/consent** (@004fb39e): the rest of the line and its NUL as `OP_Consent` (0x40b7).
  `OP_ConsentResponse` (0x40d5, {grantee[64], owner[64], u8 permission, zone[32]}):
  `msg_consent_verify` (@004e3314) says to the owner 1427 or 1428 with the grantee, to anyone else
  2080 or 2103 with the owner (not when the owner's ignored).
- **Duels** (`frontend/duel.*`; see `frontend/duel.h` for each message): eqgame keeps three
  globals, whom we challenged or whose challenge we took up (`DAT_00798674`), who challenged us
  (`DAT_00798676`) and the duel being on (`DAT_00798678`), cleared by `CEverQuest::CEverQuest`,
  `SetDefaultGameValues`, `CEverQuest_EnterZone` and `EQ_PC::ResetPlayerStats`. /duel (@004fca55)
  sends `OP_RequestDuel` (0x40cf, {u16 target, u16 us}), and when it takes up the target's
  challenge `OP_DuelAccept` (0x415d, the same) after it. `msg_duel` (@004e31b7) tells a
  challenge from the zone, or answers it unasked as `OP_DuelResponse` (0x40d0, {u16 to, u16 us, u8
  type, u8}: 0 declined, an ignored challenger turned down unseen; 1 dueling another; 2
  considering another's); /decline (@004fc966) sends 0. The zone only relays these between the two (EQMacEmu's
  `Handle_OP_RequestDuel`, `Handle_OP_DuelResponse`) and starts the duel on `OP_DuelAccept`; it
  hands that back too, which eqgame has no case for. `OP_DuelResponse` from the one we challenged
  (HandleWorldMessage's 0x40d0) says 1383..1385 and ends our challenge. The one we challenged
  despawning (0x4029) or dying (`ReportDeath`) ends it: 1409 or 12101, or our win (1408 for one who
  fled, 12100 for our killing blow) and 0x415e ({u16 loser, u16 us}; no name in `patch_Mac.conf`,
  ours `OP_DuelWon`; EQMacEmu has no handler). In a duel `AllowedToAttack` lets a player (or a
  player's pet) and us fight when either is the opponent. Checked live with Claudebot
  (`eqclient --duel`, `--duel-answer`; `frontend_preview ... duel`).
- **Friends and ignore** (`frontend/friends.*`): see `frontend/friends.h` for /friends (@004f5a37),
  /ignore (@004fc7d6), `CEverQuest_BeingIgnored`, `CFriendsWnd` and the `[Friends] Friend0..29`,
  `[Ignored] Ignored0..29` keys (`*NULL*` empty) of `<char>_<server>.ini`
  (`CEverQuest_ProcessLocalPCIni`). `msg_new_text` drops an ignored sender's channel message (not
  channels 6 and 14), but takes an ignored GM in the zone off the list unsaved.
- **/corpse** (@004f5eeb, `frontend/death.cpp`): our target if it's a corpse (Type 2 or more),
  else the last spawn but us whose `stripName` is ours, as `OP_GMSummon` (0x40c5, 152 bytes: {name,
  our name @64, zone @132, our y, x, z @136 truncated by `__ftol`}) and "Summoning %1..." (13047,
  `trimName`); none, 13048. EQMacEmu's `OPGMSummon` drags a corpse there (`Corpse::Summon`: our
  own or consented, within 50, `OP_CorpseDrag` is never sent by eqgame). **/hidecorpses**
  (@004fb5eb): nothing, the help (13202..13204); "ALL" (13205, any case) hides every corpse (Type 2
  or 3) whose `stripName` isn't ours (13206), "ALLBUTGROUP" (13207) the same but shows those of
  our group (`EQ_PC::IsAGroupMember`, 13208); anything else shows them all (13209). It sets the
  actors' `IsInvisible` once, so a corpse made later shows; ours keeps a set of spawn ids
  (`SetHiddenSpawns`, emptied in a new zone).
- **/loot** (@004fb5ae): `CEverQuest_LootCorpse` on our target, or 13201 with none.
  **/charinfo** (@004f4a7a): 12967 with `EQWorldData::GetFullZoneName` of the profile's bind zone.
  **/movelog** (@004fba78): "yes" (13219, the whole line, any case) sends MSG_MOVELOG (0x41e4, no
  body; EQMacEmu has no handler), anything else says 13220. **/stopsong** (@004f5c74): a bard's
  `StopSpellCast2`, which is `StopSpellCast(0, CastingSpellId)`; nothing for anyone else.
- **/ttell** (@004f839a): nothing with nothing typed or no target. The target's name, cut at an
  apostrophe (a player's corpse, `Name's corpse12`, is its owner's), goes to `send_tell` (12323,
  "Talking to yourself again?", when that's us) unless it has a '#' or '_' in it, which says 13090.
  The check's odd shape is eqgame's: an empty name or an NPC fails first, then anything but an NPC
  corpse is checked again by the '#' and '_' alone (so an NPC named without either passes), and an
  NPC corpse goes whatever its name.
- **/rtarget** (@004ff62d; read from the exe, Ghidra has no function there): with a name typed,
  `/target` of it; with none, of `__LastTell` (0x7ce45c, the last teller), or of what follows a
  '.' in it; no tells yet says 13286.
- **/inspect** (@004fb87f): the whole line `on` (12947) or `off` (12946), any case, sets
  `DAT_007cf28c` and writes `[Defaults] InspectOthers` (`TRUE` or `FALSE`); anything else says
  13210 and 13211. Then, every time, 13212 (able to inspect by right-clicking) or 13213 (not).
  `RightClickedOnPlayer` reads the flag before `CEverQuest_doInspect`.
- **Inspecting** (`frontend/inspect_window.*`). `CEverQuest::RightClickedOnPlayer` (@00532949)
  ends, after whatever its branches did (those that return aside), with `_consider` of our
  target and then `CEverQuest_doInspect`; a spawn of race under 0x8cd with TargetType (its body
  type) 11, 65, 67 or 60 returns before the `_consider`, so gets neither. doInspect (@0054390e) runs
  when `pinstCDisplay->CursorItemSet` (set only for an item on the cursor: coins are
  `CursorMoneyType`, a hot button neither) is 0, `DAT_007cf28c` is on and our deity isn't
  20000; a click on ourselves skips every branch and goes straight there. doInspect takes only a
  player (+0xa8, Type, 0): `PlayerDistance` 20 or more says 12378, else `OP_InspectRequest` 0x40b5
  {u16 their id, u16 ours} (EQMacEmu's `Inspect_Struct` {TargetID, PlayerID}; the zone sends it on
  to TargetID as it is). `msg_req_inspect` (@004e769d) answers at most once a second
  (`DAT_007f6f68`): 1404 in 0x111 when the asker isn't us and `DAT_007cf208` is on, then
  `OP_InspectAnswer` 0x40b6, 0x6d0 bytes: {u16 the asker, u16 us, char[22][64] the names of what's
  in `EQ_Character`+0xd78.. (the cursor, then worn slots 1..21), u16[22] their icons (+0xb6; 0xffff
  none), char[256] our inspect text (`DAT_007f69fa`), char[32] `pinstPCData->LastName + 0x20` (the
  profile's bytes 102..133)}; the zone sends it to its first field. The old UI's answer
  (`DAT_008092d8` 0) fills `EQ_Main`+0xeb0; the new UI's is `msg_inspect` (@00420efe): the spawn
  at +2 (none: nothing), over 20 away 1402 in 0x111, else the window's title 1401 ("You are
  inspecting %1."), also said in color 10 for anyone but us, `INSW_Edit` showing the text at
  +0x5b0 (theirs, read only; ours editable, +0x51, when we inspect ourselves), and one `EQ_Equipment` per name (strcpy'd, its icon at +0xb6).
  `CInvSlotMgr::UpdateSlots` shows them in EQTypes 8000..8029 (`pinstCInspectWnd` + 0x140 + (type
  - 8000) * 4); the default skin's `InvSlot1..21` are 8001..8021, so the cursor's entry 0 is never
  shown. `CInvSlot::HandleLButtonUp` and `HandleRButtonUp` return at once for 8000..8030, before
  the Alt check. `CheckInspectionDistance` (@00421112) closes it once a second if they're over 20
  away; `PlayerBeingDeleted` when they go. Enter in the box (notification 6) and `Deactivate`
  (Done, the close box) run `AcceptInspectText` (@004211c1): inspecting ourselves, the box's text
  becomes ours and `CEverQuest_saveCustom` keeps it as `[InspectText] Text` in
  `<char>_<server>.ini` (no value when empty; `loadCustomFromINI` skips a value starting `*`). The
  box's limit is 254 characters in English (`DAT_00799770` 0), else 84. Checked in the preview's
  `inspect` replay test (the packets injected), not live.
- **/note** (@004fbb72) and the notes window (`CPlayerNotesWnd` @0042e779, `frontend/player_notes.*`).
  The window reads up to 10000 bytes of `notes.txt` in the game's folder into `PlayerNotesInput`
  (limit 10000) when the UI is made. /note alone opens it (`Activate`; eqstr 13224 without the
  window); with text it's `AppendText` (@0042ea6c): `ctime`'s line with its `\n` made a space,
  `"[" + that + "]"`, then `" %s\n"` of the text with its item links taken out (a 0x12 followed by
  `'0'`: 8 characters there and the next 0x12; a 0x12 followed by anything else makes eqgame
  search for ever, which ours skips), all after the box's text; 10000 or more says 13224, else the
  box takes it and `SaveNotes` (@0042e9cd) writes the whole box to `notes.txt` (`"w"`). Enter in
  the box puts a `\n` in (`WndNotification` 6, `ReplaceSelection`); closing it saves. The old UI's
  /note appends `"[%s] %s\n"` to the file and says 13223.
- **The command table** (0x609af8, 278 entries of 20 bytes, the last empty): {u32 label eqstr
  (-1 none), name, localized name, handler, i16 GM level @0x10, i16 /help kind @0x12}.
  `CEverQuest_LoadStringTables` (@005263c5) puts each label's string at +8 (left 0 when missing,
  with a `COMMANDERROR` trace); `CEverquest_InterpretCmd` matches the typed word against the
  localized names first, then the English ones. The labels are the English names but for
  /clearchat's, "/clear" (3127), and /raidwindow and /quit (the second), which have none. Ours
  matches the English names only, which picks the same command for every word.
- **/help** (@004f92f5): the whole line against 13120..13124 ("normal", "emote", "guild",
  "voice", "chat", `UTF8_stricmp`) picks kind 1, 2, 3, 4 or 6; then 13131 "List of commands", a
  line of 80 '-', and `"  %s"` of each entry of that kind's `getCommandDescription` (@0050230c:
  the localized name, else the name), all in 0x111. Anything else prints 13125..13130. Kind 1 is
  113 commands, 2 the 92 socials, 3 the 9 guild ones, 4 /voice and /microphone, 6 the 17 chat
  channel ones; kind 0 (GM commands, the raid's, a few others) and 5 (/wincolor) are never listed.
- **/bugreport** (@004fb35a) and the bug report window (`CBugReportWnd` @004097ea,
  `frontend/bug_report.*`, screen `BugReportWindow`). The new UI's /bugreport is
  `ResetPositionAndUIState` (@00409b68): our `Position.y`, `.x` and `.z` kept (+0x174..+0x17c,
  0s with no player) and shown in `LocX`, `LocY` and `LocZ` as `"%.1f"`, the four check boxes
  cleared, `TargetName` emptied, shown. The constructor fills `BugTypes` from the table at
  0x5fc120 ({id, name, prompt}, 11 entries: names 3165 Other, then 3155..3164 Video, Audio,
  Pathing, Quest, Tradeskills, Spell stacking, Doors/Portals, Items, NPC, Dialogs; prompts 3176
  and 3166..3175, all the same text), choosing the one with id 0, and sets `Edit`'s limit to 1023
  (341 in another language). `WndNotification` (@00409d08): `BugTypes` puts its prompt in
  `Prompt`; `TargetButton` checked keeps the target's id, name and Type 0 (none: unchecked again)
  and shows `trimName`, unchecked empties `TargetName`; `CancelButton` closes it; `SendButton`
  with text sends `OP_Bug` (0x40b3, `BugReport_Struct`, 3340 bytes: the type's name at 0, our name
  at 64, the kept y, x, z at 160 and 0, the minutes played (`PCData`+0x1358) at 176, the target's
  id at 188 and name at 192, the flags at 256 (Dup 1, Crash 2, Target 4, Flags 8), the text at
  2312, 1024 at most), empties `Edit`, and closes it either way. `LocationButton` is never looked
  up. EQMacEmu stores it in `bugs` and answers "Thank you for the bug submission, %s." Checked
  live (the preview's `reports`).
- **/feedback** (@004fb37c) and `CFeedbackWnd` (@0041acaf, screen `FeedbackWindow`): the
  constructor puts our name in `FBKW_UserName`, limits `FBKW_FeedbackInput` to 1023 and hides it
  (its `Activate` @0041add7 is `Show(0)`); /feedback is `CXWnd::ShowWindow` (@0041adc2).
  `FBKW_SendButton` with text sends `OP_Feedback` (0x413c, 1131 bytes from `DAT_007f6afb`: our name,
  empty strings at 64, 96 and 101, 0s at 105 and 106, the text at 107), empties the box and closes
  it; with none it only closes. `FBKW_CancelButton` empties the box and closes. EQMacEmu answers
  "Thank you, %s. Your feedback has been recieved." Checked live. The old UI's /bugreport and
  /feedback (@00545dec) aren't ours.
- **/petition** (@004f8dfc): nothing typed says 13106, deity 20000 13107 (both 0xf); else
  `send_petition` (@0053685c), when not offline: `UserPetitions` (@004ef3f7) sends `OP_Petition`
  (0x400e) with the text and its 0 only when it's under 1024 characters, then 12325 "You petition,
  '%1'" in color 0 either way. EQMacEmu answers "Petition reporting is disabled on this server."
  unless `Petitions:PetitionSystemActive` is on.
- **/report** (@004f3e8e): nothing typed says 12943. `DAT_00798550` (Zeal's `in_game`) is 1 from
  each `OP_SendExpZonein` (HandleWorldMessage's 0x40d8); /report sets it to 2, and anything else
  says 12945 ("once per time that you zone"). The text is the line, `|`, our name, `|`, then
  `collectUIElementsText` (@00413598) of `CChatManager`: for each chat window,
  `CStmlWnd::ExtractTextFromStyledElements` (@00586090) of its output (the rows in view, top
  down, 20 at most, each with a `\n`) and `"\n===================================\n"`; cut to 0x2004
  characters, sent as `OP_Report` (0x425a) with its 0, then 12944 with the line (0xf). EQMacEmu
  splits it at the two `|`. The old UI's sends the 10 lines of `DAT_007b9190` but `"@"` ones.
- **The alarm** (`CAlarmWnd` @00403bc2, `frontend/alarm_window.*`, screen `AlarmWnd`). The
  constructor sets both boxes to digits only (`AlphaNumericOnly` 3, CEditWnd+0x210) and the hours'
  limit to 2; it calls `SetMaxChars` on the hours box a second time where the minutes' was meant,
  so the minutes keep their own limit. `Activate` (@00403d13), from `CDisplay_ActivateMainUI`,
  shows it once a run (`DAT_00807414`) when `[Defaults] ShowAlarmWindow` (eqclient.ini, default
  `"true"`) starts with `t`, `T` or `1`. OK (`WndNotification` @00403dc9) reads each box with
  `sscanf("%d")` (none or under 0 is 0; minutes over 59 carry into the hours), keeps them
  (`DAT_00807df4`, `DAT_00807e00`), and arms the alarm (`DAT_0080640c`) for `time()` + (hours * 60
  + minutes) * 60 (`DAT_008090a4`); OK and Cancel then write `ShowAlarmWindow` (`"false"` if Never
  show again is checked, else `"true"`, `SaveAlarmWindowVisibilitySetting` @00403d93) and hide it.
  `ProcessAlarmTrigger` (@00403f34, its `OnProcessFrame`) plays wave 0x8d once the time's past and
  puts eqstr 6685 "Your session (%1 hours and %2 minutes) has ended." (the `itoa`'d hours and
  minutes) in the confirmation dialog, category 0x1d (OK only) with no timeout, and disarms it.
  /played (`display_played` @004f4e19) ends with 6684 "Time until alarm: %1"
  (`formatTimeFromSeconds` of what's left) while it's armed. Checked in the preview's `alarm`
  replay test.
- **The time left window** (`CTimeLeftWnd` @00437c5b, `frontend/time_left.*`): a label of its own
  (no SIDL) at 0, 0, 640 by 480 on Z layer 999, its font CXWndManager's seventh (font 6) when it
  has seven. Its `OnProcessFrame` (@00437e49) writes `"%d:%02d:%02d"` of the hours, minutes and
  seconds left every 500 ms (0 once past), green, yellow under 30 minutes, red under 1; `Draw`
  (@00437dad) puts it at the top, right-aligned to 640. `CDisplay::InitGameUI` makes and
  activates it only when `DAT_00807dcc` is above 0, ending that many seconds on. That's the last
  dword (+0x9b4) of the 0x9b8-byte block eqgame hands eqmain.dll's `new_dll_main` (0x807418, by
  `initializeEverQuestGraphics` @00558fb7). TAKP's eqmain.dll never writes it (nothing in it stores
  at +0x9b4; it fills the login, password, server and zone fields at +0x40c..+0x68c), and eqgame
  zeroes it at startup (WinMain's `memset` of 0x5eac0 bytes from `__HWnd`) and only reads it, so
  TAKP's client never shows it; EQMacEmu's login packets carry no such time either. Ours hands over
  0 the same (`FrontEndConfig::session_seconds`). Checked in the preview's `timeleft` replay test.
- **The gems game** (`CGemsGameWnd` @0041cd06, `frontend/gems_game.*`, screen `GemsGameWnd`):
  /gems (@004fa556) opens it (`InitializeAndShowGemsGameWindow`) or, while it's up, takes it down
  paused (`HideGemsGameWindow`, its Deactivate; Done does the same). Gems (A_SpellGems' cells,
  drawn as `GGW_SpellGem` draws a spell gem: its Background tinted 0x5242de, or 0xde2121 for a bad
  gem, the icon at its SpellIconOffset, 0xff or 0xea opaque, and its Highlight; `DrawGemSprite`
  @0041d469) fall one at a time into a field 10 wide and 12 high (38 by 30 a gem, `GGW_SpellGem`'s
  size; drawn from 6, 21 into `GGW_GameView` by the window's PostDraw, `RenderGameGems`), with the
  next one under `GGW_Next` (3 left, 20 down) and the special under `GGW_Special` (7 right).
  - **State** (+0x138): 0 the instructions, 1 playing, 2 going on to +0x5a0's next frame, 3 the
    wave banner, 4 game over, 5 the high scores (`GGW_HighScores`, moved into the field, sliding
    across it 3 a frame from 120 left of it). `InitializeGemsGameWindow` reads the high scores,
    `Restart`s and puts up the instructions. `Restart` (@0041d2ac, Start): score 0, the field empty,
    the next gem rolled, `StartNewRound`, unpaused; from playing, game over or the high scores it
    goes back to the instructions. `StartNewRound` (@0041d37f): after the first, the wave's bonus
    (`UpdateScore(2)`, 1125); the wave's gems, 50 + 2 a wave (400 at most); the banner for 2 s.
  - **Update** (@0041e4dd), each frame while playing or on the banner and not paused, once
    `CalculateNextUpdateTime`'s 40 - (int)(wave * 1.5) ms (2 at least) are up (one more than 320
    ms off is brought back to that without a step): with no gem falling a new one (`GetNextBlock` @0041dac1) at the top
    of a random column, a second try if that's full, and game over if that is too; else the
    falling gem is moved by the keys and dropped (`MakeBlockDrop` @0041e360: 2 pixels, 1 under 5,
    12 more under 4, 18 more for Back held or under 0x33), then every other falling gem (18 more);
    a gem past its row's bottom moves down one if it's empty, else lands and looks for lines
    through it (`CheckForMatches` @0041df66: down and up, right and left, and both diagonals, by
    the cell's index, so a diagonal that runs off a side goes on at the other a row over; off the
    field is no match in ours, where eqgame reads what's before it). Cell 0 never matches. Each line
    of 3 or more (`ProcessMatchedGems` @0041dee4) plays wave 0x89, scores 225 + 225 * n * n for
    its n'th gem from 0 (`UpdateScore`; under 0x99 taken off, under 0x96 doubled), and goes, the
    gems above falling. Four or more of a good gem, three of a bad one (4, 0x1c, 0x28, 0x2a, 0x55,
    0x99: `CGemsGameWnd_IsSpecialGemType`), start its special (`ProcessSpecialGemEffect`, wave
    0x70). A new gem is one of the six bad ones 35 times in 100 (`GetRndBlockImage`), else one of
    the good six, where 0x33 stands 60 times in 100 and is otherwise rolled again among them.
  - **Specials** (+0x5a4, until +0x460): 4 faster (6 s), 0x15 the bottom row cleared each update
    from 2 s to 6 s (wave 99), 0x1c the next gem hidden, 0x26 every gem 0x26, 0x28 left and right
    swapped, 0x2a a point off each update, 0x33 every gem 0x33, falling fast and breaking the gem
    it lands on (wave 0x6e; 0x6b as it comes), 5 slower, 0x55 moving at random (2 in 5 left), 0x67
    five waves on, a quarter second apart, each with its bonus, 0x96 points doubled and 0x99 taken
    off (24 s each); 12 s for the rest. Pausing keeps what's left (12 s if it's over 24).
  - **Controls**: ExecuteCmd 3..6 while it's up and not paused (`HandleGemsGameInput` @0041dbec):
    Forward 0, Back held 1000 (the fast drop; let go 0), Right +1 and Left -1, a step a press, and
    they don't move us. A click on the field (`HandleMouseClickInGameArea`) pauses or goes on.
    Escape closes nothing while it's up (`CDisplay_NewUIProcessEscape`).
  - **High scores** (`LoadGemsGameHighScores`, `SaveHighScores`): `chs.dat` in eqgame's folder
    (ours: the UI ini's), ten records of 0x48 bytes `{score, wave, name[64]}`, best first; a record
    that won't read or has a wave under 0 is empty. At game over a score over one (compared
    unsigned, so a score under 0 beats them all) takes its place with our name
    (`CheckForNewHighScore`), and the high scores come up with its row blinking through the
    icon alphas, 0.2 a frame.
  - Checked in the preview's `gems` replay test.
- **The help window** (`frontend/help_window.*`, screen `HelpWindow`; TAKP's symbol list calls its
  constructor `CContainerWnd::CContainerWnd` @0041f57b, and its `WndNotification` @0041f7c4
  `ScreenWindow_handle`). `CDisplay_ActivateMainUI` calls `CHelpWnd_SetFile` (@0041f6ef) with
  `help\help.html` each time the game's UI goes up: the name is kept (+0x14c) and
  `CStmlWnd_LoadPage` (@005889b0) reads the file from the game's folder (a UTF-8 BOM skipped) into
  `Display` with `SetSTMLText`, which adds it to the box's history: the place (+0x198) one on, the
  entries past it dropped (`AddStmlHistoryEntry` @00588be0); a file that won't open changes
  nothing. A link in it loads its page the same way. `BackButton` (disabled by the constructor)
  is `NavigateBackInBrowserHistory` (@00589080: the place back one and its text shown again
  without touching the history), then enabled while `CanNavigateBackInHistory` (the place above
  0); `Contents` loads the kept name again. `OnProcessFrame` (@0041f85a) sets `BackButton` the
  same way every 250 ms. Toggle help (ExecuteCmd 0x68) loads `help\help.html` again and shows
  it when it's closed, else closes it. Its `HandleKeyboardMsg` (@0041f731, TAKP's
  `GameInstance_handleKeyboardInput`): Shift (no Ctrl or Alt) with Page Up or Page Down scrolls
  `Display` 98 pixels while the window itself has the keys (`ScrollPageKey`). The 18 pages in `help\` use only `<BR>`, `<c>`, `<a href="file:///help/...">`
  and `<body link="#ffff00" mlink="#ffffcc">`. Checked in the preview's `help` replay test.
- **/particledensity** (@004ff0b3): the line in capitals; a number (`is_number` @004f3739: a sign,
  then digits) from 0 to 3 is the level, else its first three letters `OFF`, `LOW`, `MED` or `HIG`
  are 0..3, else "Please choose either OFF, LOW, MED, or HIGH." (a literal in the exe). The level
  goes to `CDisplay::SetPCloudDensity` (@004a9507: 0, 0.33, 0.66, 1) and "Particle Cloud Density
  is currently: %s" says the line back as typed, in capitals. It doesn't change the Display
  page's setting (`DAT_00798ae4`) or write the ini.
- **/reverb**, **/resetwindows**, **/popmail** and **/alias** share one handler, @0043777e, a bare
  `ret`: they say and do nothing.
- **The MOTD on entering** (`CEverQuest::DoMainLoop` @0053df6e): `DAT_0079978a` holds the MOTD to
  print, `"~"` from the constructor and `SetDefaultGameValues` (each `DoCharacterSelection`).
  `OP_MOTD` (0x41dd) copies its text there only while it still starts with '~', empties it
  otherwise, and then copies it to /motd's text (`DAT_0079998a`). The first time in after
  character select (`DoCharacterSelection` sets `DAT_007f6ffd`), DoMainLoop says "Welcome to
  EverQuest!" (12355, 0x111) first. After "You have entered %1."
  (12357 with the zone's long name, `DAT_007987e4`, through `CEverQuest_dsp_chat`: color 0x111,
  `DefaultText`; ours the same) DoMainLoop prints 12359 "MESSAGE OF THE DAY: %1" in color 15
  unless it's empty or
  starts with '~', and empties it: the MOTD shows once, on the first zone after character
  select. EQMacEmu's world sends `OP_MOTD` with every `OP_EnterWorld`, each zone included. By the
  code a second one empties /motd's text too, but the TAKP client still shows the MOTD for /motd
  after zoning (checked live on the local server; the cause isn't found), so ours keeps the last
  text (`WorldSession::TakeEnteringMotd`, `Motd`).
  Between the two lines eqgame says 12358 "You are
  no longer in a PvP immunity zone." (color 13) on a server of type 4 under level 6 outside a
  newbie zone (`EQWorldData::IsNewbieZone` @00523f15: `IsSpecialZone`'s flag 2, which AddZone
  gives zones 1..4, 6, 8..10, 19, 22..25, 29, 30, 33, 38, 40..43, 46, 47, 49, 52, 54..56, 60..62,
  67, 68, 75, 78, 79, 82, 83, 85, 106 and 150..152; `NewbieZone` in `core/zone_names.*`). Checked
  live: the MOTD after "You have entered South Qeynos.".
- **/surname** (@004f3ddb): with one already 12939, under level 20 12940, nothing typed 12941, 32
  characters or more 2239 (color 15); else the first word (`GrabFirstWord2` into 20 bytes: 19 of
  it) is asked back (`CEverQuest_Surname` @0053d8de: 10004 in the confirmation dialog, category 10,
  10 s, nothing while it's up). Yes sends `OP_Surname` (0x41c4, 100 bytes {name[64], u32 0,
  surname[32]}) and says 10005. The zone's answer is the same struct (`surnamePassedOrRejected`
  @004e46d5): success 0 says 1374, else 1375; the name over our head is its `OP_GMLastName`.
- **/shield** (@004fd688): nothing while `allowslashcommand` refuses or with a merchant, guildmaster
  or banker active. Not a warrior (class 1) of 30 and up: 4033. With nothing typed, our target (none:
  4031 then 4034, the ability's description), or us, 4030; with a name, `DoPercentConvert` then
  `EQPlayer_get_player_partial_name` (nobody: nothing said), or us, 3278. Otherwise OP_Shielding
  (0x424b, {u16 spawn id}: EQPlayer+0x94); the server checks the class, level and its reuse timer.
- **/dynamiclights** (@004fda22): "off" (12946, 3 letters), "on" (12947, 2) or anything else turned
  over, kept as `[Defaults] ShowDynamicLights` (`DAT_007cf25c`) and said as for the next zone (13268,
  13269). `CDisplay::ChangeLight` (@004af2a3) does nothing at all while it's off, from then on: the
  carried lights there are stay as they are, a spawn that comes in has none, and a change of ours
  isn't told the zone (`CEverQuest_SendLightInfo` is in it). Turned on, a light is made as it next
  changes. The missiles', spell sprites' and zone's lights aren't ChangeLight's and stay.
- **/showspelleffects** (@004f9f4d): "off" (12946, the whole word) or anything else for on, kept as
  `[Defaults] ShowSpellEffects` (`DAT_007cf290`); nothing typed says 13168 and 13169; then 13170 or
  13171. Only `DoSpellEffect` (@0052ca8d) reads it, for a spell without a SpellsNew.eff record: off,
  its sprite and emitters aren't made, but a missile's stage 1 and the dragon breaths (effects
  61..64, `SpellUsesDragonBreathEffect`) are, and the stage's sound plays. The SpellsNew.eff effects
  go by the Display page's density and opacity alone.
- **/hitsmode** (@00500373) sets up the old UI's hit windows (`DrawHits` @00501483, only from
  `EQ_TextIO::draw`): my, me or other, then off, on or m2..m5 (0..5, m5 as m4 for all but my), any
  case; anything else prints its 14 literal usage lines (0x111). The mode goes to eqclient.ini's
  `[HitsMode]` `MyHitsMode`, `OtherHitsMeMode` or `OtherHitsOtherMode` (ours Gnomebrew.ini's), and for
  m2 up the rest after the same prefix (X, Y, Count, FontSize, ShowHeader, ShowBG, BGWidth,
  AlwaysDraw), each what it was when it isn't a number in its range, but the width, kept as it is
  (-1 with none given: its check can't be true). Nothing's said. With the new UI, `CEverQuest`'s
  constructor puts the modes at 1 and `HandleMyHitsMode` and the others go by the chat window's Hit
  Modes, so none of it shows. **/clearhits** (@00500dba, `do_clearhits`) empties those windows' lines.
- **/shownpcnames** (@004ff9d9, GM level 10): a first word starting "off" (`UTF8_strnicmp` 12946 over 3
  letters) says "SHOWNPCNAMES *OFF*" and hides everyone's name sprites but players', anything else
  "SHOWNPCNAMES *ON*" and shows them (both literal, 0x111). It sets `DAT_0063d6cc`, not the Display page's
  Show NPC Names (`DAT_00798af8`), which `StartWorldDisplay` goes by again in the next zone.
  `TurnNPCNameSpritesOn` (@004b14da) and `Off` (@004b14a4) are named the wrong way round.
- **A GM's commands** (`frontend/gm_commands.cpp`). The table's GM level is only tested for being
  over 0 (the zone checks the account's status itself). A target's or a typed name goes as it is
  (`a_rat000`); `EQPlayer_get_player` is a whole name, any case, us too. Names are 64 bytes each, the
  one meant first, then ours. EQMacEmu's answer is in brackets.
  - **/private** (@004f9062, `send_private` @005368d9) and **/broadcast** (@004f416c,
    `send_broadcast` @005384f1): `SendNewText` on channels 11 and 6, echoed by 12327 (color 0) and
    12340 (0x111). **/emotezone** (@004fb964): `OP_GMEmoteZone` (0x41e3), 512 bytes of text.
  - **/find** (@004f9092, `OP_GMFind` 0x4069) and **/goto** (@004fa723, `OP_GMGoto` 0x406e):
    `GMSummon_Struct` (152 bytes) with its names alone, our target or the name typed, who is our
    target then if they're here; 13114, or 13175, or with the target 13176 and their `%6.2f` y, x and
    z, in 0xd. [The zone answers /find for this zone only (2134 in color 10 with the struct's y as
    "x" and x as "y", or 2135), and /goto with a teleport, through the world for a player elsewhere.]
  - **/summon** (@004f8c9b, `OP_GMSummon` 0x40c5): the same struct with our zone and place, as
    /corpse's; 13105 (0xd).
  - **/zone** (`do_switchzone` @004f43e2): a short name under 32 characters
    (`GetIndexFromZoneName`, else 12949), then `OP_GMZoneRequest` (0x414f, 88 bytes: the zone @64 and
    nothing else) and `ProcessMBox` for up to a minute (ours carries on meanwhile). The answer is
    {name, zone @64, y, x, z, heading, i32 result @84}: 1, for us and that zone, puts us at the place
    given at once, off any boat, and `OP_GMZoneRequest2` (0x4208, {u32 zone}) asks to go; -2, -3, -6
    and -7 are 5049, 5050, 5052 and 252, anything else or no answer 12960, then `SavePC(0x1f)`. [A
    result of 1 or 0, then `OP_RequestClientZoneChange`.]
  - **/kick** (@004f418d, `OP_GMKick` 0x406d), **/kill** (@004f45af, `OP_GMKill` 0x406c) and
    **/delcorpse** (@004f470f, `OP_GMDelCorpse` 0x41e9): {name, ours, u8}, 129 bytes; 12959, 12961
    (0xd), and 12962 for anything but a corpse here. /kill asks first about a player or a name that
    isn't here (`CEverQuest_Kill` @0053d9bb: category 0xd, 10006, 10 s; 10007 after a Yes).
    [/kick goes to everyone in the target's zone; an NPC killed leaves no corpse.]
  - **/lastname** (@004f4086): the first two words in `OP_GMLastName` (0x416e) with a response of 0;
    12952 (0xf) with nothing, 12953 (0xd). [Sent on to all with the response 1.]
  - **/hideme** (@004f4277): our target's `VisibilityState` turned over here, 12950 (and
    `/anonymous on` of them, 13238 and 13239 for another player) or 12951; for ourselves
    `OP_GMHideMe` (0x41d4), then SpawnAppearance 3 of them. `OP_GMHideMe` is sent before its 8 bytes
    are filled in, so it carries whatever was on the stack; ours sends what EQMacEmu reads there, a
    parameter of 0 to hide us (GM and anonymous on, our spawn gone from the others') and 1 to show us.
  - **/height** (@004f47b8): our target, or us, SpawnAppearance 29 truncated to a whole number, and
    12964 with both heights as `%f`. [Ignored; its `#size` does it, sending everyone that same type.]
  - **/becomenpc** (`do_becomenpc` @004fcc2e): race, sex (M, F, anything else 2), material, head,
    face, height and highest level, for a target that's a player or whose name doesn't end in a
    digit: `OP_Illusion` with everything not typed -1, /height's, the level (65 with none) in
    ActorInfo+0x420, and `OP_GMBecomeNPC` (0x418c, {spawn id, level}). Its lines are literal. [It
    takes off their GM flag and turns their tells off.]
  - **/toggletell** (@004fa597): `OP_GMToggle` (0x41de, 68 bytes, u32 @64 1 for on). **/approval**
    (@004f9673): 0x41ef, our name and a u32 @64, 0 for on, only as it changes (`DAT_007cf200`), and
    again in each zone (`OP_SendExpZonein`) while it's off. [Not known.] **/servers** (@004f43bc):
    `OP_GMServers` (0x40a8) with our spawn id; the list comes as messages.
  - **/searchcorpse** (@004f91a1): `OP_GMSearchCorpse` (0x41a7, 132 bytes, the name @64), 13113 or
    13115 (0xf); the answer, the same struct with the zone @128, is "Corpse: %s in zone: %s" (0xf).
    [It never answers; its query names columns `character_corpses` doesn't have.]
  - **/viewpetition** (@004f8e67) and **/deletepetition** (@004f8e8f), anyone's: 0x4261 and 0x4262
    with our name. 0x4263 is the text, after a name's string: 5058 (0x111). [It handles neither.]
  - From the zone: `OP_GMKick` naming us says 1392 (color 10) and ends the game as /quit does; 0x406e
    (in control of ourselves, StunnedState 0) and 0x40c5 (1393, 0xf) put us at a place here or
    `MoveToZone` to it with reasons 5 and 3; 0x40d2 {u16 id, u8 level} is `LevelUpAffects`
    (@004eff2d: the level either way, the highest raised, full HP and mana, no practices, 12932);
    0x41bf is `msg_ability_change` (@004e1a0c: {u16 id, i32 stat @4 (1 AGI, CHA, DEX, INT, STA, STR,
    7 WIS), i32 value @8}, our base stat set silently, another's 12915 or 12916). [EQMacEmu sends only
    the kick.]
- **A spawn's height** (`msg_stat_change`'s 0x1d, `EQPlayer::ChangeHeight`): SpawnAppearance 29, the
  new height as a whole number, for anyone (shrinking, growing, `#size`); the model is built again at
  it (`ZoneSpawn::look_serial`).
- **/facepick** (@004fffcb) is `ExecuteCmd(210, 1, 0)`, `CFacePick` over the zone (`frontend/face_pick.*`,
  shared with character creation): with Luclin or Planes of Power (`Expansions & 0xc`) or as a GM
  (EQ_Character+0x1362), else nothing; on a model whose +0x3b0 isn't set (not a Luclin one) eqstr 12377 in
  red (13). `Activate` (@0041a316) says 4035 while our race isn't the profile's, else takes the selections
  from our spawn, plays animation 0x47, puts the window at the left edge, halfway down (`CXWnd::Left`),
  and takes camera view 3: `CDisplay_SetCCreateCamera(100)`'s distance (1.4 to 3.8 by race and gender)
  and 1.5, its height (`DoCamAi` keeps it 0..30 in the game, so the lower ones are level with the
  eye), round us at our heading, pitch 0, looking at us, the lens as it was (Character creation has
  the table). Each pick goes
  on our model at once. `WndNotification` (@0041a4b0): Accept takes the selections (the face is the
  model's), sends `OP_FaceChange` (0x4225: hair color, beard color, the eyes, hair style, beard, face;
  7 bytes) and says 12028; Cancel puts the profile's features back, which Accept doesn't change, so
  a Cancel later in the same zone goes back past it. Both `Deactivate` (@0041a3e6), as Escape (after the
  help window, before the AA window) and zoning do: F9's view again and view 3's place its default;
  it leaves the look alone. A face picked on eyes never set (0) shows eyes 1 and Accept still sends 0.
  `OnProcessFrame` (@0041a484) starts the rows over when our race changes. eqgame handles no 0x4225, so
  the copy EQMacEmu gives everyone near does nothing until they next see us made.
- **/viewport** (@004ffb00): "reset" anywhere in the line, or x, y, width and height (each `is_number`,
  none under 0), makes the 3D view that rectangle of the window: the size held to the window's, then
  x and y moved back for it to fit (`__ScreenX`, `__ScreenY`, `DAT_0079854c` and `DAT_0079854e` the
  far edges). Anything else prints `x=%d y=%d w=%d h=%d` and 15008. It's kept as X, Y, W and H in the
  UI ini's `[ViewPort<width>x<height>]`, read as the game's UI is made (`ReadViewportSettingFromINI`
  @004ffdf5, from `InitializeGameUserInterface`, a reload too); character select is the whole window.
  The camera's aspect is the rectangle's (`UpdateCameraAfterModeSwitch`), and eqgfx clears the whole
  window to black first when the view isn't all of it (`t3dRenderPartialScene`,
  `t3dSetCameraRenderWindow`'s flag). A click picks by its place less the rectangle's corner
  (`GetClickedActor`; `s3dPickObjectOnScreen` checks no bounds, so the ray goes on outside it), but an
  item held goes on the ground, and coins nowhere, only inside it (`CEverQuest_LMouseUp`). Ours:
  `ZoneView::SetViewport`, `FrontEnd::ReadViewport`.
- **Grass** (`render/grass.*`; `CDisplay::loadGrassObjects` @004b2043 from `StartWorldDisplay`, eqgfx's
  radial flora: `t3dSetRadialFloraObjectList` @10041000, drawn by `renderLightSources` @10041250, a
  mislabel): `<zone>.dat` is 32 byte records {float a[3], b[3] (the foot's ends, WLD coordinates),
  height, i32 texture}; dawnshroud, grimling, hollowshade, letalis, maiden, mseru, scarlet,
  shadeweaver, tenebrous, twilight and umbral have one. The texture is a name of eqgfx's table of 124
  (`PTR_s_LWEED1_DDS_100f5f90`, 36 different ones) in `grass.s3d`. Each frame, in the file's order,
  the records within 200 of the camera across the ground (`UpdateGrassRenderingPosition` @004b1ffa,
  from `MovePlayer`; the radius `_DAT_007cf270`) by `a` are drawn, 3000 at most; one whose y alone is
  farther skips the 64 after it (the files go down by y, in passes). A quad stands on the foot, v 1
  at it and 0 at the top (clamped), its color the ambient light + 0.15 alone and its alpha the
  texture's times 255 - k, k = 255 times the squared distance over the squared radius, at least 20:
  SRCALPHA over INVSRCALPHA, both sides, no depth written (renderMeshElement's kind 5, the bucket
  marked -2). **/showgrass** (@004faa05): "on" or "off" whole (12947, 12946), kept as `[Defaults]
  ShowGrass` (`DAT_007cf268`): 13179, 13181, 13182, 13183; turned on it's read there and then if the
  zone didn't; anything else says 13184 and how it is.
- **The WLD's two versions** (`t3dLoadWorldFile` @1002ac00, `WldFile::Load`): 0x15500 (bit 0 set, a
  separate file beside it, which none here has) and 0x1000xxxx; anything else is refused. The newer,
  0x1000c800, is only in the zone WLDs (not their objects.wld, lights.wld, _obj or _chr) of
  dawnshroud, grimling, hollowshade, jaggedpine, letalis, maiden, mseru, nightmareb, podisease,
  pofire, ponightmare, postorms, potranquility, povalor, powar, scarlet, shadeweaver, tenebrous,
  thegrey, twilight and umbral. Of all the fragment readers only `createDetailedMeshSprite`
  (@1002f260, 0x36) looks at the version (0x10000000): its texture coordinates are two 32-bit floats
  instead of two 16-bit numbers / 256. Checked: every 0x36 of the 21 ends within 3 bytes of its
  fragment's size, all of them load, and we stand on their floors and are in their water and lava.
- **Detail textures** (`t3dDefineBMInfoMIPMapped` @1000edd0, `WldFile::ReadSpriteFrames`): a 0x03
  bitmap's second name, when it isn't a `_LAYER`, is either `<file>_DETAIL_<n>` (n `atoi`'d: some
  cliffs and trails of the newer zones, and of poknowledge and potorment) or a terrain's palette,
  `<base>PAL.BMP`, with a name for each entry after it, `"<number>, <tile>, <n>, <file>"`: the first
  number isn't read (they go from 0 as they come) and nothing here uses the third. All 21 of the
  newer zones' base ground has a palette, 2 to 8 each; no object or item has either.
  - `renderStaticMesh` (@10051cf0, `UseTnL` and `UseUmbra` on, as by default) draws a triangle with
    one again (`renderMeshElement` @1006c7f0). Kind 4, `_DETAIL`: with the coordinates times n, out to
    600. Kind 3, the palette: the 8 bit BMP's pixel at each vertex, rows as they are in the file, at
    (v * height) and (u * width) (`__ftol`, around); each different entry at the three is drawn once,
    its tile's low byte * 18 times the coordinates, out to 400, visible only at the vertices that
    have it. An entry past the list is nothing.
  - A vertex's alpha is 255 * (1 - d / out), 160 at most, d the distance along x plus along y from the
    camera and `out` no more than the fog's end less 10; 0 where it hasn't the entry. Its color is the
    base's own lit color. `flushSpecialEffects` draws them (the bucket marked -1) before the grass and
    the translucent: the texture times the color over what's there by the vertex's alpha alone
    (ALPHAOP SELECTARG2), fogged, no depth written.
  - Ours: `ZoneScene::AddDetails` works the entries out as the zone loads and `DrawDetails` makes the
    triangles near the camera each frame, as `Blend::Detail`: over what's solid, unsorted, the same
    depth passing. eqgfx's back faces of a two-sided one fade the other way round (its vertices are
    taken in reverse); ours don't. The palette's orientation was checked against the base textures:
    the colors under each entry vary least with the rows as they are.
- **/mousespeed** (@004f9e87): a number (`is_number`: a sign and digits) goes in `DAT_0079858c` and,
  as typed, in `[Defaults] MousePointerSpeedMod`; anything else says 13165 and 13166; then 13167.
  `CEverQuest::CEverQuest` reads it as 0 when missing, under 0 or over 10. Over 1, `GetMouseInputData`
  (@0055b3b9) multiplies the cursor's movement (`__Mouse`, held to the screen) by it; the raw counts
  mouse look uses (`DAT_008092f0`, `DAT_008092f4`) aren't. eqgame moves its cursor by DirectInput's
  raw counts; ours is Windows' cursor (its speed and acceleration), which the host puts as much
  further on again (`FrontEnd::CursorSpeed`, from character select on).
- **/hotbutton** (@004ff36a): the name (`GrabFirstWord2`, quoted or not), then a color when the next
  word is all digits (else 0), and the rest the text; no name says 13278..13281. `registerHotButton`
  (@004ff251, place -1, so from the first) takes the first of the 120 socials that's empty or of
  that name (any case), whose name (15 characters), color byte and first line (255) it sets, the
  other lines kept, and puts it on the cursor (`CCursorAttachment::Activate` type 4, which takes the
  quantity window down) for a hot button: 13282, or 13283 with none free.
- **/safelock** (@004ff689): the line after it, under 32 characters (else 13292), is kept in
  `DAT_007cf29c` and the interface is locked (13291); locked, the same line (`UTF8_stricmp`) unlocks
  it (13289) and another says 13290. Nothing typed says 12095 locked, 13287 and 13288 not.
  `StartWorldDisplay` (each zone) unlocks. While it's locked (`FrontEnd::m_safelock`):
  - `CEverquest_InterpretCmd` takes only a word starting `/saf` (`strnicmp` 4) and says 12095 for
    anything else, a `;` line and a social's lines included, so the checks in `allowslashcommand`
    and /quit only matter to what calls them directly (the window's close box). Text eqgame hands
    to a command itself still goes: the Hail key's `_hail`, a tap's `_say` and `send_social`.
  - `CEverquest_ExecuteCmd`'s control flag is off (as with stance 0x66 or StunnedState over 2), so
    commands 1..74, 78 and 198..200 (Escape) do nothing, pressed or let go, all but 11 Hail, 13
    Send tell, 15 and 16 the look keys, 18 and 19 the zoom, 21 Toggle UI Display and 59 Reply. The
    chat's and the window toggles run. Ours keeps Cycle nearest target from running too.
  - `CEverQuest::ProcessControls` returns at once: no following, mouse look, camera keys or swings,
    and our speed and turning stay what they were (locked on the run, we run on).
  - `ProcessMouseEvent` doesn't read the mouse: the cursor stays, nothing's clicked. With a button
    down as it was locked it says 12095 every frame, since the button is never seen let go.
  - `CChatWindow::AddHistory` (@004149d4) never keeps a line whose first 4 are 14193's (`/saf`, case
    and all).
- **/quit** and **/exit** (@004fa8c5): only with nothing after them. Under /safelock's lock
  (`DAT_007cf29c`) 12095; while we've no control of ourselves (stance 0x66) nothing. Otherwise the
  world connection is closed (`connection_close` 1000) with no camp and no packet,
  `DAT_0079855c = 0xca` and GameState 0xff, so the game ends; ProcessGameLoop's 0xca cleanup sends
  into a closed connection. The character stays linkdead on the server.
- **/log** (@004fbad0): `UTF8_strnicmp` of the line with "off" (12946) over 3 letters turns logging
  off, with "on" (12947) over 2 on, anything else over; then 13221 or 13222 (color 0x111), so the
  OFF line itself isn't logged. The start comes from eqclient.ini's [Defaults] Log (T, t or 1;
  missing written as FALSE), ours from Gnomebrew.ini's; /log doesn't save it. `eqlog` (@005240dc)
  is called by `print_chat_dsp_chat` for each line shown: `[` ctime without its newline `] `, the
  line through `ConvertItemTags` (links as their names), `\n`, appended to
  `CreateIniFilenames`' `.\eqlog_<name>_<server>.txt` (`eqlog_mpc_<class>_` for a deity 20000 GM
  character).
- **/keys** (@004f8ec7): `OP_Key` (0x425d) with "KEY\0"; EQMacEmu checks only the size and lists
  the key ring (`Client::KeyRingList`). **/dismount** (@004ff5a6): on a mount (ActorInfo's Mount),
  13284, the SPA 113 buff removed (`GetPCSpellAffect`, `RemovePCAffect`) and `EQPlayer::Dismount`;
  else 13285, which is what an old model on its unseen horse gets (see Horses). **/adriver** and
  **/sdriver** (both @004f69f5, `CEverQuest_GetSndDriver` @0054570c) are the sound driver's, not
  boats': they only print 12379 ("Sound Card Info written to 'adriver.txt'...") in color 4, and
  nothing is written.
- **OP_Illusion** (0x4091, `Mob::SendIllusionPacket`, 20 bytes): a stub (@004e33c0) finds the spawn
  by its id (1..4999, us too) and calls `EQPlayer::do_change_form` (@005074fa): a race of -1, a
  gender of 0xff, a helm or face of -1 keep theirs, the texture is always taken; the hair style and
  color and beard and its color, all 0xff, are the face's defaults whatever the eyes
  (`SetDefaultFacialFeaturesByFace(-1, 1, 0)`), else all four are taken; a size of 0 keeps it, -1
  the race's default (`SetHeights`). The actor is made again (`CreatePlayerActor`,
  `DisplayWeaponsAndArmor`), a rider gets off and back on, ours takes back its buffs' effects
  (`HandleSpecialPCAffects`), and `PlayAnimationTrack` plays 0x47 on `pinstLocalPlayer`, whoever
  changed. The particle system's emitters on the old actor go to the new one, on its root
  (`t3dParticleSystemReplaceEmitterBinding`: each emitter's actor replaced and its dag cleared),
  before the old actor's deleted. Its old (spells.eff) clouds and blood go with it: they're bound to
  its skeleton's dags (`t3dBindParticleCloudSpawn`), and `t3dDestroyActor` ->
  `t3dDestroyHierarchicalSprite` destroys what's bound there. Clouds set down on the floor and the
  sprites (an EQEffect's own actors) stay. EQMacEmu sends texture 0 for our own spawn at zone entry, so our
  model takes the texture and helm only in a race that isn't a player's. `ZoneSession::ApplyIllusion`,
  `FrontEnd::ChangeForm`, `SpellEffects::ChangeForm`.
- **Minor Illusion and Tree (races 142, 143)** wear a zone object's actor. `SpriteCallBack`
  (@0049c251) types each zone object's actor as the zone loads (`t3dSetActorUserData`): a name
  starting `LADDER` 6, `ISLANDPALM` 8, else 7 when its definition's bounding radius
  (`t3dComputeActorDefinitionBoundingRadius`: each sprite's offset out plus its radius, at the
  most) is 80 or less, 4 bigger. `CDisplay::GetNearestActorTag` (@004aa727) takes the actors
  `s3dGetWorldVisibleActorList` gives from the spawn's place (the regions its region can see, out
  to the zone's fog end less 100, at least 50, plus each actor's scaled radius), keeps those of
  type 8 for race 143 (the palms of oasis, nro, erudsxing and kerraridge) or type 7 for 142 with a
  scaled radius (`t3dGetScaledActorBoundingRadius`) of 20 or less, and names the nearest's
  definition. `do_change_form` into those races asks first: none, and nothing changes; for us the
  SPA 0x3a buff comes off (`RemovePCAffect`, `NotifyPCAffectChange(slot, 1)`) and "You are unable
  to change form here." (1371) prints in 0x108; the hair and beard aren't touched either way.
  `CreatePlayerActor` asks again as the actor's made and wears that definition, or `HUF_ACTORDEF`
  (gender 1) or `HUM_ACTORDEF` when there's none. `SetHeights` gives them `CameraHeightOffset` 6,
  `ModelHeightOffset` 0 (0.1) and a scale factor of 1: the object at its own size, its origin on
  the feet, the server's z 0.1 over them. Ours: `ZoneScene::Objects`, `ZoneView::NearestActorTag`,
  `CharacterModels::BuildObject` (from `<zone>_obj.s3d`), `render::ModelHeightOffset` (ours, a
  spawn's and `PlayerMovement`'s); `s3dGetWorldVisibleActorList`'s regions are the place's region's
  PVS whose spheres reach within the distance (outside every region, nothing), an object being in
  the regions its bounding sphere touches (eqgfx's `updateRegionCollisions`; one with a collision
  mesh takes the mesh's). Checked live: Illusion: Tree (601) in Oasis wears `ISLANDPALM1`, in South
  Qeynos is refused; Minor Illusion (287) at Qeynos' safe point wears `LANTERN1` (the rain barrel
  nearer is too big), in Oasis is refused (the nearest small object is 815 away, past 700).
- **OP_ManaUpdate** (0x4219, {u16 spawn, u16 mana}) sets our mana, whoever it names. **OP_DespawnDoor**
  (0x409b, no body) deletes every door and switch. **OP_PlaySound** (0x4048, {u16 spawn, u16 sound})
  plays the wave where the spawn is, full to 100 and silent past it.
- **OP_CancelSneakHide** (0x415a, no body): `CEverQuest_CancelSneakHide` (@00537dc9): hiding
  (`DAT_00798780`, or `DAT_007989e2` 29) ends, `UpdateMyVisibleStatus`, 12337; sneaking ends,
  12338. **OP_ShopEndConfirm** (0x4146, 2 bytes): the old UI's `EQ_Main::ReleaseMerchant`; the new
  UI's `CMerchantWnd::Deactivate` (vtable 0x88), which runs whole even when the window's already
  down (EQMacEmu sends it in answer to our `OP_ShopEnd` too). **OP_BerserkStart** and
  **OP_BerserkEnd** (0x41a9, 0x41aa, no body) set and clear the local player's ActorInfo+0x42c:
  `EQ_Character::Str` (@004bafcb) adds level / 10 + 9 for it under 56 Drunkness, or
  (Drunkness - 40) / 16 from 56; `compute_tohit` (@004b9b96) adds level * 2 / 5 while Drunkness / 2
  is 20 or under. Past that the `__ftol` Ghidra drops is the to-hit times `(110.0 - Drunkness / 2)
  * 0.01`, 1.0 at most, truncated to a short (0x4b9c04..0x4b9c3d; constants at 0x5e5fb8, 0x5e8658,
  0x5e7950, 0x5e8638), with no berserk part: `GameValues::DrunkFactor`. **OP_GMLastName** (0x416e, {name[64], gm[64], surname[64] @128, u16, i16 @194})
  and **OP_GMNameChange** (0x40cb, {old[64], gm[64], new[64] @128, u8, u8[3]}): with the u16 at 194
  not 0, `EQPlayer_get_player` (stricmp, us included) of the first name takes the string at 128
  as its LastName (`CDisplay_UpdateNameSprite` @004e4651) or Name, ours (`pinstPCData`) too, then
  its name sprite is remade; both set `EQ_Main`+0xe64. **OP_CorpsePosition** (0x4021, {u16 spawn,
  u16, float y, x, z}): `CEverQuest_HandleWorldMessage_FloorRelated_` (@004dcdd1) puts any spawn
  there, its speeds and velocities to 0, its floor from `GetPlayerFloorHeight` at z + 1, and
  `UpdatePlayerActor`.
- **What the client tells the zone of its own** (`ZoneSession::SetRunMode`, `SavePC`,
  `CurrentProfile`, `ReportEnvDamage`, `ReportDamage`, `SafeFallSuccess`, `TargetGroupBuff`;
  `FrontEnd::SavePC`, `ApplyDamage`, `ProcessEnvironment`):
  - `OP_SetRunMode` (0x401f, {u8 mode, 3}): `DoPassageOfTime` takes `__RunWalkState` the first time
    without a word, then sends it each time we go from walking to running or back. EQMacEmu tires a
    runner (fatigue) by it, and starts each of us running.
  - `OP_Save` (0x402e): `CEverQuest::SavePC` (@00535eca) every 181 six-second ticks
    (`DoPassageOfTime`'s `DAT_007cd847`), closing the bank, merchant (before `OP_ShopEnd`) and loot
    windows, a finished trade, /anonymous, /roleplay and the options' Anonymous and Roleplaying,
    not dead or under 1 HP, and not while the zone's answer to something is waited on (then the
    next tick). The body is 0x210c bytes: `crc32mem` (the CRC-32 table with no final complement)
    of the next 0x2104, `EQ_Character`'s first 0x2104 bytes (the profile from its byte 4: the
    profile's offsets are `EQ_Character`'s + 4), then a byte saying why: 0xf the 18-minute tick,
    0x19 the bank, 0x14 a merchant, 0x15 a loot, 0x10 a trade, 0xb /anonymous, 10 /roleplay, 0x12
    the options page, 0xe `HitBySpell`'s bind, 2 and 3 `msg_stat_change`'s GM flag and anonymous
    state on us (SpawnAppearance 20, 21), 0x20 a zone refused (`MoveToZone_2`, from the safe point
    it moves us to), 0x18 the old UI's city bind (`ProcessConfirmation` type 4, which nothing
    opens). Before it, ZoneEnter and the heading take where we are, the primary's and secondary's
    IT numbers go in +0xcf4 and +0xcf8, +0xd24 is 1 for a GM, the armor's materials and tints are
    the player's (`SetArmorType`, @179 and @188), and the item numbers are written again from the
    inventory: each of the worn and general slots (@224, 0 the cursor), the bags' (@766, then the
    cursor bag's @926), the bank's (@4768) and its bags' (@4784) set to -1 with bytes 0 and 2 of
    its `ItemProperties_Struct` cleared, then each item numbered over 999, and a common one's 10
    bytes from the item's @276 (its charges at +2). Then any number still 0..999 sends
    `OP_ClientError` (0x4148, 0x5c bytes {-1, -1, which: 1 the slots, 2 the bags, 3 the bank, 4
    its bags}), which therefore never goes. The tick's save (its second argument 1) prints "%1
    saved." (12322, `CEverQuest_dsp_chat`) after it, but for deity 20000. EQMacEmu reads none of
    the body and saves the character. Ours: `ZoneSession::CurrentProfile` writes what we keep (the
    level, highest level, experience, practices, HP, mana, coins, skills, book, gems, buffs from
    `Buffs`, zone, bind, guild, hunger, thirst, drunkenness, air, fatigue, AA points, anonymous,
    GM, boat) over the profile as the zone sent it; on a boat ZoneEnter is the world's place, not
    `vehicle_premove`'s.
  - `OP_SaveOnZoneReq` (0x4155): `CEverQuest::SavePCForce` (@0052b089), `EQ_Character`'s 0x2104
    bytes alone (no crc, no why), ZoneEnter from where we are. `MoveToZone_2` sends it, then
    `OP_DeleteSpawn`, as a zone change is approved (not going home dead, its third argument 1:
    `RefitNewbieEQ` instead); `DoMainLoop`'s way out (`DAT_00799777`, after a camp's `OP_Logout`)
    sends both too for us alive (no `DeathTimer`). EQMacEmu's `Handle_OP_SaveOnZoneReq` is
    `Handle_OP_Save`.
  - A fall: `CDisplay::CheckForUnderFloor` calls `EQPlayer::IHaveFallen` at 2.5 down or faster with
    the speed past 2.5; `EQ_Character::TakeFallDamage` (@004bfe16) adds a hundredth of what we carry
    (`cur_encumbrance`) and takes 1.5 off: 10 damage a unit of that, 20000 from 9. With safe fall
    (skill 39) it takes the skill off (plus Acrobatics' 10..30%) and sends `OP_SafeFallSuccess`
    (0x41ab, no body; the zone's skill up). Nothing on a mount under 200 or in the Bazaar (zone
    151). `ApplyDamage` (@004c0150) then sends `OP_EnvDamage` (0x401e: its own 0x24-byte struct, the
    type 0xfc at +0x18 and spell -1 at +0x1e; EQMacEmu ignores it) and `OP_Damage` (0x4058, the
    first 0x18 bytes: us from no one, type 252), which EQMacEmu takes the HP for and sends back,
    and `ReportSuccessfulHit` says it here ("YOU were injured by falling.", with `fall_hit`).
    `IHaveFallen`'s sound is `fall_hit` when it did damage, else `jumpland`.
  - `EQ_Character::ApplyDamage` (@004c0150), as its three callers (`TakeFallDamage`,
    `ProcessEnvironment`, `ProcessAirSupply`) call it: on us from no one, no spell, reported (its
    fourth argument 1) and with runes (its sixth 1). Nothing while dead (StunnedState 4), frozen
    (stance 102) or linkdead, nor for races 141, 72, 73 and 114; divine aura (SPA 40) makes it -5,
    which stops there, as does HP already under -10 (1 for deity 20000). `OP_EnvDamage` goes for
    types 0xf4, 0xf6 and 0xfa..0xfd only, and any type `isDamageTypeFromMelee` (@004f30e8) says
    isn't melee prints "You were hit by non-melee for %1 damage." (12481, color 0x11b). A
    mesmerize (SPA 31) breaks, and a spin (SPA 64) one time in 10 (spell 303 by level: always
    from 40, 1 in 2 from 31, 1 in 12 from 25; spell 619 1 in 20); either way
    `SetGenericEnvironment_StunRelated` (@004c0102, its `this` the character, not CDisplay: the
    listener's generic room, StunnedState 0, the stun timer gone, 12480 "You are no longer
    stunned." in 0x111; `FrontEnd::StunRelated`). The mez's own RemovePCAffect runs it first:
    `RemovePCAffectex` calls it for any buff with SPA 31 that goes, faded or clicked off too, so a
    mez broken by damage says 12480 twice. A rune (SPA 55; for type 0xe7 SPA 78 too) takes it but for falls, drowning
    and lava (0xfc, 0xfb, 0xfa): its counters less the damage, the rest going on and the rune
    fading, else -6. Then `ModifyCurHP`, `KnockedOut` under 1 HP, and past -10 (1 for deity
    20000) `SendDeathMessage` in place of `OP_Damage` and `ReportSuccessfulHit`. Its stun (types
    10 and 30 from an attacker) and the damage shield sums it throws away never apply.
  - `EQ_Character::ProcessEnvironment` (@004c0e32), each second after `ProcessAirSupply`: the body
    (`SwimmingWaterType`) in lava (7; 3 too, which no region gives) is 50 damage of type 0xfa, 200
    in zones 217 and 212, less a third of our fire resist; in zone 200 lava rots instead, 100 less
    a third of our disease resist (0xf4); `VW` water (8; 4 too) freezes, 50 less a third of our
    cold resist (0xf6); never under 10, each through `ApplyDamage`.
  - `OP_TGB` (0x4220, u32): /targetgroupbuff and /tgb "off" (3 letters) or "on" (2) keep
    `[Defaults] TargetGroupBuff` (eqclient.ini in eqgame) and send 0 or 1; either way then 2, which
    asks the zone to say which it is (`TGB_ON`/`TGB_OFF`). `DoMainLoop` sends the kept one as each
    zone starts.
- **The environment's damage** (types 244..253): 244 rotting (5722, 5723), 245 chilled, 246
  freezing, 247 tormented, 248 burned, 249 thorns, 250 burning (12131..12142), 251 drowning
  (12128, 12130; suffocating, 12127 and 12129, in zone 171, `DAT_007f9488` set from the profile),
  252 falling (12118, 12119, with `fall_hit`), 253 a trap, by the packet's spell field: 140 and
  145..152 crushed (with `fall_hit`), 115 and 116 a saw blade, 120 and 125 a spear, 130 a pendulum,
  135 a blade, else 12126 (12120 for anyone else). Said only with damage, `0x10a` on us, `0x117`
  else.
- **What a hit does:** someone hitting us while we've no target becomes it (body type under 65;
  for a spell, a detrimental one). A hit with damage on anyone not a corpse plays the victim's
  animation (13, `D02`; 12 for 244..249, 15 burning and drowning, 14 falls and traps) and one of its
  race's four get-hit sounds (`SetSounds`' GetHit1..4). A melee hit on a race whose first get-hit
  wave is 32..89 also plays `FlshHit2` when the victim's hit points (ours, or its level x 30) are
  under ten times the damage, else `FlshHit1`. A block, parry or riposte plays
  `CEverQuest_GetSoundEffectForRiposte`: `SwordBlk` when both primaries are blades, `ShldBlk` half
  the time from a shield in the victim's secondary, else `StaffBlk`; magical skin `StaffBlk`. A hit
  on us closes the book and stands us up from sitting or kneeling, and on a horse (ActorInfo's
  `Mount`) `ChangeStance(100)` whatever the stance (it returns at once for one already 100; a
  rider can't sit, 110), and someone else's melee takes
  its damage off our hit points at once (`ModifyCurHP`) until the zone's `OP_HPUpdate`.
- **Deaths** (`CEverQuest::ReportDeath` @00528e16, `OP_Death`: `Death_Struct` {spawn, killer,
  corpse, level, spell @8, attack skill @10, damage @12}): the trade, merchant or bank of the one who
  died closes, our target clears (with auto attack), then the killing blow is told as a hit (within
  50 units across the ground unless we're in it) and the death: on us 12107 "You have been slain by
  %1!", 12108 the unseen hand, 12106 "You died.", 12103..12105 falling (skill -4), choking (-5),
  burning (-6), in `0x115`; anyone else 12113 "You have slain %1!", 12114 "%1 has been slain by
  %2!", 12112 "%1 died.", 12115, 12109..12111, in `0x116` and told as the blow is (an NPC killing
  itself says nothing).
- **What a hit does to us** (`EQPlayer::IWasHit` @0050b408): a melee hit with damage takes off our
  invisibility (the first buffs with SPA 12, 28 and 29, `RemovePCAffect`) and pushes us: the
  hit's `force` (EQMacEmu: 0.05 to 2.5 by the attacker's size, 0 for none) along its `heading`
  (512ths; the X push by its sine, Y by its cosine) and up by its `pitch`'s sine, onto our motion.
- **Our death** (`EQPlayer::IDied` @0050b637, `CEverQuest_ReportDeath_ClearOutRentables` @0052afd1,
  `frontend/death.cpp`): auto attack off, StunnedState 4, `pinstGroup` let go (the group window's
  members have no spawn until one comes in, `msg_eq_netplayer`, the group changes, `msg_wldgroup`,
  or the next zone's `CheckForGroupChanges`: ours `Group::ReleaseSpawns`), the overhead view
  (1), and (unless we died in stance 102) `ClearOutRentables` (@004ef891) on the 30 (the cursor, 21 worn, 8 general): a bag's
  items with NoRent 0 go, and a NoRent 0 bag or item goes with all in it; then the loot window's
  `DoorLoading_(1)` (OP_EndLootRequest and `fn_releaseloot`). We fall (`D05`, held), the death
  music plays (track 8), and nothing moves us (stance 120: `ProcessControls` takes the movement
  keys only standing or crouching) until the zone moves us on. `IDied`'s `KnockedOut` does nothing
  more with StunnedState already 4. ReportDeath tells the death first and `IDied` comes after, so
  the killer's and victim's Types are still the living ones while the lines are built
  (`ReportDeath`'s "an NPC that killed itself" is Type 1); `IDied` then makes any spawn Type 2,
  whatever it was, and names it its corpse (ours: `ZoneSession::BecomeCorpse` after
  `FrontEnd::ReportDeath`). The name is a player's (Type 0, deity not 20000) `"%s's corpse%u"`,
  anyone else's `MakeNPCCorpseName` (@004ef4be): the name cut to leave room for `"'s_corpse%u"`
  in its 64 bytes, then each of its last three characters, in turn, ends it there if it's a digit
  (`a_rat01` -> `a_rat's_corpse77`, `a_rat1001` -> `a_rat1's_corpse77`); `%u` is the
  `Death_Struct`'s corpse id (+4), 0 in our own `OP_Death`. Our own spawn is renamed the same way
  (`pinstLocalPlayer` is one of them) until the next zone's spawn record. EQMacEmu names its corpses
  alike (`Corpse::CalcCorpseName`: "'s corpse" and its id for a player's, "`s_corpse" for an
  NPC's), so the spawns it sends later match. Ours: `CorpseName` in `core/zone_session.cpp`. A spawn's Type is the spawn struct's NPC byte as it comes
  (`EQPlayer::EQPlayer`); EQMacEmu sends a player's corpse as 3 and an NPC's as 2
  (`Corpse::FillSpawnStruct`), so the chat's `%r` (`DoPercentConvert`: "Corpse" for 2,
  "NPC" for 1 and 3) calls a player's corpse an NPC.
- **Our own death** (`EQ_Character::SendDeathMessage` @004bfcfc, `frontend/death.cpp`): EQMacEmu
  sends the victim `OP_Death` only when an NPC killed it (`Mob::GenerateDeathPackets`' skipsender
  for Killed_Client, Killed_Self and a buff's tick); otherwise the client finds its own death.
  `DoPassageOfTime`, after its knocked-out check: under -10 HP (under 1 for deity 20000) with no
  DeathTimer; `ApplyDamage` (a fall): -10 or under after the damage, in place of `OP_Damage`.
  `SendDeathMessage`, unless StunnedState is 4 already: StunnedState 4, `OP_Death` (0x404a,
  Death_Struct 20 bytes: {u16 us, u16 killer, u16 corpse (left from the stack; ours 0), u8 our
  level, u8, i16 spell @8, u8 attack skill @10, u8, i32 damage @12, u8 is_PC @16}) and
  `ReportDeath` of it here. `DoPassageOfTime`'s is skill 0x17, spell 0xffff, damage 0 and the
  killer only when its own 6 s tick found a player's DoT on us (ours none); a fall's is skill
  0xfc with the damage. EQMacEmu's `Handle_OP_Death` runs `Client::Death` with it (Killed_Client,
  or Killed_ENV for a skill of 246 or more), which does nothing to a client it killed already.
  When an NPC kills us, the zone's HP update below -10 comes just before its `OP_Death` in the
  same burst, and both are handled before the frame's check. #kill on ourselves sends us nothing
  at all, so neither eqgame nor we die of it.
- **The HP tick** (`EQ_Character::DoPassageOfTime`, every 6 s with `ProcessAffects`,
  `FrontEnd::HitPointsTick`): see `frontend/frontend.h` for the order and numbers: heals over time
  (SPA 100) with the worn items' (`TotalSpellAffects(100, 1)`), damage over time (SPA 0) plus the
  worn items' (`CalculateSpellEffectModifier`, capped at 30, level - 30 past 60), a player's DoT
  at 70% (75% our own) with that player (`WhoPutThisEffectOnMe`) the killer if it takes us under
  -10 in that frame, a mez (SPA 31) broken (`StunRelated` twice, as in `ApplyDamage`); then, under our maximum, the regen (GetAbility 225, 29
  and 119 are Innate Regeneration, Natural Healing and Body and Mind Rejuvenation; `InitInnates`
  sets +0xc84 for trolls, Iksar and Froglok; `UnknownTimer5` is when `ChangeStance(110)` sat us
  down), "You are bleeding to death!" (12685) knocked out, and `GetConscious`. Its monk branch (2
  past level 50 with ActorInfo+0x18e set) never runs: every write of that byte in eqgame is a 0. The zone's
  `OP_HPUpdate` sets our HP over it.
- **The mana tick** (`EQ_Character::DoMeditation` @004c3def, after the HP's and before
  `ProcessAffects`, `FrontEnd::DoMeditation`): nothing at full mana; 1 fed and watered (0 with
  hunger or thirst at 0), 2 sitting; for any class but a bard, fed, sitting or
  `IsCharacterMeditating` (@004c36a1: not attacking, on a horse whose `MovementSpeed` is 0) and
  with Meditate (`HasSkill` 31), 3, 4 past 1, plus a fifteenth of the skill past 14; then
  `GetAbility` 224 (Mental Clarity) and 1 with 119 (Body and Mind Rejuvenation), 1 past level 61
  and past 63, 1 with a buff of SPA 101, and the worn items' SPA 15 up to 15
  (`CalculateSpellEffectModifier(15)`: no buff's mana regeneration counts); 65 at most, added to
  `Mana`. `EQ_PC_CheckSkillImprove` (@004d0c0e), which it and others call, is empty in this
  eqgame. Language `DAT_00799770` 1 (Korean) adds 10 sitting or 6 under level 21. The zone's mana
  packets set it over ours.
- **A group member's death** (`ReportDeath`): `pinstGroup` keeps their spawn, now a corpse, with
  `HpCurrent` -11, so the group window shows their name over an empty gauge until a player of
  that name comes in (`msg_eq_netplayer`), the group changes or the next zone.
- **Knocked out** (`EQ_Character::DoPassageOfTime` for us alive, `frontend/death.cpp`): at 0 HP or
  under with StunnedState under 3, `EQPlayer::KnockedOut` (@0050b5a7): `ChangeStance(0x73)`, and
  unless stunned already StunnedState 3, the overhead view and "You have been knocked
  unconscious!" (12877, color 15). Over 0 again with it 3, `GetConscious` (@0050b52b):
  StunnedState 0, the default view, "You are conscious again!" (12876, color 13), StandingState
  0x69 and `ChangeStance(100)` (up as from kneeling). **OP_GMKill** (0x406c, {name[64],
  gm_name[64], u8}) naming us: "%1 HAS BEEN STRUCK DOWN BY THE GODS." (1391, `trimName`, color
  10), wave 0x8f, BaseHP and HP -10000, DeathTimer 0.
- **Clicks while dead** (`EQ_3DView_MouseUp`): the right button on a merchant or banker in reach,
  our guildmaster, or anything else (`_consider`) does nothing while our `DeathTimer` runs.
- **Going home** (`ActorInfo`'s `DeathTimer`, `frontend/frontend.cpp` `UpdateDeath`): `IDied` leaves
  ours 0 and the next `CDisplay::MovePlayer` of us as a corpse starts it at the game time. More
  than 2 s on, `CDisplay::RealRender_World` prints eqstr 539 "Returning to home point, please
  wait..." in color 13 and sets it to 1; the frame after, `CEverQuest::PrepareLocalPCForRepop`
  (the options saved, `EQ_PC::PrepareForRepop`: the bind point as the zone entry, buffs, stats and
  memorized spells cleared, coins from level 10) and `MoveToZone(ZoneBoundId,
  "repop_to_home_at_death", 1, 10)`: `OP_ZoneChange` to the profile's `bind_point_zone[0]` (@3784)
  with reason 10, then zoning as through a zone line. EQMacEmu's `Client::GoToDeath` has the bind
  transfer waiting for that request (and drops a dead client that never sends it). The next zone's
  profile gives back what `PrepareForRepop` cleared, so we don't clear it ourselves. Checked with
  the sewer rat recording below through `frontend_preview`: the message 2 s after the death, then
  `OP_ZoneChange 1`. `PrepareForRepop` also drops our group invitation (in a group: `SetInvited(0)`,
  `DAT_007f6afa`), resets the raid (`SetTargetRaidPlayer(0)`, `CRaid::ResetFromDeath`) and sends
  OP_EndLootRequest (0x404f) for `pinstActiveCorpse`; `CDisplay_SwitchToDefaultCameraMode` follows
  the `MoveToZone`. When the zone refuses it, `MoveToZone_2` (@005460b5; dead, its third argument
  1, or a name with an apostrophe in it) prints "Your Home Zone is unavailable, going back to Character Selection Screen!" (color 13, in
  the exe), sends `OP_Logout` (0x4150, no body) with logout reason 8 and no camp, and
  `DAT_00799777`; EQMacEmu's `Handle_OP_Logout` takes one without a camp timer (it logs a possible
  hack). Ours shows the same line in place of "You have camped." on the way to character select.
- **Death's questions** (`frontend/death.cpp`). With the new UI each goes to the confirmation
  dialog (`CConfirmationDialog::Activate`, an hour's timeout, the timeout a No), answered by
  `ProcessYes` and `ProcessNo` (the old UI's `ProcessConfirmation` does the same):
  - `msg_resurrect` (@004e1f5f) on `OP_RezzRequest` (0x412a, Resurrect_Struct 228 bytes: {i16
    corpse id, u32 zone @4, float y @8, x @12, z @16, i32 effect value @20, your_name[64] @24,
    rezzer[64] @92, i16 spell @156, corpse[64] @158, u32 action @224}): only with your_name ours;
    "%1 wants to cast %2 (%3 percent) upon you. Do you wish this?" (10001: `trimName` of the
    rezzer, the spell's name and `EQ_Spell+0x2e`, its first base value), or 10000 without a valid
    spell. The dialog up already, it isn't asked or answered. The packet is kept in the dialog
    (+0x204); category 2's Yes and No send it back as `OP_RezzAnswer` (0x419b) with action 1 or 0.
  - `msg_resurrect_complete` (@004e212b) on `OP_RezzComplete` (0x41ec): action 1, "You are being
    resurrected..." (12917, color 0x108), every buff slot emptied; effect value under 100: mana 0,
    BaseHP `Max_HP / 3` and slot 0 Resurrection Effects (756, or Resurrection Effect 757 for an ogre, troll,
    barbarian or dwarf) as {type 2, level 0x34, 40 ticks}; else all the mana and HP. Then off any
    boat, still, at the kept question's y, x, z: in this zone onto the floor
    (`GetPlayerFloorHeight` from z + 1), else `MoveToZone(zone, "resurrect_player", 0, 9)`. Action
    not 1: "Resurrect failed, unable to find corpse." (12918). EQMacEmu's `OPRezzAnswer` does the
    same to the HP, mana and buff and arms the zone transfer for that reason 9 request.
  - `msg_sacrifice` (@004e1afe) on `OP_Sacrifice` (0x41ea, {u32 caster, u32 target, u32 confirm}):
    "%1 wants to SACRIFICE you. ..." (10008, the caster's spawn name or "Someone"); category 0x14.
    Yes sends {0, our id, 1} and 10009, No {0, our id, 0} and 10010 (color 0x111). The dialog up
    already, No at once. The old UI asks only when the target is us; the new UI doesn't look.
  - `msg_translocate` (@004e1c3e) on `OP_Translocate` (0x4206, 92 bytes: {u32 zone, i32 spell @4,
    i32 @8, caster[64] @12, float y @76, x @80, z @84, i32 complete @88}): complete 0 asks, 10016
    for Translocate: Group, Translocate and Teleport (1334, 1422, 3243), else "Are you sure you
    wish to be translocated by %1 to %2?" (10017, `trimName` of the caster and
    `EQWorldData::GetFullZoneName`); category 0x19, No at once with the dialog up. Yes sends
    complete 1, No -1 and 10018; the rest is the stack's (ours zeros; EQMacEmu reads only
    complete). Complete 1 moves us: off any boat, still, at the bind point for those three spells
    or the packet's y, x, z, wave 0x89 on us, in this zone onto the floor, else `MoveToZone(zone,
    "zone_command", 0, 8)` (4 when the caster's empty).
  Checked live against EQMacEmu (`eqclient --target-more ... --answer yes`: a GM's #castspell 392
  on our corpse, an NPC's #npccast of 1422 on us) and through those recordings
  (`frontend_preview ... rez`).
- **Filters** (`frontend/filters.*`, `/filter` @004fbc3a): `badword`, `guildsay`, `social`, `gsay`,
  `shout`, `auction`, `ooc`, `mymisses`, `othersmisses`, `othershits` and `atkmissesme` toggle;
  `npcspells` and `dmgshield` toggle the other way (0 shown); `pcspells` steps all, off, group;
  `bardsongs` all, me, group, off; `critspells` and `critmelee` all, me, off. Each says "%1 *ON*"
  (eqstr 1351), `*OFF*` (1348), `*ALL*` (1347), `*GRP*` (1349) or `*ME*` (1350) with its label in
  color `0x111`; anything else prints the usage (1354..1360). `/serverfilter` (@004fecba) takes
  `off` or `on` (its texts are the exe's). `CEverQuest_send_update_filters` sends them all as
  `OP_SetServerFilter` (0x41ff, `UpdateFilters_Struct`: damage shields, NPC spells, PC spells, bard
  songs, the server filter, the six channels, my misses, others' misses, others' hits, misses of
  me, critical spells, critical melee), as `msg_stat_change` gets our spawn id and at every change;
  EQMacEmu stops sending what's filtered. The client side reads the four melee switches and
  damage shields (`ReportSuccessfulHit`), and the three spell switches (see Spells).
- Checked against a live server: a level 1 warrior fighting a level 3 sewer rat in South Qeynos
  (`eqclient --attack a_sewer_rat --record`), then the recording through `frontend_preview`: "You
  try to punch a sewer rat, but miss!", "A sewer rat bites YOU for 8 points of damage.", "You punch
  a sewer rat for 1 point of damage.", "You have been slain by a sewer rat!".

## Skills and abilities

- **The skill table** (`frontend/skills.*`, `InitializeSkillData` @004d0e88's `__SkillDict`): each
  skill's name (eqstr), reuse time, whether it's used from a button (+9), its type (+10: 0 passive,
  1 an ability, 2 a combat skill on the combat timer), DoAttack's combat field (+0x8c), and each
  class's level to get it (+0xd) and cap (+0x4e). Taken from the exe by compiling the decompiled
  function and running it for skills 0..73. The combat skills: backstab 8 (10 s), bash 10 (8 s),
  dragon punch 21 (6.2 s), eagle strike 23 (6 s), flying kick 26 (8.5 s), kick 30 (8 s), round
  kick 38 (8.5 s), tiger claw 52 (5.5 s).
- **HasSkill** (`EQ_Character::HasSkill` @004b9f08): a value of 254 or 255, or a class cap of 0, is
  the race's own (`GetInherentRacialSkillLevel`: wood elves and Iksar forage, dark elves hide,
  dwarves sense heading, halflings and Vah Shir sneak, gnomes tinker, Vah Shir safe fall, all 50;
  Iksar swim 100); at the class's level or over, our value (1 for one at 0); else 0.
- **The buttons** (`frontend/abilities.*`, `CActionsWnd`): the abilities page's six (`DAT_007d026c`)
  and the combat page's four skill buttons (`__DoAbilityList`), kept as `[Abilities] Ability1..6`
  and `[CombatSkills] CombatSkill1..4` in `<character>_<server>.ini` (saveCustom,
  loadCustomFromINI); loadCustom drops a skill we don't have and the hot buttons that held it. A
  button shows its skill's name (`UpdateButtonText`) and is drawn down while it isn't ready
  (`UpdateAbilityButtonStates`). The right button, or a left click on an empty one (the page's
  notification 1 falls through to 3's), opens `SkillsSelectWindow`
  (`SKSW_SkillSelectorList`), listing the skills we have that are used from a button: on the combat
  page those that aren't passive (`SetTypesToDisplay(2)`), on the abilities page all of them (3); a
  click puts one on the button. A left click, the hot button, or `/doability 1..10` (1..6 the
  abilities page's, 7..10 the combat page's; else eqstr 13256, 13257) uses it.
- **Disciplines** (`/discipline` @004f4fb5, `frontend/disciplines.*`): nothing without an expansion
  (a paladin's, ranger's, shadow knight's and bard's want 0x1e of Expansions, a beastlord's 4); a
  class with none is told 12976. Nothing typed says the class's usage (12996..13003) and sends
  `OP_Discipline` (0x41e6, {u32 id}) with 0, which the zone answers with how long until the next. A
  word is compared with the class's of eqstr 1280..1314 by its first 3 to 5 letters, any case; one
  it hasn't is the usage again and nothing sent, one over our level 13004, else its id is sent. The
  ids aren't one to a word: 6 is furious, whirlwind and counterattack, 14 fellstrike, innerflame,
  duelist and bestial rage. Resistant (30) and fearless (31) take 30 and 40 of a warrior, monk or
  rogue, 51 and 54 of the rest. The zone starts it (`OP_DisciplineChange`, see Items and stats).
- **Timers** (`DoPassageOfTime`): an ability is ready (`__DoAbilityAvailable`) once its reuse time
  has gone by since its last use (`DAT_007cd650`); mend at its own time (`DAT_007cd6d0`, the
  table's entry 32) and hide at its (`DAT_007cd6c4`, entry 29), which hold when they're ready
  instead. `OP_ResetSkill` (0x423d, {i16 skill, i16, i32 seconds}; `UpdateAbilityTimer`
  @004e2550) sets a skill's entry to now + seconds * 1000 with no check of the index: for mend
  and hide that's when they're ready (EQMacEmu's 0 seconds makes mend ready at once,
  `Client::ResetSkill`), for any other its last use, so 0 starts a waiting skill's wait over and a
  time further back than its reuse readies it (`Abilities::ZoneEvent`). The combat
  skills share one timer (ActorInfo +0x164: the last one's reuse from its use), `__AltTimerReady`.
  `EQPlayer::ModifyAttackSpeed` (@0050a039) hastens a delay: `delay / (haste * 0.01)` with haste
  `TotalSpellAffects(11, 1)` (@004c6b6d, `Buffs::AttackSpeed`): over the buffs, the worst slow (a
  value 1..99), the best haste (100 and up), the best overhaste (SPA 98) and bard haste (SPA 119);
  over the worn slots 1..21, items not stackable (Stackable over 1) with a worn effect (EffectType1
  2) of a spell with a duration, at EffectLevel1: the worst slow and the best haste (110 at most
  under level 26). A slow wins (the worse of the two); else the spell and item haste are added,
  less 100 when both are 100 and up, plus overhaste's part over 100 (110 at most, over level 49),
  plus the bard haste (its part over 100 if over; 10 at most under level 51, else 25), and capped
  at level + 125 + the bard haste (185 + it over level 50, 200 + it over 59); bard haste alone is
  100 + it. EQMacEmu restarts its own combat ability timer at `reuse * 100 / GetHaste() - 1` whole
  seconds (kick and bash 8, backstab 10, round and flying kick 8, eagle strike and dragon punch 6,
  tiger claw 7), so a tiger claw at eqgame's 5.5 s comes too early for it and is dropped; a bow's also drops `delay * weight reduction * 0.0025 + 1` with a
  quiver in a pack slot, when that leaves over 1000.
- **UseSkill** (@004bdf2f): nothing at 0 HP or for a skill at 254 and up; stance 102 says 12368. A
  combat skill turns `__AltTimerReady` off; bash needs a shield in the secondary hand (or primary
  11050, 10099, 14383; trolls, ogres and barbarians bash with anything), else 12394. Then
  `EQPlayer::DoAttack(100, skill, target)`: not while casting, our invisibility goes (SPA 12, 28,
  29, 94), the skill must be a combat one we have, a backstab needs a piercer (12874), the combat
  timer must be up, and then it restarts with this skill's reuse even if what follows fails:
  standing (12368, 12369), `CanIHitTarget`, and `DoMissileHit` sends `OP_CombatAbility`
  `{u16 target, u16, u32 100, u32 skill}`. The zone swings it (`OPCombatAbility`; checked live: a
  kick's OP_Damage of type 30 and the kick animation, 1). Anything else must be ready, and its
  timer starts: forage (`OP_Forage`, standing and not attacking, else 148 or 149 and the timer
  back), mend (`OP_Mend`), disarm traps (`OP_DisarmTraps`), sense traps (`OP_SenseTraps`), sense
  heading (a 1..100 roll, under 8 as 0, against the skill, over 95 failing: 12426; else the compass
  true for 5 s, "You think you are heading %1." with North..NorthWest by 64ths of our heading, and
  `OP_SenseHeading`), intimidation (`OP_InstillDoubt`; 12398, 12691, 12400), taunt (an NPC within
  melee range, not races 141, 72, 73: 12397 and `OP_Taunt {target}`; 12395, 386, 12396) and disarm
  (within 15, `CanIHitTarget`, VisibilityState to 0 with the invisibility buffs off,
  `OP_Disarm {us, target, skill, 0xff}`; 12416..12419; the zone's answer, `msg_disarm` @004dfc2a,
  is the same struct with the ids swapped and a status at 6: over 0 says 12890 "You disarmed %1!"
  for a spawn we have and calls `EQ_PC_CheckSkillImprove` 16, 0 says 12891, both in 0x10e; 0xff
  is us being disarmed, rolled by the client, which EQMacEmu never sends). On a horse (ActorInfo's Mount, or any
  buff with SPA 113: `GetPCSpellAffect`, even with the old models, where no Mount is set) only tracking, bash, disarm, 30, mend, sense heading, fishing, intimidation, taunt
  and the AA abilities 105 and 107 go (else 12393). Sneak and hide skip the timer to stop; begging
  and pick pockets start each other's timer; hide's runs to `DAT_007cd6c4` (its reuse; Hastened
  Stealth takes 1..3 s off) and isn't ready while hidden; sneak isn't ready while sneaking. The messages
  are color 0x10e unless said:
  - **Sneak** (42): sneaking, `IsSneaking` 0 and `OP_SpawnAppearance {us, 15, 0}`, 12338; else not
    attacking (12420) nor in water (12421), `OP_Sneak` and 12422. The zone rolls and answers with
    SpawnAppearance 15 (`msg_stat_change` sets IsSneaking); EQMacEmu tells a rogue SNEAK_SUCCESS or
    _FAIL. Sneaking, forward is `EQPlayer::InitSneakMod`'s modifier (0.5, a rogue's 0.1 more per
    level over 50, 10 at most) times the walk speed, back and beside half the walk speed.
  - **Hide** (29): hiding (`DAT_007989e2` 29) stops it (12415); attacking 12423; else we must stand
    still, each of MovementSpeedY, X and Z within 0.001 (a two-thousandth per skill point over 50,
    0.5 at most; `AltAdvManager_CheckHidingSkillBonus` lets it go anyway): hidden, our position
    kept as whole numbers, `OP_Hide`, 12425, `UpdateMyVisibleStatus`; else 12424. DoPassageOfTime
    unhides us (12682) when the whole numbers change, unless we're a rogue sneaking.
  - **`UpdateMyVisibleStatus`** (@004c0b2b): VisibilityState 1 hidden or with SPA 12, else 3 with
    SPA 28, 2 with 29, else 0; when it changes the buffs that don't match go and
    `OP_SpawnAppearance {us, 3, state}` is sent. `MakeMeVisible` (@004c0a0f) sets 0, takes all
    three off, tells the zone and calls `CEverQuest_CancelSneakHide` (12337 unhidden, 12338 with
    IsSneaking cleared, neither told). `EQPlayer::IWasHit` clears VisibilityState and IsSneaking
    without telling anyone.
  - **Feign death** (25): `ChangeStance(115)` and `OP_FeignDeath {us, DAT_007985ee, 0}` (6 bytes);
    the zone decides whether it took and tells those near a failure.
  - **Bind wound** (9): a player (us too) as the target (144), under ruleset 4 not another team's
    (145), bandages (item type 18, found by
    `FindItemBySkillId` in slots 0..29 and their bags; 146), within 15 (420 with the name);
    `DAT_007d0258` and `DAT_007d0254` up, `OP_Bind_Wound {target, 0}`, `ChangeStance(105)`, 12436
    or 12437. Its answers (the 0x4093 case) by type: not 0 or 3 stands us up; 0 and 1 1432, 3 the
    counts down, 4..7 1433..1436, all in color 0xf.
  - **Begging** (67): an NPC target (12401), not attacking (12402), within 15 (12403), visible
    (12404); `DAT_007d0254` up and `OP_Begging` {target, us, skill, 0xff, .., u32 0} (18 bytes).
    `msg_beg` (@004dff87): the count down, then by byte 6: 0 12892, 1..4 12893..12896 with the u32
    at 8, added to our platinum .. copper.
  - **Pick pockets** (48): a target (12405), not a GM (nothing), not a corpse (12406), not stunned
    (12407), not attacking (12408), not us (12409); a player needs both of us PvP (12410, 12411),
    or under ruleset 4 `NotOnSameDeity` (12412), level 6 and up and within 5 levels of us (12413); within 15 (12414);
    `DAT_007d0254` up, `OP_PickPocket` as begging's, `MakeMeVisible`. `msg_steal` (@004e019a): the
    count down; 0 12898, 1..4 12899..12902 and the coins, 5 an item after the first 12 bytes
    (12903 with its name; 12904 when its slot is under 0) put in its slot; 0xff is someone picking
    ours (12897 in red, and the answer).
  - **Fishing** (55): not already (156), not in water (157), nothing on the cursor (158), not
    attacking (159), a pole (type 36; 160) in the primary or secondary hand (161), bait (type 37;
    162); 163, our position kept, standing animation 5 at half speed on us and `OP_Animation`
    `{us, 5, 0.5}`, then 2 s on the cast, `OP_Fishing`. `EQ_Character::DoFishingEvent` (@004bf8a7):
    moving (MovementSpeed over 0.01) calls it off (165); after the 2 s the hook lands 16..32 ahead,
    and if the floor there plus 3 is in water (GetEnvironment not 0, 3 or 7) and the surface
    (FindZoneTopZ) within 30 of our height, sound 99 there and 9 s more, and with a surface found
    the splash: `DoParticleEffect(2, &DAT_00667810, us, 0, 0, the surface, 0, 500)`, stage 2 of
    spells.eff record 61 (`DAT_0063dec8 + 61 * 0xae8`), emitters only, its clouds made for
    500 ms (`ZoneView::FishingSplash`); then it's over. As the cast starts `UpdateItemSlot` puts
    the pole back in its hand (`GetTextureSlot` 7 or 8), which matters after shooting, when the bow
    is there (ours: `FrontEnd::m_held_slot`, until a swing, a shot or a wear change). EQMacEmu
    does the catch. Another player's cast is an `OP_BeginCast` of spell 0xffff
    (`CEverQuest_StartCasting` @0052cbe7; `ZoneView::OthersFishingSplash`): the 32 bits at 4 are
    how far ahead of the caster (its `Position`, along its heading) the hook lands, and with the same
    water test (no 30 from its height) and a surface found, the same splash with that player as
    its caster and sound 99 there; no message and no animation. Upstream EQMacEmu sends none; ours
    (`../my-eqmac-server`, `TryFishing`) sends it to the other clients in `Range:BeginCast` with a
    distance of 16..32 of its own. Checked live: Claudebot saw Replaytest's cast (distance 29) and
    the splash landed by the fisher's own hook.
  - **Tracking** (53): `CTrackingWnd::Activate` (the old UI's list instead) and `OP_Track`; EQMacEmu
    kicks a class without it. The window, its list, sorts and filters, /trackplayers, /tracksort,
    /trackfilter and the direction lines are in `frontend/tracking.h`, from `CTrackingWnd`
    (@00437f45 on), /trackplayers (@004f9764), /tracksort (@004f98b1), /trackfilter (@004f9b3b) and
    `DoPassageOfTime`. Its quirks: the range is `Tracking * 10 + 500` outdoors (`DAT_0079892c` 1, 2,
    5), `Tracking / 2 + 500` elsewhere, more over 100, measured across the ground
    (`PlayerDistance(..., 0)`); the group goes in first at any distance; `DoTrackSort`'s consider
    sorts swap an NPC with the first later non-NPC and stop (players end up first); the consider
    colors are `DoTrackFilter`'s own (gray level 48 at 61, 51 at 62, `level * 3 / 4` under 61, else
    `level - 10`; light blue from the green ones by `level² * 100` plus a fifth of it per level from
    gray, with a level less under 55, 41 and 31, and -4 and -5 making it `level² * -80`, only over
    level 7). Sort and filter are a ranger's (13155 for anyone else, whose sort and filter are
    reset to 0 and controls disabled); Track starts 6 minutes (`DAT_007989e8`) of a line every 2 s
    (`DAT_007989ec`, the first at once) from `get_bearing` and the heading: within 32 (of 512) 12676,
    96 12677, 160 12678, 224 12679 with 12675 left when `(their y - ours) * cos(h) * 100 + (their x -
    ours) * sin(h) * 100` (h = heading * 6.28 / 512 + 1.57) is 0 or more, else 12674 right; 256
    12680; color 0x10e. Done stops it (`DAT_007989e2` 53 to -1, the spawn kept); the time running
    out says 12681, no spawn 12499, the spawn's death or despawn 12102. The list follows
    `pinstSpawnList`, which `EQPlayer::EQPlayer` (@00506802) builds by putting each new spawn at
    its head: newest first (ours by `ZoneSpawn::created`, the order the zone's spawn packets made
    them). Checked in the preview's `tracking` test.
- **CanIHitTarget** (`EQPlayer::CanIHitTarget` @00509e09): not with divine aura (SPA 40: 12695), at
  ourselves (12696) or nobody (12697), `AllowedToAttack` (PvP, below), in sight (`CastRay`: else
  eqstr 123), from foot to foot (3D) within
  `get_melee_range` plus the weapon's extra (else 124 in color `0x12f`), and the bearing to it
  within 80 of our heading (256 between players, with eqgame's wrap at north; else 108).
  `get_melee_range` (@004f3898): both models' `t3dGetScaledActorBoundingRadius` (the skeleton's
  bounding radius, flag 2 of the 0x10 fragment, times the model's scale) times 0.75, at least 14,
  plus the difference of their `ModelHeightOffset`s, plus 2, at most 75.
- **PvP** (`frontend/pvp_rules.*`). The server's ruleset is `OP_LogServer`'s u32 at 4
  (`DAT_006ec740`, copied to `DAT_00799758`): 0 none, 1 Rallos Zek, 2 the race teams, 4 the deity
  teams. The zone decides every hit itself; these are what the client refuses or won't take.
  - `EQPlayer::AllowedToAttack(target, spell)` (@0050996a), from `CanIHit` with spell -1 and from
    `HitBySpell` with the caster as `this`, in order:
    - us as an NPC to fight (+0xd14), either side: yes, or with a highest level (ActorInfo+0x420,
      which only `do_becomenpc` sets, on the GM's own client: our /becomenpc of ourselves) when the
      other's level is no more than that (`ZoneProfile::npc_max_level`);
    - never at or as races 72, 141 and 73, nor as 114; a player's spell (not a swing, nor 1771, Call
      of the Hero) not between two `SwimmingWaterType`s (each spawn's as `MovePlayer` last set it,
      kept while its body is outside every region: `ZoneView::SpawnBodyEnvironment`);
    - both in an arena: yes, but for a spell with SPA 25. A spell on oneself: yes;
    - a player's pet counts as the player from here, its level too, but the levels apart stay the
      pet's own. With an NPC either side: yes;
    - in a duel, a beneficial spell between different PvP flags no, then the opponent either side yes;
    - a swing between two players who both have a guild: yes, whoever they are (what's left of the
      guild war check), so eqgame swings and the zone turns it down;
    - a swing or detrimental spell: ruleset 2 within 8 levels and both 6 and up (its team test,
      `ReturnTrueOr1` @0054f548, is a stub); ruleset 4 at `NotOnSameDeity`, any levels, but either
      under 6 not in a newbie zone (`IsNewbieZone`); else both PvP, within 4 levels, both 6 and up;
    - a beneficial spell: a GM's yes; goodEffect 2 without SPA 81, or 1 with SPA 12, 28 or 29 first
      or spell 424 (Scale of Wolf), only from our group (`EQ_PC::IsAGroupMember`); then never between
      different PvP flags nor while dueling, nor with ruleset 4 from another team but with SPA 27.
  - **Arenas:** `MovePlayer` sets `ActorInfo::SwimmingUnknown2` (+0xa4) as the feet's region
    changes, on when a type's third letter is P (`DRP_ZONE`, `DRP__00456...`), and says "You have
    entered an Arena (PvP) area." (12009) to us at each such region, so crossing the Arena's 18 says
    it again. The Arena, and parts of West Freeport, South Qeynos, West Cabilis, Neriak, Paineel,
    Kael, Thurgadin, the City of Mist, the Plane of Mischief, the Bazaar and Sanctus Seru have them
    (`ZoneRegions::FeetAt`). Riders have it too: `RealRender_World` runs `MovePlayer` for every spawn.
  - `HitBySpell` (@004c8492) before its effects (`Buffs::Land`): nothing under divine aura but 982 and
    a spell with SPA 145 first; not our own with SPA 23 first; spells 666 and 674 (Alter Plane) under
    level 46 say 252; target type 20 from another player only with a ruleset; a goodEffect 1 spell
    with SPA 12, 28 or 29 first, Torpor (1576) or SPA 27 (not a GM's) only from our group; then
    `AllowedToAttack`. Our own spells of target types 13 and 20 skip these last two. Then a
    detrimental one takes the invisibilities (12, 28, 29), `IsSneaking` and `VisibilityState` away, and
    Screech (SPA 123) fails when our total of 123 covers it (12448).
  - `TotalSpellAffects` with a ruleset: a buff's negative resist (SPA 46..50) on a player counts half
    as much again (`value + value / 2`).
  - Ruleset 4 elsewhere, by `NotOnSameDeity`: `CastSpell` (after the line of sight) refuses a
    goodEffect 1, target type 5 spell without SPA 27 on another team's player (210; not a GM's);
    bandaging 145, stealing 12412 and 12413, the group, raid and guild invites, 12358 as a zone's
    entered, and `HitBySpell`'s bind.
  - **The Book of Discord's question** (0x41cf, MSG_QUEST_PKILL, no body): 533 in the confirmation
    dialog (category 1) for 20 s; Yes says 552 in red and sends 0x41cf back, No nothing.
    SpawnAppearance 4 is what sets the flag. EQMacEmu neither sends nor takes 0x41cf: its Priest of
    Discord sets the flag at once.
  Checked by `parser_tests`' PvpRules and on replay (`frontend_preview ... pvp`).

## Alternate advancement

- **The table** (`core/alt_adv.*`). eqgame keeps all 227 abilities in its binary:
  `AltAdvManager::AltAdvManager` (@004b74f9) makes a 0x38-byte entry for each id 0..226 with
  `AltAdvEntry_initializeAltAdvancement` (@004b4c36), a switch on the id over the defaults (level 51,
  cost 1, 1 rank, cost step 1, spell -1). An entry: +0x00 and +0x04 the eqstr ids of a hot button's
  two words; +0x08 name, +0x0c description; +0x10 the level it opens at (i16); +0x12 the first
  rank's cost; +0x14 and +0x16 the ability and rank it requires (0 none, -1 six points in the general
  abilities, -2 twelve in the archetype ones); +0x18 its ranks (u8); +0x1a each rank's cost step;
  +0x1c in use at all; +0x1e a spell id; +0x20 set once trainable (the old UI's); +0x21 its page (1
  general, 2 archetype, 3 class, 4 PoP advance, 5 PoP ability); +0x24 when it was last used (our
  time_t); +0x28 and +0x2a a PoP ability's cost type and step; +0x2c ranks per level and +0x34
  levels per rank (PoP); +0x30 the reuse in seconds (0 passive). The ids are eqgame's ("Mac AA ids");
  EQMacEmu maps them to its own (`GetMacToEmuAA`). Our table was read out of the decompile by running
  the switch for each id (its gotos as written); every name matches eqstr. MQ2's `_ALTABILITY`
  layout in `types.h` is a later client's and doesn't fit. `AltAdvManager_Add_MGB_for_Beastlords_fix`
  (@004b8231) is which abilities a class has: everyone 1..13, 15..17, 129..142 and 225 (14,
  Innate Regeneration, is no one's; 225 is its replacement), the rest by class; ours is a list per
  class taken from the decompiled function compiled and run for every class and id.
- **The rules.** `EQ_Character::GetAbility` (@004c3fb0) is ActorInfo's `AAAbilities[id]` for 1..226,
  else 0. `CalculateAbilityPointCost` (@004b7802), the next rank's cost at rank r: the cost alone for
  a one-rank ability or a step of 1; pages 1..3 (r + 1) * step (archetype 2, 4, 6; class 3, 6, 9);
  the PoP pages by cost type: 1 (r + 1) / per + 1 (plus +0x2a on a multiple), 2 the cost, 3 cost + 1
  + r, 4 cost + step * r from the second rank (step -1 makes them cheaper), others 0.
  `TotalPointsInSkill` sums ranks 0..r-1 for a class that has it. `GetAbilityRequiredLevel`
  (@004b805e): with +0x34, level + 0x34 * rank (one less at the last rank); with +0x2c, rank / 0x2c +
  level and at least 61, or past what the level allows (level - min + 1) * 0x2c the cap's level;
  never under +0x10. `CheckAbilityRequirements` (@004b7e8a): -1 counts the general ranks (141 by its
  points), -2 the archetype points; otherwise an archetype ability wants the six general ranks first,
  a class one the twelve archetype points, then the required ability at its rank; Body and Mind
  Rejuvenation (0x77) wants Mental Clarity (0xe0) and Natural Healing (0x1d) at 3 besides.
  `CanTrainAbility` (@004b812a): not at its last rank, the cost within our unspent points, the PoP
  pages only with Expansions 0x18, in use, the class's, our level at the required one, and the
  requirements. `GetCalculatedTimer` (@004b761a): the reuse less 10% a rank of its Hastened ability
  (0x27..0x2b, 0x32, 0x39, 0x42, 0x62, 0x66, 0x6b, 0x6d, 0x6e, 0x75), or a fixed time a rank (Divine
  Stun 7 s by Rush to Judgment, Mend Companion 540 s, the two touches 720 s). `IsAbilityReady`
  (@004b755b): reuse + last used <= `time()`. `GetAbilityTitle` (@004b7db5): 1 for more than 5
  general points, 2 more than 11 archetype, 3 more than 23 class; EQPlayer::EQPlayer sets our own
  spawn's from it (`ZoneSession`'s OP_ZoneEntry).
- **The packets.** The profile's `aa_array` (@5612, 120 words: the id in the low 12 bits, the rank in
  the top 4; EQMacEmu sends value * 16) fills the ranks as `EQPlayer::EQPlayer` reads them, only with
  Expansions 0x1c; `aapoints` @5902, `perAA` @5425, the GM flag @4966. `OP_RespondAA` (0x4215, 227
  bytes, a rank by id, [0] the points spent: `AltAdvManager_UpdateTrainableAbilities`) replaces them
  all; EQMacEmu sends it after a purchase and an "on"/"off", not on entering the zone.
  `OP_AAExpUpdate` (`HandleWorldMessage_AA_update2`). The zone's `OP_AAAction` (0x4214, {i32 begin,
  i16 ability, i16, i32 end}: `updateAltAdvancementTimers` @004e15c9) sets the ability's last use to
  begin + (our `time()` - end); the four elemental forms (61..64) share one, and the two touches (86,
  87). Ours is 256 bytes of text: "buy <id>", "on <percent>", "off", "activate <id> <target>". Each
  of these calls `CAAWnd::Update`.
- **The AA window** (`CAAWnd` @00401000, `frontend/aa_window.*`, the `AAWindow` screen): the
  inventory's Alt. Adv. button (`CInventoryWnd::WndNotification`) and Toggle Alt. Adv. window
  (`ExecuteCmd` 0x62: with Expansions 4 or as a GM) open or close it; it starts down in each zone
  and Escape closes it after help. `Init` puts each ability the class has and that's in use onto its
  page's list (`List1..5` on the TabBox `Subwindows`), white, yellow under the mouse, gray 0x808080
  selected, the headings 0x8aa3ff, the rank and cost centered. `Update`: `ExpCount` "%d%%";
  `LessExpButton` with a share over 0 and `MoreExpButton` under 100, both from level 51 and only with
  the world's Luclin or PoP bits (`OP_ExpansionInfo` 4 and 8, `parseUIRefreshFlags`); each row's
  "%d/%d" and next cost (blank at the last rank), white if `CanTrainAbility`, else 0xc0c0c0;
  `CurrentCount` and `TotalCount` (`TotalPointsInSkill` summed). `UpdateSelected`: nothing selected
  shows eqstr 3108 and disables Train and Hotkey; else "(ID#%d) " for a GM, "Type: Activated, Refresh
  Time:" (3109) " %d:%02d:%02d" of the table's reuse or 3110 (passive, Hotkey off), `<BR>`,
  `GetAbilityReqs` (@004b8b78: 2185 for Death Peace, 2186 for 0x77, 2187 and 2188 for -1 and -2,
  2191 with the level, 2189 a class ability needing a general one, else 2190), `<BR>`, the
  description; no name. `UpdateTimer` (and every 500 ms while an activated ability we have is
  selected): "Ready" (3111) or "%02d:%02d:%02d" left, Hotkey enabled once we have it. The buttons
  (`WndNotification`): "-" and "+" change the profile's share by 10 and send "on n" or "off"
  (`CAAWnd_WndNotification_AAAction`), Train sends "buy id" and disables itself until the zone
  answers, Done closes it; a row selects its ability; a new tab (`Subwindows`, which reports a page
  change as the button comes up) clears the old list's selection and selects nothing; Hotkey puts the
  ability on the cursor (below). `ShowAbility` (@00402015) raises the window, finds the ability's
  page and index, sets that row on the list of the page that was showing (not the ability's), and
  selects it without changing the tab. Checked live as Replaytest at 60 (`eqclient --aa`,
  `frontend_preview ... aa`).
- **Hot buttons.** An ability on a hot button is a social one (type 4) of 0x78 + its id
  (`AltAdv::HotButtonBase`): Hotkey's `CCursorAttachment::Activate(0, 4, id + 0x78)` (ours refuses
  it over an item or coins on the cursor, as the other holds). On the cursor its text is the two
  words (+0x00 and +0x04, a space between), but `Activate` tests the value, not the id, under 0xe3,
  so from id 107 on it has none. `CHotButtonWnd::OnProcessFrame` gives the button the words and
  checks it while we haven't the ability, or while `IsAbilityReady` leaves a second or more; ready
  or passive, unchecked. `DoHotButton` starts it as a social (`__CurrentSocial` = value << 3), and
  `DoPassageOfTime`'s social step turns a value from 0x78 into "/alt activate <id>" through
  `InterpretCmd` (/alt is /alternateadv's abbreviation, ahead of /alias) once, then ends it; so it
  goes as /alternateadv's "act" with our target. `DoHotButtonRightClick` opens the window on it
  (`CAAWnd::Activate`, `ShowAbility`). The zone answers an activation with `OP_AAAction`, the timer.
- **Passive effects** (`core/alt_adv.*`, used where each system is ours):
  - **Stats and resists.** `EQ_Character::Str` and the others, and `save_magic` and the others, add
    2 a rank of the Innate ability and 2 of its Advanced one (STR 1 and 0x81, STA 2, AGI 3, DEX 4,
    INT 5, WIS 6, CHA 7; fire 8, cold 9, magic 10, poison 0xb, disease 0xc, each with 0x80 more)
    after the items and food, then cap by `CalculateMaxStatAA2` (@004ba483) with EQ_Character's
    index (STR, STA, AGI, DEX, WIS, INT, CHA 0..6; magic 7, cold 8, fire 9, poison 10, disease 11):
    the resists at most 500; a stat at most 255, or from level 61 `(level - 9) * 5` plus
    `CalculateMaxStatAA` (@004b7d0c: Planar Power 0x8e 5 a rank, and Innate Enlightenment 0x90 10 a
    rank for WIS and an INT caster's INT, each no more ranks than levels past 60), and at least 1.
    `Max_Mana` uses `Int()` and `Wis()`, so it has them too. AGI is times `encum_factor` before the
    cap.
  - **Max HP.** `Max_HP(0)` adds `AltAdvManager_CalculateMaxHPAA` (@004b7bfc) of the level's, STA's
    and items' HP: Natural Durability (0x1c) 2, 5, 10%, Physical Enhancement (0x78) 2% more only
    with it, Planar Durability (0x8f) 1.5% a rank for a warrior and 1.25% for a paladin or shadow
    knight (no more ranks than levels past 60), times 0.01 and truncated. Checked against the zone's
    max HP for Replaytest with Natural Durability 3 (2626 both).
  - **Movement.** `eqspa_movement_rate` (each second from `DoPassageOfTime`, and as a buff lands or
    fades): in run mode with no speed buff or snare, Innate Run Speed (0xd) makes the modifier
    0.08, 0.14 or 0.21. `ProcessControls` caps it at 1.092006, or 1.142006, 1.192006, 1.242006 with
    Fleet of Foot (0xd3). Ours works it out each frame.
  - **Hunger.** `ProcessHungerandThirst`'s wait (46 s, a monk's 92) is 110, 125 or 150% longer with
    Innate Metabolism (0xf).
  - **Skills.** `UseSkill`: Adv. Trap Negotiation (0x79) sets sense and disarm traps' last use back
    so their reuse is 90, 70 or 50%, Rapid Feign (100) feign death's; Hastened Stealth (0xd1) takes 1,
    2 or 3 s off hide's (`CalculateHideTimeReduce`); moving, Nimble Evasion (0xcd) hides anyway when
    `RandNbr() % 100 + 1` is under 20 a rank (`CheckHidingSkillBonus`). 2 Hand Bash (0x4f) lets a
    two-handed slashing, blunt or piercing weapon (types 1, 4, 35) in the primary bash, in
    `UseSkill` and `DoAttack` (its `DoMissileHit` test stores the same item either way). `setskill`
    lets a trade skill past 200 while no more than New Tanaan Crafting Mastery's (0x8d) rank of the
    others are.
  - **Falls.** `TakeFallDamage`: Acrobatics (0x7a) adds 10, 20 or 30% of safe fall's skill.
  - **Breath.** `MaxAirSupply`: Innate Lung Capacity (0x10) makes the 100% 110, 125 or 150.
  - **Archery.** `DoAttack(11)` with Endless Quiver (0x54) uses up no arrow.
  - **Casting time.** `GetAACastingTimeModifier` (@004c5fb2), the change in ms, by the spell's
    `+0x87` (beneficial), `+0x20` (duration formula) and effects (`SpellAffectIndex`): a buff of 4 s
    or more by Spell Casting Deftness (0x1b: 95, 85, 75%) then Quick Buff (0x30: 90, 75, 50%); a
    detrimental one of 4 s or more with no duration and SPA 0, with Spell Casting Fury (0x17) at 3,
    by Quick Damage (0x2c: 98, 95, 90%); SPA 88 by Quick Evacuation (0x2a); a magician's SPA 32 or 33
    or spells 1936 and 1771 by Quick Summoning (0xdf); a rank outside 1..3 keeps the last
    percentage. Then, AA or not, a paladin's, ranger's, shadow knight's or beastlord's detrimental
    spell of 3 s or more over level 50 is `t * ((100 - 3 * (level - 50)) * 0.01f)` on the x87 stack,
    truncated (4000 at 60 is 2799). It shows only in the spell display; our own cast's time is the
    zone's (`OP_BeginCast`).
  - **Buffs.** `CalculateSpellDuration` on us with Permanent Illusion (0x37): a beneficial illusion
    (SPA 0x3a) with a duration lasts 10000 ticks.
  - **The zone's:** Channeling Focus (0x18) and Elemental Pact (0x43) in `CastingRequirementsMet`
    and Spell Casting Mastery (0x14) in `SpellFizzled`, eqgame's offline-only rolls (see Spells).
  - **Bard songs.** `CalcAffectChange` on a bard with Jam Fest (0x5e): a spell bards get
    (`EQ_Character_BardCastBard`: our class 8 and the spell's bard level, EQ_Spell+0xa4, not 0
    nor 255) counts 1, 3 or 5 levels more (rank 1, 2, 3; a byte), its decay too
    (`Buffs::OurValue`, which also passes Permanent Illusion to a decaying formula's
    `CalculateSpellDuration`: its 10000 ticks only for a beneficial illusion, SPA 0x3a). A bard's instrument and singing mastery (`CalculateBardSongMod`
    @004c589a, `CalculateInstrumentMasteryMod` @004b7a1a on AA 90 and `CalculateSingingMasteryMod`
    @004b79ab on AA 118: TAKP's list has the two names the other way round) only run from
    `CastingRequirementsMet`, the offline build's: online the zone sends the song's modifier in
    `OP_Action`.
  - **Nothing on the client:** `CheckArcherySuccess` (@004bdb36: skill 0x14, Double Attack, or AA
    0xba / 0xbb for a class without it, plus `CalculateArcheryBonusFromAbilities`' 3 a rank of
    0xba..0xbd, out of 500) and `CheckThrowingSkill` (@004bdaaa: skill 0x16, Dual Wield, plus
    level and 32 with Ambidexterity 0x51, out of 375) are DoAttack 13 and 14's second swings,
    which send nothing; Viscid Roots (0xbe) in `HitBySpell` is `GetAbility` of the caster handed
    to `EQ_Character_SetLocalVar` (@004c3fa9), which returns its argument and does nothing.
  - **Pets.** `CPetInfoWnd::Update` with Animation Empathy (0xc3) on an animation (race 127,
    EQPlayer+0x120): rank 1 Guard and Follow, 2 Attack, 3 Back (`frontend/pet_window.*`).
  - **Recast.** `AdjustSpellRecastTimeByClassAbility` (@004b7952, from `msg_launchspell_info`):
    Fervent Blessing (200) and Touch of the Wicked (0xc9), 12 min a rank off Lay on Hands and Harm
    Touch (`frontend/spell_cast.*`). A bard's 0x7b doubles memorizing (`frontend/spell_book.*`).
  - **Never on the client:** Stalwart Endurance (0xde, `CalculateStalwartEnduranceChance`
    @004b78fd) is only `ApplyDamage`'s stun, which needs an attacker and a bash (type 10) or a
    level 55+ warrior's kick (0x1e); the client's three callers (`TakeFallDamage`,
    `ProcessEnvironment`, `ProcessAirSupply`) pass neither, so the zone's stun is all there is.
    `CalculateMitigationBoost` (Combat Stability 0x21, Physical Enhancement, Innate Defense 0x98) is
    in `old_ac`'s soft caps, which the AC label leaves out.
- **/alternateadv** (@004fed79), with Expansions 4: "on" (12947, 2 letters) sets the share to 1 and
  "off" (12946) to 0, then go as typed; "list" (13271) prints each of the class's abilities (13274
  name, 13275 description, 13276 the +0x1a step) in 0x111; "buy" (13272) sends "buy <id>" if
  `CanTrainAbility`, else 13277 in red; "act" (13273) sends what was typed and our target's id;
  anything else goes as typed.

## Items and stats

- **Moving items** (`core/inventory.*`, `CInvSlot`, `SwapCombine`, `AutoInventory`): described under
  Running the GUI. Each move is `OP_MoveItem`.
- **Slots** (`CInvSlotMgr_MoveItem`, `CInvSlot::HandleLButtonUp`): 0 the cursor, 1..21 worn,
  22..29 general, 250 + (general - 22) * 10 + n in their bags and 330 + n in a bag on the cursor;
  the bank's 2000..2007 and 2030 + bank * 10 + n; the trade window's 3000..3007 (3008..3015 the
  other side's) and 3030 + trade * 10 + n; a world container's 4000 + n; a corpse's 5000..5029; a
  merchant's 6000..6079 (the inspect window's 8000..8030 take no clicks). EQMacEmu's slots are the
  same (`ServerToMacSlot` passes them through). Nothing comes back out of the trade window, a
  corpse's or a world container's stack takes no quantity window, and an item goes into a trade
  slot only while trading, an empty one, and no-drop only to an NPC.
- **Labels:** `NoWrap` defaults to false (SIDL.xml), so a label's text breaks at its spaces into
  lines as wide as the label, each line aligned on its own (`AlignCenter`, `AlignRight`): the
  merchant's "Item Being Considered" is "Item Being" over a centered "Considered".
- **Item buttons:** the bag window's `Container_Icon` and the merchant's `MW_SelectedItem` show
  their item as the button's decal (`A_DragItem`'s cell: `SetContainer`, `SelectBuySellSlot`) over
  its Normal, `A_RecessedBox`. The item display's `IconButton` is different: `SetItem` makes
  `A_DragItem` its Normal.
- **Bag windows** (`frontend/containers.*`, `CContainerMgr`, `CContainerWnd`): the right button on
  a bag (`CInvSlot::HandleRButtonUp`, no Shift, Ctrl or Alt) opens its window or closes it; at
  most 17 are up. `SetContainer` keeps it in the layout as `BagInv1..8`, `BagBank1..8`,
  `BagTrade1..16` or `BagWorld1`, first placed at the screen's spot moved 5 right and 2 down per
  general slot after the first (a bank slot 5 left and 2 down, a trade slot 5 left and 2 up). The
  bag's name goes on `Container_Label`; the title stays the screen's "Container". It
  shows `bag_slots` of its ten slots, then `Container_Combine` (bag types over 8 but not 51) and
  Done, each 4 under what's above and centered, and sizes the window 14 wider and 36 taller than
  they take. Opening and closing play wave 0x91, or 0x86 and 0x85 for bag types 6, 7, 10, 15,
  18..20 and 22. Picking up or swapping out a bag closes its window, and Escape closes them all
  after the skills window. Alt over one shows every slot's tooltip at its right less 5, its top +
  2 (+22 in the second column) (`PostDraw`). `HandleCombine` refuses the class and racial
  containers (types 24..27 a class's tome, eqstr 12010; 31..45 a race's forge or kit,
  12011..12023), a cursor with anything on it (12024) and an empty bag (12025), then sends
  `OP_TradeSkillCombine` (0x4105, 32 bytes: type, slot, the ten item ids, the bag's id @30) and
  locks the slots (`DAT_007d0254`) until the zone's empty answer.
- **Coins** (`Inventory::MoveMoney`, `CEverQuest_MoveMoney` @00530fd3): coins live in four places,
  0 the cursor, 1 the purse, 2 the bank, 3 the trade window, each platinum (0) to copper (3). A
  money button (`CInventoryWnd`/`CBankWnd::ClickedMoneyButton`) with nothing on the cursor opens the
  quantity window for that pile (`CQuantityWnd::Activate`: none does nothing; Shift all, Ctrl one)
  and its notification 0x1d moves that many onto the cursor (wave 0x8a); with coins on the cursor
  it takes them all onto its own pile. The inventory's character view takes them as their own
  button would. Another coin only while the bank's up: to a bigger coin `amount - amount % 10^n`
  goes and `amount / 10^n` comes, to a smaller one `amount * 10^n`. `OP_MoveCoin` (0x412d, 20
  bytes: from, to, from coin, to coin, amount) numbers the coins the other way, 0 copper .. 3
  platinum, and carries the amount asked even when none moved. On the cursor (`CCursorAttachment`
  type 3) they show as `A_DragItem` cell 143 + `CursorMoneyType` (1 platinum .. 4 copper, the
  biggest coin there), the count centered in font 1 over a dark box across the bottom, 4 up. The
  profile has the bank's coins at 2940 and the cursor's at 2956.
- **Bank** (`frontend/bank_window.*`, `CBankWnd`): `CEverQuest::RightClickedOnPlayer` (the right
  button let go within 500 ms of going down on the world, `CEverQuest::RMouseUp`) opens it on a
  banker (class 16) within 20 (`CDisplay::PlayerDistance`, 3D) when `CEverQuest_IsOkToTransact`
  (@0054825c: no camp, combine, world container, spellbook, trainer, bazaar, trade, bank, merchant or
  loot window, our DeathTimer not running and our deity not 20000; but on a boat, `AttachedEntity`,
  none of that: a race 141 rowboat is always fine, and a ship, a launch or the ghost ship never,
  so nothing's bought, traded or right clicked aboard). Anything else it doesn't handle is
  `_consider` with nothing typed, which considers our target, not who was clicked. `Activate` says
  eqstr 1465 ("%1 tells you, 'Welcome to my bank!'"), puts the banker's name on `BW_BankerName` and
  opens the inventory too if it was closed. `OnProcessFrame` leaves the bank when the banker is over
  20 away, checked every 500 ms. `Deactivate` (Done, Escape right after the item display and
  quantity windows, walking away) says 12143 ("Come back soon!"), closes the inventory if the bank
  opened it and closes every bag window.
- **Merchants** (`frontend/merchant_window.*`, `CMerchantWnd`): the right button on a merchant
  (class 32) within 20 sends `OP_ShopRequest` (0x400b, 12 bytes: merchant, us) and waits
  (`DAT_007d0258`, part of `IsOkToTransact`). The answer (`msg_req_merchantitems`: command @4, 1
  open; the rate @8, a float, kept as `MerchantGreed`) opens the window and the inventory with it.
  The items come deflated in `OP_ShopInventoryPacket` (0x400c: a count, a byte, then {u16 item
  class, `Item_Struct`} records), each in its `equipSlot` 0..79 (slots 6000..6079); `OP_ShopDelItem` (0x4038) takes one out. Their
  `Price` is the item's times its SellRate, and `SellRate` comes as 1. While the window's up, a
  left click on any slot only selects it (`CInvSlotMgr_SelectSlot`: a yellow 0xffff00 outline,
  `CInvSlotWnd`'s 0x114) and says its price in chat color 0x113 (`User_20`, yellow by default; what else it says is 0x111): `ValueBuy` is `round(count *
  price * rate)` (times SellRate when it's over 1), `ValueSell` is `round(price / rate) *
  count`, to the nearest 100 from 10,000,000; their text (`ValueSBuy`, `ValueSSell`) is eqstr
  2409..2412 per coin (" 1 gold 5 silver"), or 2413 / 2408 for nothing. A stack's message says
  "per" (4020 buying, 12026 selling), anything else "for the" (4019, 12027), and item type 39 its
  monthly rent (4021, a twelfth of the price). Buy is disabled when the purse can't pay for one;
  Sell for NO RENT, NO DROP (`CanDrop`) or worthless items. Buying asks the quantity window for a
  stack (20 at most), checks lore items (1573), room in the general slots (1571) and the purse
  (12060, 12061), then sends `OP_ShopPlayerBuy` (0x4035, 16 bytes: merchant, us, its slot @4,
  the count @8) and locks the slots (`DAT_007d0254`); the answer (slot @4, count @8, price @12;
  slot -1 refused) takes the price out of the purse (`HandleMoney`, breaking coins) and says
  "You give%1 to %2." (1437). Selling checks one at a time (12063), NO DROP (12921, 12062) and
  an empty bag (12064), sends `OP_ShopPlayerSell` (0x4027, the same layout), and the answer
  adds `ValueSell` to the purse (the fewest coins) and says 1361 in color 0x114; the client
  takes the item away itself, as the zone deletes it without a packet. Done, the close box,
  Escape and walking more than 20 away across the ground (every 500 ms) send `OP_ShopEnd`
  (0x4037: merchant, us) and clear our target. The slots scroll in `MW_MerchantSlotsWnd`, a
  `Style_VScroll` screen; our step is 10 pixels.
- **The Bazaar** (zone 151). See `frontend/bazaar_window.h` and `frontend/bazaar_search.h` for each
  message and button.
  - **Traders.** ActorInfo's `IsTrader` (`ZoneSpawn::trader`) comes from `OP_BecomeTrader` (0x4218,
    {u16 spawn, u16, u32 code}) and SpawnAppearance 31 (EQMacEmu's `NPCName`). In the Bazaar a
    trader's name starts "Trader " (5503) in place of an AA title; anywhere it's 0x40ffff (unless
    PvP). /who's `trader` keeps only traders, and each line starts " TRADER" (12315). A trader
    skips `ProcessHungerandThirst` (no eating, no hunger messages). SpawnAppearance 0x10 in the
    Bazaar asks for its welcome (`OP_BazaarSearch` 9), whose answer prints "Welcome to The
    Bazaar!" and the counts in color 10.
  - **The bazaar window** (`CBazaarWnd`; the decompile names its constructor
    `CBazaarSearchWnd::InitializeBazaarWindow` @004068b8, and several methods `CBazaarSearchWnd`'s):
    /trader (@004ff4d4) or Toggle bazaar window, only in the Bazaar. Its 80 slots (`BZR_BazaarSlot0..79`,
    7000..7079) show every item in the Trader's Satchels (item 17899) in the general slots, NO
    DROP ones only under the FV rules. Prices are kept by item name under `[ItemToSell]` in
    `BZR_<name>_<server>.ini` (the login host's first 8 characters; "*NULL*" missing, written 0;
    eqgame's in its own folder, ours next to the exe with Gnomebrew.ini and the UI layouts),
    set from the four money buttons through the quantity window (up to 1000000 platinum, 100 of the
    rest; at most 1000000000 copper). Start sends `OP_Trader` 1 (Trader_Struct, 644 bytes: u16 1,
    u16, u32 items[80], u32 costs[80]) for every priced item, only under the trader stalls
    (`EQ_Character::IsSpecialBazaarSpot` @004bd927: six boxes of Y (EQPlayer+0x48) and X (+0x4c));
    End and closing the window send `OP_Trader` 2, List 11, and a price change 3
    ({u16 3, u16, i32 item, u32 price}; 0 takes it off sale). The zone's `OP_Trader` (`HandleTraderMsg`
    @00406f95): 1 on (then 11 asked; u32 @4 0: not in a merchant area), 2 off, 3 a price's
    answer (0..3), 10 a customer's purchase (TraderBuy_Struct: name @16, price @8, count @12; the
    list rebuilt keeping prices), 11 the list (each id found in the satchels), 13 a customer
    browsing (spawn @4). Each line goes into `BZW_BazaarText` as `<c "#RRGGBB">` in a chat color and
    into `bzrlog_<host's 9th..11th>_<name>.txt` as "[ctime] line" (`bazaarlog` @00524219). An item
    on sale tints its slot's picture 0x00df00 (0x40ff40 under the mouse; `CInvSlotWnd` draws its
    picture in 0x128's color, 0x124's under the mouse: 0xc0c0c0 and white for every slot from
    `InitializeInventorySlotWindow`), else chat colors 12 and 10. The bazaar
    window being up fails `IsOkToTransact`.
  - **A trader's shop.** The right button on a trader within 20 (not a banker or guildmaster
    class) sends `OP_TraderShop` (0x4216, 16 bytes: the trader), waiting as for a merchant; the
    answer (approval @12; `CMerchantWnd_Activate2`) opens the merchant window at a rate of 1, and
    the items come as a merchant's. Our own slots aren't selected (nothing's sold to a trader).
    Buying sends `OP_TraderBuy` (0x4224, 80 bytes: u16, trader, u32 item, u32 `ValueBuy`'s price,
    u16 count, u16 slot) and the answer (the same; slot 0xffff refused) finishes as a merchant's
    (`FinishBuyingItem`). Done sends `OP_Trader` 4 (u32 4, u32 trader, u32 us) in place of
    `OP_ShopEnd`. EQMacEmu builds `OP_MoneyUpdate` (0x4008) for the trader but never sends it;
    their coins come as `OP_TradeMoneyUpdate`.
  - **The search window** (`CBazaarSearchWnd` @00404e21): /bazaar (@004ff4b0) or the toggle, only in
    the Bazaar. Its combos come from eqgame's tables (@005e3844 on: each a string id, -1, and the
    value sent), and All Traders plus the traders here by name. Find, or Enter in the name box,
    sends `OP_BazaarSearch` 7 (BazaarSearch_Struct, 88 bytes: trader id or 0, class, race, stat,
    slot, type, -1 for any, name @14, min @80, max @84). Each result (7: count @2, item @4,
    seller @6, cost @8, name @12 with the count appended by the zone) goes onto the list; 12 ends
    them (sorted by the last heading clicked). eqgame takes the int at 16 as the stat for a fourth
    column, which with EQMacEmu's struct is four letters of the name, but the default skin's list
    has three columns. Request Item, or the right button on a result's name, sends
    `OP_ItemLinkResponse` (0x4264, {u16 the item, its name up to the last '('}); the right button
    on its seller turns us to them (`EQPlayer::FacePlayer`). The default skin's Find (y 345) sits
    under the window's 347 high client area until it's made taller. Escape closes the search
    window, then the bazaar window, after the inventory.
  Checked live with Claudebot (`eqclient --buy-from`, `--trader`; `frontend_preview ... bazaar`).
- **Guildmasters** (`frontend/train_window.*`, `CTrainWnd`, TrainWindow): the right button on a
  guildmaster (class 17..31) within 20 trains with our own class's (our class + 16), when none is
  training us already: `EQ_Character::MakeMeVisible`, auto attack off (1466), and `OP_GMTraining`
  (0x409c, 244 bytes `GMTrainee_Struct`: guildmaster, us, the rest 0), waiting (`DAT_007d0258`).
  Another class's says eqstr 1467 ("You are not a member of the %1 class guild.  Begone.", the
  class by `CEverQuest_GetClassDesc(class - 16)`) in color 10. Neither returns, so `_consider`
  follows as for anyone. The zone answers with the same struct (`msg_req_guildmaster` @004de70a):
  the most it teaches each skill (u16 @4), its rate (float @204), success (@208) and a byte per
  language (@209). Without success (the server's faction check, which has the guildmaster say why)
  it just stops waiting; with it, `SetGMData` (@0043ad3d) lists each skill with a cap of 1..252
  that our class can have (ours isn't 255) except 72, offense (33) and defense (15), then each
  language it teaches that `EQ_PC_checkLang` (@004ef555: `DAT_0060b0ac`'s level per race and
  language, the Iksar's at index 13, the Vah Shir's at 14, with class exceptions) lets us learn,
  capped at 100. `Activate` puts music track 7 on and shows it. Each row (`UpdateSkill`) is the
  name, the rank (`CSkillsWnd`'s; "LEVEL: %1" with our class's level for 254, "LEVEL: 0" for
  255), the value (blank for 254 and up), and `CostToTrain` (@004ef6c7): `(value - 10)^3 * greed *
  0.01` copper truncated, the value 0 for a skill `HasSkill` says we lack, written a digit each
  into the copper, silver and gold columns from the right and the rest as platinum, or "--" in all
  four for nothing. The list (rows 24 high, headings 0xff8aa3ff) has coin pictures as headings
  (a column's `<Header>` names a FrameTemplate, `Header_PlatCoin`, whose `Middle` is the picture;
  `CListWnd::DrawHeader` centers it 2 in from the column's edges, 2 down).
  `UpdateRight` shows the practices (profile +156, `PracticePoints`) and the coins we carry, and
  enables Train with a row picked, a practice, the money, and our level at the skill's. Clicking a
  row has the guildmaster say 12056 (12055 for a language) in color 15; clicking the name heading
  sorts by name and the rank or value heading by value, each the other way from last time
  (`SortNames` by strcmp and `SortSkillsByValue`, selection sorts; the first click is A to Z or
  highest first). `Train` (@0043ae1d) asks `EQ_PC::BitchCanTrain` (@004efc95, cdecl: pc, the
  guildmaster's cap, bank, skill): eqstr 117 in red for the trade skills (`EQ_PC_AtSkillLimit?`'s
  57, 59..61, 63..65, 68, 69) past 20; 12925 without practices; 12928 for 255; 12929 under our
  class's level; 12930 at `setskill`'s level limit or `GetSkillLimit2`'s cap; 12931 at the
  guildmaster's cap; for a language 12924, 12926 at 100 and 12927. Then 12065 if we can't pay;
  else `HandleMoney`, `OP_GMTrainSkill` (0x4140, 12 bytes: guildmaster, a u16 eqgame leaves unset,
  u32 bank 0 or 1 for a language, u32 skill), a practice spent and the point added ourselves: a new
  skill starts at our class's level for it (12066), a language says 12066 for its first point and
  12067 after, a skill 12068, all as "tells you" in 0x111. Done, the close box, Escape (after the
  spellbook, before the social editor), walking over 20 away (every 500 ms), its despawning and
  its death close it (`Deactivate`, `CEverQuest_LeaveGuildMaster`): music off, `OP_GMEndTraining`
  (0x409d: guildmaster, us) and our target cleared.
- **`OP_LevelUpdate`** (0x4198, {u32 level, u32 old level, u32 exp};
  `CEverQuest_HandleWorldMessage_LevelUpdate` @004e06ef) counts only for a level above ours: 5
  practices when it's also above the packet's old level, the level, the highest level reached
  (PCData+0x1360, the profile's `level2` @4964), the experience, `CSkillsSelectWnd::Refresh`
  (`SetTypesToDisplay` again with its page, shown or not), our spawn's level with
  `InitSneakMod`, and wave 0x8b. A level no higher than ours is dropped whole, its experience
  too, so eqgame keeps showing the old level after a lost one (EQMacEmu's `Client::SetLevel`
  sends the same packet both ways) until the next profile. `ZoneSession` does the same and raises
  `LevelGained` for the wave and `Abilities::RefreshSelect`. The highest level reached counts in
  `EQ_Character::HasSkill` (@004b9f08) and `Skill` (@004b8efd): a level under it is taken as up to
  two more, to it (ours in `Skills::HasSkill` and `GameValues::Skill`).
- **Skill limits** (`frontend/skills.*`): `__SkillDict` +0x98 holds a second cap per class, used
  with any of the profile's expansion bits (+3392 in the packet, `+0xd3c`, `& 0x1f`):
  `GetSkillLimit2` picks it. `setskill` (@004d0808) is whether a skill is at the most our level
  allows: the trade skills (+0xb clear: 57, 60, 61, 63..65, 68, 69; tinkering never) stop at 250, or
  200 with more of the others over 200 than Trade Skill Mastery (`GetAbility(0x8d)`) allows; the
  rest by a formula per skill and class ((level + 1) * 5 mostly; offense, defense, dodge, hand to
  hand, the weapon skills, the specializations held to 50 by another over 50, swimming's +20 for an
  Iksar, 58 and 59 from their class level), then the class cap, or with an expansion
  `EQ_PC_GetKunarkThreshold`: past level 50 the classic cap rises `ceil((expansion - classic) /
  10)` (2 at least) a level, up to the expansion cap. Both tables were taken by compiling
  `InitializeSkillData`'s decompile and checked against the first cap table.
  `EQ_Character::Skill` (@004b8efd, `GameValues::Skill`) is a skill as everything that uses it
  reads it (to-hit, offense, defense, AC, `AntiTwinkAdj`, meditation, sense heading, hide): for a
  player who isn't a GM (the spawn's `IsGameMaster`), the profile's value (254 and 255 too) held
  to `GetSkillLimit` (@004efa1a, `Skills::LevelLimit`) at our level, or up to two past it to the
  highest reached, then raised to the race's own level; then the first buff with SPA 122, if its
  base is this skill, takes its formula byte (1..100) in percent off; under 252, the most a worn
  item's skill mod (slots 1..21, common items) adds in percent, and for pick lock (35) the
  lockpicks' (type 12) on the cursor, to 252. `GetSkillLimit` is not `setskill`'s formula: the
  trade skills are `GetSkillLimit2`'s cap; the weapons (0..3) and piercing (36) `level * 4 + 4`
  for classes 2, 6, 10, `(level + 1) * 3` for 11..14, else `(level + 1) * 5`; defense `(level + 1) *
  5` for a warrior, for 11..14 `level * 5` under 6, `level * 4 + 5` under 11, `(level + 5) * 3`,
  else `level * 5`; 22 `level * 7 + 5` for a monk, `level * 6 + 5` for a rogue; hand to hand `(level
  + 1) * 3` but for monks and beastlords; offense `(level + 1) * 5` for a warrior, for a monk or a
  beastlord `level * 5` under 15, `(level + 1) * 5` under 30, `(level + 2) * 5`, `level * 4` for
  11..14, else `level * 5`; 57..59 0 under the class's level, else `(level + 1) * 5 - its level *
  4`; the rest `(level + 1) * 5`; always then `EQ_PC_GetKunarkThreshold`. Checked against the
  disassembly.
- **`OP_DeleteCharge` from the zone** (0x4147; the function at @004dd106, which Ghidra starts five
  bytes late as `decreaseSkillPoints`): `MoveItem_Struct` {i32 slot, i32 -1, i32 -count}. The
  second must be -1 and the third -1 or less; the count's low byte comes off the item's charges
  (+0x116), and the item goes when it has no more than that. A slot under 30 is the inventory's
  own; from 30 it's slot `(n - 30) % 10` of the container in `(n - 30) / 10`, which is the bag
  slots' own numbering (250 is general slot 22's first). Nothing there, or other arguments, says
  1390 "MOVE ITEM FAILED IN CLIENT APPLICATION." in color 15. EQMacEmu sends it with -1 whenever
  it takes one of ours and the item stays (`Client::DeleteItemInInventory` with an update:
  reagents, a hand-in a script takes, a bandage on the cursor); the last one goes as `OP_MoveItem`
  to -1.
- **`OP_Reward`** (0x4080, `QuestReward_Struct` {u16 giver, u16 us, i32 exp, i32 faction, i32
  faction mod, i32 copper @16, silver @20, gold @24, platinum @28, i16 items[10]}): for each coin
  over 0, in that order, 1438 "You receive %1 copper %2." (1440 silver, 1441 gold, 1442 platinum)
  in 0x111 with %2 "from <the giver's trimmed name>" (1439), or nothing when the spawn isn't
  there (leaving "copper ."), and the coins added to the purse; then wave 0x8d. The exp goes to
  `EQ_PC_DetermineQuestExpGained` (@004d0565), an empty function. EQMacEmu adds the coins on its
  side and sends nothing else for them (`Client::QuestReward`).
- **A charmed player** (`mob_ai.cpp`'s three packets). `OP_FreezeClientControl` (0x406a, a name:
  ours only, by `strcmp`) sets our stance to 102 with nothing sent, StunnedState 2 and our two
  speeds 0. `OP_UnfreezeClientControl` (0x406b, which jumps into 0x40c1's block) sets StunnedState
  0 when our HP is over 0, stance 100 and `DAT_007cf1e4` 0. `OP_ReturnClientControl` (0x40b0, no
  body) is `ChangeStance(100)`, 1394 "You have control of yourself again." in color 4, and the
  two waits (`DAT_007d0254`, `DAT_007d0258`) let go. 0x40be is the freeze again with
  `DAT_007cf1e4` 1; EQMacEmu doesn't send it. `DoMainLoop` sends our `OP_ClientUpdate` without
  control of ourselves (StunnedState over 2, knocked out or dead, or stance 102) only when frozen
  and `DAT_007cf1e4` is 0: on `DoPassageOfTime`'s second flag, at most every 300 ms, the
  identical-update limit skipped; otherwise not at all. StunnedState 2 is otherwise read only as
  under 3 (`ApplyDamage` and `DoPassageOfTime` knock us out at 0 HP) and over 0 (0x406e, a GM's
  goto, refused). Ours: `ZoneSession`'s `ClientControl` event (3 for 0x40be) and `UpdateMode`,
  `FrontEnd`'s `m_frozen` and `m_frozen_silent`, `ReleaseZoneWaits` (each window's count of the
  two waits); stance 102 already takes the movement keys, auto attack, /quit and the teleports
  away.
- **`OP_MerchantItemPacket`** (0x4031) isn't a merchant's: the zone's `ItemPacketTrade` (what
  `PutItemInInventory` sends: something bought, traded for or handed back by an NPC) goes out
  under it, and eqgame's `HandleWorldMessage` gives it to `msg_snd_ieq` as it does
  `OP_ItemPacket`: the item into our slot `equipSlot`.
- **Notes and books**: the right button on one in a slot under 1000 (`EQ_Note::SendTextRequestMsg`
  @004ce45d) closes its window (the note's or the book's) and, unless it was this item's
  (CheckNote, CheckBook: a second click only closes it), sends `OP_ReadBook` 0x40ce {u8 the
  item's BookType (byte 228), its Filename (byte 231)\0}. The zone answers with the same opcode
  {u8 type, the text (no terminator)}: 0 a note, `CNoteWnd::SetNote` (the window titled with the
  item's name, the STMLbox `Note` given `<c "#000000">` + text + `</c>`) and Activate; 1 a book,
  `CBookWnd::SetBook` and Activate (`frontend/book_window.*`). Escape closes a book's window, then a
  note's (`CDisplay_NewUIProcessEscape`, after the trade window), without forgetting the item, so
  the next right click on it only forgets it.
- **Book window** (`CBookWnd`, BookWindow): `ParseAndFormatBookContent` (@0040887f) lays the text
  out in pages of 12 lines, at most 100. A '`' ends a line (the zone's book texts break their lines
  with it); otherwise a character at a time is added until `CTextureFont::DrawFormattedText` with
  Page0's font in Page0's client width counts two lines, and the line ends at its last space, or
  after that character if it had none. The '`' or space it ends at is skipped. DrawFormattedText's
  wrapping (eqgfx's `t3dDeferCachedTextW` -> `renderTextWithWordWrap` @10076fa0) adds the glyphs'
  advances: a character starts a line when it ends past the right edge, a space when it reaches
  it. Ours measures the line so far (`TextRenderer::Measure`, the same sum) with that rule for the
  character just added (`BookWindow::Fits`).
  `DisplayText` puts the left page (+0x2e8) and the next in the multiline edit boxes Page0 and
  Page1, their numbers from 1 in Page0Number and Page1Number. `ShowButtons`: RightButton enabled
  while the page two on has text, LeftButton off the first page. `WndNotification` (@004086b2):
  Done deactivates, the arrows turn two pages; `HandleKeyboardMsg` (@00408b03) does the same for
  Shift with Left or Right (no Ctrl or Alt) while the window itself has the keys, which `Activate`
  gives it (`CXWnd::SetFocus`); the key's command runs after it either way. Nothing resets the page
  for another book: it opens where the last was left.
- **Archery and throwing** (`frontend/ranged_attack.cpp`). DoPassageOfTime readies the Range button
  (`__RangeAttackReady`) when the primary's delay (Delay * 100, hand to hand's reuse without one;
  a weapon is item type under 6, 13 or 22) has passed since ActorInfo's AttackTimer, or the range
  item's after a shot (LastAttack 11); auto attack's swings take it (see Our own swings).
  `ModifyAttackSpeed(delay, bow)` (@0050a039) hastens by SPA 11 (delay / (haste * 0.01)) and for a
  bow the first quiver (bag type 2) in the general slots with a weight reduction takes
  `(int)(WR * 0.0025 * delay) + 1` off, unless that leaves 1000 or less. The button
  (CombatPageWndNotification) clears it and calls `DoAttack(11, 0, target)`: the held models become
  nothing and the range item (UpdateItemSlot 7, 8), the range item's own hastened delay must have
  passed (else nothing, the timer kept), standing (12368, 12369), not within 30 of the target
  (12698, yellow) nor 40 above or below (12699; not zone 71), `CanIHitTarget` with the reach added
  (a bow's Range plus an arrow's, or the ammo's, or the thrown item's), then `HandleAmmo`
  (@0050b0fe): not a bow (5), type 6 or throwing (19), the item itself if it has a range; with no
  ammo a stack of throwing weapons moves all but one to the ammo slot (`OP_MoveItem` 11 to 21);
  arrows (27) for a bow, 28 for type 6, the same or other throwing for throwing; else 12875. The
  ammo (or the item) goes to `DoMissileHit` (@004f3228): `EQPlayer::AimAtTarget` (@00507f3f:
  the bearing to where they'll be two steps on within 64 of our heading counts one; the pitch,
  `t3dAngleArcTangentFloat(flat distance, |the centers' heights apart|)` off 128 (a center
  `Position.z` + half `ModelHeightOffset`), negative when they're lower, within 64 of our `Pitch`
  counts another; with both, our heading and pitch are set to them, else neither),
  `OP_CombatAbility` {target, 11, skill (SkillUsed of the item type; 231 for type 9)}. Then
  `OP_DeleteCharge` {slot, -1, -1} for the ammo (a lone one from the same item in the general slots
  or bags instead, the last found, as bag slot (slot * 5 + 15) * 2 + n) or a droppable thrown item
  with charges, or `OP_MoveItem` {11, -1, 0} for the item gone.
- **/who** (`CEverQuest::Who` @0052f614, `FrontEnd::Who`): up to six words (GrabFirstWord: a quoted
  one keeps its spaces), each taken as the first of: `corpse` (our corpses), `all`, `GM`, `NONGM`,
  `friend(s)`, `LFG`, `Trader`, `guild` (ours; 12336 without one) or `guild<n>`, a class the word
  starts (CEverQuest::GetClassDesc 1..32, the first only), a race it starts (EQ_Character::Race
  0..330: the playable races and the Froglok, "Unknown" for the rest, so `/who u` asks for race 0),
  the first and second number (a level, or a range either way round), else a name (and the guild
  it starts, FindGuildIndexName). Without `all` the zone's players are listed from the spawn list
  (`pinstSpawnList` from its head, newest first by `ZoneSpawn::created`, and us, made from
  `OP_ZoneEntry` before the zone's spawns, last):
  `"%s%s%s%s[%d %s] %s (%s)%s%s"` (trader, AFK, linkdead, GM, level, class title, name, race,
  " <guild>", LFG) or `"[ANONYMOUS]"` for the anonymous, in color 0x119 between 12309/12310 and a
  count line (12316..12318). `all` sends `OP_WhoAllRequest` (0x40f4, Who_All_Struct: whom[64],
  race, class, level low and high, GM, guild; -1 unset). The answer `OP_WhoAllResponse` (0x200b)
  is a heading (an eqstr id at 4 and a dash line at 6), the closing line's id at 0x24 with numbers at
  0x28..0x34, a count at 0x38 and from 0x3a each player: u16 format, u16 pid string, name\0, u16
  rank (an eqstr id: `%T1`), guild\0, u32 GM level, u16 flag (LFG), u16 zone string, u32 zone, u16
  class, level, race, account\0, u16 (211). `msg_who_response` formats 5022 (GM view), 5023, 5024
  (anonymous) and 5025 (`"%T1[%2 %3] %4 (%5) %6 %7 %8 %9"`) in color 10, the zone's short name
  (EQWorldData::GetZoneNameFromIndex; the long name only in the Japanese client), and the closing
  line (5028..5036).
- **`allowslashcommand`** (@004f3cbb, `FrontEnd::AllowSlashCommand`): asked first by /assist, /attack,
  /book, /camp, /cast, /disband, /doability, /invite, /shield, /sit, /stand and /target, and by
  `ExecuteCmd`'s spellbook and sit keys (not by the Actions window's buttons, the Camp key or the
  Disband key, which call `CEverQuest::Camp` and the like themselves). It refuses, saying why
  (0x111), under /safelock (12095), frozen (stance 0x66, 12368), casting anything but a bard's song
  (12938), and with the merchant, loot, trade or bank window up (`IsNoSlashWndActive` @00545bbd,
  12084). /assist and /shield also do nothing with a merchant, guildmaster or banker active. `/sit
  off` only stands us up. Checked live at a merchant.
- **Distances** (`CDisplay::PlayerDistance` @004b1f80, `CDisplay_TrueDistance` @004b1ed3): the last
  argument divides the height difference, and 0 leaves it out: across the ground (/follow, socials,
  the merchant window's check), 1 the whole 3D distance, 1.2 a corpse's.
- **/follow** (@004fc259): a group member targeted (13225, 13226), not rooted (13227), in control of
  ourselves and not linkdead (13228), standing (13229); then 13230 and the two red warnings.
  `FollowPlayerAI` (@00507b08) runs from ProcessControls each frame we stand or crouch: they're dead
  (stance 120: 12692) or over 200 away across the ground (12693) ends it, as being rooted does
  (`eqspa_movement_rate`); seen (CastRay, from them, 1 higher for races 8, 11 and 12), within 20 we
  face them
  straight, further we turn toward them the short way at most 4 a frame (9 past a quarter turn);
  within both ModelHeightOffsets + 15 we stop (autorun off), within + 30 and they're slower or we're
  still we walk (`DAT_0079856d` 0), else run, autorun on. `get_bearing` is atan2 of the x and y
  differences in degrees times 511.5/360. Move back, turning and strafing call
  `TurnOffAutoFollow` (12694, autorun off, run on); their spawn going stops it silently. Riding,
  `ProcessControls` copies our `Following` to the horse and runs it on the horse: its place, its
  ModelHeightOffset and its speed, which is put to 0 at the stop rather than slowed by `SetAccel`.
  Following a rider, /follow sets the rider's `Mount` too, but that copy undoes it: it's the rider on
  the saddle who's followed, and `process_physics` keeps a rider's own `MovementSpeed` at 0, so
  from + 30 in we walk. Steering anything else (a boat, the Eye of Zomm), nobody follows. Checked
  live, riding and on foot.
- **The right button on an item** (`CInvSlot::HandleRButtonUp` @00422804): with no Shift, Ctrl or
  Alt, nothing waited on and nothing cast (a bard's song aside): a bag opens or closes, a book or
  note in a slot under 1000 is read, a common item in slots 0..30 goes to
  `CInvSlot_DoDrinkEatPoison` (@004223ca) by its ItemType: 14 food and 15 drink (over 5999 hunger or
  thirst: 12074, 12077; else 12075/12078 with its name, the level up by its CastTime * 100 / 2 to
  6000, a drink's sound 0x95, 12076/12079, and `OP_Consume` 0x4156 {slot, 999, -1, 1 or 2}); 38
  alcohol (Drunkness over 199: 12080; else 12081, Drunkness up by 40, or a roll r under the Alcohol
  Tolerance skill and under 96 makes it r * 40 / skill, to 200, `OP_DeleteCharge` 0x4147 {slot, -1,
  -1}, 12079); 42 a poison (`CEverQues_ApplyPoison` @00545c08, below); anything else its click effect: IsStackable 2 or more and EffectType2
  (byte 279) not 0 or 2, a bard singing gets 12082 for kinds 1, 2 and 4, then `CastSpell(10, 0,
  item, slot)` and a potion's sound. eqgame takes one off the stack (Charges, byte 278) itself: the
  zone doesn't say. CastSpell's item branch: an item that isn't common or is type 20 does nothing;
  EffectType1 4 must be worn (slots 1..21, 179), 5 must pass can_use_item (181), either needs
  EffectLevel1 (136); IsStackable under 2 does nothing; Effect2 the spell; Charges 0 is 182; no mana
  check; a potion (type 21) targets us for a targeted spell; no CastingTimeout of ours; OP_CastSpell
  {10, spell, the item's slot, target}.
- **Applying a poison** (`CEverQues_ApplyPoison` @00545c08, `FrontEnd::ApplyPoison`): its
  argument is the poison's item number (+0xd4), not its slot. Without Apply Poison (skill 6) eqstr
  12383; standing sits us down (`ChangeStance` 110); any stance but sitting 12381; sitting, with
  none going (`DAT_00798604`), no camp and nothing waited on (`DAT_007d0254`, `DAT_007d0258`),
  12382 and the wait begins (`DAT_00798604` the time, `DAT_00798608` the item). Those lines are
  `print_chat_dsp_chat_2`'s. `DoPassageOfTime` lets it go after 10 s, 7.5, 5 or 2.5 s with Poison
  Mastery's ranks (AA 103, `GetAbility(0x67)`): the slot holding that item number is searched in
  0..29 and the bags in them (`slot * 10 + 30 + n`, which gives 30..39 for the cursor's bag where
  EQMacEmu has 330..339), and `OP_ApplyPoison` 0x41ba {i32 slot, i32} goes with both waits set to 1;
  not found, 12497 in color 270. Any change of our stance while waiting says 12497 and ends it
  (`ChangeStance`), as does entering a zone. The zone's answer (@004e1778) clears both waits, sets
  `EQ_Main`+0xe64 to 1 (the old UI's redraw flag) and says 12905 (success at +4 not 0) or 12906, color 270;
  EQMacEmu takes the poison with its own `OP_DeleteCharge`. Not checked live: the test characters
  have no poison.
- **Groups** (`frontend/group.*`). The zone's packets: `OP_GroupInvite` (0x203e, both ways;
  `GroupInvite_Struct` {invitee[64], inviter[64], a group's name[64] (empty), u8 PvP}, 193 bytes; a
  leader's goes out as `OP_GroupInvite2` 0x4040, which the zone hands on as 0x203e),
  `OP_GroupFollow` (0x203d, {inviter[64], invitee[64]}: our yes, and the zone's to the inviter; empty
  on entering a zone ungrouped), `OP_GroupCancelInvite` (0x4041, the same and a why byte: 1
  considering another, 2 in a group, 3 declined, 4 and 5 the raid's), `OP_GroupDisband` (0x4044,
  a name twice: ours to leave, a member's for the leader to remove them; the zone disbands a group
  of two) and `OP_GroupUpdate` (0x2026: u32 action, yourname[64] at 4, a name at 68; action 3's
  new name and action 5's eqstr id at 132; action 7 the five names from 68 and the leader at 388).
  eqgame keeps two lists: the profile's `groupMembers` (byte 5012, six names with ours;
  `msg_wldgroup2` adds, removes, renames and replaces in it) and the window's five others with
  `__GroupLeader`. `CheckForGroupChanges` runs on every `OP_PlayerProfile`: coming in grouped with
  no list yet it fills it and says 12003 or 12004 (the leader "PENDING" until `OP_GroupUpdate` 8);
  otherwise it says who left (12005) and joined (1399) since, or 12001/12002 when the profile's list
  is empty. `msg_wldgroup`'s actions: 0 join (1399), 1 leave (12005, the rest moving up; ours
  12001), 3 rename (5039; eqgame sets the leader to the new name when we lead, whoever changed), 5
  and 6 disbanded (5's eqstr, 6's 12002, the invitation and selection gone), 7 the whole group
  (12004), 8 a leader (5040, 5041), 9 we formed it (12003). The leader's Disband removes the member
  selected at ActorInfo+0x278: Target party member n, a click on their gauge
  (`setTargetBasedOnIndex`, called by the gauge's own mouse handler at 0x5c2d1b with its EQType: 1
  us, 11..15 a member, 16 our pet, 17..21 a member's pet) or on them in the world
  (`EQ_3DView_MouseUp`); Target myself clears it. `/makeleader` (@004f397d), as the leader: the
  member named (EQUtil_FormatCharacterName: a capital, the rest small) or targeted gets
  `OP_GroupUpdate` {8, us, them} (136 bytes); else 5042. `/lfg on|off` (@004f9518): on refused in a
  group (13132) or as a trader (13133), 13134/13135 when it changes, 13136 otherwise; `OP_LFGCommand`
  0x41f0 {our name[64], u32}. Joining or forming a group calls it with "off"; `OP_SendExpZonein`
  sends "on" again into each zone while it's on. The group window's gauges: EQType 11..15 the
  member's name and HP, -2 (no bar) while they're out of the zone; 17..21 their pet's (the member's
  ActorInfo `PetID`, which only `OP_Charm` sets for another, so a member's summoned pet has no
  gauge, as in eqgame; `CGroupWnd::UpdateButtons` shows and hides the gauges by it, and by Pet
  Display). The player and group windows have their own menus (`CPlayerWnd::CreateLocalMenu`
  @0042ef32, `CGroupWnd::CreateLocalMenu` @0041f30d): "Window" (6643, the window menu as a
  submenu), a separator and "Pet Display" (3126, id 0x32), checked by the window's flag (+0x144
  for the player window, +0x164 for the group's; their constructors set it). Picking it flips the
  flag (`WndNotification`'s 0x13), which shows the player window's `PetHP` with a pet
  (`UpdatePlayerWindowState`, every 500 ms) and the group window's `PetGauge1..5`. Their own
  `LoadIniInfo` and `StoreIniInfo` (@0042f05a and @0042f0f9; @0041f435 and @0041f4d4) keep it in
  the UI ini as `Petbars` (`true` or `false`, read by its first character) before
  `CSidlScreenWnd`'s. Ours: `FrontEnd::BuildPetMenus`, `PetMenuPick`, `StorePetbars`. The raid has
  its say in three places: `CEverQuest_Invite` refuses one in a raid who isn't one of its group
  leaders (5087); `CEverQuest_doInvite` answers 4 while a raid invitation's pending and 5 in a raid
  unless the inviter's in it and we lead none of its groups; `msg_wldgroup` 7 and 9 drop a raid
  invitation (`CRaid::ResetFromDeath`).
- **Pets** (`frontend/pet_window.*`, `ZoneSession::PetCommand`, `MyPetId`). eqgame keeps an owner's
  pet as its ActorInfo's `PetID` (0xffff none), not by looking for `PetOwnerSpawnId`: ours is set
  as a spawn of ours that isn't a temporary pet arrives (`EQPlayer::EQPlayer`) and cleared as it
  goes (`~EQPlayer`); anyone's by `OP_Charm` 0x4244 {u16 owner, u16 pet, u16 command}
  (`updatePetTargetInfo` @004e53df: both here and the pet not temporary, 1 the pet, else none).
  The zone sends `OP_Charm` only for charm; a summoned pet is known by its spawn. SpawnAppearance
  25 sets a spawn's `PetOwnerSpawnId` (`msg_stat_change` 0x19: a charm taken or broken) and 27
  EQPlayer+0x120 (Spawn_Struct's `summoned_pc` at 97, which the zone never sets). `PetID` is what
  the gauges use (EQType 16 ours, 17..21 a group member's; labels 68 its `stripName`'d name and 69
  its HP percent, 0 without one), `setTargetBasedOnIndex`, Target party member n pressed twice,
  and the pet window. The pet window (`CPetInfoWnd` @0042cbd6): `Update` (@0042cd31, on `Activate`
  and every 250 ms in `OnProcessFrame`) enables its seven buttons with our pet here; an animation
  (race 127 with +0x120 set) enables only Animation Empathy's (`GetAbility(0xc3)`: rank 1 Guard
  and Follow, 2 Attack, 3 Back). SitButton reads eqstr 7518 "sit", or 7519 "stand" while the pet
  sits (StandingState 'n'), first letter capitalised. A click (`WndNotification` 1) runs `/pet`
  with eqstr 13092 "attack", 7506 "guard here", 7504 "get lost", the sit button's text, 7500 "back
  off", 7508 "follow me" or 7502 "taunt"; held (0x16), it goes on the cursor as type 10, which a
  hot button keeps as its type 8 with `GetButton`'s index (1 Attack, 2 Guard, 3 Lost, 4 Sit, 5
  Back, 6 Follow, 7 Taunt), reading "Pet <its text>" (format "Pet %s"). `DoHotButton` calls the
  window's `WndNotification` for that button directly, enabled or not. `/pet` (@004f8754)
  compares the whole line (any case) with eqstr's words for `CEverQuest::IssuePetCommand`
  (@00547749): 7500 and 7501 back off (1), 7502 taunt (11), 7514, 7503 and 7509 taunt off (14), 7517
  taunt on (13), 7504 get lost (2), 7505 as you were (3), 7506 guard here (5), 7507 guard me (6),
  7508 follow me (8), 7510 and 7518 sit (9), 7511 and 7519 stand (10), 7512, 7515 and 7516 health
  (4), 7513 hold (12), 13103 target (15), 7521 and 7520 leader (16), 3272 feign (17). Otherwise a
  line starting one of 13092..13101 ("attack", "kill", "kick", "maim", "slay", "murder",
  "execute", "sack", "destroy", "whack") is attack (7): with something after the word, the spawn
  `EQPlayer::findEntityByPartialName` (@005082a1) finds for it (spaces skipped before it and made
  '_' in it; `EQPlayer_get_player`'s exact name first, else the nearest player or NPC, us
  included, whose name starts with it, or does after a '#'), tried as typed, then "#", "a_" and
  "#a_" in front; with nothing after it, our target unless that's us. Both walk `pinstSpawnList`
  from its head, which `EQPlayer::EQPlayer` makes the newest spawn (ours, made first, is last):
  the first exact name, and of two as near the first (a later one must be nearer), so a tie goes
  to the newest spawn (`PetWindow::SpawnList`, by `ZoneSpawn::created`). Anything else, or no one
  found, sends nothing. `IssuePetCommand` 15 targets the first spawn in that list whose
  `PetOwnerSpawnId` is ours (temporary or not) with eqstr 13104 "Targeting your pet.", or says
  13091 "You don't have a pet to command!", and sets `EQ_Main`+0xe64 (`DAT_007f9574`, the old UI's
  redraw flag, which `EQ_Main::draw` also sets as the level or HP change); the rest go to the zone as `OP_PetCommands` 0x4245 {u32 command, u16 target,
  u16}, without our own check for a pet. The zone answers in the pet's words.
- **Raids** (`frontend/raid.*`, `ZoneSession::RaidCommand`). eqgame's `CRaid` is one global
  (`instCRaid`): a state at +0x39b4 (1 none, 2 invited, 4 in a raid; `CRaid::IsRaidLeader`
  @0049d26c is misnamed and tests 2), 72 members of 0xd0 bytes from +0x48 (name, the level and
  class title as text for the window, the class, a flag, group leader, group 0..9 or -1), the
  leader's name (+0x3934), our own leadership (+0x39b9, what `CRaidWnd::IsRaidLeader` reads), the
  inviter (+0x3974) and whether to a new raid (+0x39b8), the window's selected member (+0x39bc),
  the loot type (+0x39c0: 1 the leader, 2 and the group leaders, 3 and the leader's picks), nine
  looters (+0x39c4) and the levels added up (+0x3c04). `HandleWorldMessage` passes `OP_RaidInvite`
  (0x425f) to `HandleC2SRaidMessage` and `OP_RaidUpdate` (0x4260) to `HandleS2CRaidMessage`, only
  with the new UI (`DAT_008092d8`, set from eqclient.ini's NewUI: always ours). Both are
  `RaidGeneral_Struct` {u32 action, name[64] at 4, name[64] at 0x44, i32 at 0x84}; the name at
  0x44 is who it's about. `OP_RaidInvite` 0 and 3 invite us (`HandleCreateInviteRaid` @0049e54c:
  5065, then 5067 and the inviter kept, or back as 0x15 with why: 5066 invited already, 5060 in a
  raid, 12264 a group invitation pending); 0x15 is why ours failed (the eqstr id at 0x84 with the
  name). `OP_RaidUpdate`'s actions: 0 a member joined (`RaidAddMember_Struct`: class, level, group
  leader at 0x88..0x8a, the group at 0x84; 5059), 1 one left (5063; ours 5062 and the raid's reset),
  2 a rename (the new name at 0x84; 5068), 3 a member into group 0x84, 4 the invitation and
  leader's name dropped, 5 disbanded (5071), 6 the whole raid, 7 5072, 8 we formed it
  (`RaidCreate_Struct`, the raid id at 0x44; 5061), 10 none (5071 first if we were in one), 11 the
  loot type said (5100 with `%T1` 5101..5103), 12 and 0x15 an eqstr id said, 13 a group's new leader
  (the one before loses it, found first: the same member twice ends not leading), 0x14 the raid's
  new leader (5069, 5070), 0x16 the loot type set (1 and 2 clear the looters), 0x17 and 0x18 a looter
  added and taken off. Action 6 (`InitializeRaid` @0049d377) is a list, its numbers big-endian
  (`extractUInt32FromBytes`): action, leader's name, the raid id, the count, each member {u32 group
  (0xffffffff none), name, u8 class, level, a flag, group leader}, the loot type, the looter count,
  their names and the leader's name again. A pending group invitation goes; if we were in a raid
  already `ProcessRaidMembershipChanges` says who joined (5059) and left (5063) since, and 5070 with
  the old leader's name (eqgame's, not the new one's) when the leader changed; otherwise 5083.
  What we send is `CRaid_RaidInvite` (@0049e9b3): `OP_RaidInvite`, 0x88 bytes, {action, a name at 4,
  a name at 0x44, i32 at 0x84}. The commands work only with the Planes of Power (profile
  `Expansions` & 8) or on a test server (`OP_LogServer`'s u32 at 20, @00799760):
  `/raidinvite` (`CreateInviteRaid`: not while invited; only the leader (5073); a target (5074) who's
  a player (5075), not us (5076), on ruleset 4 our team (395), not in the raid (5077), room (5048),
  not in our group window (12272); 3 to a new raid, 0 to ours, {target, us}; 5064), `/raidaccept`
  (`SendInviteResponse`: the inviter in the zone, else 5078 in red; 5079 and {4 (1 when the
  invitation was 0), inviter, us}), `/raiddecline` (5080, {0x15, inviter, us, 5081}),
  `/raiddisband` (`RemoveRaidMember`: {5, us, the leader's selected member}, else {5, us, us},
  in a raid or not), `/makeraidleader` (`SendLeadershipChange`, as the leader: the target's name
  with nothing typed, else the name formatted; 5082 if not a member; {0x14, us, them}),
  `/setloottype N` (as the leader, one alphanumeric character 1..3 not the current: {0x16, us, us,
  N}; else 5094), `/addraidlooter` and `/removeraidlooter` (the leader with loot type 3 and a
  member selected: {0x17/0x18, the leader, them}; else 5095/5096) and `/rsay` (5108 in 0x147 out of
  a raid; 5109 and chat channel 15). EQMacEmu's zone answers an accepted invitation with 8 to a new
  raid's leader, then 0 for each member to all, 0x16 (loot type 1) and 6 to each; a raid that falls
  under two members is disbanded (5 to all). Checked live with Claudebot (`eqclient --raid-invite`,
  `--raid-accept`; `frontend_preview ... raid`).
- **The raid window** (`CRaidWnd` @0042fc89, `frontend/raid_window.*`): `/raidwindow` and Toggle Raid
  Window (`ExecuteCmd` 0x6d, Alt+R) open it (`Activate`: the buttons, then the lists rebuilt from
  `CRaid::UpdateRaidPlayerList`) or close it, both gated like the commands; `CDisplay_ActivateMainUI`
  activates it on entering a zone if it was up. Its two lists are white, yellow under the mouse, gray
  selected (`SetColors`), headings 0x8aa3ff. `RAID_PlayerList` is twelve groups of seven rows
  (`ClearPlayerList`: six rows with the group's number and "empty" in gray 0x808080, then a separator,
  83 rows in all); separator rows are item data 0x40000000, which `CListWnd::Draw` draws with
  `DrawSeparator` (`A_DividerMiddle`, 4 high, across the row's middle from 2 in to 3 short of the
  right). Group g's rows start at g * 7, its leader in the first: `AddPlayertoList` fills the group's
  first "empty" row (`FindEmptyRaidListItem`), a group leader takes the first row and whoever was
  there moves to the empty one; a member in no group (0xffffffff) is a row of
  `RAID_NotInGroupPlayerList`. Columns: group, name (white; the selected member's red, `0xffff0000`),
  level, the class title (`KunarkClass`) in its class's color, rank ("Group Leader", "Raid Leader",
  literal strings, not eqstr). `RemovePlayerFromList` writes "empty" back and moves the group's rows
  under it up one (`ResortRaidGroupList`); `ChangePosition` removes and adds; `ChangeRaidGroupLeader`
  swaps the new leader's row with the old leader's (or the group's first): text and the class
  color, not the name's color. Rows are found by their name's text (`FindPlayerIndexInGroup`,
  `FindIndexNotInGroupList`). The count and level average labels are `%d`. `UpdateRaidWindowUI` (on
  activating and every 250 ms, `ProcessRaidWindowFrame`): Accept and Decline shown while invited,
  Invite and Disband otherwise; Disband and Options enabled in a raid; another player targeted
  enables Invite out of a raid, or as the leader Invite (under 72) and Make Leader; Add and Remove
  Looter enabled for the leader. A click on a row is `CRaid::SetTargetRaidPlayer` with its name: a
  member becomes the selection (the old one's name white again, this one's red) and `/target` of
  them; "empty" and separators find no one. Make Leader is `SendLeadershipChange(0)`, the selection.
  The class colors are fifteen, alphabetical (bard, beastlord, cleric, druid, enchanter, magician,
  monk, necromancer, paladin, ranger, rogue, shadow knight, shaman, warrior, wizard), as ARGB ints
  in the UI ini (`UI_<name>_<server>.ini`) `[RaidWindow] ClassColor0..14`, -1 written for a missing
  one (`LoadClassColors`). The window's size (335x280) shows about six rows of the 83.
- **The raid options window** (`CRaidOptionsWnd` @0042f6db): opened by the raid window's Options
  (`Activate`). `UpdateRaidOptionsUI` runs only then: the combo box enabled for the raid's leader,
  and in a raid the loot type as a number and the combo at it. The looter list (`ClearLooterList`,
  `AddLooterToList`) is `CRaid::UpdateOptionsWindow`'s: the leader, then for loot type 2 the group
  leaders and for 3 the picked looters; 0x17 adds a row as it comes. Picking in the combo is
  `CRaid::SetLootType` of choice + 1. The fifteen `RAIDOPTIONS_ClassColor` buttons show their text
  in the class's color (`InitializeClassColor`) and open the color picker; its accept (`0x1e`)
  writes the ini, the button's color and `CRaid::UpdateClassColor` (the class's members' rows).
- **Guilds** (`frontend/guild.*`, `ZoneSession`'s guild packets). eqgame keeps ours apart from our
  spawn's: EQ_Character's `GuildId` and `GuildStatus` (the profile's i16 @4946 and u8 @4967; -1
  none, 0 member, 1 officer, 2 leader) and the spawn's (`Spawn_Struct` i16 @82 and u16 @122;
  `ServerZoneEntry_Struct` @164 and @336). The list (`__Guilds`, 512 slots of 96 bytes: u32 id,
  name[64] @4, u16 exists @72) comes whole as `OP_GuildsList` (0x4192, from the world and the zone)
  and one slot at a time as `OP_GuildAdded` (0x417b, {u32 slot, entry}); `FindGuildIndex` skips
  slots not marked existing, `get_player_guild_name` says "Unknown Guild" for those, while
  `msg_stat_change` and the war and peace questions read `__Guilds` by id (EQMacEmu puts each
  guild in the slot of its id). A player spawn (ours too) with a guild not in it asks
  `OP_GetGuildsList` (0x4128, {i32 guild}: `msg_eq_netplayer`, and
  `msg_eq_netplayer_missingGuilds` before `OP_ReqClientSpawn`); EQMacEmu answers with our own
  guild's entry whatever is asked. Every message is color 0x111 (`print_chat_dsp_chat_2` is it
  too) unless said.
  - `/guildinvite` (@004f4b68, `CEverQuest::GuildInvite` @0052edc0): no guild 12242, a member
    12243. GrabFirstWord's word empty, "o" or starting with 'l' takes the target (a player, not us:
    12248; ruleset 4 our deity team: 12244); else a name (ours does nothing), a spawn in the zone
    that's a player or a GM (`EQPlayer_get_player`, any case; else 12249). An officer's invite ("o"
    as the word, or as all that follows a name) is the leader's only (12247). 12245 or 12246, then
    `OP_GuildInvite` (0x4117, `GuildCommand_Struct` 136 bytes {other[64], us[64], i16 guild @128,
    u32 officer @132}). EQMacEmu uses it for promotions and demotions too.
  - `/guildremove` (`CEverQuest_GuildRemove` @0052f075): ourselves (our name exactly, or no name
    with us targeted): the leader 12251, else `OP_GuildRemove` (0x4119, the same struct with our
    rank) and 12252; another, named or targeted (a player, 12255), an officer's or leader's (12253)
    with 12254.
  - `/guilddelete` (`CEverQuest_GuildDelete` @0052f29f): under leader 10013; else the confirmation
    dialog (0x17, 20 s, 10014) and Yes sends `OP_GuildDelete` (0x411a, {i16 guild}) with 10015.
  - `/guildstatus` (`CEverQuest::GuildStatus` @0052f36b): the named spawn or the target, a player
    and not a GM (12260): "%s is not in a guild." (eqgame's own text, trimName), or 12256..12258 by
    rank (12259 above 2) with the guild's name.
  - `/guildleader` (`CEverQuest_GuildLeader` @0052f49e): the leader (12242, 12261) hands it to the
    name or the target, 12262 and `OP_GuildLeader` (0x4195, {name[64]}).
  - `/guildwar` (@004f4add, `CEverQuest_GuildWar` @00530a45): a name (or the target) and days,
    under 1 or over 14 made 14; `OP_GuildWar` (0x416f, 140 bytes {other[64], us[64], i32 guild
    @128, i32 days, i32 1}) from anyone, 12276 from the leader. `/guildpeace` (@004f4b3d,
    `CEverQuest_GuildPeace` @00530b05): the whole line or the target; the leader's says 12277 and
    sends `OP_GuildPeace` (0x4191, 0 days), anyone else's 12278. EQMacEmu ignores both.
  - `/guildmotd` (@004f4972), from our spawn: not in a guild (or over 0x1ff) 12966; an officer or
    leader with text sets "Name - text" (when name + 5 + text is under 512), anything else sends it
    empty, which asks for it: `OP_SetGuildMOTD` (0x4203, `GuildMOTD_Struct` 580 bytes {name[64],
    u32 guild @64, motd[512] @68}). `DoMainLoop` sends the empty one once after entering the game
    (`DAT_00799b8a`, set by `SetDefaultGameValues`) when our spawn has a guild. `OP_GuildMOTD`
    (0x4204, the same struct) prints the text in color 15; an empty one prints nothing.
  - An invite (`msg_invite_guild` @004dbfc5, `OP_GuildInvite` with us first and the inviter @64):
    another guild's with Receive Guild Invites off answers 5 and says 543..545 and 546; otherwise
    the question is 534..536 by rank. In another guild: 3 and the question said; the dialog up: 4
    and said; in none (rank 0..2): asked (category 0, 10 s). In ours: the rank we have answers rank
    + 10, a lower one answers it (547 too for member: "%1 has demoted you..."), a higher one asks
    548 or 549. Yes answers the rank, No and the time running out 5: `OP_GuildInviteAccept` (0x4118,
    {inviter[64], us[64], u32 response @128, i16 guild @132}).
  - War and peace asked of our leader (`msg_guild_war` @004e493c, `msg_guild_peace` @004e4b09,
    0x416f and 0x4191 with the asker @64 and a non-zero @136): 10002 or 10003 (the asker, their
    guild, the days) in the dialog (8 or 9, 10 s); Yes sends 0, No -2 back as `OP_GuildWarAnswer`
    (0x4193) or `OP_GuildPeaceAnswer` (0x4194); with the dialog up, -2 at once. From the zone
    those two say our petition failed (-5: "Could not declare war on that target's guild.  Try
    again." / "Could not sue for peace ...") or was turned down (-2: "%s has denied your request for
    war." / "... peace."); `handleRequestDenial` @004e48df and HandleWorldMessage's 0x4194.
  - 0x411e (`msg_guild_list` @004e483f: {us[64], name[64], i32 rank}) says 1429..1431; 0x4127
    (@004e473f, {i32 guild, i32 0}) takes us out of our guild (the profile's, not the spawn's)
    with 1377 in color 15. EQMacEmu sends neither.
  - `OP_SpawnAppearance` 22 (guild) and 23 (rank), `msg_stat_change`: someone else joining or
    leaving ours says 12881 or 12882, their rank in ours (0..2) 12886..12888; ours, 12878 (the
    new guild's name), 12880 (the old one's) or 12879, and 12883..12885 (and the profile's
    `GuildStatus`, only for 0..2). The spawn always takes the value. EQMacEmu sends 22 with -1
    when a guild's deleted.
  - eqgame keeps the list in `guilds2.dat` (`load_guilds`, `save_guilds`) and sends its CRC
    (`GuildFileChecksum`) with `OP_GuildsList`; EQMacEmu's world sends the list whatever it is, so
    ours keeps no file and sends 0.
  Checked live as Replaytest leading a guild: each command's messages, the MOTD set and asked
  for, and /guilddelete's Yes ending in 12880.
- **Trading** (`frontend/trade_window.*`, `CTradeWnd`, `CGiveWnd`): a left click on a player or NPC
  with an item or coins on the cursor (`LeftClickedOnPlayer`, `DropItemOrMoneyOnPlayer`) asks to
  trade when `IsOkToTransact` and they're within their `ModelHeightOffset` + 20 (3D; further:
  12294), a NO DROP item only to an NPC (12921, 12922): `OP_TradeRequest` (0x40d1,
  `BeginTrade_Struct` {target, source}). The zone answers an NPC's at once with
  `OP_TradeRequestAck` (0x40e6) and passes a player's on; their `msg_req_trade` opens the window
  and acks, or sends `OP_TradeRefused` (0x40d6, {target, source, reason}: 'b' nobody and 'c' group
  only from the General page's "Allow trading with", 1 busy) and says 1447. The ack (`msg_begin_trade`) opens ours with the cursor's item
  or coins in it, the give window for an NPC. Items go onto the same stack in our slots, else into
  the first empty one (8 for a player, 4 for an NPC), as `OP_MoveItem` to 3000 + n; full is 12319
  in color 10. Coins on the cursor onto our money buttons go in (`OP_MoveCoin` to 3). Theirs come
  as `OP_TradeItemPacket` (0x40df: {u16 from, i16 slot (0..7, or 30 + bag * 10 + n), u8 type (0
  common, 1 bag, 2 book, 0xff gone), the item, short for bags and books}; the zone sends a bag's
  items after it, each in its bag slot) and `OP_TradeCoins`
  (0x40e4, `TradeMoney_Struct`: 0 copper .. 3 platinum, how many more). The names are red, green
  once that side accepted; any change takes both back (`UpdateTradeDisplay(0)`). The
  `CTradeWnd::Add...ToHisTradeArray` functions (@00439933 on) take an item with no id (or a common
  item of type 13) as eqstr 1366 "Got a bogus item, deleting it" (color 13); a bag only into 0..7,
  empty; anything for a bag slot (under 400) only while that bag's in their slot as a container;
  the same stack tops up to 20. `DeleteItemFromHisTradeArray` takes the same slots. Trade sends
  `OP_TradeAcceptClick` (0x40da: {the other side, u8 1}), theirs comes the same way, and
  `OP_FinishTrade` (0x40dc) closes it; what we get comes as `OP_MerchantItemPacket` items and
  `OP_TradeMoneyUpdate` coins. Cancel sends `OP_CancelTrade` (0x40db, {target, source}) and the
  zone's answer (target: who cancelled) closes it with 1450, 1448 or 1449. Escape, the close box
  and walking off (every 500 ms) cancel. Closing forgets our items and coins in it: the zone hands
  them back. eqgame's `Deactivate` would send a second `OP_CancelTrade` and say 1450 again after
  the zone's cancel; ours doesn't.
- **The ground** (`frontend/ground_items.*`, `ZoneView`'s ground items): `OP_GroundSpawn` (0x402c)
  is an `Object_Struct` (224 bytes; 222 arrive): item id @8, drop id @12, charges @24, heading @140,
  z @144, x @148, y @152, the actor `"<IDFile>_ACTORDEF"` @156, a dropped bag's items' ids @186,
  the object type @212 (a tradeskill container's bag type). HandleWorldMessage keeps it in the
  EQItemList and `CreateActor`s it at `GetFloorHeight` from 1 over it, plus 0.5; ours is the item's
  model (`CharacterModels::BuildItem`: `IT<n>_HS_DEF` or `IT<n>_DMSPRITEDEF` from gequip*.s3d on a
  one-bone model), with its particle clouds (ours, see Custom changes). eqgame draws none on the
  ground: the files' own skeletons are made with `t3dCreateHierarchicalSprite`'s argument 2, which
  flags their clouds 0x40 (`createHierarchicalSpriteFromFileContext` @1002ce40), and
  `t3dRenderPartialScene` passes those over. `t3dCreateActorEx` (@1000c0d0) copies the skeleton only
  for a definition some file places (0x4000000, `createActorFromFileContext`), which no item's is,
  so a dropped item shares the flagged one. `CDisplay::ChangeDag` makes a held one its own
  (argument 0), and its clouds show. Checked on TAKP: IT10503 and IT10510 have none on the ground.
  `CDisplay::CreateActor` (@004b0120) looks `<name>_ACTORDEF` up in everything the world has loaded
  (gequip*.s3d, the zone's `_obj.s3d`, the `_chr` files); for a ground spawn a missing one is
  `IT63_ACTORDEF` (a bag), then `RED_BLOB_ACTORDEF` (a sprite in gequip.s3d). It sizes the
  tradeskill containers: in Rivervale, Ak'Anon and Kaladim (zones 19, 55, 60, 67) IT70 and IT74
  at 0.8; elsewhere IT66, IT69 and IT73 at 1.5 and IT74 at 1.3; `BBBOARD*` at 1.5. The server's
  `object` table is all `IT<n>` but one `CHEST1` in oasis (which oasis_obj.s3d doesn't have, so
  it's a bag there too); `ground_spawns` has a few bad names (`IT`, `ORD`, `63`) that show as bags.
  Ours looks in the same places (`CharacterModels::BuildGroundItem`; IT76, IT145 and IT230 have a mesh but no actor, so they can be
  held and on the ground are a bag), but for `RED_BLOB_ACTORDEF`:
  it's in gequip.s3d with IT63, so it never comes to that. `CreateActor`'s last argument isn't a
  light but which collision volume the actor gets: its definition's (flag 0x80 is type 0x2e, its
  sprite's own; without it none), or for IT66, IT69, IT70, IT73, IT74 and IT76 always type 0x2e. A
  mesh's own is its polygons (type 0x52) with flag 0x10000, else none, and the passable ones (0x10)
  don't count (`processCollisionWithObject` @10002480). The containers' meshes have no such flag, so
  a forge is walked through in eqgame too. 28 of gequip's item models are solid, from gequip3.s3d
  on (IT10300, IT10650...), and the zone objects (`CHEST1`): in our way and underfoot
  (`CDisplay_IsActorCollidable`, `CDisplay_IsCollisionValid`: an actor with no user data), through
  `ZoneScene::SetGroundItem`. An EQMacEmu whose `Object_Struct` has `object_name[16]` cuts a dropped
  item's actor name to 15 characters, so one with a five digit model (`IT10650_ACTORDE`) is a bag,
  here and in eqgame; my-eqmac-server's is 30, up to the contents @186. No actor definition carries a
  light (`createAIObject` leaves +0x54 0), so nothing on the ground lights anything. **Clicks** (`CDisplay::GetClickedActor` @004b008a,
  eqgfx `s3dPickObjectOnScreen` @10008530 with its last argument 1): a ray from the camera through
  the pixel, out to the far clip, against the zone and the actors, nearest first, in two passes.
  First the actor whose triangles it hits first (`collideRayWithEntity`): spawns, our own model
  outside first person, ground items and doors alike. If that isn't an actor (the zone is in front,
  or nothing), a second pass (filter @100084c0) takes the actors whose user data
  (`t3dSetActorUserData`, +0x60) is over 0x11, a pointer: a spawn (`CreatePlayerActor`'s
  `EQPlayer`) or a door (`EQSwitch`), not a ground item or zone object (small numbers), by their
  bounding sphere instead (`checkRaySphereIntersection` @10007d40: at the actor's location, the
  bounding radius times its scale; from inside it, distance 0), the zone still in the way. A small
  model is far easier to click than its triangles: a bixie in Misty Thicket picks on about six times
  the pixels (`scene_preview --pick-count`). Invisible ones are left out (`t3dIsActorInvisible`).
  `CEverQuest_ClickedPlayer`, `EQItemList_is_item_actor` and `CEverQuest_ClickedSwitch` each take
  that one actor, so a model in front of an item takes the click, and a door in front of a spawn
  keeps it from being targeted and opens instead (`ZoneView::Pick`, `CharacterModel::RayHit`,
  `ZoneScene::DoorHit` and `DoorSphereHit`, `render::RaySphereEntry`; the zone by
  `ZoneScene::SegmentHit`'s solid triangles).
  `CEverQuest_LMouseUp` (new UI) goes, for a click that didn't drag
  and with no transaction waiting (`DAT_007d0254`): the spawn under the cursor
  (`LeftClickedOnPlayer`); else, with no trade, an item on the cursor is dropped (not a common
  item of type 12, 33 or 39, which click the doors), coins do nothing, and with nothing held a
  ground item within 20 (3D) is asked for, `OP_ClickObject` (0x402b: drop id, us), holding
  `DAT_007d0254` and `DAT_007d0258` and opening the inventory; else the doors (`ClickedSwitch`). The
  zone answers everyone with `OP_ClickObject` (who picked it up, or 0 when it decays: either one
  answering ours lets the holds go; drop id 0xffffffff, a lore item refused), the item coming on
  the cursor as its own packet. Dropping: NO DROP says 12921 or 12922; `/fastdrop`
  (`DAT_0079966c`, 0 from eqOptions2.opt to start) 1 drops at once, -1 says 12320, 0 asks with
  the confirmation dialog (category 0x15, 20 s, 10011); `DropHeldItemOnGround` says 10012 (color
  15) and sends our own `OP_GroundSpawn` with the item where we stand (the zone puts it down there
  and tells everyone, us too). A tradeskill container answers a click with `OP_ClickObjectAction`
  (0x40d7: who @0, drop id @4, open @8, type @10, slots @12, icon @16; `msg_chest_lock`): not us,
  nothing; open 0 is 1406; one already open 1443; else `OpenWorldContainer` names it by its type
  ("Forge"...) and opens it as `BagWorld1` at 4000: an `EQ_Container` of its type, size 10, as
  `CContainerMgr`'s `pWorldItems`, which `CInvSlotMgr_MoveItem` takes as the bag of slots 4000 on,
  so what goes in passes `CanGoInBag` against it (no bags, 12933; a quiver's and a bandolier's
  rules) and nothing moves there while none is open. Its items come as `OP_ObjectItemPacket` (0x40fb,
  slot 0..9), `OP_ClearObject` (0x4205) empties it, Combine sends slot 1000, and
  `CContainerMgr::Process` closes it past 20 (every 500 ms); `CheckCloseable` keeps it open (Done
  disabled, Escape passes it by) while a NO DROP item's in it. Closing sends `OP_ClickObjectAction`
  {us, drop id, 0} (20 bytes). `AutoGenInventory` with no room for the cursor's item drops it at
  once, with no confirmation and whatever `/fastdrop` says (12937, color 15), or keeps a NO DROP
  one on the cursor (`CanDrop`'s message). The zone's merchant overflow and anything else
  `CreateGroundObject` makes come the same way. `IsOkToTransact` waits on all of it.
- **Looting** (`frontend/loot_window.*`, `CLootWnd`): the right button on a corpse is
  `CEverQuest_LootCorpse`: within `ModelHeightOffset * 1.6 + 14` (`PlayerDistance` with 1.2, up and
  down counting 1/1.2), not dead (`DeathTimer`), camping, deity 20000, on a boat (`AttachedEntity`)
  or with the zone's answer to anything waited on (`DAT_007d0258`, `DAT_007d0254`), it sends
  `OP_LootRequest` (0x404e, the corpse's id); further it says 12390 and considers our target. `OP_MoneyOnCorpse` (0x4050:
  response @0, platinum, gold, silver, copper @4..) is `DoLoot_handleLootCorpse`: 2 is 12070 ("not
  at this time"), 0 is 12073 ("someone is already looting"), 1 or 3 adds the coins (12072,
  `BuildMoneyText`'s "1 platinum, 2 gold and 3 copper", color 0x11d, wave 0x8a), kneels
  (stance 105) and opens the window with the corpse's name. TAKP's eqgame.dll hands each
  `OP_LootItemPacket` (0x4052, one `Item_Struct`) to `msg_send_corpse_eq_equip`, which puts it in
  the first free loot slot keeping its `equipSlot`, the corpse slot, for `OP_LootItem` (0x40a0, 12
  bytes: corpse, us, that slot @4, auto loot @8). Bags come the same way, so stock eqgame's
  container and note handlers (0x4053 `msg_send_corpse_con`, 0x4056 `msg_send_corpse_notes`) never
  run. A player's corpse shows only its top-level items (the zone's `MakeLootRequestPackets`): a
  bag is one slot, and the zone moves what's in it along with it; only PvP looting (the zone's
  `Loot_Request_Type` 3 and 4) lists the bags' items as slots of their own, and type 5 sends its
  one set item at slot 22. A left click asks for it onto the cursor, the
  right button into the inventory; a NO DROP item from another's corpse asks first (2072, the
  confirmation dialog for 20 s; /lootnodrop 1 only for what we can't use, 2 never). The zone's
  `OP_LootItem` answer has the slot taken (-1: 1370). Done, the close box, Escape and walking off
  past `ModelHeightOffset * 1.5 + 20` across the ground send `OP_EndLootRequest` (0x404f) once,
  and the zone's `OP_EndLootRequest` or `OP_LootComplete` (0x4145), or the corpse despawning,
  closes it, clears our target and stands us up.
- **String expansion** (`orderedStringExpansion` @004f7ea2, `EqStr::Format`): `%1`..`%9` are the
  arguments, `%Tn` the string whose id is argument n expanded with the same arguments (the
  zone's 554 "%1 says '%T2'" for a merchant's welcome), `%#id` that string inline, `%%` a
  percent sign. An argument is expanded too. Past ten deep, or a string or argument within itself, the
  whole line is empty. `%Rn(a|b|c)` expands the rest of the text, then puts rule n of
  `GrammarRulesClass::Resolve` (@0054bf5c) in place of the parentheses, ten parts at most: English's 1
  "a" or "an" by the first letter (a vowel or an h takes "an"), 2 "A" or "An", 3 the second or third
  part the same way, 4 the second part for the word "one" and the third for anything else, the number 1
  included. Not a letter to go by, or another rule, is eqstr 2302, "Bad syntax in grammar rule %1".
  Only four sample strings (2403 to 2406) use them in English. The Korean, French and German rules
  are for those clients (`DAT_00799770`).
- **Item display** (`frontend/item_display.*`, `CItemDisplayWnd`): alt+click (`CInvSlot::HandleLButtonUp`)
  or the right button held 750 ms (`HandleRButtonHeld`) shows it; letting go over a slot after the
  hold closes it. `SetItem`'s text shows the following:
  - the status flags (MAGIC, LORE, ARTIFACT, SUMMONED, NO DROP, NO RENT), slots and charges
  - a scroll's level, skill and mana, and a weapon's skill and delay
  - AC and DMG with the damage bonus, in red at full value when `AntiTwinkAdj` brings them down
  - elemental and bane damage, skill mod, faction, stats and saves
  - recommended and required levels, effect and focus spells, food and drink sizes
  - weight, range and size, and the classes, races and deities that can use it
  `LORE:` shows only when `OP_LogServer` says the world auto-identifies. It goes by each slot's own
  item, so a loot, trade, merchant or bag slot shows the item in it like an inventory slot. A
  container says "Container: OPEN." (3040) while its bag window's up (`EQ_Container::Open`,
  `CContainerMgr`), else CLOSED (3041). NO DROP is `CanDrop` (@004ef773): on FV's rules
  (`OP_LogServer` at 0, DAT_0079975c) everything drops but the ids `EQ_Item::IsSpecialNoDrop`
  (@004cdfe9) names, 75 ranges between 1079 and 31960 worked out by running the decompiled
  function over every id (`Inventory::IsSpecialNoDrop`); those keep their own flag. The same
  `CanDrop` decides dropping, trading, selling and looting. With the window itself having the keys
  (a left press on its title bar or border; a press on the description gives them to the STML box,
  which takes them), Shift with neither Ctrl nor Alt and Page Up or Page Down scroll
  `ItemDescription` 40 pixels (`HandleKeyboardMsg` @00425d69, `ScrollPageKey`). The key's command
  runs too, as for any window's keys: by default Shift+Page Up and Down also page the chat. The
  note window's (`CNoteWnd`, @00429691, which TAKP's list calls `CXWnd::HandleScrollKeyboardInput`)
  do the same for its `Note` box by 98.
- **Spell display** (`ToggleSpellDisplay`, `CItemDisplayWnd::SetSpell` @00425957): the item display
  shows a spell too. The title is eqstr 3101 "Spell:", two spaces and the name; the icon is
  `SetBuffIcon`'s (the `A_SpellIcons` cell on `Red`/`BlueIconBackground`), and `ItemValid` goes to
  0 so the icon links nothing. With details (the book and the gems) the text is "CANNOT USE" (3104)
  when our class's level is 255, else "Level: %1" (506), "Skill: %1" (3105), "Mana Cost: %1" (3006)
  only for skills 4, 5, 13, 14, 18, 24 and 43..47 (the casting skills, not a song's), and, but for
  a bard, "Cast Time: %1" (3107) in `%4.1f` seconds. With an AA or focus casting time modifier it's
  "Normal Cast Time: %1    Your Cast Time: %2" (3106), yours the cast time plus both, no less than
  half (`GetAACastingTimeModifier`, see Alternate advancement; `GetFocusCastingTimeModifier`, see
  Spells). The buff window passes no details: title and icon only. Every
  caller toggles: with the item display up (`IsActivated`, CItemDisplayWnd +0x140) it closes
  whatever it shows. Alt+click (`GetKeyboardFlags` 4) and the right button held (`WndNotification`
  0x17) on a book slot (`DisplaySpellInfo`, `DisplaySpellDetails` @0043525a), a gem
  (`DisplaySpellInfoForGemSlot` @0040a480) or a buff (`HandleSpellInfoDisplay` @00409072) call it;
  letting go after the hold (0x19) toggles again for the book and the buffs, and only closes it for
  the gems. The decompile names the gem's 0x19 check `MemorizingSpellIndex` because it reads the
  item display through a `CSpellBookWnd` pointer; it's `IsActivated`.
- **Links** (`frontend/item_tags.*`): an item tag is `0x12`, `'0'`, a six-digit id, the text, `0x12`
  (`CEditWnd::AddItemTag`, `ConvertItemTags`). EQMacEmu sends say links the same way. The chat shows
  a tag in `User_71`'s color (`convertColorIndex` 0x146), blue under the mouse and navy while pressed.
  A click sends `OP_ItemLinkResponse` (0x4264) with the id and the first word. The zone answers an
  item's with its `Item_Struct`, or says a say link's phrase for us. A line holds at most 10, and
  Backspace takes one whole.
- **Inventory window:** stats are base plus worn items through `AntiTwinkAdj`, plus the first food
  and drink in the general slots and bags (`GetAttributeModifierFromItems`), plus the innate AAs,
  to their cap (`CalculateMaxStatAA2`, see Alternate advancement: 1..255 to level 60). They're
  colored as `getComparisonColor` does: grey at the base, green above, red below. AGI is times
  `encum_factor`. The class is its Kunark title from 51 (`KunarkClass`), and the AA gauge shows
  from 51.
  - **Destroy** (`CInventoryWnd_DestroyHeld` @00421637): with the options' FastItemDestroy off
    (`DAT_00798b1c`, the General page's checkbox, `[Defaults] FastItemDestroy`, off to start with) the
    confirmation dialog (category 5, 10 s) asks "Are you absolutely sure you want to destroy your
    %1?" (eqstr 2043) for the item on the cursor or 2061 for coins; nothing on the cursor, nothing
    happens. Yes is `EQ_PC::DestroyHeldItemOrMoney` (@004d0d88): `OP_MoveItem` {0, -1, 0} and the
    item gone, or `OP_MoveCoin` {0, -1, coin, coin, amount} for the biggest coin on the cursor and
    every coin taken off it.
  - **AC** (`EQ_Main_CalcDefense`): `(old_ac without the soft caps + compute_defense) * 1000 / 847`.
    Worn AC is four thirds for all but the casters. `GetClassACBonus` adds a monk's by weight, a
    rogue's and beastlord's by AGI, and an Iksar's by level.
  - **ATK** (`CalcATKValue`): `(offense + compute_tohit) * 1000 / 744` with the primary's skill, hand
    to hand without a weapon. `offense` adds the buffs' ATK (`TotalSpellAffects(2, 0)`, buffs only)
    and the worn items' effects' (`CalculateSpellEffectModifier(2)`, to 250); with spell 2434 on us
    (`HasSpellEffect(0x982)`, a buff's level) 100 moves from the buffs' side to the items'.
  - **Spell effects in the totals:** `TotalSpellAffects(spa, worn)` (`Buffs::Total`) adds to the
    buffs' total, with `worn` 1, the worn items' effects (slots 1..21, a type 2 effect whose spell
    has a duration, at its effect level), which every stat, resist, `old_ac`, `Max_HP` and
    `Max_Mana` use (`GameValues::SpellTotal`). Every caller passes 1 but `offense` (2) and
    `DoPassageOfTime`'s damage over time (0), which take the items' through
    `CalculateSpellEffectModifier` (the worn sum alone) instead. SPA 3 (movement) is the most
    negative of the buffs' worst and the items' worst snare, else the best of either's speed; 11
    is `AttackSpeed`; 120 the buffs' smallest absolute value under 100 (else 0); a bard's song
    counts at its modifier and a type 4 buff negated, both for the buffs only. `Max_Mana` takes the
    items' mana through `AntiTwinkAdj` as the stats do.
  - **Drunkenness** (`Drunkness`): from 56, `(Drunkness - 40) / 16` more STR (berserk's bonus only
    under 56), more STA and less DEX; any at all multiplies WIS and INT by `1 - Drunkness * 0.005`,
    0.2 at least; past 20 (`Drunkness / 2`) `compute_tohit` (berserk's bonus only up to 20) and
    `compute_defense` are times `(110 - Drunkness / 2) / 100`, 1 at most. It's a short at the
    profile's 4968 (EQMacEmu's u8 `intoxication`, then `eqbackground`, always 0), so it comes
    with each zone; EQ_PC's constructor and `PrepareForRepop` (@004cff9d, with
    `SetGenericEnvironment`) zero it, as the zone does on death.
  - **Sobering** (`DoPassageOfTime`, @004c131d): more than 6000 ms on its own clock
    (`_DAT_0063d740`, a global, so the first pass is at once) since the last, a point off while
    over 0. Under 40 after that, the stagger off (ActorInfo's `DrunkMovementCounter` 0xffff,
    `DrunkMovementModifier` 0.35, `DrunkMovementSize` 1) and `SetGenericEnvironment`; else the
    counter started at 0 if it was off, the modifier `Drunkness / 4 * 0.01 + 0.35`, the size
    `Drunkness / 8 + 1` and `SetSpecialEnvironment` (23, drugged). Either undoes a stun's or the
    water's room. Over 0x45 `SetViewAngle` (first person); over 99 `MovementSpeedX` and `Y` set
    to 0.001 where 0 (on land the next `process_physics` zeroes them again before it looks).
  - **The stagger** (`process_physics`, @0054d964, after the motion and before `MovePlayer`'s
    collision): with the counter 0 or more and `MovementSpeedX` or `Y` not 0, the counter back to
    0 past 0x200, then the position pushed along the heading + 128 by `sin(counter) *
    modifier` (512ths of a turn), the counter up by the size. Once a frame, not scaled by the
    time; a rider (ActorInfo's `Mount`) returns before it, so not on a horse.
  - **Resists:** `basesave_*` by race (and a monk's disease and poison by level from 51), the worn
    items', and the class bonuses (a warrior's half level to magic; monk, ranger, beastlord,
    paladin, shadow knight and rogue more each level from 50), to 500. The Resistant Discipline
    (ActorInfo+0x31c, which `OP_DisciplineChange`, 0x41f2, sets: 30) adds 3 to each, 4 past level
    34, one more past 40 and one a level past 45, five at most.
  - **Lore duplicates** (`CheckDupLoreItems` @004f13d2, `ZoneSession::CheckDupLoreItems`): after the
    inventory (`HandleCompressedItems`), an `OP_MerchantItemPacket` (0x4031's `msg_snd_ieq`) and a
    theft (`msg_steal`), each item of ours in turn, worn 1..21, general 22..29, then the cursor (a
    bag's items before the bag), runs `DelLoreItemDup` (@004f1266): a lore item (its lore text
    starting `*`) takes every other copy out of the inventory and its bags (not its own place) and
    every copy out of the bank and its bags, a bag going with all in it. Only the client's copies
    go; the zone isn't told.
  - **Weight** (`cur_encumbrance`): the cursor, worn and general slots and their bags (less weight
    reduction), and the coins (less the coin bags 17201..17230). It's red over our STR.
- **Skills window** (`CSkillsWnd`): `Activate` (@0043287a) lists skills 0..99 that
  `EQ_Character::HasSkill` gives us (the class and level table, plus racial skills the server marks
  255), then the languages we know any of, and keeps those rows until it's opened again.
  `UpdateSkill` (@004329d6) shows eqstr names and ranks from Awful to Master (eqstr 3224..3234, the
  first rank whose limit in 10, 20 .. 100, 2000 the value is no more than; a language at 100 is
  Master). A 255 shows `HasSkill`'s value; a 254 shows "LEVEL: %1" (eqstr 2161) with the level our
  class gets it at and no value. `OP_SkillUpdate` prints
  "You have become better at %1! (%2)"; `OP_SkillUpdate2` updates it silently.

## Sound

`audio/eq_sound.cpp` is the client's `EqSoundManager` (@004d482a) and what's under it (Miles' sound
objects, `MusicManager`, the emitters), on our own mix (`audio/mixer.cpp`) instead of Miles.

- **Files:** a sound is a loose file in the EQ folder, else in `snd1.pfs` to `snd14.pfs` (the fourteen
  `EqSoundManager` mounts; `snd15`-`17` and the `snd21`-`61` copies aren't). The 2000-odd waves are all
  mono 8- or 16-bit PCM. Music is `.mp3`, or `.xmi`: Miles' Extended MIDI, several sequences to a file,
  each MIDI without running status whose delays are runs of bytes under 0x80 at a fixed 120 ticks a
  second (the files' tempo events are left over; their notes fall on the beats at 120 a second), and whose
  note-ons carry their durations. Controllers 116 and 117 are Miles' FOR and NEXT loops and 110-120 its
  own (not passed on), and the sequence volume scales every channel's volume controller, as
  `AIL_set_sequence_volume` does.
- **Music** is `MusicManager`'s list of tracks (`MusicManager::Set`: an asset and sequence, a loop count,
  a priority and three fades). Turning a track on or off leaves `MusicManager::GiveTime` to pick the one
  that plays: the active track with the lowest priority number, the playing one keeping a tie. The one it
  replaces fades out over its switch fade, or its stop fade when nothing follows. A track whose asset is
  still sounding fades back up instead of starting over (`SoundObject_PlayOrAdjustSoundVolume`), so
  walking between two areas of a zone's `.xmi` keeps the tune going until it has faded right out (Ak'Anon's
  fade out over 50 s). `LoadGlobalMusic`'s tracks: 1, the opening, and 4, character select, are both
  `eqtheme.mp3` at priority 10 (`CDisplay::InitDDraw` turns 1 on, the main loop off; character select
  turns 4 on and entering the world off); 2 combat (priority 3, `combattheme1` or `2.mp3` at random); 8
  death (priority 2, played once); and `gl.xmi`'s sequences for the merchant, bank and guild windows.
  Volumes are the options' levels / 20 (`CEverQuest_loadOptions`. TAKP's function list has
  `SetMusicVolume` and `SetWaveVolume` swapped: `SoundVolume` goes to the one it calls `SetMusicVolume`,
  which sets the emitters' volume).
- **Zone emitters:** `<zone>.emt` (`EmitterLoad`; `<zone>_sounds.eff` is the fallback, but every zone with
  sounds has an `.emt`), a line each: a leading number, the file, then the columns its header names, in
  world coordinates (the WLD's: the server's y, x, z). An `.xmi` or `.mp3` one is a music track of
  priority 10000 + its activation range, on while we're in that range. A `.wav` one (`SoundEmitter::GiveTime`)
  wants to play while we're in range and its repeat delay (min + rand() % (max - min) ms, rolled again each
  time) has passed: looping (loop type 0, or no delays) it holds its voice until we leave the range and it
  fades out, else it plays once each time the delay comes round. A randomized one plays somewhere within
  that distance around us, level with us. The day and night columns follow `SetupEmitterEnvironment`
  (night is an hour under 5 or over 18 on the 1..24 clock, so before 4:00 and from 18:00; every half second); the environment column `SetGenericEnvironment`:
  1 outside, 2 a ceiling under 500 over a covered floor (exposure under 0.48), 3 a ceiling within 20.
  An emitter for another is off.
- **Voices** come from the client's pools (`SoundManager::InitializeSoundSystem` and the constructor): 6
  plain and 6 positional on channel 0, 1 plain (MP3 music) and 2 positional on channel 1, 4 positional on
  channel 2 (the emitters), and the one sequence. A sound whose pool is empty doesn't play, so at most four
  emitters sound at once, a held loop keeps its voice until it's let go (even out of earshot: Shar Vahl's
  emitters have a 10000 activation range), and a new MP3 or XMI waits for the last to fade out.
- **Positional voices** are "Miles Fast 2D Positional Audio", the provider the client asks for: full
  volume within the emitter's full-volume radius, min / distance past it, silent past its maximum (and not
  started there), panned by where it is relative to the way the camera faces. The listener is our
  character (`SetListenerLocation` in `RealRender_World`). Volume changes are straight-line fades, as
  `updateSampleVolume` steps them, and a voice faded to 0 ends.
- **Reverb** (`audio/reverb.*`, Sound Realism): the Fast 2D provider (msssoft.m3d) isn't silent about
  room types and effects levels, though it has no EAX. `M3D_set_3D_room_type` is mss32's
  `AIL_set_digital_master_room_type` (@21115210), a preset from the table at 0x2114d070 in the EAX
  environments' order: the master wet level, and the reverb time, damping and predelay
  (`AIL_set_digital_master_reverb`). `M3D_set_3D_sample_effects_level` is the sample's wet level
  (`FUN_22401a50`: `AIL_set_sample_reverb_levels(1 - obstruction, (1 - exclusion) * effects)`; the
  client sets neither). `FUN_21116190` sends master wet * the sample's wet * its volume (from its left
  and right levels, `FUN_211146a0`) to a mono ring, at most 1; after the mix `FUN_21114d60` runs it,
  the predelay behind: a Butterworth low pass at damping * 22050 / 8 Hz (Miles' rate with
  `Sound44k=0`), four combs (29.7, 37.1, 41.1, 43.7 ms, fed back by 0.001^(length / reverb time)), and
  two allpasses (5 and 1.7 ms, gain about 0.7), the right side through the second with 0.15 in place
  of 0.25. The client's room types (`EqSoundManager` +0xfdc..+0xfe4, `SetListenerEnvironmentHigh`,
  `Low`, `Outside` from `SetGenericEnvironment`): 2 (room: wet 0.417, 0.4 s) under a high ceiling, 12
  (hallway: 0.361, 1.49 s) under a low one, 19 (plain: 0.12, 0.8 s) outside; `SetSpecialEnvironment`
  22 (underwater: 1.0, 1.5 s) with the head in water (`headEnvironmentChange`) and 23 (drugged)
  stunned (`StunMe`) or at 40 drunkenness and over (`DoPassageOfTime`), until `SetGenericEnvironment`.
  The effects level: `WavePlay`'s control's +0x24 (1 as `SoundControl` starts it) times
  `EqSoundManager::SetEffectsLevel`'s (Sound Realism / 20), so doors and actors' sounds; `WavePlay`
  without a control (our own sounds where we are, the weather's) has 0; an emitter's is the
  `EmitterManager`'s level times its own (`SoundEmitter::GiveTime`; the `.emt` column after the
  sequence, `parseEmitterDataFromCSV`'s +0x2c: 1.00 or 0 in TAKP's files). A sound keeps the level it
  started with.

- **Game sounds** are `EqSoundManager`'s 4000 numbered waves (`WaveLoad`, `WavePlay`): `LoadGlobalWaves`'
  lists (the jumps and the rest of each sex and size's, from 32; the footsteps, water, spells, weapons and so
  on from 92), the doors' and the creatures'.
- **Doors** (`EQSwitch::LoadDoorSoundEffects`, `ChangeState`): each type loads its waves as it spawns
  (metal, stone, sliding doors, the drawbridge, portcullises, levers, traps and spears), and changing state
  plays its type's for opening, closing, or (portcullises and the drawbridge) shutting, where the door is
  (`CDisplay_PlaySoundAtLocation`: full volume within 5, silent past 80). Wood doors use the global
  `DoorWd_O`/`DoorWd_C`. A door closing by itself (`ToggleDoorState`) goes round `ChangeState`, so it's quiet.
- **Creatures and us** (`frontend/actor_sound.cpp`): `EQPlayer::SetSounds` gives each race (by sex, body
  texture, and for one race its height) a set of sounds: idle and fidget loops, jump, get hit, gasps,
  drowning, death, attacks, casting, and its walk and run (a loop, or footsteps like ours). It's a 6.7 KB
  function of nested switches, so its table (`audio/actor_sound_table.cpp`) was taken by running it in
  Ghidra's emulator for every race, sex and texture. `CDisplay_PlayAnimationSound` runs with every
  `PlayAnimationTrack2`, so each frame with what the actor's doing: our footsteps (one of four, every 500
  ms), a spawn's walk or run loop on its `EqMobileEmitter` (which follows it, heard within 24 times half its
  height, and goes back to its idle loop at each change of animation), fidget loops, jumps, ladders, sitting
  and kneeling, drowning, dying, and attacks (the race's own one time in three, or by what's in hand,
  `CDisplay_GetItemType`: a weapon's whoosh, bare-handed kicks, stabs and punches, the whip). They play from
  the actor (`EQPlayer::PlaySoundA`: full volume within half its height, out to 24 times that); ours on a
  channel of our own at 0.8, and not over themselves. Landing (`CDisplay::CheckForUnderFloor`) at 1.25 a
  tick or faster out of water thumps; ours past 2.5 is `fall_hit` when `TakeFallDamage` would hurt (by the
  fall and our safe fall skill; only the sound). Our jump sound plays as the jump starts (our track holds
  the jump; the client's goes back to walking once the rise slows, which is when our footsteps carry on).

- **Water** (`EQPlayer::feetEnvironmentChange`, `headEnvironmentChange`): anyone's feet coming out of water
  or lava (`WaterOut`), or going into water at 1 a tick up or down or faster (`WaterIn`); our head going
  under plays `WatUndLp` (`Torch_Lp` in lava) once where we are, and coming up stops it. Our own sounds
  have the client's two voices, so a splash out right after a long splash in can find none.
- **Weather** (`CDisplay`'s `StartWeather`, `StopWeather`, `ProcessCloud`, `LightningStrike`): `OP_Weather` (type 1 snow, else rain; intensity 0 stops it) is taken up the next frame in
  the world. In an outdoor zone (time type 1, 2 or 5) the cloud comes in a step a frame (2/256; it goes at
  3/256), and once in, rain turns on the global `rainloop.wav` emitter ("It begins to rain.") and snow
  `wind_lp1.wav` ("It begins to snow."): half volume everywhere, 2 s in and 3 s out, silent while the floor
  over us is covered (`setSoundEmitterUnderwater`'s exposure under 0.48). While it rains, thunder
  (`thunder1`/`thunder2.wav`) comes as it arrives and every 10 to 20 s, three times in ten answered by the
  other within a second. Leaving the zone kills it at once.

  What it draws: from the start until it's gone there's no sky, and the fog is the weather's
  (`SetTimedFog`): each step coming in pulls the fog's start in by its start / 128 and its end by what's
  past 550 / 128, both times the Clip Plane (so at our 4, in a quarter of the way), to a start of 30 and an
  end of 550; going, it opens out by as much a step until the zone's own fog comes back. Once it's in,
  eqgfx's particle clouds (`render/particles.h`, from `gequip.s3d`'s sprites): rain is up to 1000 streaks
  (`RAIN_CLOUD`, one every 3 ms over a 450 square 250 above the camera, falling 200 a second, each a
  one-pixel additive line a fortieth of a second long in the rain's grey, red in the Plane of Fear),
  each tried against the world as it's made: one that meets a solid surface (or lava, slime) leaves a
  dot there for a fifth of a second (`RAINS_CLOUD`), one that meets water a ring (`RAINRING.BMP`)
  spreading to 3 over half a second (`RAINW_CLOUD`). Snow is up to 1500 flakes (`SNOWFLAKE.BMP`, half a
  unit across, wobbling) falling 50 a second over a 600 square, leaving dots where they land. When it
  stops, those falling finish. A thunder clap flashes for its frame (the ambient light at 0.99, the fog no
  darker than our floor's exposure). The debug menu's RENDER section has **No weather effects**, which
  draws none of it (the sound stays on its own switch), and a row with the weather's fog and its
  particles. Not done: the particle density option (at its highest), and the distance level of detail
  eqgfx gives a cloud made a second time.
- **/music** (@004ff4f8): `off` (12946, its first three letters) or `on` (12947, two) writes
  `[Defaults] PlayMusic` `FALSE` or `TRUE` in eqclient.ini (Gnomebrew.ini here) and says 6678 or
  6677, "the NEXT time you run the game"; anything else 6679. Nothing in eqgame.exe or eqmain.dll
  reads `PlayMusic`, so it changes nothing. (It isn't the music player's, which is left out.)
- **The debug menu's SOUND section** shows the track playing and its number (1 the opening, 4 character
  select, 17 on the zones' music), the voices, the ambient ones by name and distance (of four), the
  creatures' loops, the emitters switched on and in range, the time of day and ceiling the emitters see,
  and the files the zone wanted that aren't there; and switches for all sound, the music (ours; off, what's
  playing fades out, as when eqgame's music player turns `MusicManager`+0xc off), the zone's ambience, the game's sounds (doors, steps, jumps,
  splashes, creatures) and the weather (rain, wind, thunder). Its weather row shows what's coming, here or
  going (with the cloud's fade and when thunder comes next), the last `OP_Weather`, and the weather's sounds
  playing by name. The switches last until the client exits.

Not yet: everything triggered by game events the client doesn't have yet (combat and death music,
item and hit sounds, the merchant/bank music), and EAX reverb (the
per-zone room types `SetCurrentZone` sets, and underwater's).

## Protocol

**Transport.** RDP, the reliable UDP protocol the 2002 client uses. The client links the
vendored `third_party/rdplib` and sets it up the way `net_connect` (eqgame.exe `0x0054cfb3`) does:
- endpoint flags `0x40000002` (CRC + IPv4)
- application data on stream 1
- data rate `0x1400`, send buffer `0x40000`
- each message is a little-endian `uint16` opcode followed by the body

**Login** (port 6000):

| Step | Client sends | Server replies |
|------|--------------|----------------|
| 1 | `0x0059` SessionReady | `0x0059` with a build date string |
| 2 | `0x0001` LoginPC: 40 bytes, `{user[20], pass[20]}` DES-CBC with Verant's key as key and IV | `0x0004` LoginAccepted with `"LS#<id>"`, or `0x0002` ClientError with text |
| 3 | `0x0052` LoginBanner | `0x0052`: 4 bytes, then the banner text |
| 4 | `0x0046` ServerListRequest | `0x0046`: `u16 count, pad[2], u8 showcount`, then per world `name\0 ip\0` and 13 bytes of flags |
| 5 | `0x0047` PlayEverquestRequest with the world IP string | `0x0047`: 17 bytes, the 10-character key at offset 1 |

The DES is built in (`core/des.cpp`). It was checked against OpenSSL and a real login.

**World** (port 9000):

| Step | Client sends | Server replies |
|------|--------------|----------------|
| 1 | `0x1858` SendLoginInfo: 200 bytes, `"LS#id\0key\0"`, zoning at 188, `0xc3` at 196 | `0x41c3` LogServer, `0x1007` ApproveWorld, `0x8001` EnterWorld, `0x41d8` ExpansionInfo, `0x4047` SendCharInfo (`CharacterSelect_Struct`, 1620 bytes) |
| 2 | `0x8001` EnterWorld with `name\0` | `0x41dd` MOTD, `0x8009` SetChatServer, then `0x8004` ZoneServerInfo (`ip[128], u16 port`) or `0x8005` ZoneUnavail |

| 3 | `0x408b` ApproveName: 76 bytes, `name[64]`, race, class and deity as u32 (`SubmitNameToWorld` @0040c84f) | `0x408b`: 1 byte, 1 = approved |
| 4 | `0x4049` CharacterCreate: `CharCreate_Struct`, 8452 bytes (`FinalizeNewPCAndSendToWorld` @0040c966) | `0x4047` with the new list, or `0x408b` 0 |

A rejected world login gets no error packet. The server just drops the connection.
`ZoneServerInfo.port` is in network byte order.

**Zone** (the port from `ZoneServerInfo`), following `ZoneAuthenticate` @0054c80d, `GetZoneInfoFromNetwork`
@0053d026, `CEverQuest_EnterZone` @0053d2c4 and `CEverQuest::DoMainLoop` @0053df6e:

| Step | Client sends | Server replies |
|------|--------------|----------------|
| 1 | `0x41e8` DataRate (float, 5.0), then `0x4028` ZoneEntry: `crc32(name, 32)`, `name[64]` | `0x4036` PlayerProfile, `0x4028` ZoneEntry (our spawn), `0x415f` ZoneSpawns, inventory, time, weather |
| 2 | `0x405d` ReqNewZone with the name | `0x405b` NewZone (572 bytes) |
| 3 | `0x400a` ReqClientSpawn | doors, ground spawns, zone points, `0x40d8` SendExpZonein |
| 4 | `0x40d8` SendExpZonein | `0x40f5` SpawnAppearance type 0x10 (our spawn id), `0x40d8` again |
| 5 | `0x40f3` ClientUpdate (15-byte position) | the server completes the connect |

- **Profile and spawns:** PlayerProfile (8460 bytes) and ZoneSpawns (224 bytes per `Spawn_Struct`,
  also used for single new spawns) are deflated, then scrambled with 64-bit add/rotate passes
  (`EncryptProfilePacket` / `EncryptZoneSpawnPacket` in EQMacEmu). `core/zone_session.cpp` undoes
  them, matching TAKP-YewV4's decryptors.
- **Positions:** x and y are whole units and z is in tenths. `0x409f` MobUpdate batches up to 33
  15-byte updates after a u32 count.
- **Chat:** `0x4107` ChannelMessage is 136 bytes plus the text, and the client sends `strlen + 141`:
  language u16 @0x80, channel @0x82, the speaker's skill in the language @0x86. What we send is in
  `CEverQuest_GetCurrentLanguage`'s language (the chat window's +0x188, an index into the languages
  we know, which `CChatWindow::WndNotification` copies to `DAT_0079859a` as it sends; out of range
  it's -1), at our skill in it less `Drunkness >> 2` (no less than 0; a GM's 100).
- **Languages** (`frontend/babel.*`): `msg_new_text` (@004e25a1), English only, for any channel
  but 6 and 14 and not as a GM, runs `SpeakBabel` (@00505cfd) by the speaker's skill and the bad
  word filter (`DAT_00798b24`, /filter badword: 0 on), then `HearBabel` (@005063a9) by ours.
  `HandleWorldMessage`'s OP_Emote (0x4015) and 0x4243 (which EQMacEmu doesn't send) run
  `SpeakBabel` in language 0 with skill 100: the bad word filter alone, with nothing else changed
  (no roll beats 100), and the text untouched with the filter off. With
  the skill under 100 or the filter on, `SpeakBabel` first turns non-letters that would run into a
  word into spaces (an apostrophe, one before a space, a digit beside another and the 16th of a run
  are kept), then goes word by word (`CEverQuest_GrabFirstWord`, 15 characters at most, an item
  tag whole): a bad word (`BadWord` @00505b7f: any of `bad_word_class("word")`'s 20 within it,
  lower cased) becomes random letters with the filter on; otherwise a word of 7 letters at most
  whose roll (`number_percent`) beats the skill is swapped (I, I' and my to me; let's and we'll to
  we; they'll to them; it's and its to it; went to "did go"; a, am, an, to, or, do, the, and, are,
  was, has, were and that dropped; 20 over the skill, of and is dropped, his to him, best to "more
  better"), and each letter, on a roll over 40 and a second over 5 and over the skill + 10,
  becomes a random vowel for a vowel or consonant for a consonant (more than 30 over the skill, any
  of `'`'..'y'`), or a space inside a word on 99 or 100. The words are joined by spaces, the text's
  last character kept if it isn't a letter or digit, and the first letter capitalized, so with the
  filter on even a full-skill line comes out tidied. `HearBabel` does the letter changes alone
  (on a roll of 51 or more) by our skill, only under 100 and when `OP_LogServer` +16 (Gibberish,
  `DAT_0079976c`) is set, never inside an item tag. The letter tests are the CRT's `isalpha` and
  `isdigit` (ctype masks 0x103 and 4, which TAKP's list names `UTF8_convertToUTF16` and
  `isAlphaNumeric`). /language (@004fd44a): "help" (eqstr 13300) lists the languages we know under
  13260 as `%d - %s`; a number picks one for the active chat window (13261 out of range); then
  13262 "Current Language is %1. (%2)", all in 0x111. The new UI's /language doesn't keep it.
- **Chat font and paging:** `CChatWindow::SetChatFont` (@00414b55) puts the output in
  `CXWndManager`'s font 0..6, parsed again and scrolled to the bottom; /chatfontsize (@004fdb25)
  sets the active window's, or prints 13270 into it. `CChatManager` keeps it as [ChatManager]
  `ChatWindow<n>_FontStyle` in the UI ini. ExecuteCmd 0x55 and 0x56 (Chat text, page up and down)
  scroll the active window by its output's height less 8 (`ScrollChatWindowUp` and `Down`).
- **Server messages:** `0x4236` FormattedMessage carries an `eqstr_en.txt` id and NUL-separated
  arguments.
- **Camping:** `CEverQuest_Camp` (@00530c7b, from /camp, the Actions window's Camp and a hot button)
  does nothing while frozen (stance 102); a camp already running is called off ("You abandon your
  preparations to camp.", 12290); mesmerized (SPA 31) says 12368, not sitting (stance 110) 12291, on
  a horse 12292; else it sends `0x4207`, sets `CampingInProgress` to now + 30 s and says 12293, all in
  color 0x111. /camp (@004fd311) sets `DAT_007f95bc` first: 1 for "desk" (13258), 2 for "server"
  (13259), their first 4 letters in any case, else 0; `0x4207` carries it as a u32 when it isn't 0
  (EQMacEmu reads no body), and calling a camp off sets it to 0. Any `ChangeStance` of ours calls the camp off with 12290, and `DoPassageOfTime` calls
  it off with 12683 once we aren't sitting, and says 12684 ("It will take about %1 more seconds...")
  each time the whole seconds left reach a multiple of 5 (25, 20, 15, 10, 5): the camp starts from
  the frame's cached time (`_DAT_0079873c + 30000`) and the check reads a fresh `EqGetTime`, so
  the first pass is under 30 and says nothing after 12293. Ours counts the seconds from a
  millisecond later for the same, as its one clock can read the same millisecond as /camp's. Nothing is sent when a
  camp is called off. While it runs, `IsOkToTransact`, trades, loot and the world's right clicks
  are refused. Ours: `FrontEnd::StartCamp` and `CampPassageOfTime`; the session stays `InZone`
  through the timer (`ZoneSession::Camp`, `CancelCamp`, `CampRemainingMs`) and is `Camping` once
  `OP_Logout` is out. On the wire: `0x4207` Camp, then `0x4150` Logout 30 seconds later (the server's camp timer), and
  `0x4159` LogoutReply. Right after `OP_Logout`, `DoMainLoop`'s way out (`DAT_00799777`) sends
  `OP_SaveOnZoneReq` and `OP_DeleteSpawn` for us alive. `DoMainLoop` then ends with 0xcb, a plain
  camp, back to character select (`CEverQuest::ProcessGame` @00543cb9 sends world 0x40d9), or with
  `DAT_007f95bc` 1 or 2 with 0xca, the game ending (GameState 0xff; both alike in this eqgame).
  For either, before the connection closes `ProcessGame` ("Cleaning up groups") clears the group selection and invitation, calls
  `CEverQuest_Disband` (`OP_GroupDisband` with our name, grouped or not), and in a raid
  `SetTargetRaidPlayer(0)` and `RemoveRaidMember` (`OP_RaidInvite` 5 with our name twice), then
  `ResetRaid`. `ZoneSession` keeps the session open after LogoutReply for these (`FinishLogout`, or
  the next `Pump`, closes it).

**Chat server** (EQMacEmu's UCS, `core/chat_session.*` and `frontend/chat_server.cpp`). The chat
channels, /chat and its commands go to a server of their own, which world names as we enter it
(each zone change too): `0x8009` SetChatServer, `"host,port,shortname.character,key"` (the key is
the mail key world stores for the character and our address, which UCS checks). EQMacEmu's world
sends it only while UCS is connected to it, with `[server] ucs` from `eqemu_config.json` (host
default `eqchat.eqemulator.net`, port 7778); the Gnomebrew server sends a local (LAN) client
`[server.world] localaddress` instead, as it does the zone address. `HandleWorldMessage` splits it with
`ChannelServerApi_GetNextField` (@0049ce9f) and calls `CEverQuest::ChatServerConnect` (@00524cae):
an existing connection to the same host and port that's logged in is kept (the player and key
aren't compared), anything else is replaced by a new `ChannelServerApi` (@0049c3cf), and
`bJoinedChannel` cleared. `@00524e0e` (Ghidra's `CChatManager::Deactivate`) deletes it as
`DoCharacterSelection` starts (and in `~CDisplay`, `~CEverQuest`).

- **Transport:** not RDP but SOE's UdpLibrary, linked into eqgame (`UdpLibrary_*`, `@005511ec`..
  `@00555184`); EQMacEmu's `server/common/net/reliable_stream_connection.cpp` is its server side.
  Packets start with 0 and an opcode, or are application data (a non-zero first byte).
  `OP_SessionRequest` `00 01 {u32 version 2, u32 connect code (rand() << 16 | rand()), u32 512}`
  big-endian, sent again every 5 s (the parameters' +0x54) until `OP_SessionResponse` `00 02 {u32
  code, u32 key, u8 CRC bytes, u8 pass 1, u8 pass 2, u32 max packet}`, given up on after 30 s.
  After it every packet but those two (and 0x1d, 0x1e) carries the CRC: CRC-32 over the key's four
  bytes (low first), then the packet, its low CRC bytes big-endian at the end. Encoding passes: 4
  XOR (each four bytes against the previous four sent, the key first), 1 zlib; UCS uses none.
  Reliable data on channel 1: `00 09 {u16 seq}` and fragments `00 0d {u16 seq}` (the first with
  `u32` the whole size), acked with `00 15 {u16 seq}` (all up to it) or `00 11` (that one, out of
  order); 0x03 holds several packets, each after a length byte; 0x19 application packets the same
  way (0xff: a u16 length, 0xff 0xff 0xff a u32). `00 06` keepalive, `00 05 {u32 code}`
  disconnect, `00 1d` unreachable. `ChannelServerApi`'s parameters over
  `InitializeNetworkConnectionDefaults`': 3 connections, 16 KB buffers, packets held 20 ms (+0x2c)
  to go out together, a keepalive after 44 s of sending nothing (14.8 s with eqclient.ini's
  `ChatKeepAlive`, ours in Gnomebrew.ini's [Defaults]), channel 1 with 24 packets and 10000 bytes
  outstanding and 24 held out of order, resent after 125% of the ping + 200 ms. Its `GiveTime`
  (@0049ccb0) closes a connection that has heard nothing in 30 s (UCS keeps quiet ones alive every
  9 s).
- **Its packets:** a one-byte opcode (EQMacEmu's `chat_opcodes.conf`) and text. Ours: 1 once
  connected, `{u8 0 (the connect type), "shortname.character\0", "key\0"}`; 2 and a chat command
  (`ChannelServerApi::SendMessageA` @0049c658: `";join x"`, the `;` sent too, which UCS skips),
  sent at once. The server's, read by `ChannelManager_ProcessChannelCommand` (@0049c6c7), which
  takes our `shortname.` off the names it shows: 1 `{u8 logged in}`; 2 the channels we're on,
  `"a,b,c"` (the numbers /1../10 and the menus use); 3 `channel\0 sender\0 text\0` (channel ""
  for the server's own lines, `$name` for a tell); 4 and 5 `channel\0 name\0`, someone joined
  or left a channel we're on; 6 `{u8 status} name`, a buddy (kept in a sorted list nothing reads,
  left out); 7 a message with data (nothing). UCS sends 0x15 for /ignore changes, which eqgame
  doesn't take. `GetStatus` (@0049c632): 1 logged in, 2 connecting, 3 connected, 0 none.
- **What CEverQuest does with it** (its handlers at vtable 0x5e8d74 +0..+0x18; +0, +8, +0x14 and
  +0x18 are empty): `ChatServerGiveTime` (@00524885) runs from `DoMainLoop` each frame: the
  connection's work, the join and leave lines a second after the last, and once logged in
  `[Defaults] ChannelAutoJoin` (`*NONE*` none) sent as `";join <it>"` after "Autojoining
  channels..." (0x122), once. `CshOnMessage` (@00524b2c) prints a message: a channel's `"%s tells
  %s:%d, '%s'"` (sender, channel, its number from 1) in 0x123 + its number, ours `"You tell
  %s:%d, '%s'"` in 0x13b + it, a line without a sender as it is; the server's own lines as they
  are in 0x122; a tell to us `"%s told you, '%s'"` (its sender on the tell list, a `.` in front
  when it has none), `"You told %s, '%s'"` / `"%s told %s, '%s'"`, a channel we're not on
  `"%s tells #%s, '%s'"`, all 0x122; anyone ignored left out. `ChatServerNotificationAdd`
  (@0052498e) gathers the same person's joins (or leaves), up to 11, into one line that
  `ChatServerNotificationFlush` (@00524a34) prints, `"* %s has entered channel "` (or `"has left
  channel "`) and `"%s:%d"` each (the number from 0 here), in 0x122.
- **The commands** (`ChatServerMessage` @00524de9: `SendMessageA` then `GiveTime`): /chat
  (`do_chat` @004f6439, and a line starting with `;`: a `;` in front if it has none,
  `DoPercentConvert`; nothing typed, 13065), /join (@00500106, `";join %s"`; nothing typed, three
  usage lines), /leave (`";leave"`, `";leave %s"`), /leaveall, /list, /announce (the same way),
  /1 to /10 (`_SendToChannel` @00500266, `";%d %s"`, `DoPercentConvert`; nothing typed, `"Usage:
  /%d <msg>"`), /autojoin (@0050008a: writes `ChannelAutoJoin` and says "Set channels to be
  joined at login.", or three usage lines), /afk (`";afk on silent"` or `";afk off silent"` after
  its line), /reply to a name with a `.` (`do_reply` @004f85c1: `";tell %s %s"`), and a chat
  window whose default channel is 19 (`"#<channel> <text>"`). `/channel chat <name>` sets the
  window's chat channel to the name's number on our list (-1 when we aren't on it). All 0x111 for
  the usage lines. Nothing is sent without a logged-in connection.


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
GPLv3-compatible), TinySoundFont and rdplib (MIT), minimp3 (CC0). Release zips carry them in `LICENSES/`.
