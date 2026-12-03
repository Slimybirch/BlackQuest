@echo off
rem the whole compile test: host tablegen, clang+lld for android arm64, xbe_recomp for android arm64, the staged
rem toolchain, then the apk at out\ondevice\BlackQuest-CompileTest.apk. steps already done are skipped
setlocal
cd /d "%~dp0"
set "ROOT=%~dp0.."
set "OUT=%ROOT%\out\ondevice"
set "SRC=%OUT%\src\llvm-project-19.1.7.src"
set "TARBALL=%OUT%\src\llvm-project-19.1.7.src.tar.xz"

if exist "%SRC%\llvm\CMakeLists.txt" goto :havesrc
if not exist "%OUT%\src" mkdir "%OUT%\src"
if not exist "%TARBALL%" (
    echo [1/6] llvm 19.1.7 source from github.com/llvm/llvm-project
    curl -fL -o "%TARBALL%" https://github.com/llvm/llvm-project/releases/download/llvmorg-19.1.7/llvm-project-19.1.7.src.tar.xz || exit /b 1
)
rem only clang, lld and what they build from; the tests are left out
tar -xJf "%TARBALL%" -C "%OUT%\src" --exclude=*/test/* --exclude=*/unittests/* llvm-project-19.1.7.src/llvm llvm-project-19.1.7.src/clang llvm-project-19.1.7.src/lld llvm-project-19.1.7.src/cmake llvm-project-19.1.7.src/third-party llvm-project-19.1.7.src/libunwind || exit /b 1
:havesrc

echo [2/6] host tablegen
if not exist "%OUT%\host-tblgen\bin\clang-tblgen.exe" call scripts\host-tblgen.bat || exit /b 1
echo [3/6] clang and lld for android arm64 (an hour or so the first time)
call scripts\llvm-android.bat || exit /b 1
echo [4/6] xbe_recomp for android arm64
call scripts\recomp-android.bat || exit /b 1
echo [5/6] staging
python -I scripts\stage.py || exit /b 1
echo [6/6] apk
if not exist local.properties (echo sdk.dir=%ROOT:\=/%/toolchain/android-sdk)> local.properties
if exist "%ROOT%\toolchain\jdk17\lib\jvm.cfg" set "JAVA_HOME=%ROOT%\toolchain\jdk17"
call "%ROOT%\gradlew.bat" -p "%~dp0." assembleRelease || exit /b 1
copy /y app\build\outputs\apk\release\app-release.apk "%OUT%\BlackQuest-CompileTest.apk" >nul || exit /b 1
echo.
echo   %OUT%\BlackQuest-CompileTest.apk
