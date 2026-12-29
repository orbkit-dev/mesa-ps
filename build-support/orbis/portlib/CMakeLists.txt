# Installs the archives of a finished PlayStation 4 or 5 build of Mesa, with its headers and package files, into orbsdk's
# portlibs prefix. orbsdk's ports/orbis-mesa.sh builds Mesa and then runs this. Nothing is compiled here.
#
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.16)

project(orbis_mesa_portlib NONE)

if(PS4)
  set(ORBIS_MESA_CONSOLE "PlayStation 4")
  set(ORBIS_MESA_SYSTEM_LIBS -lSceGnmDriver -lSceVideoOut)
elseif(PROSPERO)
  set(ORBIS_MESA_CONSOLE "PlayStation 5")
  set(ORBIS_MESA_SYSTEM_LIBS -lSceAgc -lSceAgcDriver -lSceVideoOut)
else()
  message(FATAL_ERROR
    "configure with -DCMAKE_TOOLCHAIN_FILE=<orbsdk>/cmake/orbsdk.cmake. This directory installs "
    "the consoles' Mesa archives as a portlib; it is not a host build of Mesa.")
endif()

get_filename_component(MESA_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

set(ORBIS_MESA_BUILD "" CACHE PATH "mesa-ps4 build directory holding the archives (build-orbis)")
if(NOT ORBIS_MESA_BUILD AND DEFINED ENV{ORBIS_MESA_BUILD})
  set(ORBIS_MESA_BUILD "$ENV{ORBIS_MESA_BUILD}")
endif()
if(NOT ORBIS_MESA_BUILD)
  set(ORBIS_MESA_BUILD "${MESA_DIR}/build-orbis")
endif()
get_filename_component(ORBIS_MESA_BUILD "${ORBIS_MESA_BUILD}" ABSOLUTE)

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
      "orbsdk's ports/orbis-mesa.sh first, or point "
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

list(LENGTH _om_zlib_all _n)
if(_n GREATER 1)
  message(FATAL_ERROR "more than one subprojects/zlib-*/libz.a under ${ORBIS_MESA_BUILD}: ${_om_zlib_all}")
elseif(_n EQUAL 1)
  list(GET _om_zlib_all 0 _om_zlib)
  set(ORBIS_MESA_ZLIB_NAME "libz.a")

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

if(NOT EXISTS "${MESA_DIR}/VERSION")
  message(FATAL_ERROR "no ${MESA_DIR}/VERSION - the package's version comes from that file and nothing here may guess it.")
endif()
file(STRINGS "${MESA_DIR}/VERSION" ORBIS_MESA_VERSION_STRING LIMIT_COUNT 1)
string(STRIP "${ORBIS_MESA_VERSION_STRING}" ORBIS_MESA_VERSION_STRING)
if(NOT ORBIS_MESA_VERSION_STRING MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
  message(FATAL_ERROR "cannot read a major.minor.patch out of ${MESA_DIR}/VERSION ('${ORBIS_MESA_VERSION_STRING}')")
endif()
set(ORBIS_MESA_VERSION "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")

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

# Before GNUInstallDirs, which may choose lib64.
set(CMAKE_INSTALL_LIBDIR "lib" CACHE PATH "every portlib uses lib")
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(ORBIS_MESA_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/OrbisMesa"
    CACHE STRING "where OrbisMesaConfig.cmake is installed, relative to the prefix")

install(FILES "${_om_egl}" "${_om_glesv2}" "${_om_glesv1}" "${_om_radv}" "${_om_gallium}"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}")
if(_om_zlib)
  install(FILES "${_om_zlib}" DESTINATION "${CMAKE_INSTALL_LIBDIR}"
          RENAME "${ORBIS_MESA_ZLIB_NAME}")
endif()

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

install(DIRECTORY "${MESA_DIR}/licenses/"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/licenses/orbis-mesa")
install(FILES "${MESA_DIR}/docs/license.rst"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/licenses/orbis-mesa")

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

# The prefix may be moved, so the .pc files find it from where they are.
set(prefix "\${pcfiledir}/../..")
set(exec_prefix "\${prefix}")
set(libdir "\${exec_prefix}/${CMAKE_INSTALL_LIBDIR}")
set(includedir "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")

set(_om_pc_gl "-Wl,--start-group \${libdir}/libEGL.a \${libdir}/libGLESv2.a \${libdir}/libGLESv1_CM.a \${libdir}/${ORBIS_MESA_GALLIUM_NAME} -Wl,--whole-archive \${libdir}/libvulkan_radeon.a -Wl,--no-whole-archive")
set(_om_pc_vk "-Wl,--whole-archive \${libdir}/libvulkan_radeon.a -Wl,--no-whole-archive")
if(ORBIS_MESA_ZLIB_NAME)
  string(APPEND _om_pc_gl " \${libdir}/${ORBIS_MESA_ZLIB_NAME}")
  string(APPEND _om_pc_vk " \${libdir}/${ORBIS_MESA_ZLIB_NAME}")
endif()
list(JOIN ORBIS_MESA_SYSTEM_LIBS " " _om_pc_system)
string(APPEND _om_pc_gl " -Wl,--end-group -Wl,--allow-multiple-definition ${_om_pc_system}")
string(APPEND _om_pc_vk " -Wl,--allow-multiple-definition ${_om_pc_system}")
set(ORBIS_MESA_PC_GL_LIBS "${_om_pc_gl}")
set(ORBIS_MESA_PC_VK_LIBS "${_om_pc_vk}")

configure_file("${CMAKE_CURRENT_LIST_DIR}/orbis-mesa-gl.pc.in"
               "${CMAKE_CURRENT_BINARY_DIR}/orbis-mesa-gl.pc" @ONLY)
configure_file("${CMAKE_CURRENT_LIST_DIR}/orbis-mesa-vulkan.pc.in"
               "${CMAKE_CURRENT_BINARY_DIR}/orbis-mesa-vulkan.pc" @ONLY)
set(_om_pcs "${CMAKE_CURRENT_BINARY_DIR}/orbis-mesa-gl.pc"
            "${CMAKE_CURRENT_BINARY_DIR}/orbis-mesa-vulkan.pc")

foreach(_alias egl glesv2 glesv1_cm)
  if(_alias STREQUAL "egl")
    set(ORBIS_MESA_PC_NAME "egl")
    set(ORBIS_MESA_PC_DESC "Mesa EGL library for the ${ORBIS_MESA_CONSOLE}")
  elseif(_alias STREQUAL "glesv2")
    set(ORBIS_MESA_PC_NAME "glesv2")
    set(ORBIS_MESA_PC_DESC "Mesa OpenGL ES 2.0/3.x library for the ${ORBIS_MESA_CONSOLE}")
  else()
    set(ORBIS_MESA_PC_NAME "glesv1_cm")
    set(ORBIS_MESA_PC_DESC "Mesa OpenGL ES 1.1 CM library for the ${ORBIS_MESA_CONSOLE}")
  endif()
  configure_file("${CMAKE_CURRENT_LIST_DIR}/orbis-mesa-alias.pc.in"
                 "${CMAKE_CURRENT_BINARY_DIR}/${_alias}.pc" @ONLY)
  list(APPEND _om_pcs "${CMAKE_CURRENT_BINARY_DIR}/${_alias}.pc")
endforeach()
install(FILES ${_om_pcs} DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

if(_om_zlib)
  # The same archive is also find_package(ZLIB).
  install(FILES "${ORBIS_ZLIB_SRC}/zlib.h" "${ORBIS_ZLIB_SRC}/zconf.h"
          DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

  install(FILES "${ORBIS_ZLIB_SRC}/LICENSE"
          DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/licenses/zlib")
  if(EXISTS "${ORBIS_ZLIB_SRC}/LICENSE.build")
    install(FILES "${ORBIS_ZLIB_SRC}/LICENSE.build"
            DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/licenses/zlib")
  endif()

  set(ORBIS_ZLIB_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/ZLIB"
      CACHE STRING "where ZLIBConfig.cmake is installed, relative to the prefix")
  configure_package_config_file("${CMAKE_CURRENT_LIST_DIR}/ZLIBConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/ZLIBConfig.cmake"
    PATH_VARS CMAKE_INSTALL_FULL_INCLUDEDIR CMAKE_INSTALL_FULL_LIBDIR
    INSTALL_DESTINATION "${ORBIS_ZLIB_INSTALL_CMAKEDIR}")
  write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/ZLIBConfigVersion.cmake"
    VERSION "${ORBIS_ZLIB_VERSION}"
    COMPATIBILITY SameMajorVersion)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/ZLIBConfig.cmake"
                "${CMAKE_CURRENT_BINARY_DIR}/ZLIBConfigVersion.cmake"
          DESTINATION "${ORBIS_ZLIB_INSTALL_CMAKEDIR}")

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
