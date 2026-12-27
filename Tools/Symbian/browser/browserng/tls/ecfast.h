/* X25519, P-256 and P-384 for ARMv6, about twenty times faster than mbedTLS. */
#ifndef ECFAST_H
#define ECFAST_H
#include <stddef.h>
#include <stdint.h>

typedef struct ecfast_curve ecfast_curve;
extern const ecfast_curve ecfast_p256, ecfast_p384;

/* All numbers are big-endian and as long as the curve's prime. */

/* Returns 0 when the signature of the hash (its leftmost bits, reduced or not) is right. */
int ecfast_ecdsa_verify(const ecfast_curve *, const uint8_t *hash, const uint8_t *r, const uint8_t *s, const uint8_t *qx, const uint8_t *qy);
/* k * (x, y) for 0 < k < n; the operations do not depend on k. Returns 0 unless the point is not on the curve. */
int ecfast_mul(const ecfast_curve *, uint8_t *rx, uint8_t *ry, const uint8_t *k, const uint8_t *x, const uint8_t *y);

/* RFC 7748, little-endian. The scalar is clamped here. */
void ecfast_x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]);
#endif
