#!/usr/bin/env bash

set -euo pipefail
cd "$(dirname "$0")/.."
PS3DK_REF="${PS3DK_REF:-$(sed -n 's/^ARG PS3DK_REF=//p' tools/ps3-build.Dockerfile)}"
IMAGE="${PS3_IMAGE:-zluncher-ps3-build:$PS3DK_REF}"
PLATFORM="${PS3_PLATFORM:-linux/amd64}"
[ "$PLATFORM" = linux/amd64 ] || SHADERS="${SHADERS:-prebuilt}"
TARGET="${1:-pkg}"
MAKE_TARGETS=("$TARGET")
[ "$TARGET" = pkg ] && MAKE_TARGETS=(all pkg)
PS3_BUILD="${PS3_BUILD:-auto}"
REMOTE_BUILD=../ps3ctl/remote-build.sh   # the 40-core desktop; PS3_BUILD=docker builds here instead

PS3DK_PREFIX="${PS3DK_PREFIX:-$HOME/.ps3dk/${PS3DK_TAG:-v0.36.0-fixes}/ps3dev}"
native_ready() {
  [ "$(uname -s)" = Darwin ] && [ -x "$PS3DK_PREFIX/ppu/bin/ppu-gcc" ] && [ -f "$PS3DK_PREFIX/zlun-portlibs/lib/libcurl.a" ]
}
[ "$TARGET" = update-shaders ] && [ "$PS3_BUILD" = auto ] && PS3_BUILD=docker
case "$PS3_BUILD" in
  auto)
    if native_ready; then PS3_BUILD=native
    elif [[ "$TARGET" = pkg || "$TARGET" = all ]] && [ "${SHADERS:-prebuilt}" = prebuilt ] && [ -x "$REMOTE_BUILD" ] && "$REMOTE_BUILD" check; then PS3_BUILD=remote
    else PS3_BUILD=docker; fi ;;
  remote) "$REMOTE_BUILD" check || { echo "build-ps3: the build host is not ready (../ps3ctl/README.md)" >&2; exit 2; } ;;
  native)
    [ "$TARGET" = update-shaders ] && { echo "build-ps3: update-shaders needs Cg, which only the Docker image has" >&2; exit 2; }
    native_ready || { echo "build-ps3: no PS3DK with our libraries at $PS3DK_PREFIX (docs/DEVELOPMENT.md, PS3 build)" >&2; exit 2; } ;;
  docker) ;;
  *) echo "build-ps3: PS3_BUILD must be auto, remote, native or docker" >&2; exit 2 ;;
esac

if [ "$PS3_BUILD" = native ]; then
  JOBS="${JOBS:-$(sysctl -n hw.ncpu)}"
  command -v gmake >/dev/null || { echo "build-ps3: the native build needs GNU make 4: brew install make" >&2; exit 2; }
  echo "build-ps3: native PS3DK ($PS3DK_PREFIX)"
  run_make() {
    PS3DEV="$PS3DK_PREFIX" PSL1GHT="$PS3DK_PREFIX/ps3dk" PS3DK="$PS3DK_PREFIX/ps3dk" \
      PPU_PREFIX="$PS3DK_PREFIX/ppu" SPU_PREFIX="$PS3DK_PREFIX/spu" \
      PATH="$PS3DK_PREFIX/bin:$PS3DK_PREFIX/ppu/bin:$PS3DK_PREFIX/spu/bin:$PATH" \
      gmake -f Makefile.ps3 -j"$JOBS" SHADERS=prebuilt PORTLIBS="$PS3DK_PREFIX/zlun-portlibs" \
      ${DEBUG_LOG:+DEBUG_LOG="$DEBUG_LOG"} "${MAKE_TARGETS[@]}"
  }
elif [ "$PS3_BUILD" = remote ]; then
  echo "build-ps3: remote build host"
  run_make() { "$REMOTE_BUILD" . "${MAKE_TARGETS[@]}"; }
else
JOBS="${JOBS:-4}"
if [ -z "${PS3_IMAGE:-}" ] && ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  echo "Building the image $IMAGE (once; builds PS3DK from source, about an hour)"
  docker build --platform "$PLATFORM" --build-arg PS3DK_REF="$PS3DK_REF" \
    -f tools/ps3-build.Dockerfile -t "$IMAGE" tools
fi
BUILD_NAME="ps3-build-$$-$RANDOM"
trap 'docker rm -f "$BUILD_NAME" >/dev/null 2>&1' EXIT
trap 'exit 130' INT TERM HUP
run_make() {
  docker run --rm --init --name "$BUILD_NAME" --platform "$PLATFORM" \
    --mount "type=bind,source=$(pwd),target=/build" \
    -w /build "$IMAGE" timeout "${BUILD_TIMEOUT:-1800}" \
    make -f Makefile.ps3 -j"$JOBS" ${DEBUG_LOG:+DEBUG_LOG="$DEBUG_LOG"} PORTLIBS=/usr/local/ps3dev/zlun-portlibs ${SHADERS:+SHADERS="$SHADERS"} "${MAKE_TARGETS[@]}"
}
fi
case "$TARGET" in clean|update-shaders) run_make; exit ;; esac

# Queue the finished package for the PS3 (../ps3ctl/README.md). PS3_PUSH=0 skips it, PS3_INSTALL=1 also installs.
push_to_ps3() {
  [ "$TARGET" = pkg ] && [ "${PS3_PUSH:-1}" = 1 ] && [ -f ../ps3ctl/ps3ctl.py ] || return 0
  python3 ../ps3ctl/ps3ctl.py push zluncher $([ "${PS3_INSTALL:-0}" = 1 ] && echo --install) || echo "build-ps3: not on the PS3 yet; see ps3ctl queue" >&2
}

STAMP=build/ps3/.build-started
for round in 1 2 3; do
  mkdir -p build/ps3
  touch "$STAMP"
  run_make
  changed=()
  while IFS= read -r f; do
    [ -f "$f" ] && [ "$f" -nt "$STAMP" ] && changed+=("$f")
  done < <(git ls-files -co --exclude-standard source third_party Makefile.ps3 version.json 2>/dev/null)
  [ ${#changed[@]} -eq 0 ] && { push_to_ps3; exit 0; }
  echo "build-ps3: edited during the build: ${changed[*]}; building what depends on them again" >&2
  for f in "${changed[@]}"; do
    while IFS= read -r d; do rm -f "${d%.d}.o"; done < <(grep -rlF --include='*.d' "$f" build/ps3/obj 2>/dev/null || true)
  done
done
echo "build-ps3: files kept changing during three builds; the result may mix old and new code" >&2
exit 1
