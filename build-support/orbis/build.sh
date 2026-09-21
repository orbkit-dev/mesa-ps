#!/usr/bin/env bash
# Cross-build this tree for the PS4 with orbsdk, and install it into orbsdk's portlibs prefix.
#
#   build-support/orbis/build.sh            (ORBSDK_ROOT: the orbsdk checkout, default beside this one)
#
# On the orbsdk branch the build is orbsdk's: ports/orbis-mesa.sh runs meson with this tree's
# options and a cross file generated from orbsdk's sysroot, then build-support/orbis/portlib installs
# the result, and tools/orbis-portlib.sh stamps it with the sysroot's ABI (orbsdk decision-17). The
# host builds (--host-too, --host-orbis, --regress, --mingw) stay on the orbis branch.
#
# SPDX-License-Identifier: MIT
set -euo pipefail
TREE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"
ORBSDK_ROOT="${ORBSDK_ROOT:-$(cd "${TREE}/.." && pwd -P)/orbsdk}"
[[ -x ${ORBSDK_ROOT}/tools/orbis-portlib.sh ]] || { echo "!! no orbsdk at ${ORBSDK_ROOT}; set ORBSDK_ROOT" >&2; exit 2; }
(( $# == 0 )) || { echo "!! no options on the orbsdk branch; see the header" >&2; exit 2; }
export ORBIS_MESA_SRC="${TREE}"
exec "${ORBSDK_ROOT}/tools/orbis-portlib.sh" build orbis-mesa
