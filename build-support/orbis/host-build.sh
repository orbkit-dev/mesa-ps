#!/usr/bin/env bash
# Build this driver, with the console's own arm, as an ordinary x86_64 Linux ICD and run the probes.
#
#   build-support/orbis/host-build.sh [--build <dir>] [--logs <dir>] [--jobs <n>] [--no-build] [--gate-test] [--record]
#
# Needs nix with flakes. No GPU, display or console: submission is stubbed out on a host build.
# Exits non-zero when a probe exits non-zero, times out, or writes FAILED to its log, and when a command
# stream, a shader or radeon_info differs from reference/. --record writes reference/ instead of comparing.
#
# SPDX-License-Identifier: MIT
set -euo pipefail

NIXPKGS="github:NixOS/nixpkgs/${NIXPKGS_REV:-dc6ea0273c338051f4e9a3cbfc6f6525e1a04aa0}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
TREE="$(cd "${ROOT}/../.." && pwd -P)"
BUILD=""
LOGS=""
JOBS=8
DO_BUILD=yes
GATE_TEST=no
RECORD=no

die() { echo "!! $*" >&2; exit 2; }

ARGS=("$@")
while (( $# )); do
  case "$1" in
    --build) BUILD="$2"; shift 2 ;;
    --logs) LOGS="$2"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    --no-build) DO_BUILD=no; shift ;;
    --gate-test) GATE_TEST=yes; shift ;;
    --record) RECORD=yes; shift ;;
    *) die "unknown argument: $1" ;;
  esac
done
BUILD="${BUILD:-${TREE}/build-hostorbis}"
REFERENCE="${ROOT}/reference"
LOGS="${LOGS:-${BUILD}/probe-logs}"

failed_lines() { grep -w 'FAILED' "$1" || true; }

# One probe: its whole output goes to a file, and its verdict to another, so probes can run side by side.
probe() {
  local name="$1" rc=0 bad=0; shift
  timeout 120 "$@" > "${LOGS}/${name}.log" 2>&1 || rc=$?
  bad="$(failed_lines "${LOGS}/${name}.log" | wc -l)"
  echo "${rc} ${bad}" > "${LOGS}/${name}.verdict"
}

# Reads the verdicts of the named probes. A missing verdict is a failure.
report() {
  local name rc bad failed=0
  for name in "$@"; do
    rc=missing; bad=0
    [[ -f "${LOGS}/${name}.verdict" ]] && read -r rc bad < "${LOGS}/${name}.verdict"
    if [[ "${rc}" == 0 && "${bad}" == 0 ]]; then
      echo "   ok   ${name}"
    else
      echo "   FAIL ${name}: exit ${rc}, ${bad} FAILED line(s) - ${LOGS}/${name}.log"
      failed_lines "${LOGS}/${name}.log" 2> /dev/null | head -3 | cut -c1-200 | sed 's/^/          /' || true
      failed=1
    fi
  done
  return "${failed}"
}

# Compares, or records, one probe's streams or radeon_info. Prints the start of any difference.
reference() {
  local name="$1" kind="$2" new="${LOGS}/$1.ref" old="${REFERENCE}/$1.txt"
  if ! python3 "${ROOT}/tools/streamref.py" "${kind}" "${LOGS}/${name}.log" > "${new}"; then
    echo "   FAIL ${name}: no usable dump in its log"; return 1
  fi
  if [[ "${RECORD}" == yes ]]; then
    mkdir -p "${REFERENCE}"; cp "${new}" "${old}"; echo "   recorded ${name}"; return 0
  fi
  if [[ ! -f "${old}" ]]; then echo "   FAIL ${name}: no reference recorded"; return 1; fi
  if diff -U1 "${old}" "${new}" > "${LOGS}/${name}.diff"; then
    echo "   same ${name}"
  else
    echo "   DIFF ${name}: $(grep -c '^[-+][^-+]' "${LOGS}/${name}.diff") line(s) - ${LOGS}/${name}.diff"
    sed -n '3,10p' "${LOGS}/${name}.diff" | cut -c1-160 | sed 's/^/          /'
    return 1
  fi
}

if [[ "${GATE_TEST}" == yes ]]; then
  LOGS="$(mktemp -d)"
  trap 'rm -rf "${LOGS}"' EXIT
  probe good echo fine
  probe exits sh -c 'exit 3'
  probe says sh -c 'echo "self-test: FAILED - on purpose"'
  report good > /dev/null || die "gate test: a clean probe was rejected"
  for bad in exits says absent; do
    if report "${bad}" > /dev/null; then die "gate test: '${bad}' was accepted"; fi
  done
  # The same reference path with a made-up stream: one register write, then the same with another value.
  REFERENCE="${LOGS}/reference"
  fake() {
    printf '%s\n' "radv/console: submission 1: 3 dwords" "radv/console:   0000: c0016900 00000208 $1 " \
      "ACO shader stage: test" "s_endpgm" > "${LOGS}/fake.log"
  }
  fake 00000000
  RECORD=yes reference fake stream > /dev/null || die "gate test: could not record"
  reference fake stream > /dev/null || die "gate test: an equal stream was rejected"
  fake 00000001
  if reference fake stream > /dev/null; then die "gate test: a changed register was accepted"; fi
  : > "${LOGS}/fake.log"
  if reference fake stream > /dev/null 2>&1; then die "gate test: an empty log was accepted"; fi
  echo "== gate test passed: exit codes, FAILED lines, missing verdicts, changed and empty streams are all caught"
  exit 0
fi

[[ "$(uname -s)-$(uname -m)" == Linux-x86_64 ]] || die "this build runs on x86_64 Linux only"
if [[ -z "${ORBIS_HOST_SHELL:-}" ]]; then
  export ORBIS_HOST_SHELL=1
  exec nix develop "${NIXPKGS}#mesa" --command "${BASH_SOURCE[0]}" "${ARGS[@]}"
fi

mkdir -p "${LOGS}"
rm -f "${LOGS}"/*.{log,verdict,ref,diff}

if [[ "${DO_BUILD}" == yes ]]; then
  echo "== configure"
  SETUP=()
  [[ -f "${BUILD}/build.ninja" ]] && SETUP=(--reconfigure)
  # platforms=console selects our winsys arm; it says nothing about the toolchain.
  # b_lundef=false: zink calls RADV's vk_icdGetInstanceProcAddr directly, because a console title links both.
  # Here they are two shared objects, so the symbol stays open; the check after the build allows only that one.
  meson setup "${BUILD}" "${TREE}" "${SETUP[@]}" \
    -Dplatforms=console -Dvulkan-drivers=amd -Dgallium-drivers=zink \
    -Dopengl=true -Dgles1=enabled -Dgles2=enabled -Degl=enabled \
    -Dglx=disabled -Dgbm=disabled -Dglvnd=disabled -Dvideo-codecs= -Dllvm=disabled \
    -Dxmlconfig=disabled -Dzlib=disabled -Dshader-cache=disabled \
    -Dbuild-tests=true -Dbuildtype=debugoptimized -Db_lundef=false > "${LOGS}/configure.txt" 2>&1 \
    || { tail -30 "${LOGS}/configure.txt"; die "configure failed"; }
  echo "== build"
  ninja -C "${BUILD}" -j "${JOBS}" -k 0 > "${LOGS}/build.txt" 2>&1 \
    || { grep -E '^FAILED:|error:' "${LOGS}/build.txt" | head -40; die "build failed - ${LOGS}/build.txt"; }
fi

# Symbols that nothing provides. `ldd -r` resolves each object against its own dependencies.
echo "== undefined symbols"
for so in "${BUILD}"/src/amd/vulkan/libvulkan_radeon.so "${BUILD}"/src/gallium/targets/dri/libgallium-*.so; do
  [[ -f "${so}" ]] || die "not built: ${so}"
  OPEN="$(ldd -r "${so}" 2>&1 | sed -n 's/^undefined symbol: \([^[:space:]]*\).*/\1/p' | grep -vx vk_icdGetInstanceProcAddr || true)"
  [[ -z "${OPEN}" ]] || die "undefined in ${so##*/}: $(echo ${OPEN} | cut -c1-400)"
done

ICD="${BUILD}/src/amd/vulkan/radeon_devenv_icd.x86_64.json"
[[ -f "${ICD}" ]] || die "no ICD at ${ICD}"

echo "== probes"
BIN="${LOGS}/bin" # beside the logs, so that runs with their own --logs can go side by side
mkdir -p "${BIN}"
LOADER="$(nix build --no-link --print-out-paths "${NIXPKGS}#vulkan-loader" | head -1)"
for p in infoprobe presentprobe; do
  cc -O1 -g -o "${BIN}/${p}" "${ROOT}/tools/${p}.c" -I"${ROOT}/tools" -I"${TREE}/include" \
    -L"${LOADER}/lib" -lvulkan -Wl,-rpath,"${LOADER}/lib"
done

SHADERS="${BIN}/stream_shaders.h"
: > "${SHADERS}"
for src in "${ROOT}"/tools/shaders/stream/*; do
  name="$(basename "${src}")"
  glslangValidator -V --quiet --vn "${name//./_}" -o "${BIN}/shader.h" "${src}" || die "shader ${name} does not compile"
  cat "${BIN}/shader.h" >> "${SHADERS}"
done
cc -O1 -g -Wall -o "${BIN}/streamprobe" "${ROOT}/tools/streamprobe.c" -I"${BIN}" -I"${TREE}/include" \
  -L"${LOADER}/lib" -lvulkan -Wl,-rpath,"${LOADER}/lib"
# The dri directory holds libgallium, which libEGL needs at run time.
cc -O1 -g -Wall -o "${BIN}/glframe" "${ROOT}/tools/glframe.c" -I"${TREE}/include" \
  -L"${BUILD}/src/egl" -lEGL -L"${BUILD}/src/mesa/glapi/es2api" -lGLESv2 \
  -Wl,--no-as-needed "${BUILD}/src/amd/vulkan/libvulkan_radeon.so" -Wl,--allow-shlib-undefined \
  -Wl,-rpath,"${BUILD}/src/egl:${BUILD}/src/mesa/glapi/es2api:${BUILD}/src/gallium/targets/dri:${BUILD}/src/amd/vulkan"

export VK_DRIVER_FILES="${ICD}" MESA_LOG_LEVEL=info
NAMES=(info create-device present create-destroy acquire-timeout)
probe info env RADV_DEBUG=info "${BIN}/infoprobe" &
probe create-device env RADV_DEBUG=startup "${BIN}/infoprobe" --create-device &
probe present "${BIN}/presentprobe" &
probe create-destroy "${BIN}/presentprobe" --create-destroy 8 --images 3 &
probe acquire-timeout "${BIN}/presentprobe" --acquire-timeout &
NAMES+=(console-memory console-submit)
probe console-memory "${BUILD}/src/amd/vulkan/winsys/console/radv_console_memory_test" &
probe console-submit "${BUILD}/src/amd/vulkan/winsys/console/radv_console_submit_test" &
wait

for c in draw dispatch indirect-draw indirect-dispatch geometry tessellation conditional image3d meta; do
  NAMES+=("stream-${c}")
  probe "stream-${c}" env RADV_CONSOLE_DUMP_STREAMS=1 RADV_DEBUG="asm$([[ ${c} != meta ]] || echo ,metashaders)" \
    "${BIN}/streamprobe" "${c}" &
done
NAMES+=(gl-frame)
# Zink compiles and submits on threads of its own, which moves shader addresses between runs. Switch that off.
probe gl-frame env RADV_CONSOLE_DUMP_STREAMS=1 RADV_DEBUG=asm ZINK_DEBUG=nobgc,flushsync mesa_glthread=false \
  "${BIN}/glframe" &
wait

# The same programs on the PlayStation 5's GPU.
for c in draw dispatch indirect-draw indirect-dispatch geometry tessellation conditional image3d meta; do
  NAMES+=("prospero-${c}")
  probe "prospero-${c}" env RADV_CONSOLE_GPU=prospero RADV_CONSOLE_DUMP_STREAMS=1 \
    RADV_DEBUG="asm$([[ ${c} != meta ]] || echo ,metashaders)" "${BIN}/streamprobe" "${c}" &
done
NAMES+=(prospero-info prospero-gl-frame prospero-present)
probe prospero-present env RADV_CONSOLE_GPU=prospero "${BIN}/presentprobe" &
probe prospero-info env RADV_CONSOLE_GPU=prospero RADV_DEBUG=info "${BIN}/infoprobe" --create-device &
probe prospero-gl-frame env RADV_CONSOLE_GPU=prospero RADV_CONSOLE_DUMP_STREAMS=1 RADV_DEBUG=asm \
  ZINK_DEBUG=nobgc,flushsync mesa_glthread=false "${BIN}/glframe" &
wait

FAILED=0
report "${NAMES[@]}" || FAILED=1

echo "== reference"
reference info info || FAILED=1
reference prospero-info info || FAILED=1
for name in "${NAMES[@]}"; do
  case "${name}" in prospero-info|prospero-present) ;; stream-*|prospero-*|gl-frame) reference "${name}" stream || FAILED=1 ;; esac
done

if (( FAILED )); then
  echo "== host build: FAILED"
  exit 1
fi
echo "== host build: every probe passed"
