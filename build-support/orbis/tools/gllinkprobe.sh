#!/usr/bin/env bash
# Link a minimal PS4 executable against the built OpenGL ES stack.
#
#   tools/gllinkprobe.sh <build-dir> [out]
#
# WHY THIS IS A SEPARATE PROBE. linkprobe.sh links libvulkan_radeon.a alone, which is the shape a title
# that uses Vulkan directly has. The GL stack is four archives that only make sense together -
# libEGL.a, libGLESv2.a, libgallium-<ver>.a (zink + the mesa state tracker + the DRI frontend) and the
# driver underneath them - and the interesting failures are BETWEEN them: a DRI entry point that
# with_dri2 dropped, an entry-point library still expecting a shared glapi, an EGL platform whose
# implementation was never compiled. None of those are visible from `ar`.
set -euo pipefail

# Portable file size. macOS stat has no -c: `stat: illegal option -- c`, and the message goes to
# stderr while the substitution yields the empty string, so the line still prints and reads as a
# successful step with a blank number. GNU first, BSD second; both are exact.
orbis_size() { stat -c%s "$1" 2>/dev/null || stat -f%z "$1"; }

BUILD="${1:?usage: gllinkprobe.sh <build-dir> [out]}"
OUT="${2:-${BUILD}/gllinkprobe.elf}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TREE="$(cd "${ROOT}/../.." && pwd)"
# shellcheck source=orbsdk.sh
source "${ROOT}/tools/orbsdk.sh"

GALLIUM="$(echo "${BUILD}"/src/gallium/targets/dri/libgallium-*.a)"
for a in "${BUILD}/src/egl/libEGL.a" "${BUILD}/src/mesa/glapi/es2api/libGLESv2.a" \
      "${BUILD}/src/mesa/glapi/es1api/libGLESv1_CM.a" \
         "${GALLIUM}" "${BUILD}/src/amd/vulkan/libvulkan_radeon.a"; do
  [[ -f "${a}" ]] || { echo "gllinkprobe: no ${a}" >&2; exit 2; }
done

"${ORBSDK_CC}" "${ORBSDK_CFLAGS[@]}" -I"${TREE}/include" -c "${ROOT}/tools/glprobe.c" -o "${BUILD}/glprobe.o"
"${ORBSDK_CC}" -Wl,--error-limit=0 -Wl,--allow-multiple-definition \
      "${BUILD}/glprobe.o" \
      -Wl,--start-group \
      "${BUILD}/src/egl/libEGL.a" \
      "${BUILD}/src/mesa/glapi/es2api/libGLESv2.a" \
      "${BUILD}/src/mesa/glapi/es1api/libGLESv1_CM.a" \
      "${GALLIUM}" \
      -Wl,--whole-archive "${BUILD}/src/amd/vulkan/libvulkan_radeon.a" -Wl,--no-whole-archive \
      "${BUILD}"/subprojects/zlib-*/libz.a \
      -Wl,--end-group \
      "${ORBSDK_LIBS[@]}" -lSceGnmDriver -lSceVideoOut \
      -o "${OUT}"
echo "gllinkprobe: linked $(orbis_size "${OUT}") bytes -> ${OUT}"
