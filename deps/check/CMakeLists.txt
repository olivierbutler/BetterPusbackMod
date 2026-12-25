cmake_minimum_required(VERSION 3.15)
project(bpb_dependency_link_check LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include("${CMAKE_CURRENT_LIST_DIR}/../BPBDependencies.cmake")

# This is never a plugin or a runtime test. It forces representative archive
# symbols into a standalone executable so unresolved dependency links fail.
add_executable(dependency_link_check probe.cpp)
target_link_libraries(dependency_link_check PRIVATE BPB::Dependencies)
target_compile_definitions(dependency_link_check PRIVATE
    XPLM200=1 XPLM210=1 XPLM300=1 XPLM301=1 XPLM303=1 XPLM400=1 XPLM411=1 XPLM420=1)
if(APPLE)
    target_compile_definitions(dependency_link_check PRIVATE APL=1 IBM=0 LIN=0)
elseif(WIN32)
    target_compile_definitions(dependency_link_check PRIVATE APL=0 IBM=1 LIN=0 _WIN32_WINNT=0x0602)
    target_link_options(dependency_link_check PRIVATE -static-libgcc -static-libstdc++)
else()
    target_compile_definitions(dependency_link_check PRIVATE APL=0 IBM=0 LIN=1)
    # Unlike a plugin this executable has no X-Plane process to resolve GL.
    target_link_libraries(BPB::GLEW INTERFACE GL)
endif()
