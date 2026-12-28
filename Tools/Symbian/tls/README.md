# TLS client

TLS 1.2 and 1.3 for the engine's network thread, from
[mbedtls-symbian](https://github.com/shinovon/mbedtls-symbian) (mbedTLS 3.4.1) with
these changes:

- `ecfast.c`: X25519, P-256 and P-384 for the ARM11, about twenty times faster.
- `patch-mbedtls.py`: GHASH by bytes, a table for Base64, the clock and the root
  callback also in TLS 1.3.
- `tls_client.c`: the few functions that the engine calls, sessions that are resumed,
  ChaCha20-Poly1305 before AES.

Mozilla's roots are built in. Further ones, as DER or PEM files of up to 32 KB, are
read from `C:\resource\mbedtls\cacerts`.

`scripts/build-deps.sh tls` builds `libtlsclient.a`. `tests/network-host/test.sh` checks
it, and the HTTP client above it, on the host.
