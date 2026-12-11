# dot-source: . S:\BlackQuest-ondevice\env-desktop.ps1
$env:PATH = "S:\tools\cmake\bin;S:\tools\ninja;S:\tools\llvm\bin;" + $env:PATH
$env:VULKAN_SDK = "S:\tools\vulkan"
$env:OpenXR_DIR = "S:\tools\openxr\cmake"
# steam frame standalone: the steam runtime 4 arm64 sdk sysroot (cmake/aarch64-linux.cmake reads it)
$env:STEAMRT_ARM64_SYSROOT = "S:\tools\steamrt-arm64"
