/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/* TLS 1.2 and 1.3 for the engine's network thread, the only one that may call
 * this. The library behind it is private to libtlsclient.a. */
#ifndef TLS_CLIENT_H
#define TLS_CLIENT_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    TLS_OK = 0,
    TLS_AGAIN = -1, /* the transport has nothing to read, or no room */
    TLS_CLOSED = -2, /* the peer said it is done */
    TLS_TRUNCATED = -3, /* the transport ended without that */
    TLS_BAD_CERTIFICATE = -4,
    TLS_FAILED = -5,
    TLS_NO_MEMORY = -6,
};

struct tls_transport {
    /* The number of bytes moved, TLS_AGAIN, or TLS_TRUNCATED. */
    int (*send)(void *context, const uint8_t *data, size_t size);
    int (*receive)(void *context, uint8_t *data, size_t size);
};

struct tls_platform {
    void *(*allocate)(size_t); /* zeroed */
    void (*release)(void *);
    void (*random)(uint8_t *, size_t);
    int64_t (*time)(void); /* seconds since 1970 */
    /* Beyond the built-in roots: the next certificate (DER) from *position on whose
     * subject is this name, or null. */
    const uint8_t *(*find_root)(const uint8_t *subject, size_t subject_size, unsigned *position, size_t *size);
};

typedef struct tls_connection tls_connection;

/* The platform must stay valid. */
int tls_start(const struct tls_platform *);

/* An earlier session with the same name and port is resumed. */
tls_connection *tls_open(const char *host, uint16_t port, int allows_http2, const struct tls_transport *, void *context);
void tls_close(tls_connection *);

int tls_handshake(tls_connection *);
int tls_uses_http2(const tls_connection *);
/* The library's own code of the last failure. */
int tls_error(const tls_connection *);

/* The number of bytes, or a negative result from above. */
int tls_read(tls_connection *, uint8_t *data, size_t size);
/* After TLS_AGAIN the same data must be offered again. */
int tls_write(tls_connection *, const uint8_t *data, size_t size);

#ifdef __cplusplus
}
#endif
#endif
