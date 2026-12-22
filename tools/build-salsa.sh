#!/usr/bin/env bash
# Builds Salsa64 and SalsaDS with the launch API into emulators/. Each uses its own Docker toolchain image:
# run tools/docker-image.sh in ../Salsa64 and then in ../salsads once. After this, run tools/emulator-manifest.py.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$(cd .. && pwd)"
mkdir -p emulators
( cd "$root/Salsa64" && tools/build.sh -j"${JOBS:-6}" frontend ) & a=$!
( cd "$root/salsads" && tools/build.sh -j"${JOBS:-6}" -C tests/phase4/nucleo-jit ) & b=$!
status=0
wait $a || { echo "build-salsa: Salsa64 failed" >&2; status=1; }
wait $b || { echo "build-salsa: SalsaDS failed" >&2; status=1; }
[ $status = 0 ] || exit 1
cp "$root/Salsa64/build/salsa64/salsa64.self" emulators/salsa64.self
cp "$root/salsads/build/salsads-nucleo-jit/salsads-nucleo-jit.self" emulators/salsads.self
ls -l emulators/salsa64.self emulators/salsads.self
