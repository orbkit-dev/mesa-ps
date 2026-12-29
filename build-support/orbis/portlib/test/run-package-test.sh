#!/usr/bin/env bash
# Installs the package into an empty prefix, and there builds a project that knows nothing about this checkout.
#
#   ORBSDK_ROOT=<orbsdk> ORBIS_MESA_BUILD=<meson build> build-support/orbis/portlib/test/run-package-test.sh
#
# ORBSDK_TARGET=prospero tests the package for the PlayStation 5. WORKDIR=<dir> keeps what it makes.
#
# SPDX-License-Identifier: MIT
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
PORTLIB="$(cd "$HERE/.." && pwd -P)"
MESASRC="$(cd "$PORTLIB/../../.." && pwd -P)"

: "${ORBSDK_ROOT:?set ORBSDK_ROOT to an orbsdk checkout}"
TOOLCHAIN="$ORBSDK_ROOT/cmake/orbsdk.cmake"
[ -f "$TOOLCHAIN" ] || { echo "no toolchain file at $TOOLCHAIN" >&2; exit 1; }
MESABUILD="${ORBIS_MESA_BUILD:-$MESASRC/build-orbis}"

WORKDIR="${WORKDIR:-$(mktemp -d)}"
mkdir -p "$WORKDIR"
PREFIX="$WORKDIR/prefix"
case "${ORBSDK_TARGET:-orbis}" in
  prospero) SYSTEM_LIBS="-lSceAgc -lSceAgcDriver -lSceVideoOut" ;;
  *)        SYSTEM_LIBS="-lSceGnmDriver -lSceVideoOut" ;;
esac
fail=0
say(){ printf '== %s\n' "$*"; }
bad(){ printf '!! %s\n' "$*" >&2; fail=1; }

say "1. install into $PREFIX"
cmake -S "$PORTLIB" -B "$WORKDIR/build" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
      -DORBIS_MESA_BUILD="$MESABUILD" -DCMAKE_INSTALL_PREFIX="$PREFIX" \
      >"$WORKDIR/configure.log" 2>&1 \
  || { tail -20 "$WORKDIR/configure.log" >&2; echo "configure of portlib/ failed" >&2; exit 1; }
cmake --install "$WORKDIR/build" >"$WORKDIR/install.log" 2>&1 \
  || { tail -20 "$WORKDIR/install.log" >&2; echo "install failed" >&2; exit 1; }

GALLIUM_NAME="$(cd "$PREFIX/lib" && echo libgallium-*.a)"
for f in lib/libEGL.a lib/libGLESv2.a lib/libGLESv1_CM.a lib/libvulkan_radeon.a "lib/$GALLIUM_NAME" \
         lib/cmake/OrbisMesa/OrbisMesaConfig.cmake lib/cmake/OrbisMesa/OrbisMesaConfigVersion.cmake \
         lib/pkgconfig/orbis-mesa-gl.pc lib/pkgconfig/orbis-mesa-vulkan.pc lib/pkgconfig/egl.pc \
         lib/pkgconfig/glesv2.pc lib/pkgconfig/glesv1_cm.pc \
         include/EGL/egl.h include/GLES2/gl2.h include/GLES/gl.h include/vulkan/vulkan_core.h \
         share/licenses/orbis-mesa/MIT; do
  [ -e "$PREFIX/$f" ] || bad "the package is missing $f"
done

if [ -f "$PREFIX/lib/libz.a" ]; then
  for f in include/zlib.h include/zconf.h lib/cmake/ZLIB/ZLIBConfig.cmake \
           lib/cmake/ZLIB/ZLIBConfigVersion.cmake lib/pkgconfig/zlib.pc \
           share/licenses/zlib/LICENSE; do
    [ -e "$PREFIX/$f" ] || bad "lib/libz.a is installed and $f is not - that is the half-package"
  done
  if [ -e "$PREFIX/lib/libmesa_zlib.a" ]; then
    bad "both lib/libz.a and lib/libmesa_zlib.a are installed - two copies of one archive, so the Mesa group and ZLIB::ZLIB would each name a different one and they would drift"
  fi
fi

say "2. the installed package must not mention $MESASRC"
if grep -rl --binary-files=without-match "$MESASRC" "$PREFIX/lib/cmake" "$PREFIX/lib/pkgconfig" 2>/dev/null | grep -q .; then
  grep -rn --binary-files=without-match "$MESASRC" "$PREFIX/lib/cmake" "$PREFIX/lib/pkgconfig" 2>/dev/null | head -5 >&2
  bad "a package file points back into the checkout: it would resolve on this machine only"
fi

say "3. build the consumer from a copy outside the checkout"
CONSUMER="$WORKDIR/stranger"
rm -rf "$CONSUMER"; mkdir -p "$CONSUMER"
cp "$HERE/package-consumer/CMakeLists.txt" "$HERE"/package-consumer/main_*.c "$CONSUMER/"
sed 's/#.*//' "$CONSUMER/CMakeLists.txt" > "$WORKDIR/consumer-code-only.cmake"
for forbidden in -- start-group whole-archive libEGL.a libgallium ORBIS_MESA_BUILD add_subdirectory; do
  [ "$forbidden" = "--" ] && continue
  if grep -q -- "$forbidden" "$WORKDIR/consumer-code-only.cmake"; then
    bad "the consumer's CMakeLists.txt contains '$forbidden' outside a comment - it must name nothing but find_package"
  fi
done
cmake -S "$CONSUMER" -B "$WORKDIR/consumer-build" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
      -DORBSDK_PORTLIBS="$PREFIX" \
      >"$WORKDIR/consumer-configure.log" 2>&1 \
  || { tail -30 "$WORKDIR/consumer-configure.log" >&2; bad "find_package(OrbisMesa) failed"; }
grep -E "^-- consumer:" "$WORKDIR/consumer-configure.log" || true
cmake --build "$WORKDIR/consumer-build" -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)" \
      >"$WORKDIR/consumer-build.log" 2>&1 \
  || { tail -40 "$WORKDIR/consumer-build.log" >&2; bad "the consumer did not compile and link"; }
EXES="consumer_gl consumer_egl consumer_glesv2 consumer_vars consumer_vk consumer_both consumer_both_rev"
if [ -f "$PREFIX/lib/libz.a" ]; then
  EXES="$EXES consumer_zlib consumer_zlib_pkg consumer_gl_zlib"
fi
for exe in $EXES; do
  if [ -f "$WORKDIR/consumer-build/$exe" ]; then
    printf '   %-18s %s bytes\n' "$exe" "$(stat -c%s "$WORKDIR/consumer-build/$exe" 2>/dev/null || stat -f%z "$WORKDIR/consumer-build/$exe")"
  else
    bad "$exe was not produced"
  fi
done

say "4. what the link line and the executables say"
LINKTXT="$WORKDIR/consumer-build/CMakeFiles/consumer_gl.dir/link.txt"
if [ -f "$LINKTXT" ]; then
  for want in -- '--start-group' '--end-group' '--whole-archive' '--no-whole-archive' \
              "$PREFIX/lib/libEGL.a" "$PREFIX/lib/libvulkan_radeon.a" $SYSTEM_LIBS; do
    [ "$want" = "--" ] && continue
    grep -q -- "$want" "$LINKTXT" || bad "the generated link line has no $want - the package's group did not travel"
  done
  obj_at="$(awk '{ print index($0, "main_gl.c.obj") }' "$LINKTXT")"
  grp_at="$(awk '{ print index($0, "--start-group") }' "$LINKTXT")"
  if [ "$obj_at" -gt 0 ] && [ "$grp_at" -gt 0 ] && [ "$grp_at" -lt "$obj_at" ]; then
    bad "the archive group is at offset $grp_at, before main_gl.c.obj at $obj_at - it belongs after the objects"
  fi
  [ "$(grep -c -- '--start-group' "$LINKTXT")" = 1 ] \
    || bad "--start-group appears more than once on the link line: nested groups are not allowed"
else
  bad "no $LINKTXT to read the group back from"
fi

if command -v llvm-nm >/dev/null; then
  for exe in consumer_gl consumer_vk consumer_gl_zlib; do
    [ -f "$WORKDIR/consumer-build/$exe" ] || continue
    u="$(llvm-nm -u "$WORKDIR/consumer-build/$exe" 2>/dev/null | awk '{print $NF}' | grep -cE '^(vk_tramp_|egl|gl[A-Z])' || true)"
    printf '   %-18s undefined egl*/gl[A-Z]*/vk_tramp_*: %s\n' "$exe" "$u"
    [ "$u" = 0 ] || bad "$exe has $u undefined GL/EGL symbols - the group did not resolve"
  done
  defined_in(){
    local exe="$1" sym="$2" list="$WORKDIR/$(basename "$1").defined"
    [ -s "$list" ] || llvm-nm --defined-only "$exe" 2>/dev/null | awk '{print $NF}' | LC_ALL=C sort -u > "$list"
    grep -qx "$sym" "$list"
  }
  for sym in eglGetDisplay eglInitialize eglSwapBuffers glClear glGetString glLoadIdentity; do
    defined_in "$WORKDIR/consumer-build/consumer_gl" "$sym" \
      || bad "consumer_gl does not DEFINE $sym - its archive member was never fetched"
  done
  for sym in vk_icdGetInstanceProcAddr vk_icdNegotiateLoaderICDInterfaceVersion; do
    defined_in "$WORKDIR/consumer-build/consumer_vk" "$sym" \
      || bad "consumer_vk does not DEFINE $sym"
  done
  for exe in consumer_both consumer_both_rev; do
    defined_in "$WORKDIR/consumer-build/$exe" vk_common_GetPhysicalDeviceProperties2 \
      || bad "$exe does not DEFINE vk_common_GetPhysicalDeviceProperties2 - RADV was not force-loaded"
  done
  for exe in consumer_gl consumer_vk; do
    [ -f "$WORKDIR/consumer-build/$exe" ] || continue
    defined_in "$WORKDIR/consumer-build/$exe" vk_common_GetPhysicalDeviceProperties2 \
      || bad "$exe does not define vk_common_GetPhysicalDeviceProperties2 - --whole-archive did not reach the ICD"
  done
  for exe in consumer_zlib_pkg; do
    [ -f "$WORKDIR/consumer-build/$exe" ] || continue
    for sym in compress2 deflateEnd; do
      defined_in "$WORKDIR/consumer-build/$exe" "$sym" \
        || bad "$exe does not DEFINE $sym - find_package(ZLIB) configured and the archive never reached the link"
    done
  done
else
  echo "   llvm-nm absent; skipped the symbol checks"
fi

if grep -rqs --binary-files=without-match "$PREFIX/include/EGL/egl.h" "$WORKDIR/consumer-build"; then
  echo "   EGL/egl.h resolved to $PREFIX/include/EGL/egl.h"
else
  bad "the consumer did not compile $PREFIX/include/EGL/egl.h - the package's include dir lost to the SDK's Piglet headers"
fi
SYSROOT_EGL="${ORBSDK_SYSROOT:-$ORBSDK_ROOT/build/sysroot}/usr/include/EGL/egl.h"
if grep -rqs --binary-files=without-match "$SYSROOT_EGL" "$WORKDIR/consumer-build"; then
  bad "the consumer compiled the sysroot's $SYSROOT_EGL - that is Piglet's EGL, not Mesa's"
fi

say "5. pkg-config, with PKG_CONFIG_LIBDIR pointed at the prefix"
if command -v pkg-config >/dev/null; then
  export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
  for pc in orbis-mesa-gl orbis-mesa-vulkan egl glesv2 glesv1_cm; do
    pkg-config --exists "$pc" || bad "pkg-config cannot see $pc"
  done
  gl_libs="$(pkg-config --libs orbis-mesa-gl)"
  printf '   orbis-mesa-gl --libs: %s\n' "$gl_libs"
  for want in -- '--start-group' '--end-group' '--whole-archive' libEGL.a libvulkan_radeon.a; do
    [ "$want" = "--" ] && continue
    case "$gl_libs" in *"$want"*) ;; *) bad "orbis-mesa-gl.pc Libs has no $want" ;; esac
  done
  case "$gl_libs" in *"$PREFIX"*) ;; *) bad "orbis-mesa-gl.pc Libs does not resolve into $PREFIX" ;; esac
  egl_cflags="$(pkg-config --cflags egl)"
  printf '   egl --cflags: %s\n' "$egl_cflags"
  case "$egl_cflags" in *"$PREFIX"*include*) ;; *) bad "egl.pc Cflags does not resolve into $PREFIX (Requires: orbis-mesa-gl did not propagate)" ;; esac
  both="$(pkg-config --libs egl glesv2 glesv1_cm)"
  n="$(printf '%s\n' "$both" | tr ' ' '\n' | grep -c -- '--start-group' || true)"
  printf '   --libs egl glesv2 glesv1_cm: %s occurrence(s) of --start-group\n' "$n"
  [ "$n" = 1 ] || bad "asking for three of the aliases printed the group $n times, not once"

  if [ -f "$PREFIX/lib/pkgconfig/zlib.pc" ]; then
    pkg-config --exists zlib || bad "pkg-config cannot see zlib"
    z_libs="$(pkg-config --libs zlib)"
    z_ver="$(pkg-config --modversion zlib)"
    printf '   zlib %s --libs: %s\n' "$z_ver" "$z_libs"
    case "$z_libs" in *-lz*) ;; *) bad "zlib.pc Libs has no -lz" ;; esac
    case "$z_libs" in *"$PREFIX"*) ;; *) bad "zlib.pc Libs does not resolve into $PREFIX" ;; esac
    hdr_ver="$(sed -n 's/^#define ZLIB_VERSION "\([^"]*\)".*/\1/p' "$PREFIX/include/zlib.h" | head -1)"
    [ "$z_ver" = "$hdr_ver" ] \
      || bad "zlib.pc says $z_ver and the installed zlib.h says $hdr_ver"
  fi
else
  echo "   pkg-config absent; skipped"
fi

if [ "$fail" = 0 ]; then
  echo "== PASS ($WORKDIR)"
else
  echo "== FAIL ($WORKDIR)" >&2
fi
exit "$fail"
