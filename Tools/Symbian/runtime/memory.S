/* The run-time ABI's names for memcpy() and its kin (arm-mem), and strlen(). */
    .syntax unified
    .arm

.macro alias name, target
    .global \name
    .type \name, %function
    .set \name, \target
    .size \name, . - \target
.endm

.macro function name
    .section .text.\name, "ax", %progbits
    .p2align 5
    .global \name
    .type \name, %function
\name:
.endm

function __aeabi_memcpy
    b       memcpy
    .size   __aeabi_memcpy, . - __aeabi_memcpy
    alias   __aeabi_memcpy4, __aeabi_memcpy
    alias   __aeabi_memcpy8, __aeabi_memcpy

function __aeabi_memmove
    b       memmove
    .size   __aeabi_memmove, . - __aeabi_memmove
    alias   __aeabi_memmove4, __aeabi_memmove
    alias   __aeabi_memmove8, __aeabi_memmove

function __aeabi_memset
    mov     r3, r1
    mov     r1, r2
    mov     r2, r3
    b       memset
    .size   __aeabi_memset, . - __aeabi_memset
    alias   __aeabi_memset4, __aeabi_memset
    alias   __aeabi_memset8, __aeabi_memset

function __aeabi_memclr
    mov     r2, r1
    mov     r1, #0
    b       memset
    .size   __aeabi_memclr, . - __aeabi_memclr
    alias   __aeabi_memclr4, __aeabi_memclr
    alias   __aeabi_memclr8, __aeabi_memclr

/* Reads whole aligned words, which never cross into another page. */
function strlen
    bic     r1, r0, #3
    ldr     r2, [r1], #4
    ands    r3, r0, #3
    beq     1f
    /* Make the bytes before the string nonzero. */
    mov     r3, r3, lsl #3
    rsb     r3, r3, #32
    mvn     r12, #0
    orr     r2, r2, r12, lsr r3
1:  ldr     r12, =0x01010101
2:  sub     r3, r2, r12
    bic     r3, r3, r2
    ands    r3, r3, r12, lsl #7
    ldreq   r2, [r1], #4
    beq     2b
    sub     r0, r1, r0
    sub     r0, r0, #4
    /* The lowest marked byte. */
    rev     r3, r3
    clz     r3, r3
    add     r0, r0, r3, lsr #3
    bx      lr
    .ltorg
    .size   strlen, . - strlen
