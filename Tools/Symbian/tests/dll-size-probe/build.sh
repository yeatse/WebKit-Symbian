#!/usr/bin/env bash
# Builds dllprobe.sis in $PROBE_BUILD; everything in it installs on E:.
set -euo pipefail
probe_source=$(cd "$(dirname "$0")" && pwd)
probe_webkit=$(cd "$probe_source/../../../.." && pwd)
probe_work=${SYMBIAN_WEBKIT_WORK:-"$probe_webkit/../symbian-work"}
probe_build=${PROBE_BUILD:-"$probe_work/build/dll-size-probe"}
probe_sdk=${SYMBIAN_SDK_PREFIX:?Set SYMBIAN_SDK_PREFIX to the SDK root}
"$probe_sdk/bin/cmake" -S "$probe_source" -B "$probe_build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$probe_sdk/cmake/symbian-arm.cmake" \
    -DSYMBIAN_SDK_PREFIX="$probe_sdk" -DCMAKE_MAKE_PROGRAM="$probe_sdk/bin/ninja" \
    -DCMAKE_BUILD_TYPE=Release
"$probe_sdk/bin/ninja" -C "$probe_build"
files=()
for image in "$probe_build"/e32/dllprobe.exe "$probe_build"/e32/dllshell*.exe "$probe_build"/dllprobe*.dll; do
    files+=(--file "$image=e:\\sys\\bin\\$(basename "$image")")
done
python3 "$probe_webkit/Tools/Symbian/scripts/make-sis.py" --uid 0xE1A5C3C0 \
    --name "DLL size probe" --vendor symbian-webkit --version 1.0.0 \
    --platform 0x20022E6D=S60ProductID --platform 0x20032DE7=S60ProductID \
    "${files[@]}" --output "$probe_build/dllprobe.sis"
ls -l "$probe_build/dllprobe.sis" "$probe_build"/e32/*.exe "$probe_build"/dllprobe*.dll
