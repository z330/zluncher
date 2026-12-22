#!/usr/bin/env python3
"""Regenerates assets/covers: the box art names in each libretro-thumbnails repository.

ZLuncher matches normalized ROM names against these lists. The generator fetches
file names and symbolic link targets, without downloading the cover images.

    python3 -I tools/cover-index.py [work-dir]     (work-dir keeps the clones between runs)

One name per line, without ".png". "alias<TAB>name" is a symbolic link in the repository:
raw.githubusercontent.com serves the link's text instead of the image.
"""
import concurrent.futures
import pathlib
import subprocess
import sys
import tempfile
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET

REPOS = """Nintendo_-_Nintendo_Entertainment_System Nintendo_-_Super_Nintendo_Entertainment_System
Nintendo_-_Nintendo_64 Nintendo_-_Game_Boy Nintendo_-_Game_Boy_Color Nintendo_-_Game_Boy_Advance
Nintendo_-_Nintendo_DS Nintendo_-_Virtual_Boy Nintendo_-_Family_Computer_Disk_System Nintendo_-_GameCube Sony_-_PlayStation The_3DO_Company_-_3DO
Sega_-_Mega_Drive_-_Genesis Sega_-_Master_System_-_Mark_III Sega_-_Game_Gear Sega_-_Mega-CD_-_Sega_CD
Sega_-_32X Sega_-_SG-1000 Sega_-_Saturn FBNeo_-_Arcade_Games SNK_-_Neo_Geo SNK_-_Neo_Geo_Pocket
SNK_-_Neo_Geo_Pocket_Color NEC_-_PC_Engine_-_TurboGrafx_16 NEC_-_PC_Engine_SuperGrafx Atari_-_2600
Atari_-_7800 Atari_-_Lynx Bandai_-_WonderSwan Bandai_-_WonderSwan_Color GCE_-_Vectrex""".split()
FBNEO_DATS = ("https://raw.githubusercontent.com/libretro/FBNeo/master/dats/"
              "FinalBurn Neo (ClrMame Pro XML, Arcade only).dat",
              "https://raw.githubusercontent.com/libretro/FBNeo/master/dats/"
              "FinalBurn Neo (ClrMame Pro XML, Neogeo only).dat")
OUT = pathlib.Path(__file__).resolve().parent.parent / "assets" / "covers"


def git(repo, *args, data=None):
    return subprocess.run(["git", "-C", str(repo), *args], input=data, check=True, capture_output=True).stdout


def index(work, name):
    repo = work / name
    if not repo.is_dir():
        subprocess.run(["git", "clone", "-q", "--bare", "--depth", "1", "--filter=blob:none",
                        f"https://github.com/libretro-thumbnails/{name}", str(repo)], check=True)
    files, links = set(), {}
    for row in git(repo, "ls-tree", "-z", "HEAD:Named_Boxarts").split(b"\0"):
        if not row:
            continue
        meta, path = row.split(b"\t", 1)
        mode, _, sha = meta.decode().split()
        path = path.decode("utf-8", "replace")
        if not path.endswith(".png"):
            continue
        if mode == "120000":
            links[path[:-4]] = sha
        else:
            files.add(path[:-4])
    if links:
        shas = sorted(set(links.values()))
        git(repo, "fetch", "-q", "--depth", "1", "--filter=blob:none", "origin", "--stdin",
            data=("\n".join(shas) + "\n").encode())
        target = {s: git(repo, "cat-file", "blob", s).decode("utf-8", "replace") for s in shas}
        links = {k: target[v].removeprefix("./").removesuffix(".png") for k, v in links.items()}
    lines = sorted(files)
    for alias in sorted(links):
        name_, hops = links[alias], 0
        while name_ in links and hops < 5:
            name_, hops = links[name_], hops + 1
        if name_ in files:
            lines.append(f"{alias}\t{name_}")
    (OUT / f"{name}.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return f"{name}: {len(files)} images, {len(lines) - len(files)} links"


def arcade():
    names = {}
    for url in FBNEO_DATS:
        with urllib.request.urlopen(urllib.parse.quote(url, safe=":/"), timeout=60) as r:
            root = ET.fromstring(r.read())
        for game in root.iter("game"):
            names[game.get("name")] = " ".join((game.findtext("description") or "").split())
    (OUT / "arcade-names.txt").write_text("".join(f"{k}\t{v}\n" for k, v in sorted(names.items()) if v), encoding="utf-8")
    return f"arcade names: {len(names)}"


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp, concurrent.futures.ThreadPoolExecutor(8) as pool:
        work = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else pathlib.Path(tmp)
        jobs = [pool.submit(index, work, r) for r in REPOS] + [pool.submit(arcade)]
        for job in jobs:
            print(job.result())


main()
