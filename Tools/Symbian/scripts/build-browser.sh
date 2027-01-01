#!/usr/bin/env bash
# Builds the browser's programs of browser/ after build-webcore.sh: wkbrowser.exe
# with its resources, brwebkit.exe (the engine process) and brwebkitsetup.exe.
#
#   SHELL_ONLY=1 scripts/build-browser.sh   without the engine
. "$(dirname "$0")/common.sh"
require_sdk
build=$BROWSER_BUILD
"$SDK/bin/cmake" -S "$REPO/browser" -B "$build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$SDK/cmake/symbian-arm.cmake" -DSYMBIAN_SDK_PREFIX="$SDK" \
  -DCMAKE_MAKE_PROGRAM="$SDK/bin/ninja" -DCMAKE_BUILD_TYPE=Release \
  -DSYMBIAN_NATIVE_CONVERTER="$SYMBIAN_NATIVE" \
  -DWEBKIT_SOURCE_DIR="$WEBKIT_SRC" -DWEBKIT_BUILD_DIR="$WEBCORE_BUILD" \
  -DDEPS_DIR="$DEPS_DIR/install" -DICU_LIBRARY_DIR="$ICU_DIR/install/lib" \
  -DJPEG_LIBRARY="${SYMBIAN_JPEG_PREFIX:-$DEPS_DIR/install}/lib/libjpeg.a" \
  -DBROWSER_VERSION="$(package_version)" \
  -DBROWSER_ENGINE="$([ -n "${SHELL_ONLY:-}" ] && echo OFF || echo ON)" \
  -DBROWSER_SYMBOL_ORDER="${PROFILE:+${PROFILE%.profdata}.order}" \
  -DBROWSER_PROFILE_RUNTIME="$PROFILE_RUNTIME" > "$WORK/browser-configure.log"
"$SDK/bin/ninja" -j"$JOBS" -C "$build" > "$WORK/browser-build.log"

header() { python3 "$REPO/scripts/e32-header.py" "$build/e32/$1.exe" "${@:2}"; }
# Those of the phone's own browser: ReadDeviceData, WriteDeviceData,
# NetworkControl, SwEvent, NetworkServices, LocalServices, ReadUserData,
# WriteUserData and UserEnvironment.
header wkbrowser 0x10000 0x1000000 0x14000 --capabilities=0x9f430
# TCB, PowerMgmt and AllFiles.
header brwebkitsetup 0x1000 0x100000 0x4000 --capabilities=0x805
if [ -z "${SHELL_ONLY:-}" ]; then
  # Browsers know the engine by the version of the protocol. WebKit's ARMv6
  # code requires VFPv2 even when the ELF attributes omit it.
  protocol=$(sed -n 's/^const TInt KVersion = \([0-9]*\);$/\1/p' "$REPO/browser/client/EngineProtocol.h")
  header brwebkit "${BROWSER_HEAP_MIN:-0x100000}" "${BROWSER_HEAP_MAX:-0x3000000}" "${BROWSER_STACK:-0x100000}" \
    --fpu=vfpv2 --version="10.$protocol"
fi
ls -l "$build/e32/"
