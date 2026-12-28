#!/usr/bin/env bash
# Static ARMv6 builds of the libraries WebCore needs beyond the SDK's own
# (FreeType, libpng, zlib, mbedTLS): libjpeg-turbo, HarfBuzz,
# libxml2, libxslt, SQLite, fontconfig, WOFF2/Brotli decoders, libpsl, libwebp,
# nghttp2, the TLS client (tls/) and the fast runtime (runtime/). Installed into $DEPS_DIR/install.
#
#   scripts/build-deps.sh [NAME...]     default: all, in dependency order
PROFILE=none  # of the engine
. "$(dirname "$0")/common.sh"
require_sdk
src=$DEPS_DIR/src
P=$DEPS_DIR/install
mkdir -p "$src" "$P/lib" "$P/include"

# VFPv2 with the soft-float calling convention, as for JavaScriptCore. Current
# Clang makes some old-C diagnostics errors by default; these libraries predate
# that. Open C's libm macro aliases are off, as the SDK does for C++: they turn
# the SDK's own ldexpl declaration into a conflicting scalbn. Open C declares no
# alloca.
cflags="-D__LIBM_ALIASES_H__ -Dalloca=__builtin_alloca $OPTIMIZE -mfloat-abi=softfp -mfpu=vfpv2 -Wno-error=incompatible-function-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types -Wno-error=cast-function-type-strict"
sdk_portable=$SDK/include/portable
sdk_lib=$SDK/lib/armv6
export CC=$REPO/toolchain/sym-cc CXX=$REPO/toolchain/sym-c++
export AR=$SDK/bin/llvm-ar RANLIB=$SDK/bin/llvm-ranlib
export PKG_CONFIG_PATH=$P/lib/pkgconfig PKG_CONFIG_LIBDIR=$P/lib/pkgconfig

fetch() {  # fetch URL DIR
  local archive=$src/$(basename "$1")
  [ -f "$archive" ] || curl -sSfL -o "$archive" "$1"
  if [ ! -d "$src/$2" ]; then
    case $archive in
      *.zip) (cd "$src" && unzip -q "$archive") ;;
      *) tar -xf "$archive" -C "$src" ;;
    esac
  fi
}

fetch_checked() { # fetch_checked URL ARCHIVE DIR SHA256
  local url=$1 archive=$src/$2 directory=$3 checksum=$4
  if [ ! -f "$archive" ]; then
    curl -sSfL -o "$archive.tmp" "$url"
    echo "$checksum  $archive.tmp" | sha256sum -c --quiet
    mv "$archive.tmp" "$archive"
  fi
  echo "$checksum  $archive" | sha256sum -c --quiet
  if [ ! -d "$src/$directory" ]; then
    tar -xf "$archive" -C "$src"
  fi
}

# The SDK's FreeType, libpng and zlib, described for configure scripts.
sdk_pkgconfig() {
  mkdir -p "$P/lib/pkgconfig"
  cat > "$P/lib/pkgconfig/freetype2.pc" <<EOF
Name: FreeType 2
Description: SDK FreeType
Version: 24.1.18
Cflags: -I$sdk_portable/freetype
Libs: -L$sdk_lib -lsymbian_portable_freetype
EOF
  cat > "$P/lib/pkgconfig/libpng.pc" <<EOF
Name: libpng
Description: SDK libpng
Version: 1.6.53
Cflags: -I$sdk_portable/png
Libs: -L$sdk_lib -lsymbian_portable_png -lsymbian_portable_zlib
EOF
  cat > "$P/lib/pkgconfig/zlib.pc" <<EOF
Name: zlib
Description: SDK zlib
Version: 1.3
Cflags: -I$sdk_portable/zlib
Libs: -L$sdk_lib -lsymbian_portable_zlib
EOF
  # build-icu.sh installs only ICU's libraries and headers.
  local icu=$ICU_DIR/install
  cat > "$P/lib/pkgconfig/icu-uc.pc" <<EOF
Name: icu-uc
Description: ICU common library (build-icu.sh)
Version: 70.1
Cflags: -I$icu/include
Libs: -L$icu/lib -licuuc -licudata
EOF
  cat > "$P/lib/pkgconfig/icu-i18n.pc" <<EOF
Name: icu-i18n
Description: ICU internationalization library (build-icu.sh)
Version: 70.1
Requires: icu-uc
Cflags: -I$icu/include
Libs: -L$icu/lib -licui18n
EOF
}

autotools() {  # autotools DIR SUBDIR [CONFIGURE OPTIONS...]: builds and installs SUBDIR only
  local dir=$src/$1 sub=$2; shift 2
  (cd "$dir" && CFLAGS="$cflags" CXXFLAGS="$cflags" ./configure --host=arm-linux-gnueabi \
     --prefix="$P" --enable-static --disable-shared "$@" \
   && make -C "$sub" -j"$JOBS" && make -C "$sub" install && make install-pkgconfigDATA)
}

cmake_build() {  # cmake_build DIR [CMAKE OPTIONS...]
  local dir=$src/$1; shift
  cmake -S "$dir" -B "$dir/build-symbian" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$REPO/toolchain/symbian-armv6.cmake" \
    -DCMAKE_C_FLAGS="$cflags" -DCMAKE_CXX_FLAGS="$cflags" \
    -DCMAKE_INSTALL_PREFIX="$P" -DCMAKE_PREFIX_PATH="$P" \
    -DCMAKE_FIND_ROOT_PATH="$P;$ICU_DIR/install" -DBUILD_SHARED_LIBS=OFF "$@"
  ninja -C "$dir/build-symbian" -j"$JOBS" install
}

build_sqlite() {
  fetch https://www.sqlite.org/2021/sqlite-amalgamation-3350500.zip sqlite-amalgamation-3350500
  local dir=$src/sqlite-amalgamation-3350500
  # Open C has no fchown, which SQLite uses only to keep a root process's
  # files owned by their original user. No mmap or extension loading.
  cat > "$dir/symbian-fchown.h" <<'EOF'
#include <sys/types.h>
#include <fcntl.h>
/* Open C aliases O_BINARY to O_BUFFERED. SQLite needs immediately visible
 * journal writes; Symbian file descriptors already use binary I/O by default. */
#undef O_BINARY
#define O_BINARY 0
static int sqliteNoFchown(int fd, uid_t uid, gid_t gid) { (void)fd; (void)uid; (void)gid; return 0; }
#define fchown sqliteNoFchown
EOF
  # Paths with a drive (C:\Data\WebKit\cookies.db) are absolute; the Unix
  # VFS put the current directory in front of them.
  grep -q 'Symbian: a drive' "$dir/sqlite3.c" || perl -0pi - "$dir/sqlite3.c" <<'EOF'
s{(static int mkFullPathname\(.*?int i, j;\n)}{$1  if( zPath[0] && zPath[1]==':' ){ /* Symbian: a drive path is absolute. */
    if( nPath+1>nOut ) return SQLITE_CANTOPEN_BKPT;
    memcpy(zOut, zPath, nPath+1);
    return SQLITE_OK;
  }
}s;
EOF
  grep -q 'Symbian: a drive' "$dir/sqlite3.c"
  "$CC" $cflags -include "$dir/symbian-fchown.h" -DSQLITE_OMIT_LOAD_EXTENSION \
    -DSQLITE_THREADSAFE=2 -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_MAX_MMAP_SIZE=0 -DSQLITE_OMIT_WAL -DHAVE_USLEEP=1 \
    -c "$dir/sqlite3.c" -o "$dir/sqlite3.o"
  "$AR" rcs "$P/lib/libsqlite3.a" "$dir/sqlite3.o"
  cp "$dir/sqlite3.h" "$dir/sqlite3ext.h" "$P/include/"
}

build_jpeg() {
  fetch_checked https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.2/libjpeg-turbo-3.1.2.tar.gz \
    libjpeg-turbo-3.1.2.tar.gz libjpeg-turbo-3.1.2 \
    8f0012234b464ce50890c490f18194f913a7b1f4e6a03d6644179fa0f867d0cf
  local dir=$src/libjpeg-turbo-3.1.2
  cmake -S "$dir" -B "$dir/build-symbian" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$REPO/toolchain/symbian-armv6.cmake" \
    -DCMAKE_C_FLAGS="$cflags" -DCMAKE_INSTALL_PREFIX="${SYMBIAN_JPEG_PREFIX:-$P}" \
    -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_SIMD=OFF \
    -DWITH_TURBOJPEG=OFF -DWITH_TOOLS=OFF -DWITH_TESTS=OFF
  ninja -C "$dir/build-symbian" -j"$JOBS" install
}

build_harfbuzz() {
  fetch https://github.com/harfbuzz/harfbuzz/releases/download/2.7.4/harfbuzz-2.7.4.tar.xz harfbuzz-2.7.4
  # HarfBuzz turns warnings into errors with pragmas that current Clang
  # widens (-Wcast-function-type covers FreeType's finalizer casts).
  cflags="$cflags -DHB_NO_PRAGMA_GCC_DIAGNOSTIC_ERROR" \
  PKG_CONFIG_PATH=$P/lib/pkgconfig:$ICU_DIR/install/lib/pkgconfig cmake_build harfbuzz-2.7.4 \
    -DHB_HAVE_FREETYPE=ON -DHB_HAVE_ICU=ON -DHB_HAVE_GLIB=OFF -DHB_HAVE_GOBJECT=OFF \
    -DHB_BUILD_UTILS=OFF -DHB_BUILD_SUBSET=OFF -DHB_BUILD_TESTS=OFF \
    -DFREETYPE_INCLUDE_DIRS="$sdk_portable/freetype" \
    -DFREETYPE_LIBRARY="$sdk_lib/libsymbian_portable_freetype.a" \
    -DICU_INCLUDE_DIR="$ICU_DIR/install/include"
}

build_libxml2() {
  fetch https://download.gnome.org/sources/libxml2/2.9/libxml2-2.9.12.tar.xz libxml2-2.9.12
  # The tarball has stale CMake metadata and concatenates a two-digit patch
  # version incorrectly. WebCore selects APIs using the resulting headers.
  sed -i -e 's/project(libxml2 VERSION 2.9.10 /project(libxml2 VERSION 2.9.12 /' \
    -e 's/set(LIBXML_VERSION ${LIBXML_MAJOR_VERSION}0${LIBXML_MINOR_VERSION}0${LIBXML_MICRO_VERSION})/math(EXPR LIBXML_VERSION "${LIBXML_MAJOR_VERSION} * 10000 + ${LIBXML_MINOR_VERSION} * 100 + ${LIBXML_MICRO_VERSION}")/' \
    "$src/libxml2-2.9.12/CMakeLists.txt"
  cmake_build libxml2-2.9.12 -DLIBXML2_WITH_ICONV=OFF -DLIBXML2_WITH_ICU=OFF \
    -DLIBXML2_WITH_LZMA=OFF -DLIBXML2_WITH_PYTHON=OFF -DLIBXML2_WITH_PROGRAMS=OFF \
    -DLIBXML2_WITH_TESTS=OFF -DLIBXML2_WITH_HTTP=OFF -DLIBXML2_WITH_FTP=OFF \
    -DLIBXML2_WITH_MODULES=OFF -DLIBXML2_WITH_LEGACY=OFF \
    -DZLIB_INCLUDE_DIR="$sdk_portable/zlib" -DZLIB_LIBRARY="$sdk_lib/libsymbian_portable_zlib.a"
}

build_libxslt() {
  fetch https://download.gnome.org/sources/libxslt/1.1/libxslt-1.1.35.tar.xz libxslt-1.1.35
  # XSLT for WebCore (XSLTProcessorLibxslt), which links libxslt only.
  # The libraries only: xsltproc has no option and needs libm and libdl.
  sed -i '/^add_executable(xsltproc/,/^install(TARGETS xsltproc/d' "$src/libxslt-1.1.35/CMakeLists.txt"
  cmake_build libxslt-1.1.35 -DLIBXSLT_WITH_CRYPTO=OFF -DLIBXSLT_WITH_DEBUGGER=OFF \
    -DLIBXSLT_WITH_MODULES=OFF -DLIBXSLT_WITH_PROFILER=OFF -DLIBXSLT_WITH_XSLT_DEBUG=OFF \
    -DLIBXSLT_WITH_PYTHON=OFF -DLIBXSLT_WITH_TESTS=OFF \
    -DZLIB_INCLUDE_DIR="$sdk_portable/zlib" -DZLIB_LIBRARY="$sdk_lib/libsymbian_portable_zlib.a"
}

build_fontconfig() {
  fetch_checked https://www.freedesktop.org/software/fontconfig/release/fontconfig-2.13.94.tar.xz \
    fontconfig-2.13.94.tar.xz fontconfig-2.13.94 \
    a5f052cb73fd479ffb7b697980510903b563bbb55b8f7a2b001fcfb94026003c
  # WebCore's FreeType font code selects fonts through fontconfig. The phone's
  # fonts are in Z:\resource\fonts; the configuration and cache live on C:.
  # Configuration files are parsed with libxml2 (built above) instead of expat.
  # Open C's sys/time.h has no BSD timercmp.
  cat > "$src/fontconfig-2.13.94/symbian-compat.h" <<'EOF2'
#include <sys/time.h>
#ifndef timercmp
#define timercmp(a, b, CMP) (((a)->tv_sec == (b)->tv_sec) ? ((a)->tv_usec CMP (b)->tv_usec) : ((a)->tv_sec CMP (b)->tv_sec))
#endif
EOF2
  python3 "$REPO/scripts/patch-fontconfig-paths.py" "$src/fontconfig-2.13.94"
  (cd "$src/fontconfig-2.13.94" && CFLAGS="$cflags -include $src/fontconfig-2.13.94/symbian-compat.h" LIBXML2_CFLAGS="-I$P/include/libxml2" \
     LIBXML2_LIBS="-L$P/lib -lxml2" ./configure --host=arm-linux-gnueabi --prefix="$P" \
     --enable-static --disable-shared --enable-libxml2 --disable-docs --disable-cache-build \
     --disable-nls --with-default-fonts=Z:/resource/fonts \
     --with-baseconfigdir=C:/resource/fontconfig --with-configdir=C:/resource/fontconfig/conf.d \
     --with-templatedir=C:/resource/fontconfig/conf.avail \
     --with-cache-dir=C:/Data/fontconfig-cache)
  make -C "$src/fontconfig-2.13.94/src" -j"$JOBS"
  make -C "$src/fontconfig-2.13.94/src" install
  make -C "$src/fontconfig-2.13.94" install-pkgconfigDATA
  make -C "$src/fontconfig-2.13.94/fontconfig" install
}

build_woff2() {
  # Release commits: Brotli 028fb5a23661f123017c060daa546b55cf4bde29,
  # WOFF2 1bccf208bca986e53a647dfe4811322adb06ecf8. Checksums pin bytes.
  fetch_checked https://codeload.github.com/google/brotli/tar.gz/refs/tags/v1.2.0 \
    brotli-1.2.0.tar.gz brotli-1.2.0 \
    816c96e8e8f193b40151dad7e8ff37b1221d019dbcb9c35cd3fadbfe6477dfec
  fetch_checked https://codeload.github.com/google/woff2/tar.gz/refs/tags/v1.0.2 \
    woff2-1.0.2.tar.gz woff2-1.0.2 \
    add272bb09e6384a4833ffca4896350fdb16e0ca22df68c0384773c67a175594
  # This decoder only uses integer std::abs. <complex> unnecessarily requires
  # long-double math declarations absent from Open C; <cstdlib> owns this API.
  python3 - "$src/woff2-1.0.2/src/woff2_dec.cc" <<'EOF'
import pathlib
import sys
path = pathlib.Path(sys.argv[1])
source = path.read_text()
before = '#include <complex>'
after = '#include <cstdlib> // Symbian: integer std::abs, no complex arithmetic.'
if before in source:
    if source.count(before) != 1:
        raise SystemExit('Unexpected WOFF2 decoder source')
    path.write_text(source.replace(before, after))
elif after not in source:
    raise SystemExit('Unexpected WOFF2 decoder source')
EOF
  # Upstream's install also builds encoder command-line programs, which
  # are not guest apps. Build/install only decoder and common libraries.
  cmake -S "$REPO/cmake/woff2" -B "$DEPS_DIR/woff2-build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$REPO/toolchain/symbian-armv6.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="$cflags" -DCMAKE_CXX_FLAGS="$cflags" \
    "${release_flags[@]}" -DCMAKE_INSTALL_PREFIX="$P" \
    -DBROTLI_SOURCE_DIR="$src/brotli-1.2.0" -DWOFF2_SOURCE_DIR="$src/woff2-1.0.2"
  ninja -C "$DEPS_DIR/woff2-build" -j"$JOBS" install
}

build_libpsl() {
  fetch https://github.com/rockdaboot/libpsl/releases/download/0.21.1/libpsl-0.21.1.tar.gz libpsl-0.21.1
  # The public suffix list is compiled in (no data files on the phone); ICU
  # handles internationalized domain names.
  (cd "$src/libpsl-0.21.1" && CFLAGS="$cflags" \
     PKG_CONFIG_PATH="$P/lib/pkgconfig:$ICU_DIR/install/lib/pkgconfig" ./configure \
     --host=arm-linux-gnueabi --prefix="$P" --enable-static --disable-shared \
     --enable-builtin=libicu --enable-runtime=libicu --disable-man --disable-gtk-doc)
  make -C "$src/libpsl-0.21.1/src" -j"$JOBS"
  make -C "$src/libpsl-0.21.1/src" install
  make -C "$src/libpsl-0.21.1/include" install
  make -C "$src/libpsl-0.21.1" install-pkgconfigDATA
}

build_webp() {
  fetch_checked https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz \
    libwebp-1.6.0.tar.gz libwebp-1.6.0 \
    e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564
  local dir=$src/libwebp-1.6.0
  [ -f "$dir/src/dsp/armv6.c" ] || patch -d "$dir" -p1 < "$REPO/patches/libwebp-1.6.0/0001-armv6-simd.patch"
  # ARM11 has no NEON, but the SIMD instructions of ARMv6.
  cmake_build libwebp-1.6.0 -DWEBP_ENABLE_SIMD=OFF \
    -DCMAKE_C_FLAGS="$cflags -fno-strict-aliasing -DWEBP_USE_ARMV6" -DWEBP_BUILD_ANIM_UTILS=OFF \
    -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_GIF2WEBP=OFF \
    -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF \
    -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF
}

build_nghttp2() {
  fetch_checked https://github.com/nghttp2/nghttp2/releases/download/v1.68.0/nghttp2-1.68.0.tar.xz \
    nghttp2-1.68.0.tar.xz nghttp2-1.68.0 \
    5511d3128850e01b5b26ec92bf39df15381c767a63441438b25ad6235def902c
  cmake_build nghttp2-1.68.0 -DENABLE_LIB_ONLY=ON -DBUILD_STATIC_LIBS=ON \
    -DENABLE_DOC=OFF -DBUILD_TESTING=OFF -DENABLE_FAILMALLOC=OFF
}

build_tls() {
  local commit=65146e3 source=$src/mbedtls-symbian
  if [ ! -d "$source" ]; then
    git clone -q https://github.com/shinovon/mbedtls-symbian "$source.tmp"
    git -C "$source.tmp" checkout -q "$commit"
    mv "$source.tmp" "$source"
  fi
  "$REPO/tls/build-tls.sh" "$source" "$(ca_bundle)" "$DEPS_DIR/tls"
  cp "$DEPS_DIR/tls/libtlsclient.a" "$P/lib/"
}

build_runtime() { "$REPO/scripts/build-runtime.sh"; }

# One library per process, so set -e applies inside build_NAME (it does not in
# a command list joined with ||).
if [ "${1:-}" = --one ]; then
  set -e
  "build_$2"
  exit
fi
all=(jpeg sqlite libxml2 libxslt fontconfig harfbuzz woff2 libpsl webp nghttp2 tls runtime)
sdk_pkgconfig
for name in "${@:-${all[@]}}"; do
  step "$name"
  "$0" --one "$name" > "$DEPS_DIR/$name.log" 2>&1 || { tail -30 "$DEPS_DIR/$name.log"; exit 1; }
done
ls -la "$P/lib"
