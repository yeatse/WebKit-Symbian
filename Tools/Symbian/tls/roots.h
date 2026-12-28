#ifndef ROOTS_H
#define ROOTS_H
#include <stddef.h>
#include <stdint.h>

/* The next root (DER) from *position on whose subject is this name, or null. */
const uint8_t *tls_builtin_root(const uint8_t *subject, size_t subject_size, unsigned *position, size_t *size);
#endif
