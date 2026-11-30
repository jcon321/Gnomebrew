# Single player launcher

What's behind the start screen's SINGLE PLAYER button: a private EQMacEmu server on this PC,
reachable from this PC only (127.0.0.1). The server side, meaning the server build, the bundle and
its layout, lives in the Gnomebrew-SinglePlayer-Server repo (`../my-eqmac-server` in this
workspace; its `singleplayer/README.md` is the bundle's contract). This folder is the client side.

It's self-contained so it can be lifted out. The front end only knows
`frontend/single_player_hooks.h`, and `frontend/win32_main.cpp` wires the launcher to it under
`GNOMEBREW_SINGLE_PLAYER`. Building with `-DGNOMEBREW_SINGLE_PLAYER=OFF`, or removing this folder and
its `add_subdirectory`, leaves the button off and changes nothing else.

## Files

| File | What |
|------|------|
| `singleplayer.ini` | The pins: which bundle release (tag, URL, SHA-256, sizes), and the ports and names its config uses. Built into the exe (`pins.cpp.in`); a `singleplayer.ini` next to `eqclient_gui.exe` replaces it |
| `launcher.*` | The work, on a thread of its own: bundle, database, migrations, config, servers; the plan text; stopping |
| `platform.h`, `platform_win32.cpp` | Starting the programs hidden (`CREATE_NO_WINDOW`, a job object that kills them with Gnomebrew), stopping them with Ctrl+C (`AttachConsole`), WinHTTP, folders |
| `platform_posix.cpp` | The same on Linux, only for testing against the native server build. No download |
| `zip_reader.*`, `sha256.*` | Unpacking (core's `Inflate::Raw`, zip64, CRC checked, no paths out of the folder) and the download's hash |
| `frontend_hooks.*` | The launcher as `SinglePlayerHooks`, and loading the pins |
| `sp_check.cpp` | Linux tool: the launcher without the game |

## What it does

Everything lives in `singleplayer-data` next to `eqclient_gui.exe` (or `[SinglePlayer] Folder`, a
relative one from the exe's folder), so the whole game is one folder to move or delete:
`downloads/` (the zip, deleted once unpacked), `server/<tag>/` (the unpacked bundle; older tags
removed), `db/` (MariaDB's data: the world and the characters, kept), `runtime/` (the servers'
working folder: config, `logs/`, `shared/`) and `launcher.log`. On Windows, if that path isn't plain
ASCII (a folder with accented letters), its 8.3 short form is used instead, because the servers
and MariaDB open paths through ANSI calls. The folder has to be writable, so not under Program
Files.

1. Refuse if the DB, world or login-for-world port is already taken.
2. The bundle: `BundleDir` as it is, or `server/<tag>/.complete`, or unpack `BundleFile`, or
   download the pinned URL, check its SHA-256, and unpack into `server/<tag>.partial`, then rename.
   `bundle.ini` must say `format=1`.
3. The database: the first time (no `db/gnomebrew-imported`), `mariadb-install-db` with a random
   root password (saved as `DbPassword`), then `peq` and the dump's `alkabor_`, `data_tables_`,
   `login_tables_`, `player_tables_` files in that order, then the marker. After that, only
   `mariadbd` on `127.0.0.1:<db_port>`.
4. `sql/migrations/*.sql`, in name order, each once, recorded in `gnomebrew_migrations` (the same
   rule as the server repo's `sql/migrate.sh`).
5. `config/*` into `runtime/`, with `@BUNDLE@`, `@ZONE_EXE@`, `@DB_PORT@`, `@DB_PASSWORD@` and
   `@WORLD_KEY@` filled in, in the `.json` files.
6. `shared_memory` (to the end), `loginserver` (waits for 5998), `world` (waits for 9000),
   `eqlaunch singleplayer` (three dynamic zones). The local account is made then (`singleplayer`,
   a random password, kept in my-client.ini).
7. Ready: the front end logs in to `127.0.0.1:6000` (a second time if the first only made the
   account), waits for the world in the server list, and plays it.

Stopping, when Gnomebrew closes: Ctrl+C to `eqlaunch` (its zones share its console and get it
too), `world` and `loginserver`, each given 10 to 15 seconds before it's killed; then
`mariadb-admin shutdown`; then the job object takes anything left.

## Releasing a new server bundle

1. Tag the server repo (`vX.Y.Z`). Its workflow builds and publishes
   `gnomebrew-sp-server-vX.Y.Z-win64.zip` and `.sha256`, and prints the sizes.
2. Here, set `[bundle] version`, `url`, `page`, `sha256`, `size` and `unpacked` in
   `singleplayer.ini`, and rebuild. Existing players get the new bundle on their next SINGLE
   PLAYER: it unpacks next to `db/`, applies the new migrations, and removes the old folder.

## Testing on Linux

From the server repo, make a bundle out of the native build (symlinks, plus the system's MariaDB):

```bash
../my-eqmac-server/singleplayer/linux-test-bundle.sh /tmp/sp-bundle
build/singleplayer/sp_check --bundle-dir /tmp/sp-bundle --root /tmp/sp-root --hold 120
build/frontend_preview ../TAKP-Client/TAKPv2-1 OUT --singleplayer /tmp/sp-bundle /tmp/sp-root
```

`sp_check` prints each step and the login, holds the server up (log in with `build/eqclient -u
singleplayer -p <password> --login 127.0.0.1:6000`), then stops it. `frontend_preview
--singleplayer` clicks through the real front end to character select. Both keep their
`[SinglePlayer]` settings in `<root>/sp_check.ini`. The native server mustn't be running (same
ports). Loopback connections need the sandbox off when run from Claude Code.
