# ssl.dll with an ARM11 mbedTLS

The phone's browser uses TLS through `ssl.dll`, which nnproject's symbian-tls replaces. This
directory builds that DLL with mbedTLS linked in:

- `ecfast.c`: X25519, P-256 and P-384 with UMAAL.
- `patch-mbedtls.py`, `tls_config.h`: assembly bignum, table lookups for GHASH and base64,
  no unused modules, 256 PSA key slots.
- `symbian-tls.patch` (against shinovon/symbian-tls f0f7728): one CA store, random generator and
  session cache for the process, sessions that resume, key material from `Math::Random`.

1. `build-mbedtls.sh MBEDTLS_CHECKOUT OUT`
2. Apply `symbian-tls.patch`, put the tree in `C:\work\ssl` of the XP machine, the headers of
   `OUT/tree/include` and `libmbedtls.a` (as `mbedtls.lib`) in `C:\work\ssl\mbed`.
3. `build-ssl.bat`. `sbs` compiles; its export step fails with GCCE, so the script links by itself.
