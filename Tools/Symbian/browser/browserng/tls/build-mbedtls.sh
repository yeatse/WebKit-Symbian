#!/bin/bash
# build-mbedtls.sh SOURCE OUT : OUT/libmbedtls.a from a checkout of shinovon/mbedtls-symbian (65146e3)
set -e
D=$(cd "$(dirname "$0")" && pwd); T=$2
SDK=$D/../../../../../WebKitBuild/Symbian/sdk-view
rm -rf $T/tree $T/obj; mkdir -p $T/obj; cp -R $1 $T/tree; python3 $D/patch-mbedtls.py $T/tree
FL="--target=armv6-none-eabi -marm -march=armv6 -mfpu=none -mfloat-abi=soft -mabi=aapcs -fno-short-enums -ffreestanding -nostdinc -isystem $SDK/include/compiler -I$D/include -I$T/tree/include -I$T/tree/library -D__SYMBIAN32__ -DMBEDTLS_SSL_PROTO_TLS1_3 -DNDEBUG -O2 -fomit-frame-pointer -fvisibility=hidden -ffunction-sections -fdata-sections -fno-addrsig -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident -std=gnu11 -w"
cd $T/tree/library
export FL SDK T
ls *.c | grep -v "^symbian.c\|snprintf.c\|net_sockets.c\|timing.c\|padlock\|aesni\|aesce" | xargs -P8 -n1 bash -c '$SDK/bin/clang $FL -c $0 -o $T/obj/$0.o 2> $T/obj/$0.log || (echo FAIL $0; grep -m3 error: $T/obj/$0.log)' > $T/cc.log 2>&1 || true; grep -E "error|FAIL" $T/cc.log | head -40 || true
rm -f $T/libmbedtls.a; $SDK/bin/llvm-ar rcs --format=gnu $T/libmbedtls.a $T/obj/*.o; ls -la $T/libmbedtls.a
