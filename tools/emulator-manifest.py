#!/usr/bin/env python3
"""Writes assets/emulators.json, the list ZLuncher installs emulators from, out of the files in emulators/.

    python3 -I tools/emulator-manifest.py [--base-url URL]

--base-url is the folder the files are published in: a web address, or a path on the console such as
/net0/EMULATORS. Without it the address already in the list is kept.
"""
import argparse
import hashlib
import json
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIST = ROOT / "assets/emulators.json"
# The first emulator that lists a system is the one installed for it.
EMULATORS = [
    ("nestopia_libretro_ps3.SELF", "Nestopia UE", ["NES", "Famicom Disk System"]),
    ("snes9x2010_libretro_ps3.SELF", "Snes9x 2010", ["SNES"]),
    ("salsa64.self", "Salsa64", ["N64"]),
    ("salsads.self", "SalsaDS", ["NDS"]),
    ("gambatte_libretro_ps3.SELF", "Gambatte", ["GB", "GBC"]),
    ("mgba_libretro_ps3.SELF", "mGBA", ["GBA"]),
    ("mednafen_vb_libretro_ps3.SELF", "Beetle VB", ["Virtual Boy"]),
    ("genesis_plus_gx_libretro_ps3.SELF", "Genesis Plus GX",
     ["Genesis", "Sega CD", "Master System", "Game Gear", "SG-1000"]),
    ("picodrive_libretro_ps3.SELF", "PicoDrive", ["Sega 32X"]),
    ("opera_libretro_ps3.SELF", "Opera", ["3DO"]),
    ("fbneo_neogeo_libretro_ps3.SELF", "FinalBurn Neo (Neo Geo)", ["Neo Geo"]),
    ("fbalpha2012_libretro_ps3.SELF", "FB Alpha 2012", ["Arcade", "Neo Geo"]),
    ("mame2003_plus_libretro_ps3.SELF", "MAME 2003-Plus", ["Arcade"]),
    ("mednafen_pce_fast_libretro_ps3.SELF", "Beetle PCE Fast", ["PC Engine"]),
    ("mednafen_ngp_libretro_ps3.SELF", "Beetle NeoPop", ["Neo Geo Pocket"]),
    ("mednafen_wswan_libretro_ps3.SELF", "Beetle WonderSwan", ["WonderSwan"]),
    ("handy_libretro_ps3.SELF", "Handy", ["Atari Lynx"]),
    ("stella2014_libretro_ps3.SELF", "Stella 2014", ["Atari 2600"]),
    ("prosystem_libretro_ps3.SELF", "ProSystem", ["Atari 7800"]),
    ("vecx_libretro_ps3.SELF", "VecX", ["Vectrex"]),
]


def main():
    args = argparse.ArgumentParser()
    args.add_argument("--base-url")
    url = args.parse_args().base_url
    if url is None:
        url = json.loads(LIST.read_text())["base_url"] if LIST.exists() else ""
    entries = []
    for file, name, systems in EMULATORS:
        path = ROOT / "emulators" / file
        if not path.is_file():
            print(f"not built: {file}")
            continue
        data = path.read_bytes()
        entries.append({"file": file, "name": name, "systems": systems, "size": len(data),
                        "sha256": hashlib.sha256(data).hexdigest()})
    LIST.write_text(json.dumps({"base_url": url, "emulators": entries}, indent=1) + "\n")
    print(f"{len(entries)} emulators, {sum(e['size'] for e in entries) / 1e6:.0f} MB, source: {url or '(none)'}")


main()
