@echo off
rem xbe_recomp cross-built for android arm64 with the ndk
setlocal
set "ROOT=%~dp0..\.."
set "OUT=%ROOT%\out\ondevice"
set "NDK=%ROOT%\toolchain\android-sdk\ndk\28.2.13676358"
set "PATH=%ROOT%\toolchain\android-sdk\cmake\3.31.6\bin;%PATH%"
set "DEPS="
rem the pc recompiler build's checkouts when there, else cmake clones them
if exist "%ROOT%\out\build\android-tools\_deps\zydis-src\CMakeLists.txt" set "DEPS=-DFETCHCONTENT_SOURCE_DIR_ZYDIS=%ROOT%\out\build\android-tools\_deps\zydis-src -DFETCHCONTENT_SOURCE_DIR_TOMLPLUSPLUS=%ROOT%\out\build\android-tools\_deps\tomlplusplus-src"
cmake -G Ninja -S "%~dp0..\recomp" -B "%OUT%\recomp-android" -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_TOOLCHAIN_FILE="%NDK%\build\cmake\android.toolchain.cmake" ^
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static %DEPS% || exit /b 1
cmake --build "%OUT%\recomp-android" --target xbe_recomp || exit /b 1
