#include "ecfast.h"
#include <string.h>

#define MAXN 12
#define INLINE static inline __attribute__((always_inline))
#define NOINLINE static __attribute__((noinline))
typedef uint32_t u32;
typedef uint64_t u64;
typedef u32 fe[MAXN];

struct ecfast_curve {
    int n; /* words */
    fe p, order, rr, order_rr, one, b, gx, gy; /* the last four in Montgomery form */
    u32 p0, order0; /* -1/p and -1/order mod 2^32 */
};

/* lo, hi = a * b + lo + hi */
#if defined(__arm__)
#define UMAAL(lo, hi, a, b) __asm__("umaal %0, %1, %2, %3" : "+r"(lo), "+r"(hi) : "r"(a), "r"(b))
#else
#define UMAAL(lo, hi, a, b) do { u64 t_ = (u64) (a) * (b) + (lo) + (hi); (lo) = (u32) t_; (hi) = (u32) (t_ >> 32); } while (0)
#endif

/* r = a - m when that is not negative or a has a carry, else a */
INLINE void reduce_once(u32 *r, const u32 *a, u32 carry, const u32 *m, int n)
{
    u32 t[MAXN], borrow = 0, mask;
    int i;
    for (i = 0; i < n; ++i) {
        u64 d = (u64) a[i] - m[i] - borrow;
        t[i] = (u32) d;
        borrow = (u32) (d >> 32) & 1;
    }
    mask = 0 - (carry | (borrow ^ 1));
    for (i = 0; i < n; ++i)
        r[i] = (t[i] & mask) | (a[i] & ~mask);
}

INLINE void mont_mul_n(u32 *r, const u32 *a, const u32 *b, const u32 *m, u32 m0, int n)
{
    u32 t[MAXN], top = 0;
    int i, j;
    for (i = 0; i < n; ++i)
        t[i] = 0;
    for (i = 0; i < n; ++i) {
        const u32 bi = b[i];
        u32 c1 = 0, c2 = 0, x = t[0], q;
        u64 sum;
        UMAAL(x, c1, a[0], bi);
        q = x * m0;
        UMAAL(x, c2, q, m[0]);
#pragma clang loop unroll(full)
        for (j = 1; j < n; ++j) {
            x = t[j];
            UMAAL(x, c1, a[j], bi);
            UMAAL(x, c2, q, m[j]);
            t[j - 1] = x;
        }
        sum = (u64) c1 + c2 + top;
        t[n - 1] = (u32) sum;
        top = (u32) (sum >> 32);
    }
    reduce_once(r, t, top, m, n);
}

NOINLINE void mont_mul_8(u32 *r, const u32 *a, const u32 *b, const u32 *m, u32 m0) { mont_mul_n(r, a, b, m, m0, 8); }
NOINLINE void mont_mul_12(u32 *r, const u32 *a, const u32 *b, const u32 *m, u32 m0) { mont_mul_n(r, a, b, m, m0, 12); }

INLINE void mont_mul(int n, u32 *r, const u32 *a, const u32 *b, const u32 *m, u32 m0)
{
    if (n == 8)
        mont_mul_8(r, a, b, m, m0);
    else
        mont_mul_12(r, a, b, m, m0);
}

#define MUL(r, a, b) mont_mul(c->n, r, a, b, c->p, c->p0)
#define SQR(r, a) MUL(r, a, a)

static void add(const ecfast_curve *c, u32 *r, const u32 *a, const u32 *b)
{
    u32 t[MAXN], carry = 0;
    int i;
    for (i = 0; i < c->n; ++i) {
        u64 s = (u64) a[i] + b[i] + carry;
        t[i] = (u32) s;
        carry = (u32) (s >> 32);
    }
    reduce_once(r, t, carry, c->p, c->n);
}

static void sub(const ecfast_curve *c, u32 *r, const u32 *a, const u32 *b)
{
    u32 borrow = 0, carry = 0, mask;
    int i;
    for (i = 0; i < c->n; ++i) {
        u64 d = (u64) a[i] - b[i] - borrow;
        r[i] = (u32) d;
        borrow = (u32) (d >> 32) & 1;
    }
    mask = 0 - borrow;
    for (i = 0; i < c->n; ++i) {
        u64 s = (u64) r[i] + (c->p[i] & mask) + carry;
        r[i] = (u32) s;
        carry = (u32) (s >> 32);
    }
}

static int is_zero(const u32 *a, int n)
{
    u32 x = 0;
    while (n--)
        x |= a[n];
    return !x;
}

static int compare(const u32 *a, const u32 *b, int n)
{
    while (n--)
        if (a[n] != b[n])
            return a[n] < b[n] ? -1 : 1;
    return 0;
}

static void load(u32 *r, const uint8_t *in, int n)
{
    int i;
    for (i = 0; i < n; ++i, in += 4)
        r[n - 1 - i] = (u32) in[0] << 24 | (u32) in[1] << 16 | (u32) in[2] << 8 | in[3];
}

static void store(uint8_t *out, const u32 *a, int n)
{
    int i;
    for (i = n - 1; i >= 0; --i, out += 4) {
        out[0] = (uint8_t) (a[i] >> 24);
        out[1] = (uint8_t) (a[i] >> 16);
        out[2] = (uint8_t) (a[i] >> 8);
        out[3] = (uint8_t) a[i];
    }
}

/* r = a^(m - 2) in Montgomery form; m is prime and public */
static void invert(int n, u32 *r, const u32 *a, const u32 *m, u32 m0)
{
    fe table[16], e, x;
    int i;
    memcpy(e, m, 4 * n);
    e[0] -= 2; /* neither prime ends in a word below 2 */
    memcpy(table[1], a, 4 * n);
    for (i = 2; i < 16; ++i)
        mont_mul(n, table[i], table[i - 1], a, m, m0);
    memcpy(x, table[e[n - 1] >> 28], 4 * n); /* the first digit is 15 */
    for (i = 8 * n - 2; i >= 0; --i) {
        const u32 digit = e[i >> 3] >> (4 * (i & 7)) & 15;
        int k;
        for (k = 0; k < 4; ++k)
            mont_mul(n, x, x, x, m, m0);
        if (digit)
            mont_mul(n, x, x, table[digit], m, m0);
    }
    memcpy(r, x, 4 * n);
}

typedef struct { fe x, y, z; } point; /* Jacobian; z = 0 is infinity */

static void dbl(const ecfast_curve *c, point *r, const point *a)
{
    fe delta, gamma, beta, alpha, t, u;
    SQR(delta, a->z);
    SQR(gamma, a->y);
    MUL(beta, a->x, gamma);
    sub(c, t, a->x, delta);
    add(c, u, a->x, delta);
    MUL(alpha, t, u);
    add(c, t, alpha, alpha);
    add(c, alpha, t, alpha);
    add(c, t, a->y, a->z); /* z3 before a->y may be overwritten */
    SQR(t, t);
    sub(c, t, t, gamma);
    sub(c, r->z, t, delta);
    add(c, beta, beta, beta);
    add(c, beta, beta, beta);
    SQR(t, alpha);
    sub(c, t, t, beta);
    sub(c, r->x, t, beta);
    sub(c, t, beta, r->x);
    MUL(t, alpha, t);
    SQR(gamma, gamma);
    add(c, gamma, gamma, gamma);
    add(c, gamma, gamma, gamma);
    add(c, gamma, gamma, gamma);
    sub(c, r->y, t, gamma);
}

static void add_points(const ecfast_curve *c, point *r, const point *a, const point *b)
{
    fe z1z1, z2z2, u1, u2, s1, s2, h, i, j, v, t;
    if (is_zero(a->z, c->n)) {
        *r = *b;
        return;
    }
    if (is_zero(b->z, c->n)) {
        *r = *a;
        return;
    }
    SQR(z1z1, a->z);
    SQR(z2z2, b->z);
    MUL(u1, a->x, z2z2);
    MUL(u2, b->x, z1z1);
    MUL(s1, a->y, b->z);
    MUL(s1, s1, z2z2);
    MUL(s2, b->y, a->z);
    MUL(s2, s2, z1z1);
    sub(c, h, u2, u1);
    sub(c, s2, s2, s1);
    if (is_zero(h, c->n)) {
        if (is_zero(s2, c->n))
            dbl(c, r, a);
        else
            memset(r, 0, sizeof(*r));
        return;
    }
    MUL(t, a->z, b->z);
    MUL(r->z, t, h);
    SQR(i, h);
    MUL(j, h, i);
    MUL(v, u1, i);
    SQR(t, s2);
    sub(c, t, t, j);
    sub(c, t, t, v);
    sub(c, r->x, t, v);
    sub(c, t, v, r->x);
    MUL(t, s2, t);
    MUL(s1, s1, j);
    sub(c, r->y, t, s1);
}

static void negate(const ecfast_curve *c, point *r, const point *a)
{
    static const fe zero;
    memcpy(r->x, a->x, sizeof(fe));
    memcpy(r->z, a->z, sizeof(fe));
    sub(c, r->y, zero, a->y);
}

static int load_point(const ecfast_curve *c, point *r, const uint8_t *x, const uint8_t *y)
{
    fe left, right, t;
    memset(r, 0, sizeof(*r));
    load(r->x, x, c->n);
    load(r->y, y, c->n);
    if (compare(r->x, c->p, c->n) >= 0 || compare(r->y, c->p, c->n) >= 0)
        return -1;
    MUL(r->x, r->x, c->rr);
    MUL(r->y, r->y, c->rr);
    memcpy(r->z, c->one, sizeof(fe));
    /* y^2 = x^3 - 3x + b */
    SQR(left, r->y);
    SQR(right, r->x);
    MUL(right, right, r->x);
    add(c, t, r->x, r->x);
    add(c, t, t, r->x);
    sub(c, right, right, t);
    add(c, right, right, c->b);
    return compare(left, right, c->n) ? -1 : 0;
}

/* Signed digits, odd or 0 and below 2^(w-1), from the lowest. Returns their count. */
static int wnaf(int8_t *digits, const u32 *k, int n, int w)
{
    u32 a[MAXN + 1];
    int count = 0, i;
    memcpy(a, k, 4 * n);
    a[n] = 0;
    while (!is_zero(a, n + 1)) {
        int d = 0;
        if (a[0] & 1) {
            u32 carry;
            d = a[0] & ((1 << w) - 1);
            if (d >= 1 << (w - 1))
                d -= 1 << w;
            if (d > 0)
                a[0] -= d;
            else {
                carry = -d;
                for (i = 0; carry && i <= n; ++i) {
                    a[i] += carry;
                    carry = a[i] < carry;
                }
            }
        }
        digits[count++] = (int8_t) d;
        for (i = 0; i < n; ++i)
            a[i] = a[i] >> 1 | a[i + 1] << 31;
        a[n] >>= 1;
    }
    return count;
}

static void odd_multiples(const ecfast_curve *c, point *table, const point *a, int count)
{
    point twice;
    int i;
    table[0] = *a;
    dbl(c, &twice, a);
    for (i = 1; i < count; ++i)
        add_points(c, &table[i], &table[i - 1], &twice);
}

int ecfast_ecdsa_verify(const ecfast_curve *c, const uint8_t *hash, const uint8_t *r8, const uint8_t *s8, const uint8_t *qx, const uint8_t *qy)
{
    const int n = c->n;
    fe r, s, z, u1, u2, t;
    point q, g, sum, table1[8], table2[8];
    int8_t digits1[32 * MAXN + 2], digits2[32 * MAXN + 2];
    int count1, count2, i;

    load(r, r8, n);
    load(s, s8, n);
    load(z, hash, n);
    if (is_zero(r, n) || is_zero(s, n) || compare(r, c->order, n) >= 0 || compare(s, c->order, n) >= 0)
        return -1;
    if (load_point(c, &q, qx, qy))
        return -1;
    reduce_once(z, z, 0, c->order, n);

    /* w = 1/s, u1 = z w, u2 = r w */
    mont_mul(n, t, s, c->order_rr, c->order, c->order0);
    invert(n, t, t, c->order, c->order0);
    mont_mul(n, u1, z, t, c->order, c->order0);
    mont_mul(n, u2, r, t, c->order, c->order0);

    memset(&g, 0, sizeof(g));
    memcpy(g.x, c->gx, sizeof(fe));
    memcpy(g.y, c->gy, sizeof(fe));
    memcpy(g.z, c->one, sizeof(fe));
    odd_multiples(c, table1, &g, 8);
    odd_multiples(c, table2, &q, 8);
    memset(digits1, 0, sizeof(digits1));
    memset(digits2, 0, sizeof(digits2));
    count1 = wnaf(digits1, u1, n, 5);
    count2 = wnaf(digits2, u2, n, 5);
    memset(&sum, 0, sizeof(sum));
    for (i = (count1 > count2 ? count1 : count2) - 1; i >= 0; --i) {
        const int d1 = digits1[i], d2 = digits2[i];
        point t2;
        dbl(c, &sum, &sum);
        if (d1 > 0)
            add_points(c, &sum, &sum, &table1[d1 >> 1]);
        else if (d1) {
            negate(c, &t2, &table1[-d1 >> 1]);
            add_points(c, &sum, &sum, &t2);
        }
        if (d2 > 0)
            add_points(c, &sum, &sum, &table2[d2 >> 1]);
        else if (d2) {
            negate(c, &t2, &table2[-d2 >> 1]);
            add_points(c, &sum, &sum, &t2);
        }
    }
    if (is_zero(sum.z, n))
        return -1;

    /* x / z^2 = r mod order, without an inversion */
    SQR(z, sum.z);
    MUL(t, r, c->rr);
    MUL(t, t, z);
    if (!compare(t, sum.x, n))
        return 0;
    {
        u32 carry = 0;
        for (i = 0; i < n; ++i) {
            u64 a = (u64) r[i] + c->order[i] + carry;
            r[i] = (u32) a;
            carry = (u32) (a >> 32);
        }
        if (carry || compare(r, c->p, n) >= 0)
            return -1;
    }
    MUL(t, r, c->rr);
    MUL(t, t, z);
    return compare(t, sum.x, n) ? -1 : 0;
}

int ecfast_mul(const ecfast_curve *c, uint8_t *rx, uint8_t *ry, const uint8_t *k8, const uint8_t *x, const uint8_t *y)
{
    const int n = c->n;
    fe k, zi, zz;
    point table[17], sum;
    int i, j;
    u32 a[MAXN + 1];

    load(k, k8, n);
    if (is_zero(k, n) || compare(k, c->order, n) >= 0 || load_point(c, &table[1], x, y))
        return -1;
    memset(&table[0], 0, sizeof(point));
    dbl(c, &table[2], &table[1]);
    for (i = 3; i < 17; ++i)
        add_points(c, &table[i], &table[i - 1], &table[1]);

    /* Digits from -16 to 15: add 16 to each, so that they are plain 5-bit fields. */
    memcpy(a, k, 4 * n);
    a[n] = 0;
    for (i = 0; i < 32 * n; i += 5) {
        const int word = (i + 4) >> 5, bit = (i + 4) & 31;
        u32 add_ = (u32) 1 << bit;
        for (j = word; j <= n; ++j) {
            a[j] += add_;
            if (a[j] >= add_)
                break;
            add_ = 1;
        }
    }
    memset(&sum, 0, sizeof(sum));
    for (i = (32 * n) / 5 * 5 + 5; i >= 0; i -= 5) {
        const int word = i >> 5, bit = i & 31;
        u32 field = word <= n ? a[word] >> bit : 0;
        int digit;
        u32 sign;
        point t;
        fe minus;
        static const fe zero;
        if (bit > 27 && word + 1 <= n)
            field |= a[word + 1] << (32 - bit);
        digit = (int) (field & 31) - (i < 32 * n ? 16 : 0);
        sign = (u32) (digit >> 31);
        t = table[(digit ^ (int) sign) - (int) sign];
        sub(c, minus, zero, t.y);
        for (j = 0; j < n; ++j)
            t.y[j] = (minus[j] & sign) | (t.y[j] & ~sign);
        for (j = 0; j < 5; ++j)
            dbl(c, &sum, &sum);
        add_points(c, &sum, &sum, &t);
    }
    if (is_zero(sum.z, n))
        return -1;
    invert(n, zi, sum.z, c->p, c->p0);
    SQR(zz, zi);
    MUL(sum.x, sum.x, zz);
    MUL(zz, zz, zi);
    MUL(sum.y, sum.y, zz);
    memset(k, 0, sizeof(k));
    k[0] = 1;
    MUL(sum.x, sum.x, k);
    MUL(sum.y, sum.y, k);
    store(rx, sum.x, n);
    store(ry, sum.y, n);
    memset(a, 0, sizeof(a));
    memset(table, 0, sizeof(table));
    return 0;
}

/* X25519: words below 2^256, reduced to below 2^255 - 19 at the end */

NOINLINE void mul25519(u32 *r, const u32 *a, const u32 *b)
{
    u32 t[16], carry, top;
    int i, j;
    for (i = 0; i < 8; ++i)
        t[i] = 0;
    for (i = 0; i < 8; ++i) {
        const u32 bi = b[i];
        u32 c = 0;
#pragma clang loop unroll(full)
        for (j = 0; j < 8; ++j)
            UMAAL(t[i + j], c, a[j], bi);
        t[i + 8] = c;
    }
    carry = 0;
#pragma clang loop unroll(full)
    for (i = 0; i < 8; ++i) {
        u32 x = t[i];
        UMAAL(x, carry, t[i + 8], 38);
        t[i] = x;
    }
    /* carry < 39: fold it and bit 255 in */
    top = carry << 1 | t[7] >> 31;
    t[7] &= 0x7fffffff;
    carry = top * 19;
#pragma clang loop unroll(full)
    for (i = 0; i < 8; ++i) {
        u64 s = (u64) t[i] + carry;
        r[i] = (u32) s;
        carry = (u32) (s >> 32);
    }
}

INLINE void fold(u32 *r, u32 carry)
{
    /* r + carry * 2^256 with carry 0 or 1; the second round ends any carry */
    int i, round;
    for (round = 0; round < 2; ++round) {
        u32 add_ = (0 - carry) & 38;
        carry = 0;
        for (i = 0; i < 8; ++i) {
            u64 s = (u64) r[i] + add_ + carry;
            r[i] = (u32) s;
            carry = (u32) (s >> 32);
            add_ = 0;
        }
    }
}

static void add25519(u32 *r, const u32 *a, const u32 *b)
{
    u32 carry = 0;
    int i;
    for (i = 0; i < 8; ++i) {
        u64 s = (u64) a[i] + b[i] + carry;
        r[i] = (u32) s;
        carry = (u32) (s >> 32);
    }
    fold(r, carry);
}

static void sub25519(u32 *r, const u32 *a, const u32 *b)
{
    u32 borrow = 0;
    int i, round;
    for (i = 0; i < 8; ++i) {
        u64 d = (u64) a[i] - b[i] - borrow;
        r[i] = (u32) d;
        borrow = (u32) (d >> 32) & 1;
    }
    for (round = 0; round < 2; ++round) {
        u32 take = (0 - borrow) & 38;
        borrow = 0;
        for (i = 0; i < 8; ++i) {
            u64 d = (u64) r[i] - take - borrow;
            r[i] = (u32) d;
            borrow = (u32) (d >> 32) & 1;
            take = 0;
        }
    }
}

/* r = a + 121665 b */
static void muladd25519(u32 *r, const u32 *a, const u32 *b)
{
    u32 carry = 0, top;
    int i;
    for (i = 0; i < 8; ++i) {
        u32 x = a[i];
        UMAAL(x, carry, b[i], 121665);
        r[i] = x;
    }
    top = carry << 1 | r[7] >> 31;
    r[7] &= 0x7fffffff;
    carry = top * 19;
    for (i = 0; i < 8; ++i) {
        u64 s = (u64) r[i] + carry;
        r[i] = (u32) s;
        carry = (u32) (s >> 32);
    }
}

static void sqr_times(u32 *r, const u32 *a, int count)
{
    mul25519(r, a, a);
    while (--count)
        mul25519(r, r, r);
}

static void invert25519(u32 *r, const u32 *z)
{
    u32 z2[8], z9[8], z11[8], a[8], b[8], t[8], t2[8];
    sqr_times(z2, z, 1);
    sqr_times(t, z2, 2);
    mul25519(z9, t, z);
    mul25519(z11, z9, z2);
    sqr_times(t, z11, 1);
    mul25519(a, t, z9); /* 2^5 - 1 */
    sqr_times(t, a, 5);
    mul25519(a, t, a); /* 2^10 - 1 */
    sqr_times(t, a, 10);
    mul25519(b, t, a); /* 2^20 - 1 */
    sqr_times(t, b, 20);
    mul25519(t, t, b); /* 2^40 - 1 */
    sqr_times(t, t, 10);
    mul25519(b, t, a); /* 2^50 - 1 */
    sqr_times(t, b, 50);
    mul25519(a, t, b); /* 2^100 - 1 */
    sqr_times(t2, a, 100);
    mul25519(t, t2, a); /* 2^200 - 1 */
    sqr_times(t, t, 50);
    mul25519(t, t, b); /* 2^250 - 1 */
    sqr_times(t, t, 5);
    mul25519(r, t, z11);
}

static void swap25519(u32 *a, u32 *b, u32 mask)
{
    int i;
    for (i = 0; i < 8; ++i) {
        const u32 t = (a[i] ^ b[i]) & mask;
        a[i] ^= t;
        b[i] ^= t;
    }
}

static u32 little(const uint8_t *p) { return p[0] | (u32) p[1] << 8 | (u32) p[2] << 16 | (u32) p[3] << 24; }

void ecfast_x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t input[32])
{
    static const u32 prime[8] = { 0xffffffed, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0x7fffffff };
    u32 k[8], x1[8], x2[8] = { 1 }, z2[8] = { 0 }, x3[8], z3[8] = { 1 }, a[8], b[8], aa[8], bb[8], e[8], c[8], d[8];
    u32 swap = 0;
    int i;
    for (i = 0; i < 8; ++i) {
        k[i] = little(scalar + 4 * i);
        x1[i] = little(input + 4 * i);
    }
    k[0] &= ~7u;
    k[7] = (k[7] & 0x7fffffff) | 0x40000000;
    x1[7] &= 0x7fffffff;
    memcpy(x3, x1, 32);
    for (i = 254; i >= 0; --i) {
        const u32 bit = k[i >> 5] >> (i & 31) & 1;
        swap ^= bit;
        swap25519(x2, x3, 0 - swap);
        swap25519(z2, z3, 0 - swap);
        swap = bit;
        add25519(a, x2, z2);
        sub25519(b, x2, z2);
        add25519(c, x3, z3);
        sub25519(d, x3, z3);
        mul25519(aa, a, a);
        mul25519(bb, b, b);
        mul25519(d, d, a);
        mul25519(c, c, b);
        sub25519(e, aa, bb);
        mul25519(x2, aa, bb);
        muladd25519(z2, aa, e);
        mul25519(z2, z2, e);
        add25519(x3, d, c);
        mul25519(x3, x3, x3);
        sub25519(z3, d, c);
        mul25519(z3, z3, z3);
        mul25519(z3, z3, x1);
    }
    swap25519(x2, x3, 0 - swap);
    swap25519(z2, z3, 0 - swap);
    invert25519(z2, z2);
    mul25519(x2, x2, z2);
    reduce_once(x2, x2, 0, prime, 8);
    reduce_once(x2, x2, 0, prime, 8);
    for (i = 0; i < 32; ++i)
        out[i] = (uint8_t) (x2[i >> 2] >> (8 * (i & 3)));
    memset(k, 0, sizeof(k));
}

const ecfast_curve ecfast_p256 = {
    8,
    { 0xffffffff, 0xffffffff, 0xffffffff, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0xffffffff },
    { 0xfc632551, 0xf3b9cac2, 0xa7179e84, 0xbce6faad, 0xffffffff, 0xffffffff, 0x00000000, 0xffffffff },
    { 0x00000003, 0x00000000, 0xffffffff, 0xfffffffb, 0xfffffffe, 0xffffffff, 0xfffffffd, 0x00000004 },
    { 0xbe79eea2, 0x83244c95, 0x49bd6fa6, 0x4699799c, 0x2b6bec59, 0x2845b239, 0xf3d95620, 0x66e12d94 },
    { 0x00000001, 0x00000000, 0x00000000, 0xffffffff, 0xffffffff, 0xffffffff, 0xfffffffe, 0x00000000 },
    { 0x29c4bddf, 0xd89cdf62, 0x78843090, 0xacf005cd, 0xf7212ed6, 0xe5a220ab, 0x04874834, 0xdc30061d },
    { 0x18a9143c, 0x79e730d4, 0x5fedb601, 0x75ba95fc, 0x77622510, 0x79fb732b, 0xa53755c6, 0x18905f76 },
    { 0xce95560a, 0xddf25357, 0xba19e45c, 0x8b4ab8e4, 0xdd21f325, 0xd2e88688, 0x25885d85, 0x8571ff18 },
    0x00000001, 0xee00bc4f,
};
const ecfast_curve ecfast_p384 = {
    12,
    { 0xffffffff, 0x00000000, 0x00000000, 0xffffffff, 0xfffffffe, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff },
    { 0xccc52973, 0xecec196a, 0x48b0a77a, 0x581a0db2, 0xf4372ddf, 0xc7634d81, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff },
    { 0x00000001, 0xfffffffe, 0x00000000, 0x00000002, 0x00000000, 0xfffffffe, 0x00000000, 0x00000002, 0x00000001, 0x00000000, 0x00000000, 0x00000000 },
    { 0x19b409a9, 0x2d319b24, 0xdf1aa419, 0xff3d81e5, 0xfcb82947, 0xbc3e483a, 0x4aab1cc5, 0xd40d4917, 0x28266895, 0x3fb05b7a, 0x2b39bf21, 0x0c84ee01 },
    { 0x00000001, 0xffffffff, 0xffffffff, 0x00000000, 0x00000001, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000 },
    { 0x9d412dcc, 0x08118871, 0x7a4c32ec, 0xf729add8, 0x1920022e, 0x77f2209b, 0x94938ae2, 0xe3374bee, 0x1f022094, 0xb62b21f4, 0x604fbff9, 0xcd08114b },
    { 0x49c0b528, 0x3dd07566, 0xa0d6ce38, 0x20e378e2, 0x541b4d6e, 0x879c3afc, 0x59a30eff, 0x64548684, 0x614ede2b, 0x812ff723, 0x299e1513, 0x4d3aadc2 },
    { 0x4b03a4fe, 0x23043dad, 0x7bb4a9ac, 0xa1bfa8bf, 0x2e83b050, 0x8bade756, 0x68f4ffd9, 0xc6c35219, 0x3969a840, 0xdd800226, 0x5a15c5e9, 0x2b78abc2 },
    0x00000001, 0xe88fdc45,
};
