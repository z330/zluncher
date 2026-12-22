#!/usr/bin/env bash
# Builds the RetroArch cores ZLuncher starts, on the build desktop (../ps3ctl/README.md).
#   tools/build-cores.sh [SYSTEM...]     systems of ../retroarch-ps3/cores.txt, plus 3do
# The cores belong to ZLuncher's title ID and return to it when a game is closed
# (tools/retroarch-patches).
# Output: emulators/<core>_libretro_ps3.SELF, then run tools/emulator-manifest.py
set -euo pipefail
cd "$(dirname "$0")/.."
# user@address of the build desktop: PS3_BUILD_HOST, or the file .build-host (not in git).
host="${PS3_BUILD_HOST:-$(cat .build-host 2>/dev/null || true)}"
[ -n "$host" ] || { echo "build-cores: put user@address of the build desktop in .build-host" >&2; exit 2; }
opts=(-o BatchMode=yes -o ConnectTimeout=5 -o ServerAliveInterval=15)
src=../retroarch-ps3
work=ps3-build/cores
systems=("$@")
[ $# -gt 0 ] || systems=(nes snes gb gba virtualboy megadrive 32x neogeo arcade-fbneo arcade-mame ngp pce
  atari2600 atari7800 lynx wonderswan vectrex 3do)
for s in "${systems[@]}"; do [[ "$s" =~ ^[a-z0-9-]+$ ]] || { echo "odd system name: $s" >&2; exit 2; }; done

# One core per job: the ones source/webman/webman_parser.cpp and source/retro/retro_cores.cpp choose.
keep=" fceumm snes9x2010 gambatte mgba mednafen_vb genesis_plus_gx picodrive fbneo_neogeo fbalpha2012
  mame2003_plus mednafen_ngp mednafen_pce_fast stella2014 prosystem handy mednafen_wswan vecx opera "

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
rsync -a --exclude=/build --exclude=/dist --exclude=/.git "$src/" "$stage/"
sed -i -e 's/^NAME=.*/NAME=ZLuncher/' -e 's/^TITLE_ID=.*/TITLE_ID=ZLUN00001/' -e 's/^USER_DIR=.*/USER_DIR=zluncher/' \
  -e 's/^CONTENT_ID=.*/CONTENT_ID=UP0001-ZLUN00001_00-ZLUNCHERCORES001/' "$stage/versions.env"
grep -q '^3do ' "$stage/cores.txt" ||
  echo '3do 1 opera https://github.com/libretro/opera-libretro.git master ad9d717a44076282f059830ddf52f716bbd844d2 Makefile . THREADED_DSP=0' >> "$stage/cores.txt"

cp -R tools/core-patches/. "$stage/patches/cores/"
cp tools/retroarch-patches/*.patch "$stage/patches/retroarch/"
awk -v keep="$(echo $keep)" 'BEGIN { n = split(keep, k, " "); for (i = 1; i <= n; i++) want[k[i]] = 1 }
  /^#/ || NF < 4 || ($3 in want)' "$stage/cores.txt" > "$stage/cores.new" && mv "$stage/cores.new" "$stage/cores.txt"

export RSYNC_RSH="ssh ${opts[*]}"
ssh "${opts[@]}" "$host" "mkdir -p $work"
rsync -a --delete --exclude=/build --exclude=/dist "$stage/" "$host:$work/retroarch-ps3/"
# PSL1GHT's sprxlinker needs libelf's headers; the desktop has only the library.
rsync -a /usr/include/libelf.h /usr/include/gelf.h "$host:$work/hostdev-include/"
ssh "${opts[@]}" "$host" "set -e; cd $work
  mkdir -p hostdev-lib; ln -sfn /usr/lib/x86_64-linux-gnu/libelf.so.1 hostdev-lib/libelf.so
  export CPATH=\"\$PWD/hostdev-include\" LIBRARY_PATH=\"\$PWD/hostdev-lib\"
  [ -x toolchain/ps3dev/ppu/bin/ppu-gcc ] && [ -f toolchain/.ready ] || { rm -rf toolchain; bash retroarch-ps3/scripts/ci/setup-toolchain.sh \"\$PWD/toolchain\"; touch toolchain/.ready; }
  cd retroarch-ps3; PS3DEV=\"\$HOME/$work/toolchain/ps3dev\" JOBS=${REMOTE_JOBS:-32} nice -n 5 bash scripts/build.sh ${systems[*]}" || status=$?
# RetroArch's own package, made last, is not used here and needs systems left out above. What counts is
# that every system asked for has a core.
results="$(ssh "${opts[@]}" "$host" "cat $work/retroarch-ps3/dist/results.tsv")"
missing=0
for s in "${systems[@]}"; do
  grep -qP "^$s\t.*\tdefault$" <<< "$results" || { echo "build-cores: no core for $s (build status ${status:-0})" >&2; missing=1; }
done
mkdir -p emulators
wanted=()
for core in $keep; do wanted+=("--include=${core}_libretro_psl1ght.SELF"); done  # out/ may hold cores no longer used
rsync -a "${wanted[@]}" --exclude='*' "$host:$work/retroarch-ps3/build/out/" emulators/
for f in emulators/*_libretro_psl1ght.SELF; do
  [ -e "$f" ] && mv -f "$f" "${f%_psl1ght.SELF}_ps3.SELF"
done
ls -l emulators
exit $missing
