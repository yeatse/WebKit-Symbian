#!/usr/bin/env bash
# test.sh BUILD : checks the HTTP client of the engine on this Mac, with the address sanitizer.
# BUILD holds deps/ (WebKitBuild/Symbian); needs node and openssl.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
build=$(cd "$1" && pwd)
out=$build/network-host base=${BASE:-9500}
network=$root/Source/WebCore/platform/network/symbian
tls=$build/deps/tls/tree nghttp2=$(echo "$build"/deps/src/nghttp2-*/lib)
export TLS_FLAGS="-O1 -g -w -std=gnu11 -DMBEDTLS_SSL_PROTO_TLS1_3 -I$tls/include -I$tls/library"
export HTTP2_FLAGS="-O1 -g -w -DNGHTTP2_STATICLIB -DHAVE_ARPA_INET_H -DHAVE_NETINET_IN_H -DHAVE_TIME_H -I$nghttp2/includes"
mkdir -p "$out/tls" "$out/nghttp2"
cd "$out"
if [ "$build/deps/tls/libtlsclient.a" -nt built ]; then
    # tls_client.c brings the locks that threading.c has too.
    ls "$tls"/library/*.c | grep -v "/symbian.c\|snprintf.c\|net_sockets.c\|timing.c\|threading.c\|padlock\|aesni\|aesce" \
        | xargs -P8 -n1 sh -c 'clang $TLS_FLAGS -c "$0" -o "tls/$(basename "$0").o"'
    clang $TLS_FLAGS -Dmbedtls_mutex_init=a -Dmbedtls_mutex_free=b -Dmbedtls_mutex_lock=c -Dmbedtls_mutex_unlock=d -c "$tls/library/threading.c" -o tls/threading.c.o
    ls "$nghttp2"/*.c | xargs -P8 -n1 sh -c 'clang $HTTP2_FLAGS -c "$0" -o "nghttp2/$(basename "$0").o"'
    touch built
fi
clang++ -std=c++20 -fno-rtti -g -O1 -fsanitize=address,undefined -Wall -I"$network" -I"$here/../../tls" -I"$nghttp2/includes" -DNGHTTP2_STATICLIB \
    "$network/SymbianHTTPPool.cpp" "$network/SymbianSocketChannel.cpp" "$here/fetch.cpp" tls/*.o nghttp2/*.o -o fetch
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -keyout key.pem -out cert.pem -days 7 -subj /CN=localhost -addext subjectAltName=DNS:localhost 2> /dev/null
openssl x509 -in cert.pem -outform der -out cert.der
node "$here/server.js" key.pem cert.pem "$base" > server.txt 2>&1 &
trap "kill $!" EXIT
for _ in $(seq 50); do grep -q ready server.txt && break; sleep 0.1; done

sed "s/BASE/${base%0}/" "$here/expected.txt" > expected.txt
awk '{ body = ""; if ($1 == "POST") body = $5 == "size=8" ? 0 : 3000000; print $1, $7, body }' expected.txt > requests.txt
failed=0
check() { # check NAME [FLAG...]
    ./fetch -k cert.der "${@:2}" < requests.txt | grep -v ^connections | awk '{ if ($9 ~ "/abort") { $6 = "size=*"; $7 = "sum=*" } print $1, $2, $3, $4, $6, $7, $9 }' | sort > "$1.txt"
    if diff <(sort expected.txt) "$1.txt" > "$1.diff"; then echo "PASS $1"; else echo "FAIL $1"; cat "$1.diff"; failed=1; fi
}
check plain
check held -h 3
check serial -p 1
# What the proxy makes of the odd replies is its own matter.
grep -v "${base%0}3/\|/reset\|/cut\|/hints\|2/headers" requests.txt > few.txt; mv few.txt requests.txt
grep -v "${base%0}3/\|/reset\|/cut\|/hints\|2/headers" expected.txt > few.txt; mv few.txt expected.txt
check proxy -x "localhost:$((base + 4))"

for i in $(seq 200); do
    echo "GET https://localhost:$base/size?n=$((i * 977))"
    echo "GET https://localhost:$((base + 1))/chunked?n=$((i * 977))"
done > many.txt
for _ in 1 2 3 4 5; do echo "GET http://localhost:$((base + 3))/once"; echo "wait 100"; done >> many.txt
./fetch -k cert.der -h 5 < many.txt > many.out
pairs=$(grep n= many.out | awk '$2 == 0 && $4 == 200 { print $6, $7 }' | sort | uniq -c | awk '$1 == 2' | wc -l)
once=$(grep -c "^GET 0 h1 200 .*/once" many.out)
if [ "$pairs" -eq 200 ] && [ "$once" -eq 5 ]; then echo "PASS many"; else echo "FAIL many: $pairs pairs, $once retries"; failed=1; fi
exit $failed
