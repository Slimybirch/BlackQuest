@echo off
rem the on-device apk (out\ondevice\BlackQuest-OnDevice.apk): the game's host prebuilt as a static library, clang,
rem lld and xbe_recomp for arm64, and the toolchain; the headset builds the game from the player's disc at first launch.
rem BLACKQUEST_TOOLS_ROOT: the checkout with toolchain\, ref\ and generated\game (a worktree points at the main one);
rem only generated\game\image_symbols.h is read from it (config\game.toml's names and addresses)
setlocal
cd /d "%~dp0.."
set "ROOT=%CD%"
if not defined BLACKQUEST_TOOLS_ROOT set "BLACKQUEST_TOOLS_ROOT=%ROOT%"
set "TR=%BLACKQUEST_TOOLS_ROOT%"
set "OUT=%TR%\out\ondevice"
set "GEN=%TR%\generated\game"
if not exist "%GEN%\image_symbols.h" (echo no %GEN%\image_symbols.h: run build.bat once, it recompiles the game & exit /b 1)
if exist "%TR%\toolchain\jdk17\lib\jvm.cfg" set "JAVA_HOME=%TR%\toolchain\jdk17"
if not exist local.properties (echo sdk.dir=%TR:\=/%/toolchain/android-sdk)> local.properties

echo [1/5] clang, lld and xbe_recomp for android arm64
if not exist "%OUT%\llvm-android\bin\lld" (echo run ondevice\build.bat first: it builds llvm from source & exit /b 1)
if not exist "%OUT%\recomp-android\xbe_recomp" call ondevice\scripts\recomp-android.bat || exit /b 1
echo [2/5] the host kit
call "%ROOT%\gradlew.bat" -p "%ROOT%" :app:externalNativeBuildRelease -Pondevice -PondeviceOut=%OUT% -PxbeGenerated=%GEN% || exit /b 1
echo [3/5] staging
python -I ondevice\stage_game.py --root "%TR%" --out "%OUT%" || exit /b 1
echo [4/5] apk
call "%ROOT%\gradlew.bat" -p "%ROOT%" assembleRelease -Pondevice -PondeviceOut=%OUT% -PxbeGenerated=%GEN% || exit /b 1
echo [5/5] checking it carries nothing of the game
python -I ondevice\scripts\check_apk.py app\build\outputs\apk\release\app-release.apk || exit /b 1
copy /y app\build\outputs\apk\release\app-release.apk "%OUT%\BlackQuest-OnDevice.apk" >nul || exit /b 1
echo.
echo   %OUT%\BlackQuest-OnDevice.apk
