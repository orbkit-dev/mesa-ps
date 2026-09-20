# A stranger's project. Nothing here knows where Mesa came from.
#
#   cmake -S <a copy of this directory> -B <build> \
#         -DCMAKE_TOOLCHAIN_FILE=$ORBIS_KIT_DIR/cmake/ps4-openorbis.cmake \
#         -DORBIS_PORTLIBS_DIR=<prefix>
#   cmake --build <build>
#
# ⚠ THE POINT IS WHAT IS ABSENT, AND IT IS ABSENT ON PURPOSE. There is no ORBIS_MESA_BUILD, no
# add_subdirectory, no path into the Mesa checkout, no glob of libgallium-*.a, and above all NO
# ARCHIVE GROUP: not one -Wl,--start-group, not one -Wl,--whole-archive, nothing that names an
# archive. Those thirteen items are what every consumer in this organisation writes out by hand today
# - RetroArch's Makefile.orbis:525, sonic3air's _ps4 CMakeLists, mesa's own gllinkprobe.sh, and until
# now SDL2's package-consumer test - and making them unnecessary is the entire reason the OrbisMesa
# package exists. If they were here this test would prove nothing.
#
# ⚠ AND IT MUST BE BUILT FROM A COPY OUTSIDE THE MESA CHECKOUT. test/run-package-test.sh does that,
# for the reason SDL2's does: with the checkout reachable, a package that leaked a path back into
# build-orbis or into mesa's include/ would link and compile against THOSE files and pass.

cmake_minimum_required(VERSION 3.16)
project(orbis_mesa_package_consumer C)

find_package(OrbisMesa REQUIRED)

# The umbrella target a GL or GLES title links: EGL, both GLES entry-point libraries, gallium (zink
# and the state tracker, which is also where the desktop GL entry points live as mapi stubs - there is
# no libGL.a on this target) and the ICD underneath them.
add_executable(consumer_gl main_gl.c)
target_link_libraries(consumer_gl PRIVATE OrbisMesa::GL)

# The spellings a stranger reaches for first. Each is the whole group, because no subset of these
# archives resolves; the package says so in its own header and these two targets are the proof that
# the aliasing works rather than a claim that it does.
add_executable(consumer_egl main_gl.c)
target_link_libraries(consumer_egl PRIVATE OrbisMesa::EGL)

add_executable(consumer_glesv2 main_gl.c)
target_link_libraries(consumer_glesv2 PRIVATE OrbisMesa::GLESv2)

# The autotools-era variable spelling, which a 2013-era CMakeLists uses.
add_executable(consumer_vars main_gl.c)
target_include_directories(consumer_vars PRIVATE ${OrbisMesa_INCLUDE_DIRS})
target_link_libraries(consumer_vars PRIVATE ${OrbisMesa_LIBRARIES})

# The ICD on its own - no gallium, no EGL - which is what a title that talks Vulkan directly links.
add_executable(consumer_vk main_vk.c)
target_link_libraries(consumer_vk PRIVATE OrbisMesa::Vulkan)

# ⚠ THE ONE SHAPE THE TEST USED TO MISS, AND THE DEFECT IT HID. Every consumer above links exactly
# one OrbisMesa target. A title that uses GL through SDL2 and Vulkan directly links two, and CMake
# de-duplicates raw -Wl, items across targets keeping the first - so two half-pairs of
# --whole-archive/--no-whole-archive used to collapse into an empty pair, RADV became a lazy archive,
# and the image lost vk_common_GetPhysicalDeviceProperties2 while linking clean and passing every
# check here. Measured 2026-09-20: 33,264,816 bytes against 48,404,840, 258 vk_common_* against 278.
#
# Both orders are built because the de-duplication keeps whichever came first, and the two orders
# failed differently: Vulkan-then-GL emptied the pair, GL-then-Vulkan ejected RADV from the group.
add_executable(consumer_both main_gl.c)
target_link_libraries(consumer_both PRIVATE OrbisMesa::Vulkan OrbisMesa::GL)

add_executable(consumer_both_rev main_gl.c)
target_link_libraries(consumer_both_rev PRIVATE OrbisMesa::GL OrbisMesa::Vulkan)

# Mesa's zlib wrap, the one archive in this package that does link alone. sonic3air globs it out of
# the build tree today; this is what the glob becomes.
if(TARGET OrbisMesa::zlib)
  add_executable(consumer_zlib main_zlib.c)
  target_link_libraries(consumer_zlib PRIVATE OrbisMesa::zlib)
  target_include_directories(consumer_zlib PRIVATE ${OrbisMesa_INCLUDE_DIRS})
endif()

# ------------------------------------------------------------------------------ the ZLIB portlib
#
# ⚠ THESE TWO LINES ARE THE ENTIRE CLAIM, AND THEY MENTION NEITHER MESA NOR THIS TARGET. They are
# what the consumer already has for Linux, macOS and Windows. find_package(ZLIB) reaching a package
# in the portlibs prefix - rather than CMake's FindZLIB reaching a host libz - is the difference
# between a project needing a PS4 arm and not needing one, and it is the reason the prefix exists.
find_package(ZLIB REQUIRED)
add_executable(consumer_zlib_pkg main_zlib.c)
target_link_libraries(consumer_zlib_pkg PRIVATE ZLIB::ZLIB)

# ⚠ THE SHAPE A REAL GAME HAS, AND THE ONE THAT PUTS libz.a ON THE LINK LINE TWICE. sonic3air links
# SDL2::SDL2 - which carries OrbisMesa::GL, whose archive group contains libz.a - and then wants zlib
# for its own save files. One archive, two packages naming it: this executable is that, built, so
# that "it resolves lazily and --allow-multiple-definition covers the rest" is measured rather than
# asserted. If the two packages ever named two different copies of zlib, this is where it shows.
add_executable(consumer_gl_zlib main_gl.c)
target_link_libraries(consumer_gl_zlib PRIVATE OrbisMesa::GL ZLIB::ZLIB)

message(STATUS "consumer: ZLIB_VERSION_STRING=${ZLIB_VERSION_STRING} ZLIB_CONFIG=${ZLIB_CONFIG}")
message(STATUS "consumer: ZLIB_INCLUDE_DIRS=${ZLIB_INCLUDE_DIRS} ZLIB_LIBRARIES=${ZLIB_LIBRARIES}")

message(STATUS "consumer: OrbisMesa_VERSION=${OrbisMesa_VERSION} STRING=${OrbisMesa_VERSION_STRING}")
message(STATUS "consumer: OrbisMesa_MESA_COMMIT=${OrbisMesa_MESA_COMMIT}")
message(STATUS "consumer: OrbisMesa_INCLUDE_DIRS=${OrbisMesa_INCLUDE_DIRS}")
get_target_property(_libs OrbisMesa::GL INTERFACE_LINK_LIBRARIES)
message(STATUS "consumer: OrbisMesa::GL INTERFACE_LINK_LIBRARIES=${_libs}")
get_target_property(_vlibs OrbisMesa::Vulkan INTERFACE_LINK_LIBRARIES)
message(STATUS "consumer: OrbisMesa::Vulkan INTERFACE_LINK_LIBRARIES=${_vlibs}")
