# Mesa for the PlayStation 4, as a portlib: the archives build.sh already produced, installed into
# ORBIS_PORTLIBS_DIR together with the files a stranger's build system looks for on its own.
#
#   cmake -S <mesa>/build-support/orbis/portlib -B build-portlib \
#         -DCMAKE_TOOLCHAIN_FILE=$ORBIS_KIT_DIR/cmake/ps4-openorbis.cmake
#   cmake --install build-portlib            # no --prefix: defaults to ORBIS_PORTLIBS_DIR
#
# ... and in the other project, which has never heard of this checkout:
#
#   find_package(OrbisMesa REQUIRED)
#   target_link_libraries(mygame PRIVATE OrbisMesa::GL)
#
# ⚠ THIS PROJECT COMPILES NOTHING - project(... NONE). Mesa is built by meson, by
# build-support/orbis/build.sh, and that build is paired with orbis-compat's include/ by a content
# hash (mesa-ps4's release.yml records orbis-compat-include-sha256; the kit's make-sdk-bundle.sh
# refuses a bundle whose two halves disagree). A CMake project that COMPILED any of this would be a
# second Mesa, unpaired, and the pairing machinery could not see it. So this file only packages what
# is already in build-orbis, which is also why it costs a second rather than an afternoon.
#
# ⚠ AND IT RECORDS NO NEW NOTION OF WHICH MESA THIS IS. The version comes out of the tree's own
# VERSION file - the same string meson puts in libgallium-<ver>.a and the release workflow puts in
# manifest.txt as mesa-version - and the commit is the same `git rev-parse HEAD` that workflow writes
# as mesa-commit. Nothing here hashes orbis-compat's include/ tree: that measurement exists in three
# places already (mesa-ps4's release.yml, the kit's make-sdk-bundle.sh, and the bundle's own
# BUNDLE.txt), a fourth implementation of it could drift from the other three, and a package that
# claimed to have checked the pairing when it had not would be worse than one that does not claim it.
# Pairing stays where it is: mesa/manifest.txt, which travels in the bundle beside this prefix.
#
# ⚠ WHY A PACKAGE AT ALL, MEASURED 2026-09-19. The SDL2 portlib cannot give any consumer zero lines
# without this one. ld.lld --why-extract on libSDL2.a: SDL_assert.o -> SDL.o -> SDL_video.o ->
# ORBIS_bootstrap, so calling ANY SDL function, SDL_strlcpy included, ends at ~30 undefined egl*
# symbols. Those live in libEGL.a, and until this file existed no package supplied it, so SDL2's
# consumer test had to copy a title's hand-written archive group. It no longer does.

cmake_minimum_required(VERSION 3.16)

# CMake reads CMAKE_TOOLCHAIN_FILE when project() runs, so PS4 and ORBIS_PORTLIBS_DIR do not exist
# before this line and a guard placed above it could only ever fire. (The kit's release test G1/G2
# assert exactly this about hello's guard; the same rule applies here.)
project(orbis_mesa_portlib NONE)

if(NOT PS4)
  message(FATAL_ERROR
    "configure with -DCMAKE_TOOLCHAIN_FILE=<kit>/cmake/ps4-openorbis.cmake. This directory installs "
    "the PS4 Mesa archives as a portlib; it is not a host build of Mesa.")
endif()

get_filename_component(MESA_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

# ------------------------------------------------------------------ where the archives come from
#
# The build tree, not a copy: build-support/orbis/build.sh writes build-orbis/ and every consumer in
# the organisation already names it through ORBIS_MESA_BUILD (RetroArch's Makefile.orbis:61,
# OpenGothic's ps4/build.sh, sonic3air's _ps4 CMakeLists, the SDL2 consumer test).
set(ORBIS_MESA_BUILD "" CACHE PATH "mesa-ps4 build directory holding the archives (build-orbis)")
if(NOT ORBIS_MESA_BUILD AND DEFINED ENV{ORBIS_MESA_BUILD})
  set(ORBIS_MESA_BUILD "$ENV{ORBIS_MESA_BUILD}")
endif()
if(NOT ORBIS_MESA_BUILD)
  set(ORBIS_MESA_BUILD "${MESA_DIR}/build-orbis")
endif()
get_filename_component(ORBIS_MESA_BUILD "${ORBIS_MESA_BUILD}" ABSOLUTE)

# ⚠ THE NAMES AND THE COUNT ARE ASSERTED, NOT ASSUMED. Two of these are globbed because meson names
# them after the version (libgallium-26.3.0-devel.a) or after the wrap it fetched
# (subprojects/zlib-1.3.1/libz.a), and a glob that quietly matched nothing would install a package
# whose group is missing an archive - which surfaces in a stranger's build as a hundred undefined
# symbols inside Mesa, reading exactly like a broken driver.
set(_om_egl      "${ORBIS_MESA_BUILD}/src/egl/libEGL.a")
set(_om_glesv2   "${ORBIS_MESA_BUILD}/src/mesa/glapi/es2api/libGLESv2.a")
set(_om_glesv1   "${ORBIS_MESA_BUILD}/src/mesa/glapi/es1api/libGLESv1_CM.a")
set(_om_radv     "${ORBIS_MESA_BUILD}/src/amd/vulkan/libvulkan_radeon.a")
file(GLOB _om_gallium_all "${ORBIS_MESA_BUILD}/src/gallium/targets/dri/libgallium-*.a")
file(GLOB _om_zlib_all    "${ORBIS_MESA_BUILD}/subprojects/zlib-*/libz.a")

foreach(_a _om_egl _om_glesv2 _om_glesv1 _om_radv)
  if(NOT EXISTS "${${_a}}")
    message(FATAL_ERROR
      "no ${${_a}}.\n"
      "This directory packages an EXISTING Mesa build; it does not produce one. Run "
      "${MESA_DIR}/ps4/build.sh (or build-support/orbis/build.sh) first, or point "
      "-DORBIS_MESA_BUILD=<dir> at a build tree that has the archives.")
  endif()
endforeach()

list(LENGTH _om_gallium_all _n)
if(NOT _n EQUAL 1)
  message(FATAL_ERROR
    "expected exactly one ${ORBIS_MESA_BUILD}/src/gallium/targets/dri/libgallium-*.a, found ${_n}: "
    "${_om_gallium_all}. Two would mean a stale archive from an earlier version is still in the "
    "build tree and the package would pick one of them at random.")
endif()
list(GET _om_gallium_all 0 _om_gallium)
get_filename_component(ORBIS_MESA_GALLIUM_NAME "${_om_gallium}" NAME)

# zlib is conditional in exactly the way RetroArch's Makefile.orbis:497 says it is: Mesa built with
# -Dshader-cache=enabled needs compression and takes it from its own wrap, and a build without the
# shader cache has no such archive. Absent, the group is one archive shorter and still links.
list(LENGTH _om_zlib_all _n)
if(_n GREATER 1)
  message(FATAL_ERROR "more than one subprojects/zlib-*/libz.a under ${ORBIS_MESA_BUILD}: ${_om_zlib_all}")
elseif(_n EQUAL 1)
  list(GET _om_zlib_all 0 _om_zlib)
  # ⚠ IT IS libz.a AGAIN SINCE 2026-09-20, AND THE RENAME THAT USED TO BE HERE IS WHY. Until this
  # commit the archive was installed as libmesa_zlib.a, because named libz.a it sits in the one
  # prefix CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY points find_library() at - so a stranger's
  # find_package(ZLIB) would find the LIBRARY, miss zlib.h, and report "missing: ZLIB_INCLUDE_DIR"
  # about a half-package we had invented. The name comes back together with the header and the
  # ZLIB config package below, and not one line before: the two are the same change, and splitting
  # them re-creates exactly the half-package the old name existed to avoid.
  set(ORBIS_MESA_ZLIB_NAME "libz.a")

  # ⚠ THE HEADERS COME OUT OF THE WRAP DIRECTORY THE ARCHIVE'S OWN PATH NAMES, NOT OUT OF A SECOND
  # GLOB. meson extracts zlib-<version>/ into <mesa>/subprojects and builds it into
  # <build>/subprojects/zlib-<version>/, so that directory name IS the pairing between this archive
  # and the header tree it was compiled from. Deriving the source any other way - a second glob, a
  # hard-coded 1.3.1 - is how a prefix ends up with libz.a from one wrap and zlib.h from another,
  # which compiles, links, and differs by a struct field.
  get_filename_component(_om_zlib_dirname "${_om_zlib}" DIRECTORY)
  get_filename_component(_om_zlib_dirname "${_om_zlib_dirname}" NAME)
  set(ORBIS_ZLIB_SRC "${MESA_DIR}/subprojects/${_om_zlib_dirname}")
  if(NOT EXISTS "${ORBIS_ZLIB_SRC}/zlib.h" OR NOT EXISTS "${ORBIS_ZLIB_SRC}/zconf.h")
    message(FATAL_ERROR
      "found ${_om_zlib} but no zlib.h and zconf.h in ${ORBIS_ZLIB_SRC}.\n"
      "The archive is installed as libz.a, and libz.a with no header beside it is the half-package "
      "find_package(ZLIB) reports as 'missing: ZLIB_INCLUDE_DIR'. Restore the wrap source (meson "
      "subprojects download) or build Mesa with -Dshader-cache=disabled, which produces no zlib "
      "archive at all and packages fine without one.")
  endif()
  # ⚠ zconf.h IS THE CHECKED-IN ONE AND MUST NOT BE TAKEN FROM A GENERATED COPY. zlib ships zconf.h,
  # zconf.h.in and zconf.h.cmakein side by side; its autotools configure and its own CMakeLists both
  # WRITE a zconf.h out of the .in, and meson does neither - subprojects/zlib-<v>/meson.build says
  # `headers = files('zconf.h', 'zlib.h')` and installs those two verbatim. So the checked-in zconf.h
  # is the one every object in this archive compiled against. A zconf.h.cmakein substituted here
  # would carry a different Z_HAVE_UNISTD_H from the one the archive was built with.
  #
  # ⚠ AND NOTHING HERE PROPAGATES meson's -D_LARGEFILE64_SOURCE, DELIBERATELY. That project argument
  # gives zconf.h its Z_LARGE64 arm, which in zlib.h renames gzopen to gzopen64 and gzseek to
  # gzseek64 IN THE CONSUMER. Measured 2026-09-20 with llvm-nm over this archive: both spellings of
  # all six pairs are defined (gzopen/gzopen64, gzseek/gzseek64, gztell/gztell64,
  # gzoffset/gzoffset64, adler32_combine/64, crc32_combine/64), so a consumer compiled without the
  # macro links either way, and z_off_t is off_t, which is 64-bit on this target down both arms.
  # Upstream's own meson-generated zlib.pc carries no such Cflags; a package that added one would be
  # handing every consumer a define upstream does not.
  file(STRINGS "${ORBIS_ZLIB_SRC}/zlib.h" _om_zlib_ver REGEX "^#define ZLIB_VERSION ")
  if(NOT _om_zlib_ver MATCHES "\"([0-9]+\\.[0-9]+\\.[0-9]+)")
    message(FATAL_ERROR
      "cannot read ZLIB_VERSION out of ${ORBIS_ZLIB_SRC}/zlib.h. The package's version is read from "
      "the header the archive was compiled from and nothing here may guess it - the same rule the "
      "Mesa version below follows, and for the same reason: a number typed into this file is a "
      "number the next wrap bump leaves behind.")
  endif()
  set(ORBIS_ZLIB_VERSION "${CMAKE_MATCH_1}")
  unset(_om_zlib_ver)
  unset(_om_zlib_dirname)
else()
  set(_om_zlib "")
  set(ORBIS_MESA_ZLIB_NAME "")
  set(ORBIS_ZLIB_SRC "")
  message(STATUS "OrbisMesa: no subprojects/zlib-*/libz.a - packaging without it (shader cache off)")
endif()

# ------------------------------------------------------------------ identity: version and commit
#
# Read, never written down here, for the reason SDL2's package gives about SDL_version.h: a number
# typed into this file is a number a rebase leaves behind, and a stale version file is a
# find_package(OrbisMesa 26.4) that refuses to configure with no hint of where 26.3 came from.
if(NOT EXISTS "${MESA_DIR}/VERSION")
  message(FATAL_ERROR "no ${MESA_DIR}/VERSION - the package's version comes from that file and nothing here may guess it.")
endif()
file(STRINGS "${MESA_DIR}/VERSION" ORBIS_MESA_VERSION_STRING LIMIT_COUNT 1)
string(STRIP "${ORBIS_MESA_VERSION_STRING}" ORBIS_MESA_VERSION_STRING)
# ⚠ TWO VERSIONS, ON PURPOSE. "26.3.0-devel" is what Mesa calls itself, what meson put in the
# gallium archive's name and what manifest.txt records as mesa-version, so it is what the .pc files
# and OrbisMesa_VERSION_STRING say. write_basic_package_version_file cannot compare a string with a
# suffix, so the CMake version file gets the three numbers out of it - a find_package(OrbisMesa 26.3)
# has to mean something.
if(NOT ORBIS_MESA_VERSION_STRING MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
  message(FATAL_ERROR "cannot read a major.minor.patch out of ${MESA_DIR}/VERSION ('${ORBIS_MESA_VERSION_STRING}')")
endif()
set(ORBIS_MESA_VERSION "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")

# The same field mesa-ps4's release.yml writes as mesa-commit, read the same way. It is provenance,
# not a pairing check - see the header.
set(ORBIS_MESA_COMMIT "unrecorded" CACHE STRING "mesa-ps4 commit this build came from")
if(ORBIS_MESA_COMMIT STREQUAL "unrecorded")
  find_program(ORBIS_MESA_GIT git)
  if(ORBIS_MESA_GIT)
    execute_process(COMMAND "${ORBIS_MESA_GIT}" -C "${MESA_DIR}" rev-parse HEAD
                    OUTPUT_VARIABLE _sha OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET RESULT_VARIABLE _rc)
    if(_rc EQUAL 0 AND _sha)
      set(ORBIS_MESA_COMMIT "${_sha}")
    endif()
  endif()
endif()

# ------------------------------------------------------------------ the prefix
#
# ⚠ lib/, PINNED BEFORE GNUInstallDirs CAN SAY lib64, and the install prefix defaulted to the
# toolchain's portlibs prefix rather than /usr/local. Both for the reasons SDL2/orbis/CMakeLists.txt
# spells out at length: the prefix belongs to the TARGET, ps4-openorbis.cmake looks in
# portlibs/lib/pkgconfig either way, the bundle stages one fixed layout, and an install of
# cross-compiled archives must never be able to land in the host's /usr/local/lib.
set(CMAKE_INSTALL_LIBDIR "lib" CACHE PATH "the portlib prefix's layout is fixed; see the comment")
# ⚠ BEFORE GNUInstallDirs, AND IT USED TO BE AFTER IT. GNUInstallDirs computes
# CMAKE_INSTALL_FULL_INCLUDEDIR and _FULL_LIBDIR from the prefix AS IT STANDS WHEN IT IS INCLUDED,
# and configure_package_config_file bakes those two into OrbisMesaConfig.cmake through PATH_VARS.
# With the default forced afterwards the files installed into the portlibs prefix - correctly - and
# the config beside them said /usr/local/include, so every consumer died at
#
#   File or directory /usr/local/include referenced by variable OrbisMesa_INCLUDE_DIR does not exist
#
# Measured 2026-09-20: it hid for as long as every install passed -DCMAKE_INSTALL_PREFIX by hand,
# and surfaced the first time somebody relied on the default this block exists to provide. An
# install that lands in one prefix and describes another is worse than one that refuses.
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT AND ORBIS_PORTLIBS_DIR)
  set(CMAKE_INSTALL_PREFIX "${ORBIS_PORTLIBS_DIR}" CACHE PATH "" FORCE)
  message(STATUS "OrbisMesa: install prefix defaulted to the portlibs prefix ${CMAKE_INSTALL_PREFIX}")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(ORBIS_MESA_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/OrbisMesa"
    CACHE STRING "where OrbisMesaConfig.cmake is installed, relative to the prefix")

# ------------------------------------------------------------------ the archives and the headers
install(FILES "${_om_egl}" "${_om_glesv2}" "${_om_glesv1}" "${_om_radv}" "${_om_gallium}"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}")
if(_om_zlib)
  install(FILES "${_om_zlib}" DESTINATION "${CMAKE_INSTALL_LIBDIR}"
          RENAME "${ORBIS_MESA_ZLIB_NAME}")
endif()

# ⚠ THE HEADERS ARE MESA'S include/, WHICH IS THE TREE THE ARCHIVES WERE COMPILED FROM, and the
# reason a consumer needs them from here rather than from the SDK is in SDL2/orbis/CMakeLists.txt and
# in Makefile.orbis:58: $OO_PS4_TOOLCHAIN/include carries PIGLET's EGL and GLES2 headers, a different
# GL stack with different enum values and a different eglplatform.h. The package's include directory
# is therefore an INTERFACE_INCLUDE_DIRECTORIES -I, which clang searches ahead of every -isystem the
# toolchain file adds. Only the API directories: CL, drm-uapi, android_stub, tensorflow, winddk and
# pci_ids are Mesa's build-internal copies of other people's headers and no consumer includes them.
install(DIRECTORY
          "${MESA_DIR}/include/EGL"
          "${MESA_DIR}/include/GL"
          "${MESA_DIR}/include/GLES"
          "${MESA_DIR}/include/GLES2"
          "${MESA_DIR}/include/GLES3"
          "${MESA_DIR}/include/KHR"
          "${MESA_DIR}/include/vulkan"
          "${MESA_DIR}/include/vk_video"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
        FILES_MATCHING PATTERN "*.h")

# The licence travels with the binary, because the binary is what gets redistributed - the rule the
# SDK bundle's ledger follows and the one SDL2's package follows.
install(DIRECTORY "${MESA_DIR}/licenses/"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/licenses/orbis-mesa")
install(FILES "${MESA_DIR}/docs/license.rst"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/licenses/orbis-mesa")

# ------------------------------------------------------------------ the config package
configure_package_config_file("${CMAKE_CURRENT_LIST_DIR}/OrbisMesaConfig.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/OrbisMesaConfig.cmake"
  PATH_VARS CMAKE_INSTALL_FULL_INCLUDEDIR CMAKE_INSTALL_FULL_LIBDIR
  INSTALL_DESTINATION "${ORBIS_MESA_INSTALL_CMAKEDIR}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/OrbisMesaConfigVersion.cmake"
  VERSION "${ORBIS_MESA_VERSION}"
  COMPATIBILITY SameMinorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/OrbisMesaConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/OrbisMesaConfigVersion.cmake"
        DESTINATION "${ORBIS_MESA_INSTALL_CMAKEDIR}")

# ------------------------------------------------------------------ the .pc files
#
# ⚠ ONE .pc CARRIES THE GROUP AND THE OTHERS Require IT, rather than each carrying its own copy.
# --start-group cannot nest (GNU ld: "nested groups are not allowed"), so a consumer that asked
# `pkg-config --libs egl glesv2` and got the group twice would get a link error about the flags
# rather than about its own code. pkg-config collapses a shared Requires to one, so through this
# shape `--libs egl glesv2 glesv1_cm` prints the group exactly once. Measured by
# test/run-package-test.sh step 5.
#
# ⚠ AND THE PREFIX IS RELATIVE TO THE .pc FILE. This prefix is installed once and then MOVED:
# release/make-sdk-bundle.sh stages it into a tarball somebody else unpacks elsewhere, and the cut
# refuses a package file that contains its own absolute path. ${pcfiledir} is pkg-config >= 0.29 and
# every pkgconf. Same reasoning as sdl2.pc's.
set(prefix "\${pcfiledir}/../..")
set(exec_prefix "\${prefix}")
set(libdir "\${exec_prefix}/${CMAKE_INSTALL_LIBDIR}")
set(includedir "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")

# ⚠ THE SAME LINE AS OrbisMesaConfig.cmake's GROUP, WRITTEN ONCE PER AUDIENCE AND NEVER GUESSED.
# A CMake consumer never reads the .pc and a pkg-config consumer never reads the CMake package, so
# the archive order, --whole-archive's position and the two Sce stubs have to appear in both - and a
# package whose two copies of the same link line are not the same line is a package that will one day
# disagree with itself. This is the reason the zlib name is a variable rather than a literal in the
# template: see the comment at the top of orbis-mesa-gl.pc.in.
set(_om_pc_gl "-Wl,--start-group \${libdir}/libEGL.a \${libdir}/libGLESv2.a \${libdir}/libGLESv1_CM.a \${libdir}/${ORBIS_MESA_GALLIUM_NAME} -Wl,--whole-archive \${libdir}/libvulkan_radeon.a -Wl,--no-whole-archive")
set(_om_pc_vk "-Wl,--whole-archive \${libdir}/libvulkan_radeon.a -Wl,--no-whole-archive")
if(ORBIS_MESA_ZLIB_NAME)
  string(APPEND _om_pc_gl " \${libdir}/${ORBIS_MESA_ZLIB_NAME}")
  string(APPEND _om_pc_vk " \${libdir}/${ORBIS_MESA_ZLIB_NAME}")
endif()
string(APPEND _om_pc_gl " -Wl,--end-group -Wl,--allow-multiple-definition -lSceGnmDriver -lSceVideoOut")
string(APPEND _om_pc_vk " -Wl,--allow-multiple-definition -lSceGnmDriver -lSceVideoOut")
set(ORBIS_MESA_PC_GL_LIBS "${_om_pc_gl}")
set(ORBIS_MESA_PC_VK_LIBS "${_om_pc_vk}")

configure_file("${CMAKE_CURRENT_LIST_DIR}/orbis-mesa-gl.pc.in"
               "${CMAKE_CURRENT_BINARY_DIR}/orbis-mesa-gl.pc" @ONLY)
configure_file("${CMAKE_CURRENT_LIST_DIR}/orbis-mesa-vulkan.pc.in"
               "${CMAKE_CURRENT_BINARY_DIR}/orbis-mesa-vulkan.pc" @ONLY)
set(_om_pcs "${CMAKE_CURRENT_BINARY_DIR}/orbis-mesa-gl.pc"
            "${CMAKE_CURRENT_BINARY_DIR}/orbis-mesa-vulkan.pc")

# egl.pc, glesv2.pc and glesv1_cm.pc are the names Mesa's own meson install rules publish and the
# names a stranger's configure script asks for. Here they are one line of Requires each.
foreach(_alias egl glesv2 glesv1_cm)
  if(_alias STREQUAL "egl")
    set(ORBIS_MESA_PC_NAME "egl")
    set(ORBIS_MESA_PC_DESC "Mesa EGL library for the PlayStation 4")
  elseif(_alias STREQUAL "glesv2")
    set(ORBIS_MESA_PC_NAME "glesv2")
    set(ORBIS_MESA_PC_DESC "Mesa OpenGL ES 2.0/3.x library for the PlayStation 4")
  else()
    set(ORBIS_MESA_PC_NAME "glesv1_cm")
    set(ORBIS_MESA_PC_DESC "Mesa OpenGL ES 1.1 CM library for the PlayStation 4")
  endif()
  configure_file("${CMAKE_CURRENT_LIST_DIR}/orbis-mesa-alias.pc.in"
                 "${CMAKE_CURRENT_BINARY_DIR}/${_alias}.pc" @ONLY)
  list(APPEND _om_pcs "${CMAKE_CURRENT_BINARY_DIR}/${_alias}.pc")
endforeach()
install(FILES ${_om_pcs} DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

# ============================================================================ zlib, as a PORTLIB
#
# The second package this directory installs, and the only one whose name was not invented here:
# find_package(ZLIB) and `pkg-config zlib` are spellings CMake and thousands of build systems
# already write, and a prefix that answers them is a prefix a stranger's CMakeLists.txt needs no PS4
# arm for. sonic3air's CMakeLists.txt:73 globs $ORBIS_MESA_BUILD/subprojects/zlib-*/libz.a today;
# this is what that glob becomes.
#
# ⚠ IT IS INSTALLED BY THE MESA PORTLIB BECAUSE MESA IS WHERE THE ARCHIVE COMES FROM, and the
# alternative was worse. A separate CMake project would have to name the same build tree, read the
# same wrap directory and install a SECOND copy of the same 135 KB archive under a second name - and
# then the OrbisMesa group would link one copy and ZLIB::ZLIB the other, which is two archives that
# are equal today and drift the first time somebody rebuilds one of them. One archive, one name, two
# packages around it: OrbisMesa::GL has libz.a inside its group, ZLIB::ZLIB is the same file.
#
# ⚠ AND A CONSUMER LINKING BOTH IS THE NORMAL CASE, NOT AN EDGE ONE. A game linking SDL2::SDL2 gets
# OrbisMesa::GL's group, which contains libz.a, and then writes find_package(ZLIB) for its own save
# files - so libz.a appears twice on one link line. That resolves: an archive member is extracted
# lazily and once, the group already carries -Wl,--allow-multiple-definition, and
# test/package-consumer's consumer_gl_zlib is the case that links both in that order and is measured.
#
# ⚠ AND THE HEADER, NOT THE CONFIG FILE, IS THE LOAD-BEARING HALF - MEASURED, AGAINST WHAT
# PORTLIBS.md PREDICTED. The plan said zlib would need CMAKE_FIND_PACKAGE_PREFER_CONFIG in the
# toolchain to be reachable at all. It does not: with the header and the archive in the prefix under
# their standard names, CMake's OWN FindZLIB probes CMAKE_FIND_ROOT_PATH and reports
# `Found ZLIB: <prefix>/lib/libz.a (found version "1.3.1")`, and both modes linked a byte-identical
# 1,077,480-byte executable on 2026-09-20. The toolchain line is set anyway and for a different
# reason - it decides WHICH package answers, and the OpenGL/Vulkan compatibility spellings queued
# after this one genuinely cannot be reached without it.
if(_om_zlib)
  # Beside Mesa's own headers, at the top of include/, because that is where a consumer's
  # `#include <zlib.h>` looks and where upstream's `install_headers(headers)` puts them.
  install(FILES "${ORBIS_ZLIB_SRC}/zlib.h" "${ORBIS_ZLIB_SRC}/zconf.h"
          DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

  # zlib's licence is not Mesa's, so it gets its own directory under share/licenses rather than
  # being folded into orbis-mesa/ - the same rule the bundle's ledger follows, one component one
  # entry. LICENSE.build is the wrapdb patch's own licence and travels with the meson.build that
  # produced this archive.
  install(FILES "${ORBIS_ZLIB_SRC}/LICENSE"
          DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/licenses/zlib")
  if(EXISTS "${ORBIS_ZLIB_SRC}/LICENSE.build")
    install(FILES "${ORBIS_ZLIB_SRC}/LICENSE.build"
            DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/licenses/zlib")
  endif()

  # ⚠ lib/cmake/ZLIB/ZLIBConfig.cmake, AND BOTH SPELLINGS MATTER. find_package(ZLIB) in config mode
  # searches <prefix>/lib/cmake/ZLIB (the package name, case preserved) for ZLIBConfig.cmake or
  # zlib-config.cmake. A directory named zlib/ with a file named ZLIBConfig.cmake in it is a package
  # CMake does not find, and the failure is indistinguishable from not having installed it.
  set(ORBIS_ZLIB_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/ZLIB"
      CACHE STRING "where ZLIBConfig.cmake is installed, relative to the prefix")
  configure_package_config_file("${CMAKE_CURRENT_LIST_DIR}/ZLIBConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/ZLIBConfig.cmake"
    PATH_VARS CMAKE_INSTALL_FULL_INCLUDEDIR CMAKE_INSTALL_FULL_LIBDIR
    INSTALL_DESTINATION "${ORBIS_ZLIB_INSTALL_CMAKEDIR}")
  # ⚠ SameMajorVersion, NOT SameMinorVersion LIKE MESA'S. zlib keeps its ABI across the whole 1.x
  # series by policy and every consumer in the wild writes find_package(ZLIB 1.2) or no version at
  # all; SameMinorVersion here would refuse find_package(ZLIB 1.2.11) against the 1.3.1 in this
  # prefix, which is a refusal upstream zlib does not make and nobody would understand.
  write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/ZLIBConfigVersion.cmake"
    VERSION "${ORBIS_ZLIB_VERSION}"
    COMPATIBILITY SameMajorVersion)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/ZLIBConfig.cmake"
                "${CMAKE_CURRENT_BINARY_DIR}/ZLIBConfigVersion.cmake"
          DESTINATION "${ORBIS_ZLIB_INSTALL_CMAKEDIR}")

  # zlib.pc is upstream's own name for the .pc - meson's pkg.generate(zlib, name: 'zlib') writes
  # exactly this file - so an autotools or meson consumer asking `pkg-config --libs zlib` gets an
  # answer without knowing where it came from. ${pcfiledir} for the same reason every other .pc here
  # uses it: the prefix is staged on one machine and unpacked on another, and the cut refuses a .pc
  # that carries its own absolute path.
  set(ORBIS_ZLIB_PC_VERSION "${ORBIS_ZLIB_VERSION}")
  configure_file("${CMAKE_CURRENT_LIST_DIR}/zlib.pc.in"
                 "${CMAKE_CURRENT_BINARY_DIR}/zlib.pc" @ONLY)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/zlib.pc"
          DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

  message(STATUS "OrbisMesa: zlib ${ORBIS_ZLIB_VERSION} packaged as a portlib "
                 "(lib/libz.a, include/zlib.h, find_package(ZLIB))")
endif()

message(STATUS "OrbisMesa: portlib package ${ORBIS_MESA_VERSION_STRING} "
               "(${ORBIS_MESA_GALLIUM_NAME}) -> ${CMAKE_INSTALL_PREFIX}")
