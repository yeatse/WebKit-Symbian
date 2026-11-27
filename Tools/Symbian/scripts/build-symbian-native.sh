#!/usr/bin/env bash
# Builds symbian-native from symbian-platform 0.3.0 with
# patches/symbian-native (large images/unwind tables and validated LLD thunks).
. "$(dirname "$0")/common.sh"
mkdir -p "$WORK"
JSON=${NLOHMANN_JSON_SRC:-$WORK/src/nlohmann-json}
SYMBIAN_NATIVE_TESTS=${SYMBIAN_NATIVE_TESTS:-ON}
if [ ! -d "$SYMBIAN_PLATFORM_SRC/.git" ]; then
  git clone -q --depth 1 --branch v0.3.0 \
    https://github.com/hpnkv/symbian-platform "$SYMBIAN_PLATFORM_SRC"
fi
if [ ! -d "$JSON" ]; then
  git clone -q --depth 1 --branch v3.12.0 https://github.com/nlohmann/json "$JSON"
fi
# zlib.net answers CI runners with a challenge page; GitHub serves the same
# archive, which the script still checks against its pinned digest.
sed -i 's|https://zlib.net/fossils/zlib-1.3.1.tar.gz|https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz|' \
  "$SYMBIAN_PLATFORM_SRC/scripts/bootstrap_wheel_deps.sh"
# The repository's host dependencies (static OpenSSL, libusb, Boost).
export SYMBIAN_DEPS_PREFIX=${SYMBIAN_DEPS_PREFIX:-$SYMBIAN_PLATFORM_SRC/.symbian/host-deps}
(cd "$SYMBIAN_PLATFORM_SRC" &&
  CMAKE_BUILD_PARALLEL_LEVEL="$JOBS" scripts/bootstrap_wheel_deps.sh > "$WORK/symbian-native-deps.log" 2>&1)
# Cache entries may already contain overlapping patches. Verify the complete
# stack against v0.3.0; individual reverse checks are not valid after later edits.
python3 "$REPO/scripts/apply-native-patches.py" \
  --source "$SYMBIAN_PLATFORM_SRC" --base v0.3.0 \
  --patch-dir "$REPO/patches/symbian-native"
test_options=()
if [ -f "$SDK/host/lib/cmake/GTest/GTestConfig.cmake" ]; then
  test_options+=(-DGTest_DIR="$SDK/host/lib/cmake/GTest")
fi
cmake -S "$SYMBIAN_PLATFORM_SRC" -B "$SYMBIAN_NATIVE_BUILD" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DSYMBIAN_BUILD_PYTHON=OFF \
  -DSYMBIAN_BUILD_GUI_EXAMPLE=OFF -DSYMBIAN_BUILD_NATIVE_EXAMPLES=OFF \
  -DBUILD_TESTING="$SYMBIAN_NATIVE_TESTS" "${test_options[@]}" \
  -DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON="$JSON" \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ > "$WORK/symbian-native-configure.log" 2>&1
ninja -C "$SYMBIAN_NATIVE_BUILD" -j "$JOBS" symbian_native_tool > "$WORK/symbian-native-build.log" 2>&1
if [ "$SYMBIAN_NATIVE_TESTS" = ON ]; then
  ninja -C "$SYMBIAN_NATIVE_BUILD" -j "$JOBS" symbian_e32_test >> "$WORK/symbian-native-build.log" 2>&1
  ctest --test-dir "$SYMBIAN_NATIVE_BUILD" --output-on-failure \
    -R '^symbian_e32_test$' | tee "$WORK/symbian-native-tests.log"
fi
# Exercise the cached/already-patched path on a fresh CI build too.
python3 "$REPO/scripts/apply-native-patches.py" \
  --source "$SYMBIAN_PLATFORM_SRC" --base v0.3.0 \
  --patch-dir "$REPO/patches/symbian-native"
ls -la "$SYMBIAN_NATIVE"
