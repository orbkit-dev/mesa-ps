# Sourced by the probes here: orbsdk's compiler, sysroot and link line.
#
# ORBSDK_ROOT is the orbsdk checkout (default: beside this repository). The link is orbsdk.pc from its
# sysroot, the same line cmake/orbsdk.cmake uses, placed after the program's objects.
#
# SPDX-License-Identifier: MIT
_tree="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
ORBSDK_ROOT="${ORBSDK_ROOT:-$(cd "${_tree}/.." && pwd)/orbsdk}"
[[ -f ${ORBSDK_ROOT}/scripts/env.sh ]] || { echo "no orbsdk at ${ORBSDK_ROOT}; set ORBSDK_ROOT" >&2; exit 2; }
# shellcheck source=/dev/null
source "${ORBSDK_ROOT}/scripts/env.sh"
[[ -f ${ORBSDK_SYSROOT}/.orbsdk-sysroot ]] || { echo "no orbsdk sysroot; run ${ORBSDK_ROOT}/scripts/build-sysroot.sh" >&2; exit 2; }
ORBSDK_CC="${ORBSDK_LLVM_BIN}/clang"
ORBSDK_CXX="${ORBSDK_LLVM_BIN}/clang++"
_pc() { PKG_CONFIG_LIBDIR="${ORBSDK_SYSROOT}/usr/lib/pkgconfig" PKG_CONFIG_SYSROOT_DIR= pkg-config "$@" orbsdk; }
read -r -a ORBSDK_CFLAGS <<<"--target=x86_64-unknown-freebsd11 --sysroot=${ORBSDK_SYSROOT} $(_pc --cflags)"
read -r -a ORBSDK_LIBS <<<"--target=x86_64-unknown-freebsd11 --sysroot=${ORBSDK_SYSROOT} $(_pc --libs)"
unset _tree
