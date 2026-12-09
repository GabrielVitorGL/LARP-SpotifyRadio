#!/usr/bin/env bash
set -euo pipefail
sdk="${XWIN_DIR:-$HOME/.cache/cargo-xwin/xwin}"
[[ "$sdk" = /* ]] || sdk="$PWD/$sdk"
cd "$(dirname "$0")/.."
root=$PWD
if [[ ! -f "$sdk/crt/include/vector" || ! -f "$sdk/sdk/include/um/windows.h" ]]; then
    echo 'Set XWIN_DIR to the Windows SDK and CRT directory produced by xwin splat.' >&2
    exit 1
fi
mkdir -p build/linux/mods
cd build/linux
common=(--target=x86_64-pc-windows-msvc /nologo /W4 /EHsc /std:c++17 /O2 /MT
    "/imsvc$sdk/crt/include" "/imsvc$sdk/sdk/include/ucrt" "/imsvc$sdk/sdk/include/shared"
    "/imsvc$sdk/sdk/include/um" "/imsvc$sdk/sdk/include/winrt")
libs=("/libpath:$sdk/crt/lib/x86_64" "/libpath:$sdk/sdk/lib/ucrt/x86_64" "/libpath:$sdk/sdk/lib/um/x86_64")
lld-link /lib /nologo /machine:x64 "/def:$root/src/radio-trial/ViceHook.def" /out:ViceHook.lib
clang-cl "${common[@]}" -fuse-ld=lld /LD "$root/src/radio-trial/RadioTrial.cpp" ViceHook.lib \
    /link "${libs[@]}" /out:mods/zSpotifyRadioTrial.dll
clang-cl "${common[@]}" -fuse-ld=lld "$root/src/spatial-radio/SpatialAudio.cpp" \
    /link "${libs[@]}" /out:mods/SpotifySpatialAudio.exe /subsystem:windows /entry:mainCRTStartup \
    xaudio2.lib mmdevapi.lib ole32.lib runtimeobject.lib
clang-cl "${common[@]}" -fuse-ld=lld "$root/src/radio-trial/LinuxDesktop.cpp" \
    /link "${libs[@]}" /out:mods/SpotifyRadioMetadata.exe /subsystem:windows /entry:wmainCRTStartup
cp "$root/config/SpotifyRadio.ini" mods/
cp "$root/Install.mjs" "$root/linux/run.py" "$root/LICENSE" "$root/README.md" .
cp -r "$root/tools" "$root/assets" .
