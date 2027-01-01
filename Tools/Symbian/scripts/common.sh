# Shared settings for the build scripts. Override any of these in the
# environment before running build.sh or an individual step.
set -euo pipefail
# REPO is Tools/Symbian; WEBKIT_SRC is the WebKit checkout around it.
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WEBKIT_SRC=${WEBKIT_SRC:-$(cd "$REPO/../.." && pwd)}
WORK=${SYMBIAN_WEBKIT_WORK:-$WEBKIT_SRC/WebKitBuild/Symbian}
export SYMBIAN_SDK_PREFIX=${SYMBIAN_SDK_PREFIX:-$WORK/symbian-sdk}
SDK=$SYMBIAN_SDK_PREFIX
JOBS=${JOBS:-$(nproc)}

WEBKIT_BUILD=${WEBKIT_BUILD:-$WORK/build/jsc}
E32_BUILD=${E32_BUILD:-$WORK/build/e32}
WEBCORE_BUILD=${WEBCORE_BUILD:-$WORK/build/webcore}
BROWSER_BUILD=${BROWSER_BUILD:-$WORK/build/browser}
ICU_DIR=${ICU_DIR:-$WORK/icu}
DEPS_DIR=${DEPS_DIR:-$WORK/deps}
SYMBIAN_PLATFORM_SRC=${SYMBIAN_PLATFORM_SRC:-$WORK/symbian-platform}
SYMBIAN_NATIVE_BUILD=${SYMBIAN_NATIVE_BUILD:-$WORK/symbian-native}
SYMBIAN_NATIVE=$SYMBIAN_NATIVE_BUILD/cpp/symbian/tools/symbian-native

ICU_TAG=release-70-1
# ICU_DATA=static links the ICU data into the images, where it is compressed and
# paged in like the code. ICU_DATA=file keeps it in icudt70l.dat, which every
# process reads into its heap from ICU_DATA_DIR on the phone.
ICU_DATA=${ICU_DATA:-static}
ICU_DATA_DIR=${ICU_DATA_DIR:-C:/resource/icu}
# Languages whose locale data is kept, or "all".
ICU_LOCALES=${ICU_LOCALES:-"en zh ja ko es fr de ru pt it ar hi tr vi id th nl pl uk ms"}

# Optimization for the code in the images: -Os (default) or -O2/-O3.
# CMake's Release default, -O3, made wkbrowser.exe's code 34 MB.
# PROFILE=<file>.profdata instead builds what the profile found hot for speed
# and the rest for size; <file>.order beside it gives the linker's order. The
# default is the one in profile/, if any; PROFILE=none builds without, and
# PROFILE=generate builds an engine that counts (profile/README.md).
if [ -z "${PROFILE:-}" ] && [ -f "$REPO/profile/browser.profdata.xz" ]; then
  PROFILE=$WORK/profile/browser.profdata
  if [ ! -f "$PROFILE" ] || [ "$REPO/profile/browser.profdata.xz" -nt "$PROFILE" ]; then
    mkdir -p "$WORK/profile"
    for kind in order profdata; do xz -dc "$REPO/profile/browser.$kind.xz" > "$WORK/profile/browser.$kind"; done
  fi
fi
PROFILE_RUNTIME=
if [ "${PROFILE:=none}" = generate ]; then
  OPTIMIZE="-O2 -mtune=arm1176jzf-s -fprofile-generate -mllvm -disable-vp -mllvm -static-func-full-module-prefix=false"
  JSC_OPTIMIZE=
  PROFILE_RUNTIME=$WORK/profile/libprofile.a
  export SYMBIAN_PROFILE_RUNTIME=$PROFILE_RUNTIME
  PROFILE=
elif [ "$PROFILE" = none ]; then
  PROFILE=
fi
if [ -n "$PROFILE" ]; then
  OPTIMIZE="-O2 -mtune=arm1176jzf-s -fprofile-use=$PROFILE -mllvm -static-func-full-module-prefix=false -mllvm -pgo-cold-func-opt=minsize -Wno-profile-instr-out-of-date -Wno-backend-plugin"
  JSC_OPTIMIZE=
fi
OPTIMIZE=${OPTIMIZE:--Os}
# JavaScriptCore and WTF alone are built for speed: JSC_OPTIMIZE, or empty to
# build them like the rest.
JSC_OPTIMIZE=${JSC_OPTIMIZE--O2}
# Assertions name the source files; keep the checkout's location out of them.
macro_prefix="-fmacro-prefix-map=$WEBKIT_SRC/="
release_flags=(-DCMAKE_C_FLAGS_RELEASE="$OPTIMIZE -DNDEBUG $macro_prefix" -DCMAKE_CXX_FLAGS_RELEASE="$OPTIMIZE -DNDEBUG $macro_prefix")
webkit_release_flags=("${release_flags[@]}" -DSYMBIAN_JSC_OPTIMIZE="$JSC_OPTIMIZE")

# Keep an explicit interpreter fallback and allow each execution tier to be
# built independently. Use separate build directories when switching modes.
SYMBIAN_JSC_MODE=${SYMBIAN_JSC_MODE:-dfg}
case "$SYMBIAN_JSC_MODE" in
  dfg)      jit_flags=(-DENABLE_JIT=ON -DENABLE_DFG_JIT=ON -DENABLE_C_LOOP=OFF) ;;
  baseline) jit_flags=(-DENABLE_JIT=ON -DENABLE_DFG_JIT=OFF -DENABLE_C_LOOP=OFF) ;;
  llint)    jit_flags=(-DENABLE_JIT=OFF -DENABLE_DFG_JIT=OFF -DENABLE_C_LOOP=OFF) ;;
  cloop)    jit_flags=(-DENABLE_JIT=OFF -DENABLE_DFG_JIT=OFF -DENABLE_C_LOOP=ON) ;;
  *) echo "Unknown SYMBIAN_JSC_MODE: $SYMBIAN_JSC_MODE (use dfg, baseline, llint or cloop)" >&2; exit 1 ;;
esac

step() { printf '\n== %s\n' "$*"; }

# A package's version is WebKit's, with BUILD_NUMBER in the last of its three
# parts: build 204 of WebKit 2.54.2 is 2.54.2204. SIS_VERSION overrides it.
webkit_version() { sed -n "s/^set(PROJECT_VERSION_$1 \([0-9]*\))\$/\1/p" "$WEBKIT_SRC/Source/cmake/OptionsSymbian.cmake"; }
package_version() {
  echo "${SIS_VERSION:-$(webkit_version MAJOR).$(webkit_version MINOR).$(($(webkit_version MICRO) * 1000 + 10#${BUILD_NUMBER:-0} % 1000))}"
}

require_sdk() {
  if [ ! -x "$SDK/bin/clang++" ] || [ ! -f "$SDK/cmake/symbian-arm.cmake" ]; then
    echo "SYMBIAN_SDK_PREFIX ($SDK) is not a symbian-platform 0.3.0 SDK" >&2
    exit 1
  fi
}

# The file with Mozilla's trusted roots, as curl's maintainers extract them.
ca_bundle() {
  local bundle=$WORK/downloads/cacert-2026-09-25.pem
  if [ ! -f "$bundle" ]; then
    mkdir -p "$(dirname "$bundle")"
    curl -sSfL -o "$bundle.tmp" "https://curl.se/ca/$(basename "$bundle")"
    echo "a41b5d356aea97a529fe27e0f7316d2f9d946d75927476cf9cf1b90637d00505  $bundle.tmp" | sha256sum -c --quiet
    mv "$bundle.tmp" "$bundle"
  fi
  echo "$bundle"
}
