#!/usr/bin/env bash
# Builds, for speed and as ARM code, what the SDK ships as Thumb code or calls
# the kernel for: memory allocation, thread-local data, memcpy() and its kin,
# 64-bit division, FreeType, zlib and libpng. Installed into
# $DEPS_DIR/install/lib/arm, which the browser links instead (runtime/).
. "$(dirname "$0")/common.sh"
require_sdk
src=$DEPS_DIR/src
out=$DEPS_DIR/install/lib/arm
obj=$DEPS_DIR/runtime
platform=$WORK/symbian-platform/cpp/symbian/runtime
here=$REPO/runtime
mkdir -p "$src" "$out" "$obj"
# The 808's boot loader turns unaligned access on (SCTLR 0xC02805: U set, A clear).
flags="-O2 -march=armv6kz -munaligned-access -mtune=arm1176jzf-s -mfloat-abi=softfp -mfpu=vfpv2 -fno-math-errno -fomit-frame-pointer -DNDEBUG -D__LIBM_ALIASES_H__"

fetch_source() { # fetch_source URL DIR SHA256
  local archive=$src/$(basename "$1")
  [ -f "$archive" ] || curl -sSfL -o "$archive" "$1"
  echo "$3  $archive" | shasum -a 256 -c - > /dev/null
  [ -d "$src/$2" ] || tar -xf "$archive" -C "$src"
}
fetch_git() { # fetch_git URL DIR REVISION
  [ -d "$src/$2" ] || git clone -q "$1" "$src/$2"
  git -C "$src/$2" checkout -q "$3"
}
fetch_git https://github.com/microsoft/mimalloc mimalloc d4881d338125e1cb7c47ba4cfb398d6f7c0c8d45
fetch_git https://github.com/bavison/arm-mem arm-mem ee8ac1d
# The SDK's revision, whose headers WebCore is compiled with.
if [ ! -d "$src/freetype" ]; then
  git init -q "$src/freetype"
  git -C "$src/freetype" fetch -q --depth 1 https://github.com/freetype/freetype f42ce25563b73fed0123d18a2556b9ba01d2c76b
  git -C "$src/freetype" checkout -q FETCH_HEAD
fi
fetch_source https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.xz zlib-1.3.1 38ef96b8dfe510d42707d9c781877914792541133e1870841463bfa73f883e32
fetch_source https://download.sourceforge.net/libpng/libpng-1.6.53.tar.xz libpng-1.6.53 1d3fb8ccc2932d04aa3663e22ef5ef490244370f4e568d7850165068778d98d4

pids=()
compile() { # compile GROUP SOURCE FLAGS...
  local group=$1 source=$2 compiler=$REPO/toolchain/sym-cc; shift 2
  case $source in *.cc) compiler=$REPO/toolchain/sym-c++ ;; esac
  "$compiler" $flags "$@" -c "$source" -o "$obj/$group/$(basename "$source").o" &
  pids+=($!)
}
archive() { # archive GROUP
  local pid; for pid in "${pids[@]}"; do wait "$pid"; done; pids=()
  rm -f "$out/lib$1.a"
  "$SDK/bin/llvm-ar" rcs "$out/lib$1.a" "$obj/$1"/*.o
}
group() { rm -rf "$obj/$1"; mkdir -p "$obj/$1"; }

group runtime
# LLVM's assembler knows neither .func nor the divided syntax, and does not
# read "align" where no argument has that name, nor "2log2cl", as GNU's does.
cond='(eq|ne|cs|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)'
mkdir -p "$obj/arm-mem"
for file in "$src"/arm-mem/{arm-mem.h,*-v6l.S}; do
  sed -E -e '/^ *\.func/d' -e '/^ *\.endfunc/d' -e 's/^( *)\.arch armv6$/&\
    .syntax unified/' \
    -e 's/^( *memcpy_leading_15bytes backwards), align$/\1, 1/' -e 's/2log2cl/log2cl/' \
    -e "s/^([0-9]*:? +)(ldr|str)$cond(b|h|sh|sb|d) /\\1\\2\\4\\3 /" -e "s/^([0-9]*:? +)(ldm|stm)$cond(ia|ib|da|db) /\\1\\2\\4\\3 /" \
    -e "s/^([0-9]*:? +)(add|adc|sub|sbc|rsb|and|orr|eor|bic|mov|mvn)${cond}s /\\1\\2s\\3 /" "$file" > "$obj/arm-mem/$(basename "$file")"
done
for name in memcmp memcpymove memset; do compile runtime "$obj/arm-mem/$name-v6l.S" -I"$obj/arm-mem"; done
compile runtime "$here/memory.S"
compile runtime "$here/int64.c" -fno-builtin
compile runtime "$here/threads.c"
compile runtime "$here/mutex.cc" -std=c++23 -fno-exceptions -fno-rtti -fno-threadsafe-statics
mi="$src/mimalloc"
# Page information found by alignment would give each 16 MB arena 48 MB of addresses.
mimalloc_flags="-std=gnu11 -fdeclspec -Wno-ignored-attributes -I$here -I$mi/include -I$SDK/include/abseil -include $here/port.h
  -DMI_DEBUG=0 -DMI_DEFAULT_ARENA_RESERVE=16384 -DMI_FREE_USE_PAGEMAP=1 -DSYMBIAN_RUNTIME_MIMALLOC=1"
compile runtime "$here/heap.c" $mimalloc_flags
# Threads each have pages of 64 KB for every size they use; do not commit them whole.
sed 's/^  { 0,\(.*MI_OPTION(page_commit_on_demand)\)/  { 1,\1/' "$mi/src/options.c" > "$mi/src/options-symbian.c"
grep -q '^  { 1,.*page_commit_on_demand' "$mi/src/options-symbian.c"
for name in alloc alloc-aligned alloc-posix arena bitmap heap init libc options-symbian os page page-map \
    prim/prim-tls random sample-guarded sample-profile stats subproc theap threadlocal; do
  mkdir -p "$obj/runtime"
  "$REPO/toolchain/sym-cc" $flags $mimalloc_flags -c "$mi/src/$name.c" -o "$obj/runtime/mi-$(basename "$name").o" &
  pids+=($!)
done
compile runtime "$platform/mimalloc_prim.c" $mimalloc_flags
# heap.cc's plain versions give way to memory.S and arm-mem.
sed -E 's/^extern "C" (void|size_t|int) (__aeabi_mem|strlen|memcmp)/extern "C" [[gnu::weak]] \1 \2/' "$platform/heap.cc" > "$obj/heap.cc"
for file in "$obj/heap.cc" "$platform"/{sdk_heap,sdk_mimalloc_pages}.cc; do
  compile runtime "$file" -std=c++23 -fno-exceptions -fno-rtti -I"$platform" -I"$SDK/include/abseil" \
    -DSYMBIAN_RUNTIME_MIMALLOC=1 -DSYMBIAN_MIMALLOC_ADDRESS_BUDGET_BYTES=536870912
done
archive runtime

group freetype
ft=$src/freetype
for file in autofit/autofit base/{ftbase,ftbbox,ftbdf,ftbitmap,ftcid,ftfstype,ftgasp,ftglyph,ftgxval,ftinit,ftmm,ftotval,ftpatent,ftpfr,ftstroke,ftsynth,fttype1,ftwinfnt,ftsystem,ftdebug} \
    bdf/bdf bzip2/ftbzip2 cache/ftcache cff/cff cid/type1cid gzip/ftgzip lzw/ftlzw pcf/pcf pfr/pfr psaux/psaux pshinter/pshinter \
    psnames/psnames raster/raster sdf/sdf sfnt/sfnt smooth/smooth svg/svg truetype/truetype type1/type1 type42/type42 winfonts/winfnt; do
  compile freetype "$ft/src/$file.c" -DFT2_BUILD_LIBRARY -I"$ft/include"
done
archive freetype

group z
for name in adler32 compress crc32 deflate infback inffast inflate inftrees trees uncompr zutil gzclose gzlib gzread gzwrite; do
  compile z "$src/zlib-1.3.1/$name.c" -DHAVE_UNISTD_H -Wno-implicit-function-declaration
done
archive z

group png
[ -f "$src/libpng-1.6.53/pnglibconf.h" ] || cp "$SDK/include/portable/png/pnglibconf.h" "$src/libpng-1.6.53/"
for name in png pngerror pngget pngmem pngpread pngread pngrio pngrtran pngrutil pngset pngtrans pngwio pngwrite pngwtran pngwutil; do
  compile png "$src/libpng-1.6.53/$name.c" -I"$src/zlib-1.3.1"
done
archive png
ls -la "$out"
