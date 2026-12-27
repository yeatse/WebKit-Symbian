/* Per-thread values found through the thread register that EUSER uses
 * (TPIDRURW points at the running thread's local data), without the kernel
 * calls of Open C's pthread_getspecific(). */
#pragma once

#include <pthread.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SYMBIAN_THREAD_SLOTS 64
#define SYMBIAN_THREAD_KEYS 32

typedef struct SymbianThreadSlot {
    volatile uintptr_t thread; /* 0 never used, 1 released. */
    int semaphore; /* To wait for mutexes and conditions; kept for the next thread. */
    pthread_t self;
    uintptr_t reserved;
    struct {
        uintptr_t key; /* Plus one. */
        void* value;
    } entries[SYMBIAN_THREAD_KEYS];
} SymbianThreadSlot;

extern SymbianThreadSlot symbianThreadSlots[SYMBIAN_THREAD_SLOTS];

static inline uintptr_t symbianThreadRegister(void)
{
    uintptr_t thread;
    __asm__("mrc p15, 0, %0, c13, c0, 2" : "=r"(thread));
    return thread;
}

static inline unsigned symbianThreadHash(uintptr_t thread)
{
    return ((thread >> 6) ^ (thread >> 12) ^ (thread >> 18)) % SYMBIAN_THREAD_SLOTS;
}

void* symbianThreadGetSpecificSlow(pthread_key_t);
/* Null for a thread that pthread_create() did not start. */
SymbianThreadSlot* symbianThreadOwnSlot(void);

static inline void* symbianThreadGetSpecific(pthread_key_t key)
{
    const uintptr_t thread = symbianThreadRegister();
    const SymbianThreadSlot* slot = &symbianThreadSlots[symbianThreadHash(thread)];
    const unsigned index = (unsigned)key % SYMBIAN_THREAD_KEYS;
    if (__builtin_expect(slot->thread == thread && slot->entries[index].key == (uintptr_t)key + 1, 1))
        return slot->entries[index].value;
    return symbianThreadGetSpecificSlow(key);
}

#ifdef __cplusplus
}
#endif
