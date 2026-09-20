#!/usr/bin/env bash
# Install the OrbisMesa portlib into a scratch prefix and build a stranger's project against it - out
# of a copy of package-consumer/ that sits outside this checkout, so nothing it compiles or links can
# reach Mesa's sources or its build tree.
#
#   ORBIS_KIT_DIR=<kit> OO_PS4_TOOLCHAIN=<sdk> ORBIS_COMPAT_DIR=<overlay> \
#     ORBIS_MESA_BUILD=<mesa>/build-orbis  build-support/orbis/portlib/test/run-package-test.sh
#
# Optional: WORKDIR=<dir> to keep the artefacts.
#
# ⚠ WHAT EACH STEP IS FOR, because a test that can see the build tree proves nothing:
#   1. install into a prefix that contains nothing else
#   2. grep the installed package for this checkout's path - a package file that still named
#      build-orbis would link the RIGHT archives for the WRONG reason, and it is invisible here while
#      the build tree is still on disk. It is not invisible to somebody who unpacks a bundle.
#   3. configure and build the consumer from a COPY, with only -DORBIS_PORTLIBS_DIR pointing at the
#      prefix. Its CMakeLists.txt contains no archive group, so if the package does not carry one
#      nothing links.
#   4. read the archive group back off the generated link line and off the linked executables, and
#      assert the two things a link that merely succeeded would not: that EGL/egl.h came out of the
#      prefix rather than out of the SDK's Piglet copy, and that no weakly-referenced vk_common_*
#      slot was left undefined - the --whole-archive failure that passed a probe and died on hardware.
#   5. read the .pc files back through pkg-config, including two names at once, which is where a
#      nested --start-group would surface.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
PORTLIB="$(cd "$HERE/.." && pwd -P)"
MESASRC="$(cd "$PORTLIB/../../.." && pwd -P)"

: "${ORBIS_KIT_DIR:?set ORBIS_KIT_DIR to an orbis-porting-kit checkout}"
TOOLCHAIN="$ORBIS_KIT_DIR/cmake/ps4-openorbis.cmake"
[ -f "$TOOLCHAIN" ] || { echo "no toolchain file at $TOOLCHAIN" >&2; exit 1; }
MESABUILD="${ORBIS_MESA_BUILD:-$MESASRC/build-orbis}"

WORKDIR="${WORKDIR:-$(mktemp -d)}"
mkdir -p "$WORKDIR"
PREFIX="$WORKDIR/prefix"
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

# ⚠ THE ZLIB PORTLIB IS FOUR FILES OR IT IS NOTHING, AND THAT IS WHY THEY ARE LISTED TOGETHER. The
# archive alone under the libz.a name is the half-package the old libmesa_zlib.a name existed to
# prevent: find_package(ZLIB) finds the library, misses the header and reports "missing:
# ZLIB_INCLUDE_DIR" about something we invented. zlib is conditional on Mesa's -Dshader-cache, so the
# list is checked only when the archive is there at all.
if [ -f "$PREFIX/lib/libz.a" ]; then
  for f in include/zlib.h include/zconf.h lib/cmake/ZLIB/ZLIBConfig.cmake \
           lib/cmake/ZLIB/ZLIBConfigVersion.cmake lib/pkgconfig/zlib.pc \
           share/licenses/zlib/LICENSE; do
    [ -e "$PREFIX/$f" ] || bad "lib/libz.a is installed and $f is not - that is the half-package"
  done
  # ⚠ WRITTEN AS AN if, NOT AS `[ -e x ] && bad ...`. This script runs under `set -e`, and a false
  # test at the end of a block is the block's exit status - the run would end here, silently, having
  # printed nothing. verify-sdk-bundle.sh carries the same warning over the same one-liner.
  if [ -e "$PREFIX/lib/libmesa_zlib.a" ]; then
    bad "both lib/libz.a and lib/libmesa_zlib.a are installed - two copies of one archive, so the Mesa group and ZLIB::ZLIB would each name a different one and they would drift"
  fi
fi

say "2. the installed package must not mention $MESASRC"
# ⚠ TEXT FILES ONLY. The archives themselves legitimately carry the build directory in their debug
# info and in __FILE__ strings; it is the PACKAGE FILES - the config file, the .pc files - that must
# resolve from their own location, which is what make-sdk-bundle.sh refuses a prefix for.
if grep -rl --binary-files=without-match "$MESASRC" "$PREFIX/lib/cmake" "$PREFIX/lib/pkgconfig" 2>/dev/null | grep -q .; then
  grep -rn --binary-files=without-match "$MESASRC" "$PREFIX/lib/cmake" "$PREFIX/lib/pkgconfig" 2>/dev/null | head -5 >&2
  bad "a package file points back into the checkout: it would resolve on this machine only"
fi

say "3. build the consumer from a copy outside the checkout"
CONSUMER="$WORKDIR/stranger"
rm -rf "$CONSUMER"; mkdir -p "$CONSUMER"
cp "$HERE/package-consumer/CMakeLists.txt" "$HERE"/package-consumer/main_*.c "$CONSUMER/"
# ⚠ AND THE COPY IS CHECKED FOR THE THING IT MUST NOT CONTAIN. If somebody ever "fixes" a failing
# consumer by pasting the group back in, this test would go green while proving the opposite of what
# it claims. RetroArch, sonic3air and gllinkprobe.sh all write those flags out by hand; the whole
# point of the package is that this file does not have to.
#
# ⚠ COMMENTS STRIPPED FIRST. The consumer's CMakeLists.txt explains at length which flags it must NOT
# contain, and naming them is how it explains it - so grepping the raw file fired on every one of its
# own warnings and reported five failures about a file that is correct.
sed 's/#.*//' "$CONSUMER/CMakeLists.txt" > "$WORKDIR/consumer-code-only.cmake"
for forbidden in -- start-group whole-archive libEGL.a libgallium ORBIS_MESA_BUILD add_subdirectory; do
  [ "$forbidden" = "--" ] && continue
  if grep -q -- "$forbidden" "$WORKDIR/consumer-code-only.cmake"; then
    bad "the consumer's CMakeLists.txt contains '$forbidden' outside a comment - it must name nothing but find_package"
  fi
done
cmake -S "$CONSUMER" -B "$WORKDIR/consumer-build" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
      -DORBIS_PORTLIBS_DIR="$PREFIX" \
      >"$WORKDIR/consumer-configure.log" 2>&1 \
  || { tail -30 "$WORKDIR/consumer-configure.log" >&2; bad "find_package(OrbisMesa) failed"; }
grep -E "^-- consumer:" "$WORKDIR/consumer-configure.log" || true
cmake --build "$WORKDIR/consumer-build" -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)" \
      >"$WORKDIR/consumer-build.log" 2>&1 \
  || { tail -40 "$WORKDIR/consumer-build.log" >&2; bad "the consumer did not compile and link"; }
EXES="consumer_gl consumer_egl consumer_glesv2 consumer_vars consumer_vk consumer_both consumer_both_rev"
# ⚠ THREE zlib CONSUMERS, AND THEY ANSWER THREE DIFFERENT QUESTIONS. consumer_zlib links
# OrbisMesa::zlib, the name sonic3air's _ps4 build was written against when it was the only one;
# consumer_zlib_pkg links ZLIB::ZLIB out of find_package(ZLIB), which is the portable spelling and
# the whole point of the portlib; consumer_gl_zlib links OrbisMesa::GL AND ZLIB::ZLIB, which puts one
# archive on the link line twice and is the shape a real game has.
# ⚠ AND `x=y && ...` IS AN if HERE FOR THE set -e REASON GIVEN ABOVE.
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
              "$PREFIX/lib/libEGL.a" "$PREFIX/lib/libvulkan_radeon.a" -lSceGnmDriver -lSceVideoOut; do
    [ "$want" = "--" ] && continue
    grep -q -- "$want" "$LINKTXT" || bad "the generated link line has no $want - the package's group did not travel"
  done
  # ⚠ THE GROUP MUST FOLLOW THE CONSUMER'S OWN OBJECT FILE. In INTERFACE_LINK_OPTIONS it would precede
  # it, which ld.lld tolerates only because it keeps archive symbols lazy for the whole link; GNU ld
  # does not. Checked by byte offset rather than by eye.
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
  # ⚠ NOT "ZERO UNDEFINED SYMBOLS", AND THE FIRST DRAFT OF THIS CHECK GOT IT WRONG. A correctly linked
  # executable on this target has about 500 undefined vk_common_* symbols: Mesa's dispatch tables
  # reference every entry point in the Vulkan spec weakly, and the ones RADV does not implement stay
  # undefined and resolve to NULL on purpose. Measured 2026-09-20: the SDL2 package test's own
  # consumer_static, which links and runs, has exactly 500 of them. Asserting zero would have failed a
  # package that is entirely correct and, worse, would have been "fixed" by weakening it.
  #
  # What separates a resolved group from an unresolved one is therefore two other things:
  #   * nothing undefined among egl*, gl[A-Z]* or vk_tramp_* - the baseline has 0 of each
  #   * the entry points the consumer actually calls are DEFINED in the executable, i.e. the archive
  #     members were fetched rather than the reference being satisfied by a weak zero
  # consumer_gl_zlib is in this list rather than in one of its own: it is consumer_gl's source with
  # ZLIB::ZLIB added, so the interesting question about it is whether naming libz.a a SECOND time -
  # it is already inside OrbisMesa::GL's group - disturbed the group that was resolving before.
  for exe in consumer_gl consumer_vk consumer_gl_zlib; do
    [ -f "$WORKDIR/consumer-build/$exe" ] || continue
    u="$(llvm-nm -u "$WORKDIR/consumer-build/$exe" 2>/dev/null | awk '{print $NF}' | grep -cE '^(vk_tramp_|egl|gl[A-Z])' || true)"
    printf '   %-18s undefined egl*/gl[A-Z]*/vk_tramp_*: %s\n' "$exe" "$u"
    [ "$u" = 0 ] || bad "$exe has $u undefined GL/EGL symbols - the group did not resolve"
  done
  # ⚠ THE SYMBOL LIST GOES TO A FILE AND grep READS THE FILE. Never `llvm-nm … | grep -q X`: under
  # `set -o pipefail` that pipeline fails even when X is present, because grep -q exits at the first
  # match, the writer upstream of it dies of SIGPIPE, and pipefail reports the whole pipeline as
  # failed. Two drafts of this check got it wrong - the second by moving the pipe rather than removing
  # it - and both reported "eglGetDisplay was never fetched" about an executable that defines it three
  # times over. A harness that invents facts about the thing it is measuring is the failure mode this
  # organisation has already paid for twice; a file costs nothing.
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
  # ⚠ AND THE SAME SYMBOL IN A TARGET THAT LINKS BOTH OrbisMesa TARGETS, WHICH IS WHERE IT WENT
  # MISSING. CMake de-duplicates raw -Wl, items across targets and keeps the first, so two halves of a
  # --whole-archive pair used to collapse into an empty one: RADV became lazy, this symbol was never
  # fetched, and the link still succeeded. Both orders, because the two failed differently - see
  # package-consumer/CMakeLists.txt. The pair is one -Wl,a,b,c argument now and cannot be separated.
  for exe in consumer_both consumer_both_rev; do
    defined_in "$WORKDIR/consumer-build/$exe" vk_common_GetPhysicalDeviceProperties2 \
      || bad "$exe does not DEFINE vk_common_GetPhysicalDeviceProperties2 - RADV was not force-loaded"
  done
  # ⚠ THE ONE SYMBOL THAT CAUGHT THE --whole-archive DEFECT ON HARDWARE. tools/gllinkprobe.sh records
  # it by name: with --start-group alone, vk_common_GetPhysicalDeviceProperties2 stayed undefined
  # because its only reference is a weak one from a generated dispatch table, the slot was NULL and
  # vk_tramp_GetPhysicalDeviceProperties2 did `jmpq *%rax` with rax = 0. It is defined only if
  # --whole-archive really travelled with the imported target.
  for exe in consumer_gl consumer_vk; do
    [ -f "$WORKDIR/consumer-build/$exe" ] || continue
    defined_in "$WORKDIR/consumer-build/$exe" vk_common_GetPhysicalDeviceProperties2 \
      || bad "$exe does not define vk_common_GetPhysicalDeviceProperties2 - --whole-archive did not reach the ICD"
  done
  # ⚠ A CONFIGURE THAT PRINTED NOTHING IS NOT EVIDENCE THAT A PACKAGE WORKS. find_package(ZLIB) can
  # succeed, ZLIB::ZLIB can exist and the executable can link while the archive it named was never
  # read - so the assertion is a DEFINED symbol, and two of them, from two different members of the
  # archive: compress2 is compress.c and deflateEnd is deflate.c. One member could be a fluke; two
  # means the archive is on the line.
  #
  # ⚠ consumer_gl_zlib IS NOT IN THIS LIST AND MUST NOT BE. It is built from main_gl.c, which calls
  # no zlib function at all, and an archive member is fetched only when something references it - so
  # asserting compress2 there would be asserting that lazy archive extraction is broken. What that
  # executable is for is the undefined-symbol check above: libz.a appears on its link line twice,
  # once inside OrbisMesa::GL's group and once as ZLIB::ZLIB, and the question is whether the group
  # still resolves.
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

# Which EGL/egl.h the consumer actually compiled. The SDK ships Piglet's copy of the same Khronos
# header at an older generation date, so no #if can tell them apart - the resolved path can.
if grep -rqs --binary-files=without-match "$PREFIX/include/EGL/egl.h" "$WORKDIR/consumer-build"; then
  echo "   EGL/egl.h resolved to $PREFIX/include/EGL/egl.h"
else
  bad "the consumer did not compile $PREFIX/include/EGL/egl.h - the package's include dir lost to the SDK's Piglet headers"
fi
if grep -rqs --binary-files=without-match "$OO_PS4_TOOLCHAIN/include/EGL/egl.h" "$WORKDIR/consumer-build"; then
  bad "the consumer compiled the SDK's $OO_PS4_TOOLCHAIN/include/EGL/egl.h - that is Piglet's EGL, not Mesa's"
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
  # ⚠ THE SUBSTRING IS $PREFIX, NOT "$PREFIX/include", because prefix= is relative to the .pc file on
  # purpose (see orbis-mesa-gl.pc.in) so --cflags prints .../lib/pkgconfig/../../include - which
  # resolves correctly and reads oddly. The SDL2 test's step 4 makes the same allowance for the same
  # reason; comparing the literal string is the mistake that failed a correct package once already.
  egl_cflags="$(pkg-config --cflags egl)"
  printf '   egl --cflags: %s\n' "$egl_cflags"
  case "$egl_cflags" in *"$PREFIX"*include*) ;; *) bad "egl.pc Cflags does not resolve into $PREFIX (Requires: orbis-mesa-gl did not propagate)" ;; esac
  # ⚠ TWO NAMES AT ONCE, WHICH IS THE WHOLE REASON egl.pc IS A Requires LINE. Two copies of the group
  # would be a nested --start-group, which GNU ld rejects outright.
  both="$(pkg-config --libs egl glesv2 glesv1_cm)"
  n="$(printf '%s\n' "$both" | tr ' ' '\n' | grep -c -- '--start-group' || true)"
  printf '   --libs egl glesv2 glesv1_cm: %s occurrence(s) of --start-group\n' "$n"
  [ "$n" = 1 ] || bad "asking for three of the aliases printed the group $n times, not once"

  # zlib.pc is the one .pc here that uses the ordinary -L/-l spelling, because libz.a links alone -
  # the Mesa ones name their archives by full path because the ORDER inside one group is the point.
  # `pkg-config --libs zlib` is what a stranger's configure script runs, and the name is upstream's.
  if [ -f "$PREFIX/lib/pkgconfig/zlib.pc" ]; then
    pkg-config --exists zlib || bad "pkg-config cannot see zlib"
    z_libs="$(pkg-config --libs zlib)"
    z_ver="$(pkg-config --modversion zlib)"
    printf '   zlib %s --libs: %s\n' "$z_ver" "$z_libs"
    case "$z_libs" in *-lz*) ;; *) bad "zlib.pc Libs has no -lz" ;; esac
    case "$z_libs" in *"$PREFIX"*) ;; *) bad "zlib.pc Libs does not resolve into $PREFIX" ;; esac
    # The .pc and the CMake package read the same header, so a disagreement here means one of them
    # started writing a version down instead of reading it.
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
