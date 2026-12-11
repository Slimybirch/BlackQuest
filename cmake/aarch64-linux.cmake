# steam frame standalone: linux arm64, cross-compiled from windows with llvm (clang, clang++, lld) against a steam
# runtime arm64 sysroot. cmake -B build-frame -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-linux.cmake
#   -DSTEAMRT_ARM64_SYSROOT=<sysroot>  (or the STEAMRT_ARM64_SYSROOT environment variable)
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)

# lld: the windows host has no gnu ld for arm64
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "-fuse-ld=lld")

# the sysroot: the cache variable, else the environment's; try_compile projects see it too
if(NOT STEAMRT_ARM64_SYSROOT AND DEFINED ENV{STEAMRT_ARM64_SYSROOT})
    set(STEAMRT_ARM64_SYSROOT "$ENV{STEAMRT_ARM64_SYSROOT}")
endif()
set(STEAMRT_ARM64_SYSROOT "${STEAMRT_ARM64_SYSROOT}" CACHE PATH "the steam runtime arm64 sysroot")
if(NOT STEAMRT_ARM64_SYSROOT)
    message(FATAL_ERROR "Set STEAMRT_ARM64_SYSROOT (cache or environment) to the steam runtime arm64 sysroot")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES STEAMRT_ARM64_SYSROOT)
set(CMAKE_SYSROOT "${STEAMRT_ARM64_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH "${STEAMRT_ARM64_SYSROOT}")

# the build's tools (python, git) from the host; libraries, headers and packages only from the sysroot
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# pkg-config (openxr's fallback in CMakeLists.txt) reads the sysroot's .pc files
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${STEAMRT_ARM64_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR} "${STEAMRT_ARM64_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig:${STEAMRT_ARM64_SYSROOT}/usr/share/pkgconfig")

# env-desktop.ps1 points these at the windows sdks; the sysroot has its own arm64 vulkan and openxr
unset(ENV{VULKAN_SDK})
unset(ENV{OpenXR_DIR})

# sdl: native wayland alongside x11 (needs a host wayland-scanner and pkg-config to find the sysroot's wayland)
set(SDL_WAYLAND ON CACHE BOOL "" FORCE)
