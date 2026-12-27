#!/usr/bin/env bash
# Builds browser.exe (the AVKON shell around the Symbian WebView) with its
# AppArc registration and caption resources, after build-webcore.sh.
#
#   scripts/build-browser.sh            the browser
#   STUB=1 scripts/build-browser.sh     the shell with a stand-in engine
#   ENGINE=1 scripts/build-browser.sh   the engine process of browser/browserng
. "$(dirname "$0")/common.sh"
require_sdk
if [ -n "${ENGINE:-}" ]; then BROWSER_PRESENTATION=bitmap; fi
if [ "${BROWSER_PRESENTATION:-auto}" != bitmap ]; then
  python3 "$REPO/scripts/rebuild-sdk-screenplay.py" \
    --sdk "$SDK" --converter "$SYMBIAN_NATIVE" \
    --work "$WORK/sdk-screenplay-interfaces"
fi
if [ -n "${STUB:-}" ]; then
  build=$WORK/build/browser-stub
  options=(-DBROWSER_STUB_ENGINE=ON)
else
  build=$BROWSER_BUILD
  options=(-DBROWSER_STUB_ENGINE=OFF)
fi
if [ -n "${ENGINE:-}" ]; then
  build=$build-engine
  options+=(-DBROWSER_ENGINE_PROCESS=ON -DBROWSER_UID3=0xE1A5C003)
fi
options+=(-DBROWSER_SYMBOL_ORDER="${PROFILE:+${PROFILE%.profdata}.order}")
"$SDK/bin/cmake" -S "$REPO/browser" -B "$build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$SDK/cmake/symbian-arm.cmake" -DSYMBIAN_SDK_PREFIX="$SDK" \
  -DCMAKE_MAKE_PROGRAM="$SDK/bin/ninja" -DCMAKE_BUILD_TYPE=Release \
  -DSYMBIAN_NATIVE_CONVERTER="$SYMBIAN_NATIVE" \
  -DWEBKIT_SOURCE_DIR="$WEBKIT_SRC" -DWEBKIT_BUILD_DIR="$WEBCORE_BUILD" \
  -DDEPS_DIR="$DEPS_DIR/install" -DICU_LIBRARY_DIR="$ICU_DIR/install/lib" \
  -DJPEG_LIBRARY="${SYMBIAN_JPEG_PREFIX:-$DEPS_DIR/install}/lib/libjpeg.a" \
  -DBROWSER_PRESENTATION="${BROWSER_PRESENTATION:-auto}" \
  "${options[@]}" > "$WORK/browser-configure.log"
"$SDK/bin/ninja" -j"$JOBS" -C "$build" > "$WORK/browser-build.log"
# WebKit needs far more than a GUI application's default 1 MB heap, and its
# ARMv6 code requires VFPv2 even when the executable's own ELF attributes omit it.
flags=()
if [ -z "${STUB:-}" ]; then flags=(--fpu=vfpv2); fi
# The engine only runs on the 808, whose version of this library is 12.9.
if [ -n "${ENGINE:-}" ]; then flags+=(--import-version=mediaclientvideo=12); BROWSER_HEAP_MAX=${BROWSER_HEAP_MAX:-0x3000000}; fi
python3 "$REPO/scripts/e32-header.py" "$build/e32/browser.exe" \
  "${BROWSER_HEAP_MIN:-0x100000}" "${BROWSER_HEAP_MAX:-0x8000000}" "${BROWSER_STACK:-0x100000}" ${flags[@]+"${flags[@]}"}
ls -l "$build/e32/"
