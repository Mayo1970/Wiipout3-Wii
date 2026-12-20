/* Host thread only: libogc's heap functions take no lock that covers a realloc. */
#include "mem2.h"

#include <gccore.h>
#include <ogc/lwp_heap.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* The block's size, in 32 bytes so that the data after it keeps the cache line alignment. */
enum { HEAP_BYTES = 14 << 20, HEADER = 32 };

static heap_cntrl heap;
static bool ready;

static bool init(void)
{
    if (ready) return true;
    uint8_t *lo = (uint8_t *)(((uintptr_t)SYS_GetArena2Lo() + 31) & ~(uintptr_t)31);
    if ((uint8_t *)SYS_GetArena2Hi() - lo < HEAP_BYTES) return false;
    SYS_SetArena2Lo(lo + HEAP_BYTES);
    return ready = __lwp_heap_init(&heap, lo, HEAP_BYTES, 32) != 0;
}

void *mem2_malloc(size_t bytes)
{
    if (!init() || bytes > HEAP_BYTES) return NULL;
    uint8_t *p = __lwp_heap_allocate(&heap, (u32)bytes + HEADER);
    if (!p) return NULL;
    *(size_t *)p = bytes;
    return p + HEADER;
}

void *mem2_calloc(size_t count, size_t bytes)
{
    if (bytes && count > HEAP_BYTES / bytes) return NULL;
    void *p = mem2_malloc(count * bytes);
    if (p) memset(p, 0, count * bytes);
    return p;
}

void mem2_free(void *p)
{
    if (p) __lwp_heap_free(&heap, (uint8_t *)p - HEADER);
}

void *mem2_realloc(void *old, size_t bytes)
{
    void *p = mem2_malloc(bytes);
    if (!p || !old) return p;
    const size_t had = *(size_t *)((uint8_t *)old - HEADER);
    memcpy(p, old, had < bytes ? had : bytes);
    mem2_free(old);
    return p;
}
