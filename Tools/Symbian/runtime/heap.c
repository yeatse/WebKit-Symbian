/* malloc() and its kin for the whole image (linked with --wrap): mimalloc
 * instead of Open C's malloc, whose heap takes a kernel lock for every call.
 * Memory that Open C allocated itself, by strdup() for example, goes back to
 * it. */

#include <mimalloc.h>
#include <string.h>

void* __real_realloc(void*, size_t);
void __real_free(void*);

static inline size_t atLeastDoubleword(size_t size)
{
    return size < 8 ? 8 : size;
}

void* __wrap_malloc(size_t size)
{
    return mi_malloc(atLeastDoubleword(size));
}

void* __wrap_calloc(size_t count, size_t size)
{
    size_t bytes;
    if (__builtin_mul_overflow(count, size, &bytes))
        return 0;
    return mi_zalloc(atLeastDoubleword(bytes));
}

void __wrap_free(void* pointer)
{
    if (!pointer)
        return;
    if (__builtin_expect(mi_is_in_heap_region(pointer), 1))
        mi_free(pointer);
    else
        __real_free(pointer);
}

void* __wrap_realloc(void* pointer, size_t size)
{
    if (pointer && !mi_is_in_heap_region(pointer))
        return __real_realloc(pointer, size);
    return mi_realloc(pointer, atLeastDoubleword(size));
}
