# ZLuncher for PS3

Built by ZeeO. Title ID `ZLUN00001`. Requires webMAN MOD for network browsing and disc mounting.

## Testing 1.2.0

1. Enable HEN if needed. Install the numbered package from the PS3 system storage. Check the version in the lower right.
2. Navigate Emulators → Homebrew → webMAN → Settings and back. The wrench uses cached readings. Square queries connected drives. X opens controls.
3. Triangle → Sync library reads local folders, installed titles, compact webMAN XML, and network folders. Cover downloads continue in the background. Triangle can stop the cover job.
4. Select toggles Grid and Cover Flow. Left and Right slide between covers. Up and Down jump five places. X opens a title's details. Scroll with Up and Down. X again opens actions including screenshots for supported systems. Start launches.
5. Test the internal Animal Crossing copy in PlayCube first. For network games, ZLuncher copies just the selection and maps its directory to `/dev_usb007/GCISO`. Choose the title in PlayCube. Do not use a physical USB007 drive with this feature. Circle cancels a copy. Switching tabs stops a pending copy.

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
