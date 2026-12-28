#!/usr/bin/env bash
# build-tls.sh SOURCE BUNDLE.pem OUT : OUT/libtlsclient.a with tls_client.h's functions, from a
# checkout of shinovon/mbedtls-symbian (65146e3) and Mozilla's CA bundle.
set -e
here=$(cd "$(dirname "$0")" && pwd)
source=$1 bundle=$2 out=$3
export SDK=${SYMBIAN_SDK_PREFIX:?}
rm -rf "$out/tree" "$out"/obj*
mkdir -p "$out/obj1" "$out/obj2"
cp -R "$source" "$out/tree"
python3 "$here/patch-mbedtls.py" "$out/tree"
cp "$here"/tls_client.[ch] "$here/roots.h" "$out/tree/library/"
python3 "$here/make-roots.py" "$bundle" "$out/tree/library/roots.c"
export FLAGS="--target=armv6-none-eabi -marm -march=armv6 -mfpu=none -mfloat-abi=soft -mabi=aapcs -fno-short-enums -ffreestanding -nostdinc -isystem $SDK/include/compiler -I$here/include -I$out/tree/include -I$out/tree/library -D__SYMBIAN32__ -DMBEDTLS_SSL_PROTO_TLS1_3 -DNDEBUG -O2 -fomit-frame-pointer -fvisibility=hidden -ffunction-sections -fdata-sections -fno-addrsig -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident -std=gnu11 -w"
cd "$out/tree/library"
files=$(ls *.c *.S 2>/dev/null | grep -v "^symbian.c\|snprintf.c\|net_sockets.c\|timing.c\|padlock\|aesni\|aesce")
compile() { # compile DIRECTORY [FLAG...]
  export OBJ=$1 EXTRA="${*:2}"
  echo "$files" | xargs -P8 -n1 bash -c '"$SDK/bin/clang" $FLAGS $EXTRA -c "$0" -o "$OBJ/$0.o"'
}
compile "$out/obj1"
# WebCrypto has an mbedTLS of its own in the image: rename this one's symbols.
"$SDK/bin/llvm-nm" --defined-only --extern-only "$out"/obj1/*.o | awk 'NF == 3 { print $3 }' | sort -u \
  | grep -v -E '^tls_(start|open|close|handshake|uses_http2|error|read|write)$' \
  | sed 's/.*/#define & tlsclient_&/' > "$out/rename.h"
compile "$out/obj2" -include "$out/rename.h"
rm -f "$out/libtlsclient.a"
"$SDK/bin/llvm-ar" rcs --format=gnu "$out/libtlsclient.a" "$out"/obj2/*.o
cp "$here/tls_client.h" "$out/"
ls -l "$out/libtlsclient.a"
