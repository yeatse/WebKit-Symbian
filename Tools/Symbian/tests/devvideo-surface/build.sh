#!/usr/bin/env bash
# Builds e32/devvideosurface.exe and devvideosurface.sis, with the test streams, in $SURFACE_BUILD.
set -euo pipefail
source_dir=$(cd "$(dirname "$0")" && pwd)
webkit=$(cd "$source_dir/../../../.." && pwd)
work=${SYMBIAN_WEBKIT_WORK:-"$webkit/../symbian-work"}
build=${SURFACE_BUILD:-"$work/build/devvideo-surface"}
sdk=${SYMBIAN_SDK_PREFIX:?Set SYMBIAN_SDK_PREFIX to the SDK root}
"$sdk/bin/cmake" -S "$source_dir" -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$sdk/cmake/symbian-arm.cmake" \
    -DSYMBIAN_SDK_PREFIX="$sdk" -DCMAKE_MAKE_PROGRAM="$sdk/bin/ninja" \
    -DCMAKE_BUILD_TYPE=Release
"$sdk/bin/ninja" -C "$build"
python3 "$webkit/Tools/Symbian/scripts/e32-header.py" "$build/e32/devvideosurface.exe" 0x10000 0x2000000 0x40000
"$source_dir/../devvideo-probe/make-fixtures.sh" "$build/fixtures"
files=(--file "$build/e32/devvideosurface.exe=c:\\sys\\bin\\devvideosurface.exe")
for stream in avc-high-ipp-1280x720 avc-main-640x360 avc-high-1280x720 avc-high-1920x1080 avc-high-r0-1280x720; do
    for file in "$stream.264" "$stream.264.ts"; do
        files+=(--file "$build/fixtures/$file=c:\\data\\devvideosurface\\$file")
    done
done
python3 "$webkit/Tools/Symbian/scripts/make-sis.py" --uid 0xE1A5C3B7 \
    --name "DevVideo surface" --vendor symbian-webkit --version 1.0.0 \
    --platform 0x20022E6D=S60ProductID --platform 0x20032DE7=S60ProductID \
    "${files[@]}" --output "$build/devvideosurface.sis"
sha256sum "$build/e32/devvideosurface.exe" "$build/devvideosurface.sis"
