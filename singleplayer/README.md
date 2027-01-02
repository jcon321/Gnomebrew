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
| `singleplayer.ini` | Where the releases are (`[source]`: the GitHub repository, or a `releases_url`; the asset names) and the ports and names the bundle's config uses. Built into the exe (`pins.cpp.in`); a `singleplayer.ini` next to `Gnomebrew.exe` replaces it. No release is pinned: the player picks one |
| `launcher.*` | The work, on threads of its own: the release list and each release's `bundle-info.ini`, the plan text, then bundle, database, migrations, config, servers; stopping |
| `json.*` | A small JSON reader, for GitHub's release list |
| `platform.h`, `platform_win32.cpp` | Starting the programs hidden (`CREATE_NO_WINDOW`, a job object that kills them with Gnomebrew), stopping them with Ctrl+C (`AttachConsole`), WinHTTP (the list, `bundle-info.ini`, the zip), folders |
| `platform_posix.cpp` | The same on Linux, only for testing against the native server build; downloads through `curl` |
| `zip_reader.*`, `sha256.*` | Unpacking (core's `Inflate::Raw`, zip64, CRC checked, no paths out of the folder) and the download's hash |
| `frontend_hooks.*` | The launcher as `SinglePlayerHooks`, and loading the pins |
| `sp_check.cpp` | Linux tool: the launcher without the game |

## What it does

Everything lives in `singleplayer-data` next to `Gnomebrew.exe` (or `[SinglePlayer] Folder`, a
relative one from the exe's folder), so the whole game is one folder to move or delete:
`downloads/` (the zip, deleted once unpacked), `server/<tag>/` (the unpacked bundle; older tags
removed), `db/` (MariaDB's data: the world and the characters, kept), `runtime/` (the servers'
working folder: config, `logs/`, `shared/`) and `launcher.log`. On Windows, if that path isn't plain
ASCII (a folder with accented letters), its 8.3 short form is used instead, because the servers
and MariaDB open paths through ANSI calls. The folder has to be writable, so not under Program
Files.

The question (every time SINGLE PLAYER is clicked, unless its server is already up):
- The list: GitHub's `GET /repos/<repository>/releases` (no drafts; only releases with the zip,
  `<zip_prefix><tag><zip_suffix>`), newest first, plus any release unpacked here or the player's own
  that the list doesn't have (offline, or taken down). Each row: the tag, its date and the zip's
  size, marked "your release", "downloaded", "newest".
- Picked: the player's release (`[SinglePlayer] Release`) as it opens, or nothing the first time;
  a click picks another. A picked release's `bundle-info.ini` is read for its SHA-256 and its
  `[contents]` (each folder's files and bytes).
- The plan, for the picked release: the downloads (with sizes and where from), every file and
  folder made, changed or deleted in `singleplayer-data` (the release's folders one by one, the old
  release's folder, `db/`, `runtime/`, `launcher.log`) with sizes, the Gnomebrew.ini keys written,
  the programs and ports, and the totals (downloaded, added on disk, freed). `db/` and `runtime/`
  are as big as the release's `[installed]` says, or about 400 and 20 MB when it doesn't.
- OK is on once a release is picked and either unpacked here or its SHA-256 is known.

Then, on OK:

1. Refuse if the DB, world or login-for-world port is already taken.
2. The bundle: `BundleDir` as it is, or `server/<tag>/.complete`, or unpack `BundleFile`, or
   download the release's zip (through `downloads/<zip>.part`, which stays when a download stops and
   is gone on with, by an HTTP range, the next time), check it against `bundle-info.ini`'s SHA-256 (GitHub's own asset
   digest if that file couldn't be read), and unpack into `server/<tag>.partial`, then rename and
   remove the other `server/*` and `downloads/`. `bundle.ini` must say `format=1`. The release is now the player's
   (`[SinglePlayer] Release`, saved), and stays picked until they pick another, whatever's newer.
3. The database: the first time (no `db/gnomebrew-imported`), `mariadb-install-db` with a random
   root password (saved as `DbPassword`), then `peq` and the dump's `alkabor_`, `data_tables_`,
   `login_tables_`, `player_tables_` files in that order, then the marker. After that, only
   `mariadbd` on `127.0.0.1:<db_port>`, and `mariadb-upgrade` when it's a newer MariaDB than
   `db/gnomebrew-mariadb` says (or that's missing). A bundle without `mariadb-upgrade` skips it.
4. `sql/migrations/*.sql`, in name order, each once, recorded in `gnomebrew_migrations` (the same
   rule as the server repo's `sql/migrate.sh`).
5. `config/*` into `runtime/`, with `@BUNDLE@`, `@ZONE_EXE@`, `@DB_PORT@`, `@DB_PASSWORD@` and
   `@WORLD_KEY@` filled in, in the `.json` files. `[SinglePlayer] GM=1` turns `defaultstatus` from 0
   to 255, for the accounts the world makes from then on; those it has made already get their `status`
   set (255, or back to 0 when GM is off and it was 255): every account is the player's, one for each
   character. `[SinglePlayer] KeepItemsOnDeath=1` (the default) sets the rule
   `Character:DeathItemLossLevel` to 255 in each ruleset that has it, and adds it to `default` if
   missing: items and coin stay on you at any level, the corpse is naked (back to 10 when it's off
   and it was 255). The data bucket `gnomebrew-bots` is set to `1`, for the
   commands `/bot`'s bots send (the server's `quests/lua_modules/gnomebrew-bots`).
6. `shared_memory` (to the end), `loginserver` (waits for 5998), `world` (waits for 9000),
   `eqlaunch singleplayer` (its dynamic zones: 30, or 3 up to server v0.4). The first account's name
   (`singleplayer`) and the password every local account uses (random) are made then, and kept in
   Gnomebrew.ini.
7. Ready: the front end asks who to play. `Launcher::RefreshCharacters` reads, in the background,
   every login server account (`tblLoginServerAccounts`), the world's row for it (`account`, by
   `lsaccount_id`) and its character (`character_data`, not `is_deleted`, with its zone's long name),
   the last played first, and the first of `singleplayer`, `singleplayer2`... with no character, for
   New character. `UseAccount` keeps the one picked as `[SinglePlayer] Account`. The front end logs
   in to it on `127.0.0.1:6000` (a second time if the first only made the account; the world makes
   its row as it first logs in), waits for the world in the server list, and plays it. The world reads DOWN until
   eqlaunch's zones have reached it (world tells the login server every 15 s), so while it waits
   the front end asks for the list every 3 s (not eqmain's 60); after 90 s it says the world didn't
   come up. PLAY pressed by hand, or leaving server select, ends the wait.

Stopping, when Gnomebrew closes: Ctrl+C to `eqlaunch` (its zones share its console and get it
too; they save their players as they stop, and it waits up to 8 seconds for them), `world` and `loginserver`, each given 10 to 15 seconds before it's killed; then
`mariadb-admin shutdown`; then the job object takes anything left.

## Releasing a new server bundle

Tag the server repo (`vX.Y.Z`). Its workflow builds and publishes
`gnomebrew-sp-server-vX.Y.Z-win64.zip`, its `.sha256` and `bundle-info.ini` as the tag's release.
Nothing changes here: the next time a player opens the question it's in the list, marked
"newest". Players stay on their own release until they pick the new one; then it unpacks, the
database is kept and the new migrations are applied, and the old folder is removed.

## Testing on Linux

From the server repo, make a bundle out of the native build (symlinks, plus the system's MariaDB),
and, to test the release list, download, SHA-256 check and unpacking, fake releases of it (zips
with `bundle-info.ini` and a GitHub-style `releases.json` of `file://` URLs):

```bash
../my-eqmac-server/singleplayer/linux-test-bundle.sh /tmp/sp-bundle
../my-eqmac-server/singleplayer/linux-test-release.sh /tmp/sp-bundle /tmp/sp-releases v0.0.1 --no-maps
../my-eqmac-server/singleplayer/linux-test-release.sh /tmp/sp-bundle /tmp/sp-releases v0.0.2 --no-maps
printf '[source]\nreleases_url=file:///tmp/sp-releases/releases.json\n' > /tmp/sp-pins.ini

build/singleplayer/sp_check --pins /tmp/sp-pins.ini --root /tmp/sp-root --release v0.0.1 --hold 120
build/singleplayer/sp_check --pins /tmp/sp-pins.ini --root /tmp/sp-root --plan     # the question's text
build/singleplayer/sp_check --bundle-dir /tmp/sp-bundle --root /tmp/sp-root --hold 120
build/frontend_preview ../TAKP-Client/TAKPv2-1 OUT --singleplayer /tmp/sp-pins.ini /tmp/sp-root
```

`sp_check` prints the list, the plan, each step and the login, holds the server up (log in with
`build/eqclient -u singleplayer -p <password> --login 127.0.0.1:6000`), then stops it. Without
`--pins` it reads GitHub's real list. `frontend_preview --singleplayer` clicks through the real
front end (picking a release) to character select. Both keep their `[SinglePlayer]` settings in
`<root>/sp_check.ini`. The native server mustn't be running (same
ports). Loopback connections need the sandbox off when run from Claude Code.
