#!/usr/bin/env bash
# Builds $WORK/profile/libprofile.a, which PROFILE=generate links, from the
# directory compiler-rt of the LLVM that the SDK's compiler is from.
#
#   profile/build-runtime.sh /path/to/llvm-project/compiler-rt
PROFILE=none
. "$(dirname "$0")/../scripts/common.sh"
require_sdk
source=${1:?compiler-rt directory}
out=$WORK/profile/runtime
rm -rf "$out"; mkdir -p "$out"
flags=(-O2 -DCOMPILER_RT_PROFILE_BAREMETAL -I"$source/include" -I"$source/lib/profile" -c)
for name in InstrProfiling InstrProfilingBuffer InstrProfilingInternal InstrProfilingPlatformLinux InstrProfilingVersionVar InstrProfilingWriter; do
  "$REPO/toolchain/sym-cc" "${flags[@]}" "$source/lib/profile/$name.c" -o "$out/$name.o"
done
"$REPO/toolchain/sym-c++" "${flags[@]}" "$REPO/profile/runtime.cpp" -o "$out/runtime.o"
rm -f "$WORK/profile/libprofile.a"
"$SDK/bin/llvm-ar" rcs "$WORK/profile/libprofile.a" "$out"/*.o
