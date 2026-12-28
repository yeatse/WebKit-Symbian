/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "common.h"
#include "tls_client.h"
#include "roots.h"
#include "ssl_misc.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/platform.h"
#include "mbedtls/ssl.h"
#include "mbedtls/threading.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"
#include <string.h>

#define SESSION_COUNT 48

struct session_record {
    char *host;
    uint16_t port;
    uint32_t age;
    mbedtls_ssl_session session;
};

struct tls_connection {
    mbedtls_ssl_context ssl;
    struct tls_transport transport;
    void *context;
    char *host;
    uint16_t port;
    int error;
};

static const struct tls_platform *platform;
static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context random_context;
static mbedtls_ssl_config configurations[2]; /* the second one offers HTTP/2 */
static struct session_record sessions[SESSION_COUNT];
static uint32_t session_age;

/* What the library asks of its platform. */

void *tls_calloc(size_t count, size_t size)
{
    return size && count > 0x7fffffff / size ? NULL : platform->allocate(count * size);
}

void tls_free(void *cell)
{
    if (cell)
        platform->release(cell);
}

mbedtls_time_t tls_time(mbedtls_time_t *result)
{
    const mbedtls_time_t now = (mbedtls_time_t) platform->time();
    if (result)
        *result = now;
    return now;
}

int mbedtls_hardware_poll(void *data, unsigned char *output, size_t length, size_t *output_length)
{
    (void) data;
    platform->random(output, length);
    *output_length = length;
    return 0;
}

/* One thread only. */
static void ignore_mutex(mbedtls_threading_mutex_t *mutex) { (void) mutex; }
static int take_mutex(mbedtls_threading_mutex_t *mutex) { (void) mutex; return 0; }
void (*mbedtls_mutex_init)(mbedtls_threading_mutex_t *) = ignore_mutex;
void (*mbedtls_mutex_free)(mbedtls_threading_mutex_t *) = ignore_mutex;
int (*mbedtls_mutex_lock)(mbedtls_threading_mutex_t *) = take_mutex;
int (*mbedtls_mutex_unlock)(mbedtls_threading_mutex_t *) = take_mutex;

static int find_roots(void *context, const mbedtls_x509_crt *child, mbedtls_x509_crt **candidates)
{
    unsigned position = 0, extra_position = 0;
    size_t size;
    const uint8_t *der;
    mbedtls_x509_crt *list = NULL;
    (void) context;
    *candidates = NULL;
    for (;;) {
        der = tls_builtin_root(child->issuer_raw.p, child->issuer_raw.len, &position, &size);
        if (!der)
            der = platform->find_root(child->issuer_raw.p, child->issuer_raw.len, &extra_position, &size);
        if (!der)
            break;
        if (!list) {
            list = mbedtls_calloc(1, sizeof(*list));
            if (!list)
                return MBEDTLS_ERR_X509_ALLOC_FAILED;
            mbedtls_x509_crt_init(list);
        }
        /* The caller frees the list, and not the certificate's bytes. */
        mbedtls_x509_crt_parse_der_nocopy(list, der, size);
    }
    *candidates = list;
    return 0;
}

/* ChaCha20 takes about a third of the time that AES does here. */
static const int ciphers[] = {
    MBEDTLS_TLS1_3_CHACHA20_POLY1305_SHA256,
    MBEDTLS_TLS1_3_AES_128_GCM_SHA256,
    MBEDTLS_TLS1_3_AES_256_GCM_SHA384,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
    MBEDTLS_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
    MBEDTLS_TLS_DHE_RSA_WITH_AES_128_GCM_SHA256,
    MBEDTLS_TLS_DHE_RSA_WITH_AES_256_GCM_SHA384,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA256,
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_CBC_SHA384,
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA384,
    MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA,
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA,
    MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA,
    MBEDTLS_TLS_RSA_WITH_AES_128_GCM_SHA256,
    MBEDTLS_TLS_RSA_WITH_AES_256_GCM_SHA384,
    MBEDTLS_TLS_RSA_WITH_AES_128_CBC_SHA256,
    MBEDTLS_TLS_RSA_WITH_AES_128_CBC_SHA,
    MBEDTLS_TLS_RSA_WITH_AES_256_CBC_SHA,
    0
};

static const uint16_t groups[] = {
    MBEDTLS_SSL_IANA_TLS_GROUP_X25519,
    MBEDTLS_SSL_IANA_TLS_GROUP_SECP256R1,
    MBEDTLS_SSL_IANA_TLS_GROUP_SECP384R1,
    MBEDTLS_SSL_IANA_TLS_GROUP_SECP521R1,
    MBEDTLS_SSL_IANA_TLS_GROUP_NONE
};

int tls_start(const struct tls_platform *functions)
{
    static const char *http2[] = { "h2", "http/1.1", NULL };
    static const char *http1[] = { "http/1.1", NULL };
    int i;

    platform = functions;
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&random_context);
    if (mbedtls_ctr_drbg_seed(&random_context, mbedtls_entropy_func, &entropy, NULL, 0) || psa_crypto_init() != PSA_SUCCESS)
        return TLS_FAILED;
    for (i = 0; i < 2; ++i) {
        mbedtls_ssl_config *configuration = &configurations[i];
        mbedtls_ssl_config_init(configuration);
        if (mbedtls_ssl_config_defaults(configuration, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)
            || mbedtls_ssl_conf_alpn_protocols(configuration, i ? http2 : http1))
            return TLS_FAILED;
        mbedtls_ssl_conf_authmode(configuration, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_cb(configuration, find_roots, NULL);
        mbedtls_ssl_conf_rng(configuration, mbedtls_ctr_drbg_random, &random_context);
        mbedtls_ssl_conf_ciphersuites(configuration, ciphers);
        mbedtls_ssl_conf_groups(configuration, groups);
        mbedtls_ssl_conf_session_tickets(configuration, MBEDTLS_SSL_SESSION_TICKETS_ENABLED);
        mbedtls_ssl_conf_renegotiation(configuration, MBEDTLS_SSL_RENEGOTIATION_DISABLED);
    }
    return TLS_OK;
}

static int send_records(void *context, const unsigned char *data, size_t size)
{
    tls_connection *connection = context;
    const int result = connection->transport.send(connection->context, data, size);
    return result >= 0 ? result : result == TLS_AGAIN ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_CONN_EOF;
}

static int receive_records(void *context, unsigned char *data, size_t size)
{
    tls_connection *connection = context;
    const int result = connection->transport.receive(connection->context, data, size);
    return result > 0 ? result : result == TLS_AGAIN ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_SSL_CONN_EOF;
}

static struct session_record *session_for(const char *host, uint16_t port)
{
    int i;
    for (i = 0; i < SESSION_COUNT; ++i) {
        if (sessions[i].host && sessions[i].port == port && !strcmp(sessions[i].host, host))
            return &sessions[i];
    }
    return NULL;
}

static void forget_session(struct session_record *record)
{
    if (!record->host)
        return;
    mbedtls_ssl_session_free(&record->session);
    tls_free(record->host);
    record->host = NULL;
}

static char *copy_text(const char *text)
{
    const size_t size = strlen(text) + 1;
    char *copy = tls_calloc(1, size);
    if (copy)
        memcpy(copy, text, size);
    return copy;
}

static void keep_session(tls_connection *connection)
{
    struct session_record *record = session_for(connection->host, connection->port);
    if (!record) {
        int i;
        record = sessions;
        for (i = 1; i < SESSION_COUNT && record->host; ++i) {
            if (!sessions[i].host || sessions[i].age < record->age)
                record = &sessions[i];
        }
    }
    forget_session(record);
    record->host = copy_text(connection->host);
    if (!record->host)
        return;
    record->port = connection->port;
    record->age = ++session_age;
    mbedtls_ssl_session_init(&record->session);
    if (mbedtls_ssl_get_session(&connection->ssl, &record->session))
        forget_session(record);
}

static int fail(tls_connection *connection, int error)
{
    switch (error) {
    case MBEDTLS_ERR_SSL_WANT_READ:
    case MBEDTLS_ERR_SSL_WANT_WRITE:
        return TLS_AGAIN;
    case MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY:
        return TLS_CLOSED;
    }
    connection->error = error;
    switch (error) {
    case 0:
    case MBEDTLS_ERR_SSL_CONN_EOF:
        return TLS_TRUNCATED;
    case MBEDTLS_ERR_SSL_ALLOC_FAILED:
        return TLS_NO_MEMORY;
    case MBEDTLS_ERR_X509_CERT_VERIFY_FAILED:
    case MBEDTLS_ERR_SSL_CA_CHAIN_REQUIRED:
        return TLS_BAD_CERTIFICATE;
    }
    return TLS_FAILED;
}

tls_connection *tls_open(const char *host, uint16_t port, int allows_http2, const struct tls_transport *transport, void *context)
{
    struct session_record *record;
    tls_connection *connection = tls_calloc(1, sizeof(*connection));
    if (!connection)
        return NULL;
    connection->transport = *transport;
    connection->context = context;
    connection->port = port;
    mbedtls_ssl_init(&connection->ssl);
    connection->host = copy_text(host);
    if (!connection->host || mbedtls_ssl_setup(&connection->ssl, &configurations[!!allows_http2]) || mbedtls_ssl_set_hostname(&connection->ssl, host)) {
        tls_close(connection);
        return NULL;
    }
    mbedtls_ssl_set_bio(&connection->ssl, connection, send_records, receive_records, NULL);
    record = session_for(host, port);
    if (record) {
        record->age = ++session_age;
        if (mbedtls_ssl_set_session(&connection->ssl, &record->session))
            forget_session(record);
    }
    return connection;
}

void tls_close(tls_connection *connection)
{
    if (!connection)
        return;
    mbedtls_ssl_free(&connection->ssl);
    tls_free(connection->host);
    tls_free(connection);
}

int tls_handshake(tls_connection *connection)
{
    const int error = mbedtls_ssl_handshake(&connection->ssl);
    if (error) {
        const int result = fail(connection, error);
        struct session_record *record = result == TLS_AGAIN ? NULL : session_for(connection->host, connection->port);
        /* A session that the server chokes on must not be offered again. */
        if (record)
            forget_session(record);
        return result;
    }
    /* TLS 1.3 sends its tickets later. */
    if (mbedtls_ssl_get_version_number(&connection->ssl) == MBEDTLS_SSL_VERSION_TLS1_2)
        keep_session(connection);
    return TLS_OK;
}

int tls_uses_http2(const tls_connection *connection)
{
    const char *protocol = mbedtls_ssl_get_alpn_protocol(&connection->ssl);
    return protocol && !strcmp(protocol, "h2");
}

int tls_error(const tls_connection *connection)
{
    return connection->error;
}

int tls_read(tls_connection *connection, uint8_t *data, size_t size)
{
    for (;;) {
        const int result = mbedtls_ssl_read(&connection->ssl, data, size);
        if (result > 0)
            return result;
        if (result == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
            keep_session(connection);
            continue;
        }
        return fail(connection, result);
    }
}

int tls_write(tls_connection *connection, const uint8_t *data, size_t size)
{
    for (;;) {
        const int result = mbedtls_ssl_write(&connection->ssl, data, size);
        if (result >= 0)
            return result;
        /* The library first deals with one that it has read. */
        if (result != MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
            return fail(connection, result);
        keep_session(connection);
    }
}
