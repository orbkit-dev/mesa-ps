#!/usr/bin/env bash
# Link a minimal PS4 executable against the built RADV archive.
#
#   tools/linkprobe.sh <build-dir> [out]      (orbsdk: tools/orbsdk.sh)
#
# WHY THIS IS A BUILD STEP. The archive being self-contained was an assumption for as long as the build
# stopped at `ar`, and two measurements of it disagreed - the shared-library link said three undefined
# symbols, `nm` over the archive suggested 244 more. Linking settles it, and settling it once is worth
# less than keeping it settled: the 21 symbols this probe found the first time (zlib and libelf, both the
# HOST's, reached through meson's cmake fallback and lld's default library paths) were invisible to a
# configure that reported success.
set -euo pipefail

# Portable file size. macOS stat has no -c: `stat: illegal option -- c`, and the message goes to
# stderr while the substitution yields the empty string, so the line still prints and reads as a
# successful step with a blank number. GNU first, BSD second; both are exact.
orbis_size() { stat -c%s "$1" 2>/dev/null || stat -f%z "$1"; }

BUILD="${1:?usage: linkprobe.sh <build-dir> [out]}"
OUT="${2:-${BUILD}/linkprobe.elf}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=orbsdk.sh
source "${ROOT}/tools/orbsdk.sh"

# The link line is a title's: orbsdk's whole-archive corrections and liborbis are on it, which is
# where util/os_misc.c's orbis_sysconf comes from.
A="${BUILD}/src/amd/vulkan/libvulkan_radeon.a"
[[ -f "${A}" ]] || { echo "linkprobe: no ${A}" >&2; exit 2; }

"${ORBSDK_CC}" "${ORBSDK_CFLAGS[@]}" -c "${ROOT}/tools/linkprobe.c" -o "${BUILD}/linkprobe.o"
"${ORBSDK_CC}" -Wl,--error-limit=0 "${BUILD}/linkprobe.o" \
      -Wl,--whole-archive "${A}" -Wl,--no-whole-archive "${BUILD}"/subprojects/zlib-*/libz.a \
      "${ORBSDK_LIBS[@]}" -lSceGnmDriver -lSceVideoOut \
      -o "${OUT}"
echo "linkprobe: linked $(orbis_size "${OUT}") bytes -> ${OUT}"
