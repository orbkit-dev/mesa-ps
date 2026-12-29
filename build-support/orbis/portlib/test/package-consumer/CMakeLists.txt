# A project that only knows find_package. The test builds it from a copy outside this checkout.
#
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.16)
project(orbis_mesa_package_consumer C)

find_package(OrbisMesa REQUIRED)

add_executable(consumer_gl main_gl.c)
target_link_libraries(consumer_gl PRIVATE OrbisMesa::GL)

add_executable(consumer_egl main_gl.c)
target_link_libraries(consumer_egl PRIVATE OrbisMesa::EGL)

add_executable(consumer_glesv2 main_gl.c)
target_link_libraries(consumer_glesv2 PRIVATE OrbisMesa::GLESv2)

add_executable(consumer_vars main_gl.c)
target_include_directories(consumer_vars PRIVATE ${OrbisMesa_INCLUDE_DIRS})
target_link_libraries(consumer_vars PRIVATE ${OrbisMesa_LIBRARIES})

add_executable(consumer_vk main_vk.c)
target_link_libraries(consumer_vk PRIVATE OrbisMesa::Vulkan)

# CMake removes repeated link items and keeps the first, so both orders are built.
add_executable(consumer_both main_gl.c)
target_link_libraries(consumer_both PRIVATE OrbisMesa::Vulkan OrbisMesa::GL)

add_executable(consumer_both_rev main_gl.c)
target_link_libraries(consumer_both_rev PRIVATE OrbisMesa::GL OrbisMesa::Vulkan)

if(TARGET OrbisMesa::zlib)
  add_executable(consumer_zlib main_zlib.c)
  target_link_libraries(consumer_zlib PRIVATE OrbisMesa::zlib)
  target_include_directories(consumer_zlib PRIVATE ${OrbisMesa_INCLUDE_DIRS})
endif()

find_package(ZLIB REQUIRED)
add_executable(consumer_zlib_pkg main_zlib.c)
target_link_libraries(consumer_zlib_pkg PRIVATE ZLIB::ZLIB)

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
