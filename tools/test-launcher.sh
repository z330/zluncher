#!/usr/bin/env bash
# Builds and runs the launcher tests. Files compile in parallel.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
sources=(tests/launcher_runner.cpp tests/test_zluncher.cpp
  source/webman/{webman_parser,webman_client,webman_setup,rom_identify}.cpp source/db/game_db.cpp source/store/sfo.cpp
  source/retro/{retro_cores,emulator_store}.cpp
  source/core/{fs,usb_ext_none,text,log,json,i18n,sha256}.cpp source/net/url.cpp)
printf '%s\n' "${sources[@]}" | xargs -P "$(nproc)" -I{} sh -c \
  'g++ -std=c++17 -DLIB_HOST -DFAKE_WEB -O0 -I. -Isource -Itests -c "$1" -o "$2/$(basename "$1" .cpp).o"' _ {} "$out"
g++ "$out"/*.o -lpthread -o "$out/run"
"$out/run"
