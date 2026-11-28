#!/usr/bin/env bash
# Builds dlllimit.sis in $PROBE_BUILD; everything in it installs on E:.
set -euo pipefail
probe_source=$(cd "$(dirname "$0")" && pwd)
probe_webkit=$(cd "$probe_source/../../../.." && pwd)
probe_work=${SYMBIAN_WEBKIT_WORK:-"$probe_webkit/../symbian-work"}
probe_build=${PROBE_BUILD:-"$probe_work/build/dll-limit-probe"}
probe_sdk=${SYMBIAN_SDK_PREFIX:?Set SYMBIAN_SDK_PREFIX to the SDK root}
"$probe_sdk/bin/cmake" -S "$probe_source" -B "$probe_build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$probe_sdk/cmake/symbian-arm.cmake" \
    -DSYMBIAN_SDK_PREFIX="$probe_sdk" -DCMAKE_MAKE_PROGRAM="$probe_sdk/bin/ninja" \
    -DCMAKE_BUILD_TYPE=Release
"$probe_sdk/bin/ninja" -C "$probe_build"
files=(--file "$probe_build/e32/dlllimit.exe=e:\\sys\\bin\\dlllimit.exe")
for image in "$probe_build"/dlllim*.dll; do
    files+=(--file "$image=e:\\sys\\bin\\$(basename "$image")")
    python3 -I -c 'import struct,sys,os
h=open(sys.argv[1],"rb").read(0x80)
code,data=struct.unpack_from("<II",h,0x30)
print("%-20s code %8.3f MiB  data %6.3f MiB  file %8.3f MiB"%(os.path.basename(sys.argv[1]),code/2**20,data/2**20,os.path.getsize(sys.argv[1])/2**20))' "$image"
done
python3 "$probe_webkit/Tools/Symbian/scripts/make-sis.py" --uid 0xE1A5C3E0 \
    --name "DLL limit probe" --vendor symbian-webkit --version 1.0.0 \
    --platform 0x20022E6D=S60ProductID --platform 0x20032DE7=S60ProductID \
    "${files[@]}" --output "$probe_build/dlllimit.sis"
ls -l "$probe_build/dlllimit.sis"
