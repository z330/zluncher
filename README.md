# ZLuncher for PS3

Built by ZeeO. Title ID `ZLUN00001`. Requires webMAN MOD for network browsing and disc mounting.

## Testing 1.2.0

1. Enable HEN if needed. Install the numbered package from the PS3 system storage. Check the version in the lower right.
2. Navigate Emulators → Homebrew → webMAN → Settings and back. The wrench uses cached readings. Square queries connected drives. X opens controls.
3. Triangle → Sync library reads local folders, installed titles, compact webMAN XML, and network folders. Cover downloads continue in the background. Triangle can stop the cover job.
4. Select toggles Grid and Cover Flow. Left and Right slide between covers. Up and Down jump five places. X opens a title's details. Scroll with Up and Down. X again opens actions including screenshots for supported systems. Start launches.
5. Test the internal Animal Crossing copy in PlayCube first. For network games, ZLuncher copies just the selection and maps its directory to `/dev_usb007/GCISO`. Choose the title in PlayCube. Do not use a physical USB007 drive with this feature. Circle cancels a copy. Switching tabs stops a pending copy.

## ROMs and emulators

Put ROMs under `ROMS/<system>` on the HDD, a USB drive or a network share, then sync. Folder names such as `SNES`, `Mega Drive` or `Nintendo - Game Boy (Verified)` all work. A system's icon appears when it has games. Files in other folders are recognised by extension or header; the rest are under ROMs.

ZLuncher starts emulators from its own `USRDIR/cores`, where they do not touch an installed RetroArch, Salsa64 or SalsaDS. BIOS files go to `/dev_hdd0/game/ZLUN00001/USRDIR/system`; 3DO needs `panafz10.bin`. Settings and saves of the RetroArch cores are in `/dev_hdd0/home/<user>/zluncher`.

| System | Emulator |
| --- | --- |
| N64 | Salsa64 |
| DS | SalsaDS (`.nds` only, not archives) |
| Everything else | RetroArch cores from `../retroarch-ps3`, with the settings in `source/retro/core_settings.h` |

**Launch API.** An emulator is started with the game's path as its first argument and `--return=<path of ZLuncher.self>` as its second. It opens the game without its own menu and starts the `--return` program when the game ends, except after the PS button's Quit. The contract is in `../Salsa64/src/frontend/launcher_api.h`.

**Starting games.** Network ROMs are copied to the HDD first. Settings > Game cache sets how much each system and all of them together may use; the games played longest ago go first. Disc images are mounted by webMAN, PS1 discs (`PSXISO`) in the PS3's own PS1 emulator. Installed titles are started by webMAN from the XMB, because a program cannot start an NPDRM title. PS1, PS2 and PSP store titles start only from the XMB.

**webMAN settings.** Settings > webMAN reads webMAN's own `/setup.ps3` form and sends it back whole. A form that arrived incomplete cannot be saved, because webMAN clears every setting it is not sent.

**Building them:**

```bash
tools/build-cores.sh [system...]     # RetroArch cores, on the build desktop
tools/build-salsa.sh                 # Salsa64 and SalsaDS, in Docker
python3 -I tools/emulator-manifest.py [--base-url URL]
```

The manifest `assets/emulators.json` holds each file's size and SHA-256. The package carries the files built into `emulators/` (`make BUNDLE_EMULATORS=0` leaves them out). With a `--base-url`, or a folder set under Settings → Emulator downloads, the app downloads what the library needs after each sync.

**Return after disc games.** With this setting on, ZLuncher adds a marked block to webMAN MOD's `/dev_hdd0/ingame.bat` and `/dev_hdd0/onxmb.bat`. Turning it off removes only that block.

## Local files

The data directory is `/dev_hdd0/game/ZLUN00001/USRDIR/data`. The database is `zluncher.db`, settings are in `zluncher.json`, and the diagnostic log is `zluncher.log`. The default GameCube share is `/net0/GAMECUBE` under the key `gamecube_share`. The optional `enabled_mounts` array selects other roots. A local file under `/dev_hdd0/GCISO` takes precedence over an identically named network release.

Two workers store downloaded images in `Covers`. Screenshots are saved under `Screenshots`. Settings → Missing artwork changes the source for future requests. The image cache is budgeted at 24 MiB for 720p or 20 MiB for 1080p. This excludes other allocations such as compressed responses, decoder workspace and display buffers.

Network games are cached in separate folders under `PlayCube`. These copies use disk space until removed. After closing PlayCube and unmapping USB007, delete unwanted cached copies there if space is needed. Original network games are unchanged. The emulator's own language, save files and compatibility are independent of ZLuncher.

## Build and deploy

Run these commands from this directory.

```bash
tools/test-launcher.sh
JOBS=4 bash tools/build-ps3.sh pkg   # builds the toolchain image from tools/ps3-build.Dockerfile on first run
tools/upload-launcher.sh <ps3-ip>
```

The upload helper checks the staged icon and SFO version, uploads a versioned package to `/dev_hdd0/packages`, then compares a fresh download with the local bytes. Optional host capture tests use `ZLUNCHER_XML` and `ZLUNCHER_GC` paths to this console's mygames.xml and 613-file GameCube HTML listing.

## Push to the PS3 and debug on screen

A finished `pkg` build is queued and uploaded to `/dev_hdd0/packages/zluncher-dev.pkg`. If the PS3 is offline, stalled or running an app, it retries every minute. `PS3_PUSH=0` skips this and `PS3_INSTALL=1` also installs.

```bash
ps3ctl status            # console state and build queue
# ask the user to open the app or press buttons, then:
ps3ctl shot              # one small screenshot; open the path it prints
ps3ctl log zluncher --grep 'error|fail'
```

Read the log before taking screenshots, and never capture in a loop: it slows the console. Details: [ps3ctl](../ps3ctl/README.md).

## Sources

See LICENSE, NOTICE and licenses. Cover and screenshot providers include [Libretro Thumbnails](https://github.com/libretro-thumbnails) via GitHub or jsDelivr, [GameTDB](https://www.gametdb.com/) and local webMAN art. Availability depends on the exact filename or title ID.

The English metadata index uses [GameTDB GameCube](https://www.gametdb.com/Wii/Downloads), [GameTDB PS3](https://www.gametdb.com/PS3/Downloads) and [OpenVGDB v29](https://github.com/OpenVGDB/OpenVGDB/releases/tag/v29.0). To regenerate it, run `python3 tools/game-info.py gc.zip ps3.zip openvgdb.sqlite` with the English GameTDB databases including GameCube and the extracted OpenVGDB SQLite file. Title matching can group regional variants. Some games have no description.

## Library organization

ZLuncher 1.2.0 registers as an HDD game (HG) in the Game column. Recognized retail and PSN title IDs stay under PS3. Unknown installed PS3 IDs go to Homebrew, with known emulator IDs routed to Emulators. This is a classification heuristic, so a homebrew app using a retail ID can still appear under PS3. The database updates these categories when loaded. Missing art sorts after local art within each category. Press Select or choose the view in the Triangle menu. The view is stored in data/view.txt.

Afterglow uses the original fantasy preference key so the updated track plays with existing volume and enabled settings. Music can be changed or disabled in Look & sound.

### Mayonaise music

Version 1.2.1 streams a local stereo render of [Mayonaise (2) from FreeMIDI](https://freemidi.net/download3-16191-mayonaise-2-smashing-pumpkins). The audio is separate from the package. To reproduce the render and install it with webMAN FTP, run

```sh
fluidsynth -ni -q -g 0.45 -r 48000 -F song.wav -T wav -O float TimGM6mb.sf2 song.mid
ffmpeg -i song.wav -af volume=4dB master.wav
tools/import-mayonaise.sh master.wav <ps3-ip>
```

Restart ZLuncher after import. The launcher reads USRDIR/data/Music/Mayonaise.s16be at 48 kHz and uses Night Drive if the file is unavailable. Subsequent music selections override the initial default.
