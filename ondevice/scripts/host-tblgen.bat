@echo off
rem the tablegen tools llvm's cross build runs on the pc: built from the same llvm source, so their output matches
setlocal
set "ROOT=%~dp0..\.."
set "OUT=%ROOT%\out\ondevice"
set "SRC=%OUT%\src\llvm-project-19.1.7.src"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 >nul
set "PATH=%ROOT%\toolchain\android-sdk\cmake\3.31.6\bin;%PATH%"
set "CLANGCL=%ROOT%\toolchain\llvm\bin\clang-cl.exe"
cmake -G Ninja -S "%SRC%\llvm" -B "%OUT%\host-tblgen" -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_C_COMPILER="%CLANGCL%" -DCMAKE_CXX_COMPILER="%CLANGCL%" ^
  -DLLVM_ENABLE_PROJECTS=clang -DLLVM_TARGETS_TO_BUILD=AArch64 ^
  -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF ^
  -DCLANG_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_DOCS=OFF -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF ^
  -DCMAKE_CXX_FLAGS="-D_MSVC_STL_USE_ABORT_AS_DOOM_FUNCTION" || exit /b 1
cmake --build "%OUT%\host-tblgen" --target llvm-tblgen clang-tblgen llvm-min-tblgen || exit /b 1
