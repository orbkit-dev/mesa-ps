#!/usr/bin/env bash
# Build glrun.c into a PS4 eboot.bin - the first OpenGL frame this port has ever attempted on hardware.
#
#   build-support/orbis/tools/glrun.sh <gl-build-dir> [out-dir] [source.c]      (orbsdk: tools/orbsdk.sh)
#
# SPDX-License-Identifier: MIT
#
# ⚠ THIS IS gllinkprobe.sh's LINK LINE PLUS A LOG CHANNEL: orbsdk's runtime/ps4-app, compiled here,
# which a program that goes on the console needs and a link probe does not.
#
# ⚠ NO vkloader THUNKS, AND THAT IS NOT AN OVERSIGHT. zink resolves the whole Vulkan API through
# vk_icdGetInstanceProcAddr, which is a definition inside libvulkan_radeon.a, so a GL title needs no
# generated thunks.
set -euo pipefail

# Portable file size. macOS stat has no -c: `stat: illegal option -- c`, and the message goes to
# stderr while the substitution yields the empty string, so the line still prints and reads as a
# successful step with a blank number. GNU first, BSD second; both are exact.
orbis_size() { stat -c%s "$1" 2>/dev/null || stat -f%z "$1"; }

BUILD="${1:?usage: glrun.sh <gl-build-dir> [out-dir] [source.c]}"
SRC="${3:-glrun.c}"
OUT_DIR="${2:-${BUILD}/${SRC%.c}}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TREE="$(cd "${ROOT}/../.." && pwd)"
# shellcheck source=orbsdk.sh
source "${ROOT}/tools/orbsdk.sh"
die() { echo "glrun: $*" >&2; exit 2; }
PS4APP="${ORBSDK_ROOT}/runtime/ps4-app/ps4_app.cpp"
[[ -f "${PS4APP}" ]] || die "no ${PS4APP}"

GALLIUM="$(echo "${BUILD}"/src/gallium/targets/dri/libgallium-*.a)"
for a in "${BUILD}/src/egl/libEGL.a" "${BUILD}/src/mesa/glapi/es2api/libGLESv2.a" \
      "${BUILD}/src/mesa/glapi/es1api/libGLESv1_CM.a" \
         "${GALLIUM}" "${BUILD}/src/amd/vulkan/libvulkan_radeon.a"; do
  [[ -f "${a}" ]] || die "no ${a} - build Mesa first (orbsdk: tools/orbis-portlib.sh build orbis-mesa)"
done
mkdir -p "${OUT_DIR}"

echo "== compile"
"${ORBSDK_CC}" "${ORBSDK_CFLAGS[@]}" -I"${TREE}/include" -O2 -c "${ROOT}/tools/${SRC}" -o "${OUT_DIR}/app.o"
STAMP="$(git -C "${TREE}" describe --tags --always --dirty 2> /dev/null || echo unknown)"
"${ORBSDK_CXX}" "${ORBSDK_CFLAGS[@]}" -include orbis_prefix.h -std=c++17 -O2 \
  -DPS4_APP_BUILD_STAMP="\"$(date -u '+%Y-%m-%d %H:%M') ${STAMP}\"" \
  -c "${PS4APP}" -o "${OUT_DIR}/ps4_app.o"

echo "== link"
"${ORBSDK_CC}" -Wl,--error-limit=0 -Wl,--allow-multiple-definition \
      "${OUT_DIR}/app.o" "${OUT_DIR}/ps4_app.o" \
      -Wl,--start-group \
      "${BUILD}/src/egl/libEGL.a" \
      "${BUILD}/src/mesa/glapi/es2api/libGLESv2.a" \
      "${BUILD}/src/mesa/glapi/es1api/libGLESv1_CM.a" \
      "${GALLIUM}" \
      -Wl,--whole-archive "${BUILD}/src/amd/vulkan/libvulkan_radeon.a" -Wl,--no-whole-archive \
      "${BUILD}"/subprojects/zlib-*/libz.a \
      -Wl,--end-group \
      "${ORBSDK_LIBS[@]}" -lSceGnmDriver -lSceVideoOut \
      -o "${OUT_DIR}/app.elf"

echo "== fself"
# ⚠ REMOVED FIRST, BECAUSE A STALE eboot.bin MADE THE CHECK BELOW LIE. create-fself writes nothing and
# exits non-zero when it cannot resolve a symbol; with a previous run's file still there, the existence
# test passed, the script reported success, and what went to the console was the last good build.
rm -f "${OUT_DIR}/eboot.bin"
case "$(uname -s)" in Darwin) FSELF="${ORBSDK_SDK}/bin/macos/create-fself-macos" ;; *) FSELF="${ORBSDK_SDK}/bin/linux/create-fself" ;; esac
OO_PS4_TOOLCHAIN="${ORBSDK_SDK}" "${FSELF}" \
  -in="${OUT_DIR}/app.elf" -out="${OUT_DIR}/app.oelf" \
  --eboot "${OUT_DIR}/eboot.bin" --paid 0x3800000000000011 > /dev/null

[[ -f "${OUT_DIR}/eboot.bin" ]] || die "create-fself produced no eboot.bin"

echo "${SRC%.c}: eboot.bin is $(orbis_size "${OUT_DIR}/eboot.bin") bytes  (stamp ${STAMP})"
echo "       (linker output was $(orbis_size "${OUT_DIR}/app.elf") bytes of plain ELF)"
echo "       log    -> klog and /data/orbis-<app>.log; ${ORBSDK_ROOT}/tools/logs.sh fetches it"
echo "       next: ${ORBSDK_ROOT}/tools/make-pkg.sh --eboot ${OUT_DIR}/eboot.bin --out-dir ${OUT_DIR}/pkg ..."
