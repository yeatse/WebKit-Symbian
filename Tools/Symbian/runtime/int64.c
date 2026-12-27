/* 64-bit division; the SDK's goes through software floating point. */

#include <stdint.h>

int __aeabi_idiv0(int);

/* high:low / divisor, where high < divisor (Hacker's Delight, divlu). */
static uint32_t divideWide(uint32_t high, uint32_t low, uint32_t divisor, uint32_t* remainder)
{
    if (!high) {
        uint32_t quotient = low / divisor;
        *remainder = low - quotient * divisor;
        return quotient;
    }
    const unsigned shift = __builtin_clz(divisor);
    if (shift) {
        divisor <<= shift;
        high = high << shift | low >> (32 - shift);
        low <<= shift;
    }
    const uint32_t d1 = divisor >> 16, d0 = divisor & 0xffff;
    uint32_t q1 = high / d1, r = high - q1 * d1;
    const uint32_t n1 = low >> 16, n0 = low & 0xffff;
    while (q1 >> 16 || q1 * d0 > (r << 16 | n1)) {
        --q1;
        r += d1;
        if (r >> 16)
            break;
    }
    const uint32_t middle = (high << 16 | n1) - q1 * divisor;
    uint32_t q0 = middle / d1;
    r = middle - q0 * d1;
    while (q0 >> 16 || q0 * d0 > (r << 16 | n0)) {
        --q0;
        r += d1;
        if (r >> 16)
            break;
    }
    *remainder = ((middle << 16 | n0) - q0 * divisor) >> shift;
    return q1 << 16 | q0;
}

uint64_t __udivmoddi4(uint64_t a, uint64_t b, uint64_t* remainder)
{
    const uint32_t bh = b >> 32, bl = b, ah = a >> 32, al = a;
    if (!bh) {
        if (!bl)
            return __aeabi_idiv0(0);
        uint32_t qh = 0, r = ah;
        if (ah >= bl) {
            qh = ah / bl;
            r = ah - qh * bl;
        }
        const uint32_t ql = divideWide(r, al, bl, &r);
        if (remainder)
            *remainder = r;
        return (uint64_t)qh << 32 | ql;
    }
    if (a < b) {
        if (remainder)
            *remainder = a;
        return 0;
    }
    const unsigned shift = __builtin_clz(bh);
    const uint32_t top = (b << shift) >> 32;
    const uint64_t half = a >> 1;
    uint32_t unused;
    uint32_t q = ((uint64_t)divideWide(half >> 32, half, top, &unused) << shift) >> 31;
    if (q)
        --q;
    uint64_t r = a - (uint64_t)q * bl - ((uint64_t)(q * bh) << 32);
    if (r >= b) {
        ++q;
        r -= b;
    }
    if (remainder)
        *remainder = r;
    return q;
}

int64_t __divmoddi4(int64_t a, int64_t b, int64_t* remainder)
{
    const int64_t sa = a >> 63, sb = b >> 63;
    uint64_t r;
    const uint64_t q = __udivmoddi4((a ^ sa) - sa, (b ^ sb) - sb, &r);
    if (remainder)
        *remainder = (r ^ sa) - sa;
    return (q ^ (sa ^ sb)) - (sa ^ sb);
}

uint64_t __udivdi3(uint64_t a, uint64_t b) { return __udivmoddi4(a, b, 0); }
int64_t __divdi3(int64_t a, int64_t b) { return __divmoddi4(a, b, 0); }
uint64_t __umoddi3(uint64_t a, uint64_t b) { uint64_t r; __udivmoddi4(a, b, &r); return r; }
int64_t __moddi3(int64_t a, int64_t b) { int64_t r; __divmoddi4(a, b, &r); return r; }

__attribute__((naked)) void __aeabi_uldivmod(void)
{
    __asm__("push {r6, lr}\n sub sp, sp, #16\n add r6, sp, #8\n str r6, [sp]\n bl __udivmoddi4\n"
        "ldrd r2, r3, [sp, #8]\n add sp, sp, #16\n pop {r6, pc}");
}

__attribute__((naked)) void __aeabi_ldivmod(void)
{
    __asm__("push {r6, lr}\n sub sp, sp, #16\n add r6, sp, #8\n str r6, [sp]\n bl __divmoddi4\n"
        "ldrd r2, r3, [sp, #8]\n add sp, sp, #16\n pop {r6, pc}");
}
