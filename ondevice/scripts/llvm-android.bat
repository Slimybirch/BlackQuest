@echo off
rem clang and lld from the official llvm source, cross-built with the ndk to run on the quest (android arm64)
setlocal
set "ROOT=%~dp0..\.."
set "OUT=%ROOT%\out\ondevice"
set "SRC=%OUT%\src\llvm-project-19.1.7.src"
set "NDK=%ROOT%\toolchain\android-sdk\ndk\28.2.13676358"
set "PATH=%ROOT%\toolchain\android-sdk\cmake\3.31.6\bin;%PATH%"
if not exist "%OUT%\host-tblgen\bin\llvm-tblgen.exe" (echo run host-tblgen.bat first & exit /b 1)
rem c++_static and -s: one self-contained, stripped executable each, needing only the system's libc/libm/libdl
cmake -G Ninja -S "%SRC%\llvm" -B "%OUT%\llvm-android" -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_TOOLCHAIN_FILE="%NDK%\build\cmake\android.toolchain.cmake" ^
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static ^
  -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD=AArch64 ^
  -DLLVM_HOST_TRIPLE=aarch64-unknown-linux-android29 -DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-unknown-linux-android29 ^
  -DLLVM_NATIVE_TOOL_DIR="%OUT%\host-tblgen\bin" ^
  -DLLVM_TABLEGEN="%OUT%\host-tblgen\bin\llvm-tblgen.exe" -DCLANG_TABLEGEN="%OUT%\host-tblgen\bin\clang-tblgen.exe" ^
  -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF ^
  -DLLVM_INCLUDE_UTILS=OFF -DLLVM_BUILD_UTILS=OFF -DLLVM_BUILD_TOOLS=OFF ^
  -DCLANG_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_DOCS=OFF -DCLANG_ENABLE_ARCMT=OFF -DCLANG_ENABLE_STATIC_ANALYZER=OFF ^
  -DCLANG_BUILD_TOOLS=OFF -DCLANG_PLUGIN_SUPPORT=OFF -DLLVM_ENABLE_PLUGINS=OFF ^
  -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_LIBEDIT=OFF ^
  -DLLVM_ENABLE_TERMINFO=OFF -DLLVM_ENABLE_LIBPFM=OFF -DLLVM_ENABLE_BINDINGS=OFF -DLLVM_ENABLE_PIC=ON ^
  -DCMAKE_EXE_LINKER_FLAGS="-s -Wl,--gc-sections" -DCMAKE_C_FLAGS="-ffunction-sections -fdata-sections" ^
  -DCMAKE_CXX_FLAGS="-ffunction-sections -fdata-sections" || exit /b 1
cmake --build "%OUT%\llvm-android" --target clang lld || exit /b 1
