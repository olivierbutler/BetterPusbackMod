# CDDL HEADER START
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source.  A copy of the CDDL is also available via the Internet at
# http://www.illumos.org/license/CDDL.
#
# CDDL HEADER END

# Copyright 2022 Saso Kiselkov. All rights reserved.

cmake_minimum_required(VERSION 3.16)

project(bp)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_C_STANDARD 11)

option(BP_EMULATE_MAC_UI_SCALE
    "Use the macOS Ground Operations scale on a development build" OFF)
if(BP_EMULATE_MAC_UI_SCALE)
    add_compile_definitions(BP_EMULATE_MAC_UI_SCALE=1)
else()
    add_compile_definitions(BP_EMULATE_MAC_UI_SCALE=0)
endif()

option(BP_ENABLE_RUNTIME_TELEMETRY
    "Record per-pushback diagnostic CSV files at runtime" OFF)
if(BP_ENABLE_RUNTIME_TELEMETRY)
    add_compile_definitions(BP_ENABLE_RUNTIME_TELEMETRY=1)
else()
    add_compile_definitions(BP_ENABLE_RUNTIME_TELEMETRY=0)
endif()

if (NOT DEFINED COPYRIGHT_YEAR)
    string(TIMESTAMP COPYRIGHT_YEAR "%Y")
endif()

add_compile_definitions(COPYRIGHT_YEAR="${COPYRIGHT_YEAR}")

# Platform-specific variables
if(APPLE)
	set(PLAT_SHORT "mac64")
	set(PLAT_LONG "mac-64")
	set(PLAT_ONLY "mac")
	set(PLUGIN_BIN_OUTDIR "mac_x64")
elseif(WIN32)
	set(PLAT_SHORT "win64")
	set(PLAT_LONG "win-64")
	set(PLAT_ONLY "win")
	set(PLUGIN_BIN_OUTDIR "win_x64")
else()
	set(PLAT_SHORT "lin64")
	set(PLAT_LONG "linux-64")
	set(PLAT_ONLY "linux")
	set(PLUGIN_BIN_OUTDIR "lin_x64")
endif()

# Set include directories used by our code and dependencies.
include_directories("${CMAKE_SOURCE_DIR}/")
include_directories("${CMAKE_SOURCE_DIR}/imgui")
include_directories("${CMAKE_SOURCE_DIR}/imgui/misc/cpp")
include_directories("${CMAKE_SOURCE_DIR}/imgui/misc/freetype")
include_directories("${CMAKE_SOURCE_DIR}/ImgWindow")
include_directories("${CMAKE_SOURCE_DIR}/Font")

# The reviewed independent prefix is the sole SDK and static-library owner.
set(BPB_LINUX_HOST_IMPORTS ON)
include("${CMAKE_CURRENT_SOURCE_DIR}/../deps/BPBDependencies.cmake")
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
set(BPB_DEP_VERIFY_COMMAND
    "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../deps/bootstrap.py"
    verify --prefix "${BPB_DEPS_ROOT}" --platform "${BPB_DEPS_PLATFORM}")
execute_process(COMMAND ${BPB_DEP_VERIFY_COMMAND} RESULT_VARIABLE BPB_DEP_VERIFY_RESULT)
if(NOT BPB_DEP_VERIFY_RESULT EQUAL 0)
    message(FATAL_ERROR "BPB dependency verification failed")
endif()
add_custom_target(bp_verify_dependencies COMMAND ${BPB_DEP_VERIFY_COMMAND} VERBATIM)

file(GLOB SRC *.cpp *.c  "imgui/*.cpp" "imgui/misc/cpp/*.cpp"  "imgui/misc/freetype/*.cpp"   "ImgWindow/*.cpp")
list(REMOVE_ITEM SRC "${CMAKE_CURRENT_SOURCE_DIR}/airport_cache_manifest.c")
file(GLOB HDR "*.h" "imgui/*.h" "imgui/misc/cpp/*.h" "imgui/misc/freetype/*.h"  "ImgWindow/*.h"  "Font/*.h")

set(ALL_SRC ${SRC} ${HDR})
list(SORT ALL_SRC)

if(APPLE)
	add_executable(bp ${ALL_SRC})
else()
	add_library(bp SHARED ${ALL_SRC})
endif()

# Keep the existing product warning and numerical compilation profile.
# The separate support target retains the pinned decoder's own compile options.
target_compile_options(bp PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-Wall;-Wextra;-Werror;-Wno-type-limits;-Wno-unused-local-typedefs;-fvisibility=hidden>)
if(APPLE)
    target_compile_options(bp PRIVATE -Wno-deprecated
        $<$<COMPILE_LANGUAGE:CXX>:-Wno-nontrivial-memcall>)
endif()

# Defines
add_definitions(-D_GNU_SOURCE)
add_definitions(-D_FILE_OFFSET_BITS=64)
add_definitions(-DDEBUG)
add_definitions("-DCHECK_RESULT_USED=__attribute__((warn_unused_result))")

# Retain upstream's version identity. A container or exported source tree
# can receive the same tag from its invoking build driver.
set(BPB_BUILD_VERSION "" CACHE STRING "Version tag from the source checkout")
if(BPB_BUILD_VERSION STREQUAL "")
    execute_process(COMMAND git describe --abbrev=0 --tags
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE BPB_BUILD_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE BPB_VERSION_RESULT)
    if(NOT BPB_VERSION_RESULT EQUAL 0)
        message(FATAL_ERROR "Cannot determine source version; set BPB_BUILD_VERSION")
    endif()
endif()
set(BP_PLUGIN_VERSION "${BPB_BUILD_VERSION}")
add_definitions(-DBP_PLUGIN_VERSION="${BP_PLUGIN_VERSION}")
add_definitions(-DXPLM200=1 -DXPLM210=1 -DXPLM300=1 -DXPLM301=1 -DXPLM303=1 -DXPLM400=1 -DXPLM411=1 -DXPLM420=1)
if(APPLE)
	add_definitions(-DAPL=1 -DIBM=0 -DLIN=0)
elseif(WIN32)
	add_definitions(-DAPL=0 -DIBM=1 -DLIN=0)
	target_compile_definitions(bp PRIVATE _WIN32_WINNT=0x0602)
else()
	add_definitions(-DAPL=0 -DIBM=0 -DLIN=1)
endif()

# All private services change owners together. No old archive in the link.
add_subdirectory(support)
add_dependencies(bpb_support bp_verify_dependencies)
add_dependencies(bp bp_verify_dependencies)
target_link_libraries(bp PRIVATE bpb_support BPB::Dependencies)

# The static airport catalog runs in the plugin on all platforms.
set(BP_AIRPORT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/airport_catalog")
target_sources(bp PRIVATE
    "${BP_AIRPORT_DIR}/cache_store.cpp"
    "${BP_AIRPORT_DIR}/source_io.cpp"
    "${BP_AIRPORT_DIR}/input_plan.cpp"
    "${BP_AIRPORT_DIR}/apt_parser.cpp"
    "${BP_AIRPORT_DIR}/cifp_facts.cpp")
if(CMAKE_DL_LIBS)
    target_link_libraries(bp PRIVATE ${CMAKE_DL_LIBS})
endif()

set(BP_TRACE_FINGERPRINT "")
foreach(trace_source bp.c driving.c xplane.c trace.cpp trace.h)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/${trace_source}")
    file(SHA256 "${CMAKE_SOURCE_DIR}/${trace_source}" trace_hash)
    string(APPEND BP_TRACE_FINGERPRINT "${trace_hash}")
endforeach()
string(SHA256 BP_TRACE_FINGERPRINT "${BP_TRACE_FINGERPRINT}")
target_compile_definitions(bp PRIVATE BP_TRACE_BUILD_ID="${BP_TRACE_FINGERPRINT}")

set_target_properties(bp PROPERTIES PREFIX "")
set_target_properties(bp PROPERTIES SUFFIX "")

if(APPLE)
	set_target_properties(bp PROPERTIES LINK_FLAGS
	    "${CMAKE_SHARED_LINKER_FLAGS} -fvisibility=hidden -bundle \
	    -arch x86_64 -arch arm64")
elseif(WIN32)
	set_target_properties(bp PROPERTIES LINK_FLAGS
	    "${CMAKE_SHARED_LINKER_FLAGS} -undefined_warning \
	    -fvisibility=hidden -static-libgcc -static-libstdc++")
else()
	set_target_properties(bp PROPERTIES LINK_FLAGS
	    "${CMAKE_SHARED_LINKER_FLAGS} -rdynamic -nodefaultlibs \
	    -undefined_warning -fPIC -fvisibility=hidden \
	    -static-libgcc -static-libstdc++")
endif()
set_target_properties(bp PROPERTIES LINKER_LANGUAGE CXX)

set(BPB_PLUGIN_OUTPUT_ROOT "${CMAKE_SOURCE_DIR}/.." CACHE PATH "Plugin artifact directory")
set_target_properties(bp PROPERTIES RUNTIME_OUTPUT_DIRECTORY
    "${BPB_PLUGIN_OUTPUT_ROOT}/${PLUGIN_BIN_OUTDIR}")
set_target_properties(bp PROPERTIES LIBRARY_OUTPUT_DIRECTORY
    "${BPB_PLUGIN_OUTPUT_ROOT}/${PLUGIN_BIN_OUTDIR}")
if(APPLE)
    target_link_options(bp PRIVATE "-Wl,-map,${CMAKE_CURRENT_BINARY_DIR}/BetterPushback.map")
else()
    target_link_options(bp PRIVATE "-Wl,-Map,${CMAKE_CURRENT_BINARY_DIR}/BetterPushback.map")
endif()
set_target_properties(bp PROPERTIES OUTPUT_NAME "BetterPushback.xpl")
