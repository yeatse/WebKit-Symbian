/* The image is linked with --wrap for these functions. */

#include "thread_slots.h"

#include <stdlib.h>

SymbianThreadSlot symbianThreadSlots[SYMBIAN_THREAD_SLOTS];

int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
void __real_pthread_exit(void*);
void* __real_pthread_getspecific(pthread_key_t);
int __real_pthread_setspecific(pthread_key_t, const void*);
int __real_pthread_key_delete(pthread_key_t);
pthread_t __real_pthread_self(void);

static SymbianThreadSlot* findSlot(uintptr_t thread)
{
    unsigned hash = symbianThreadHash(thread);
    for (unsigned i = 0; i < SYMBIAN_THREAD_SLOTS; ++i) {
        SymbianThreadSlot* slot = &symbianThreadSlots[(hash + i) % SYMBIAN_THREAD_SLOTS];
        if (slot->thread == thread)
            return slot;
        if (!slot->thread)
            return 0;
    }
    return 0;
}

static void claimSlot(void)
{
    const uintptr_t thread = symbianThreadRegister();
    SymbianThreadSlot* slot = findSlot(thread);
    unsigned hash = symbianThreadHash(thread);
    for (unsigned i = 0; !slot && i < SYMBIAN_THREAD_SLOTS; ++i) {
        SymbianThreadSlot* candidate = &symbianThreadSlots[(hash + i) % SYMBIAN_THREAD_SLOTS];
        uintptr_t old = candidate->thread;
        if (old <= 1 && __sync_bool_compare_and_swap(&candidate->thread, old, thread))
            slot = candidate;
    }
    if (!slot)
        return;
    /* Whatever a killed thread at the same address left behind. */
    for (unsigned i = 0; i < SYMBIAN_THREAD_KEYS; ++i)
        slot->entries[i].key = 0;
    slot->self = __real_pthread_self();
}

static void releaseSlot(void)
{
    SymbianThreadSlot* slot = findSlot(symbianThreadRegister());
    if (!slot)
        return;
    for (unsigned i = 0; i < SYMBIAN_THREAD_KEYS; ++i)
        slot->entries[i].key = 0;
    __sync_synchronize();
    slot->thread = 1;
}

/* The first caller runs static initializers, in the main thread. */
SymbianThreadSlot* symbianThreadOwnSlot(void)
{
    static int claimedMain;
    if (__builtin_expect(!claimedMain, 0)) {
        claimedMain = 1;
        claimSlot();
    }
    return findSlot(symbianThreadRegister());
}

void* symbianThreadGetSpecificSlow(pthread_key_t key)
{
    SymbianThreadSlot* slot = symbianThreadOwnSlot();
    const unsigned index = (unsigned)key % SYMBIAN_THREAD_KEYS;
    if (slot && slot->entries[index].key == (uintptr_t)key + 1)
        return slot->entries[index].value;
    void* value = __real_pthread_getspecific(key);
    if (slot) {
        slot->entries[index].value = value;
        slot->entries[index].key = (uintptr_t)key + 1;
    }
    return value;
}

void* __wrap_pthread_getspecific(pthread_key_t key)
{
    return symbianThreadGetSpecific(key);
}

pthread_t __wrap_pthread_self(void)
{
    SymbianThreadSlot* slot = symbianThreadOwnSlot();
    return slot ? slot->self : __real_pthread_self();
}

int __wrap_pthread_setspecific(pthread_key_t key, const void* value)
{
    int result = __real_pthread_setspecific(key, value);
    SymbianThreadSlot* slot = result ? 0 : symbianThreadOwnSlot();
    if (slot) {
        const unsigned index = (unsigned)key % SYMBIAN_THREAD_KEYS;
        slot->entries[index].value = (void*)value;
        slot->entries[index].key = (uintptr_t)key + 1;
    }
    return result;
}

int __wrap_pthread_key_delete(pthread_key_t key)
{
    const unsigned index = (unsigned)key % SYMBIAN_THREAD_KEYS;
    for (unsigned i = 0; i < SYMBIAN_THREAD_SLOTS; ++i) {
        if (symbianThreadSlots[i].entries[index].key == (uintptr_t)key + 1)
            symbianThreadSlots[i].entries[index].key = 0;
    }
    return __real_pthread_key_delete(key);
}

struct Start {
    void* (*function)(void*);
    void* argument;
};

/* Open C runs the keys' destructors after the function returns; from there on
 * they see its own values. */
static void* runThread(void* data)
{
    struct Start start = *(struct Start*)data;
    claimSlot();
    free(data);
    void* result = start.function(start.argument);
    releaseSlot();
    return result;
}

int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attributes, void* (*function)(void*), void* argument)
{
    struct Start* start = malloc(sizeof(*start));
    if (!start)
        return 12; /* ENOMEM */
    start->function = function;
    start->argument = argument;
    int result = __real_pthread_create(thread, attributes, runThread, start);
    if (result)
        free(start);
    return result;
}

void __wrap_pthread_exit(void* value)
{
    releaseSlot();
    __real_pthread_exit(value);
}

/* The SDK's own cache of mimalloc's two values, which this one replaces. */
void SymbianMimallocForgetThread(void) { }
void SymbianMimallocCacheEnter(pthread_key_t defaultKey, pthread_key_t cachedKey) { (void)defaultKey; (void)cachedKey; }
