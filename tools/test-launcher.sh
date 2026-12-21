#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp)
trap 'rm -f "$out"' EXIT
g++ -std=c++17 -DLIB_HOST -O0 -I. -Isource -Itests tests/launcher_runner.cpp tests/test_zluncher.cpp \
  source/webman/{webman_parser,webman_client}.cpp source/db/game_db.cpp source/store/sfo.cpp \
  source/core/{fs,usb_ext_none,text,log,json,i18n}.cpp source/net/url.cpp -lpthread -o "$out"
"$out"
