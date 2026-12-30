cmake_minimum_required(VERSION 3.16)
project(BPBSupportP4 LANGUAGES C CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../../deps/BPBDependencies.cmake")
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../src/support" support)
