# CLAUDE.md

Gnomebrew (this repo, in the `my-client` folder) is a from-scratch EQMac (TAKP-era) EverQuest client in C++20/CMake. It is ported from
the decompiled original (`eqgame.exe`, `eqmain.dll`, `eqgfx_dx8.dll` in
`../TAKP-Client-Underthehood/decomp`) and reads only assets from an EQ install
(`../TAKP-Client/TAKPv2-1`). It never loads or reads `eqgame.exe`: logic and tables the real client
keeps in its binary are ported into the source. Settings go only in `Gnomebrew.ini`, never
`eqclient.ini`.

- `eqclient_gui` (Windows only, built as `Gnomebrew.exe`): the real game, with the front end, character select and the
  3D zone.
- `eqclient` (Linux and Windows): a console client for testing against a server.
- `gnomebrew-bots` (Linux and Windows): runs the `bots/` library (headless characters that play beside you,
  `HeadlessClientBots.md`) from a console.
- `frontend_preview`, `scene_preview`, `sound_preview` (Linux): headless tools that drive the
  real code and write PNGs or WAVs.

`core/` (protocol, files, rules), `audio/` and `render/` are portable. `frontend/` is portable
except for `win32_*.cpp`.

`singleplayer/` is the launcher behind the start screen's SINGLE PLAYER button (its own
`README.md`): it downloads, sets up and runs the Gnomebrew-SinglePlayer-Server bundle
(`../my-eqmac-server`) on 127.0.0.1. Keep it self-contained: the front end sees only
`frontend/single_player_hooks.h`, and `win32_main.cpp` wires it in under `GNOMEBREW_SINGLE_PLAYER`.
The player picks the server release in SINGLE PLAYER's question (GitHub's list of the server repo's
releases); the one started is kept in `[SinglePlayer] Release`. `singleplayer/singleplayer.ini` only
says where the releases are. The start screen's
setup panel (`frontend/setup_panel.*`: the TAKP folder, required, and `[Login] Server`, which
CONNECT needs) is ours too.

## Build

Linux (console client and the preview tools), in `build/`:

```bash
cmake -S . -B build -G Ninja        # once
ninja -C build
```

Windows, cross-compiled on Linux with llvm-mingw (`../toolchains/llvm-mingw-*`), in `build-win/`:

```bash
tools/cross-check-windows.sh        # once: configures build-win/ with cmake/llvm-mingw.cmake
ninja -C build-win                  # Gnomebrew.exe, eqclient.exe
```

After any source change, build both, and run `ctest --test-dir build` (`parser_tests`; set
`MYCLIENT_EQDIR` to the EQ install's absolute path for the real-file checks too: ctest runs it in `build/`). The user tests by copying
`build-win/Gnomebrew.exe` to Windows, so tell them it's ready. Visual Studio 2022 also builds the folder directly on Windows.

## Headless testing

There's no GUI on Linux, so check changes with the tools (full flags and modes in `README.md`'s
Preview tools):

- **Live server:** `build/eqclient -u replaytest -p replaytest --char Replaytest --zone 30` logs in,
  enters the zone and camps out. In the zone, `--say`, `--cast`, `--move`, `--click-door`,
  `--click-link` and `--zone-to` exercise features. Reuse the `replaytest` account rather than
  making new ones. A killed run leaves the character linkdead for about 2 minutes (error 1018).
- **Record / replay:** `--record DIR` writes the zone session to a `.eqr` packet log.
  `build/frontend_preview ../TAKP-Client/TAKPv2-1 OUTDIR --replay FILE.eqr [SECONDS]` plays it back
  without a server through the real front end. It writes PNG snapshots and prints what the windows
  hold, which is how in-zone UI work is checked. Text is real (FreeType) when Arial or Liberation
  Sans is found (`MYCLIENT_FONT_DIR` or the system font folders), else boxes.
- **Front end against a server:** `build/frontend_preview EQDIR OUTDIR HOST:PORT USER PASS
  [charselect|create]`.
- **3D:** `build/scene_preview EQDIR OUT.png ...` renders character select, a free camera, or a
  character in a zone (spawns, doors, weather, spell effects, jumps, debug draws). Look at the PNG.
- **Sound:** `build/sound_preview EQDIR OUT.wav --zone NAME --at X Y Z ...` mixes and prints what
  plays.
- **Single player:** see `singleplayer/README.md`'s Testing: a bundle from the native build
  (`../my-eqmac-server/singleplayer/linux-test-bundle.sh`), fake releases of it
  (`linux-test-release.sh`, a `releases.json` of `file://` URLs), then
  `build/singleplayer/sp_check` (the launcher alone: the list, the plan, the steps; log in with
  `eqclient` meanwhile) or `build/frontend_preview EQDIR OUT --singleplayer PINS.ini ROOT` (the
  button, picking a release, through to character select). Same ports as the native server, so
  stop that first; loopback needs the sandbox off.

Pipe long runs through `stdbuf -oL` so output isn't lost on a timeout.

## Releases

`.github/workflows/release.yml`: a `v*` tag cross-compiles `Gnomebrew.exe` on GitHub's Linux runner
with the same pinned llvm-mingw, packages it with `tools/package-release.sh` (the exe,
`release/README.txt`, the libraries' `LICENSES/`; it refuses an exe needing a non-Windows DLL) and
publishes `Gnomebrew-<tag>-win64.zip` as the tag's release. Pushing the tag again replaces it.

## Docs

- `GameLogic.md` is the reference on how the original client works, as recovered from the
  decompile: game logic, formulas, file formats, packets, eqgame function names and addresses.
  Read the relevant section before porting something (its Contents lists them).
- `README.md` is building and usage: Layout, the `Gnomebrew.ini` keys, the console client's and
  preview tools' flags, plus **Custom changes** (what we do that eqgame doesn't, on any server), **Single player only**
  (what only a SINGLE PLAYER game has: bots, enhanced item info, the quest journal) and **Left out**
  (what eqgame does that we don't port). Check both before calling something a bug or a gap.
- Keep both current with the `update-readme` skill.
- `TODO.md` is what the client doesn't do yet. Keep it current with the `update-todo` skill.
