# xbe_recomp for android arm64: the sdk's recompiler, as tools/CMakeLists.txt builds it for the pc, to run on the quest
cmake_minimum_required(VERSION 3.22)
project(xbe_recomp_android C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(REPO ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
set(SDK ${REPO}/ref/XboxXBE-Recomp CACHE PATH "the sdk at the pinned commit")
if(NOT EXISTS ${SDK}/tools/recomp/main.cpp)
    message(FATAL_ERROR "no sdk at ${SDK}")
endif()

# same tags as tools/CMakeLists.txt; FETCHCONTENT_SOURCE_DIR_* can point at the pc build's checkouts
include(FetchContent)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zydis GIT_REPOSITORY https://github.com/zyantific/zydis.git GIT_TAG v4.1.1 GIT_SHALLOW TRUE)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(zydis tomlplusplus)

file(GLOB RECOMP_SOURCES ${SDK}/tools/recomp/*.cpp)
add_executable(xbe_recomp ${RECOMP_SOURCES})
target_include_directories(xbe_recomp PRIVATE ${SDK}/runtime ${SDK}/tools/recomp)
target_link_libraries(xbe_recomp PRIVATE Zydis tomlplusplus::tomlplusplus)
# one stripped executable needing only the system's libc/libm/libdl (c++_static)
target_link_options(xbe_recomp PRIVATE -s)
