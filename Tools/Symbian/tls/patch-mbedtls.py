#!/usr/bin/env python3
"""Makes the changes to nnproject's mbedtls-symbian (65146e3, mbedTLS 3.4.1): patch-mbedtls.py TREE"""
import sys, pathlib, shutil

here = pathlib.Path(__file__).parent
tree = pathlib.Path(sys.argv[1])


def change(name, *pairs):
    path = tree / name
    text = path.read_text()
    for old, new in pairs:
        if text.count(old) != 1:
            sys.exit(f"{name}: {text.count(old)} matches of {old[:60]!r}")
        text = text.replace(old, new)
    path.write_text(text)


shutil.copy(here / "tls_config.h", tree / "include/mbedtls/tls_config.h")
for name in ("ecfast.c", "ecfast.h", "platform.c"):
    shutil.copy(here / name, tree / "library" / name)

config = tree / "include/mbedtls/mbedtls_config.h"
config.write_text(config.read_text() + '\n#include "mbedtls/tls_config.h"\n')

# Curves: ecfast.c instead of the generic code, where the caller needs no restart.
change("library/ecp.c",
    ("#if defined(MBEDTLS_ECP_RESTARTABLE)\n    /* reset ops count for this call if top-level */\n", """    if (grp->id == MBEDTLS_ECP_DP_CURVE25519 || grp->id == MBEDTLS_ECP_DP_SECP256R1 || grp->id == MBEDTLS_ECP_DP_SECP384R1) {
        (void) f_rng;
        (void) p_rng;
        (void) rs_ctx;
        return ecp_mul_fast(grp, R, m, P);
    }

#if defined(MBEDTLS_ECP_RESTARTABLE)
    /* reset ops count for this call if top-level */
"""),
    ("/*\n * Restartable multiplication R = m * P\n *\n * This internal function", """#include "ecfast.h"

static int ecp_mul_fast(mbedtls_ecp_group *grp, mbedtls_ecp_point *R, const mbedtls_mpi *m, const mbedtls_ecp_point *P)
{
    int ret = MBEDTLS_ERR_ERROR_CORRUPTION_DETECTED;
    unsigned char k[48], x[48], y[48];

    if (grp->id == MBEDTLS_ECP_DP_CURVE25519) {
        MBEDTLS_MPI_CHK(mbedtls_ecp_check_privkey(grp, m));
        MBEDTLS_MPI_CHK(mbedtls_ecp_check_pubkey(grp, P));
        MBEDTLS_MPI_CHK(mbedtls_mpi_write_binary_le(m, k, 32));
        MBEDTLS_MPI_CHK(mbedtls_mpi_write_binary_le(&P->X, x, 32));
        ecfast_x25519(x, k, x);
        MBEDTLS_MPI_CHK(mbedtls_mpi_read_binary_le(&R->X, x, 32));
        mbedtls_mpi_free(&R->Y);
    } else {
        const ecfast_curve *curve = grp->id == MBEDTLS_ECP_DP_SECP256R1 ? &ecfast_p256 : &ecfast_p384;
        const size_t size = grp->id == MBEDTLS_ECP_DP_SECP256R1 ? 32 : 48;
        MBEDTLS_MPI_CHK(mbedtls_mpi_write_binary(m, k, size));
        MBEDTLS_MPI_CHK(mbedtls_mpi_write_binary(&P->X, x, size));
        MBEDTLS_MPI_CHK(mbedtls_mpi_write_binary(&P->Y, y, size));
        if (ecfast_mul(curve, x, y, k, x, y)) {
            ret = MBEDTLS_ERR_ECP_INVALID_KEY;
            goto cleanup;
        }
        MBEDTLS_MPI_CHK(mbedtls_mpi_read_binary(&R->X, x, size));
        MBEDTLS_MPI_CHK(mbedtls_mpi_read_binary(&R->Y, y, size));
    }
    MBEDTLS_MPI_CHK(mbedtls_mpi_lset(&R->Z, 1));

cleanup:
    mbedtls_platform_zeroize(k, sizeof(k));
    mbedtls_platform_zeroize(x, sizeof(x));
    return ret;
}

/*
 * Restartable multiplication R = m * P
 *
 * This internal function"""))

change("library/ecdsa.c",
    ("""    ECDSA_RS_ENTER(ver);
""", """    if (grp->id == MBEDTLS_ECP_DP_SECP256R1 || grp->id == MBEDTLS_ECP_DP_SECP384R1) {
        const size_t size = grp->id == MBEDTLS_ECP_DP_SECP256R1 ? 32 : 48;
        unsigned char number[5][48] = { { 0 } };
        const size_t used = blen > size ? size : blen;
        memcpy(number[0] + size - used, buf, used);
        if (mbedtls_mpi_write_binary(r, number[1], size) || mbedtls_mpi_write_binary(s, number[2], size)
            || mbedtls_mpi_write_binary(&Q->X, number[3], size) || mbedtls_mpi_write_binary(&Q->Y, number[4], size)
            || r->s < 0 || s->s < 0
            || ecfast_ecdsa_verify(size == 32 ? &ecfast_p256 : &ecfast_p384, number[0], number[1], number[2], number[3], number[4])) {
            return MBEDTLS_ERR_ECP_VERIFY_FAILED;
        }
        return 0;
    }

    ECDSA_RS_ENTER(ver);
"""),
    ('#include "mbedtls/ecdsa.h"\n', '#include "mbedtls/ecdsa.h"\n#include "ecfast.h"\n'))

# A table instead of a constant-time decoder: only certificates are decoded.
base64 = (tree / "library/base64.c").read_text()
base64 = base64.replace("mbedtls_ct_base64_dec_value(", "decode_digit(")
base64 = base64.replace("EXPORT_C int mbedtls_base64_decode(", """static signed char digits[128];

static inline int decode_digit(unsigned char c)
{
    if (!digits['A']) {
        int i;
        for (i = 127; i >= 0; --i) {
            digits[i] = (signed char) mbedtls_ct_base64_dec_value((unsigned char) i);
        }
        digits['A'] = 64;
    }
    return digits[c] & 64 ? (digits[c] < 0 ? -1 : 0) : digits[c];
}

EXPORT_C int mbedtls_base64_decode(""", 1)
(tree / "library/base64.c").write_text(base64)

# GHASH by bytes instead of by nibbles.
change("library/gcm.c",
    ("static int gcm_gen_table(mbedtls_gcm_context *ctx)\n", """static uint32_t ghash_reduction[256];

static void ghash_prepare(mbedtls_gcm_context *ctx)
{
    uint32_t v[4], (*t)[4] = ctx->T8;
    int i, j, k;

    if (!ghash_reduction[1]) {
        for (i = 255; i > 0; i--) {
            uint32_t r = (uint32_t) i;
            for (j = 0; j < 8; j++) {
                r = r & 1 ? r >> 1 ^ 0xe1000000U : r >> 1;
            }
            ghash_reduction[i] = r;
        }
    }
    v[0] = (uint32_t) (ctx->HH[8] >> 32);
    v[1] = (uint32_t) ctx->HH[8];
    v[2] = (uint32_t) (ctx->HL[8] >> 32);
    v[3] = (uint32_t) ctx->HL[8];
    memset(t[0], 0, 16);
    for (i = 128; i; i >>= 1) {
        uint32_t carry = v[3] & 1;
        memcpy(t[i], v, 16);
        v[3] = v[3] >> 1 | v[2] << 31;
        v[2] = v[2] >> 1 | v[1] << 31;
        v[1] = v[1] >> 1 | v[0] << 31;
        v[0] = v[0] >> 1 ^ (carry ? 0xe1000000U : 0);
    }
    for (i = 2; i < 256; i *= 2) {
        for (j = 1; j < i; j++) {
            for (k = 0; k < 4; k++) {
                t[i + j][k] = t[i][k] ^ t[j][k];
            }
        }
    }
}

static int gcm_gen_table(mbedtls_gcm_context *ctx)
"""),
    ("""            HiL[j] = vl ^ ctx->HL[j];
        }
    }
""", """            HiL[j] = vl ^ ctx->HL[j];
        }
    }
    ghash_prepare(ctx);
"""),
    ("""    lo = x[15] & 0xf;

    zh = ctx->HH[lo];
""", """    {
        const uint32_t *t = ctx->T8[x[15]];
        uint32_t a = t[0], b = t[1], c = t[2], d = t[3];
        for (i = 14; i >= 0; i--) {
            const uint32_t r = ghash_reduction[d & 255];
            t = ctx->T8[x[i]];
            d = (d >> 8 | c << 24) ^ t[3];
            c = (c >> 8 | b << 24) ^ t[2];
            b = (b >> 8 | a << 24) ^ t[1];
            a = a >> 8 ^ r ^ t[0];
        }
        MBEDTLS_PUT_UINT32_BE(a, output, 0);
        MBEDTLS_PUT_UINT32_BE(b, output, 4);
        MBEDTLS_PUT_UINT32_BE(c, output, 8);
        MBEDTLS_PUT_UINT32_BE(d, output, 12);
        return;
    }

    lo = x[15] & 0xf;

    zh = ctx->HH[lo];
"""))
change("include/mbedtls/gcm.h",
    ("    uint64_t MBEDTLS_PRIVATE(HL)[16];", "    uint32_t MBEDTLS_PRIVATE(T8)[256][4];             /*!< H times each byte. */\n    uint64_t MBEDTLS_PRIVATE(HL)[16];"))

change("include/mbedtls/stdint.h", ("#if !defined(__SYMBIAN32__)\n", "#if !defined(__SYMBIAN32__) || defined(__clang__)\n"))

# rand() is no source of keys; ssl.dll provides this instead.
symbian = tree / "library/symbian.c"
text = symbian.read_text()
symbian.write_text(text[:text.index("#ifdef __SYMBIAN32__")])

# The platform's clock everywhere.
change("library/ssl_tls13_client.c", ("->start = time(NULL);", "->start = mbedtls_time(NULL);"))

# TLS 1.3 asks the callback for roots too.
change("library/ssl_tls13_generic.c",
    ("""    ret = mbedtls_x509_crt_verify_with_profile(
        ssl->session_negotiate->peer_cert,
""", """    if (ssl->conf->f_ca_cb != NULL) {
        ret = mbedtls_x509_crt_verify_with_ca_cb(
            ssl->session_negotiate->peer_cert,
            ssl->conf->f_ca_cb, ssl->conf->p_ca_cb,
            ssl->conf->cert_profile,
            ssl->hostname,
            &verify_result,
            ssl->conf->f_vrfy, ssl->conf->p_vrfy);
    } else
    ret = mbedtls_x509_crt_verify_with_profile(
        ssl->session_negotiate->peer_cert,
"""),
    ("if (ca_chain == NULL && authmode", "if (ca_chain == NULL && ssl->conf->f_ca_cb == NULL && authmode"))
