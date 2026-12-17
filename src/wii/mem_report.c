/* Wii memory budget: free MEM1/MEM2 space, the malloc heap and the G stack's high-water mark. */
#include <gccore.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mem_report.h"

enum { STACK_PAINT = 0xA5, KB = 1024 };

typedef struct {
    size_t mem1;
    size_t mem2;
    size_t heap;
} FreeSpace;

/* Start of MEM1 after the DOL's statics: the heap grows up from here through sbrk. */
extern uint8_t __Arena1Lo[];

static uint8_t *g_stack;
static size_t g_stack_bytes;
static size_t peak_low_mem1 = SIZE_MAX;
static size_t peak_low_mem2 = SIZE_MAX;

/* The sbrk heap takes MEM1 only (libogc's MALLOC_MEM2 stays 0). mallinfo's arena and uordblks
 * grow past MEM1 on device, so the heap is the sbrk bump minus malloc's free bytes. */
static FreeSpace measure(void)
{
    const struct mallinfo info = mallinfo();
    const size_t bumped = (size_t)((uintptr_t)SYS_GetArena1Lo() - (uintptr_t)__Arena1Lo);
    FreeSpace now;
    now.mem1 = (size_t)((uintptr_t)SYS_GetArena1Hi() - (uintptr_t)SYS_GetArena1Lo()) + info.fordblks;
    now.mem2 = (size_t)((uintptr_t)SYS_GetArena2Hi() - (uintptr_t)SYS_GetArena2Lo());
    now.heap = bumped - info.fordblks;
    if (now.mem1 < peak_low_mem1) peak_low_mem1 = now.mem1;
    if (now.mem2 < peak_low_mem2) peak_low_mem2 = now.mem2;
    return now;
}

/* Bytes used from the far (low) end: the stack grows down, so a painted low end is untouched. */
static size_t stack_used(void)
{
    if (!g_stack) return 0;
    size_t untouched = 0;
    while (untouched < g_stack_bytes && g_stack[untouched] == STACK_PAINT) untouched++;
    return g_stack_bytes - untouched;
}

void mem_sample(void)
{
    measure();
}

void mem_report(const char *phase)
{
    const FreeSpace now = measure();
    printf("WIIPOUT3: mem %s MEM1 free %lu KB (peak low %lu KB) MEM2 free %lu KB (peak low %lu KB) "
           "heap %lu KB G stack used %lu KB\n",
           phase, (unsigned long)(now.mem1 / KB), (unsigned long)(peak_low_mem1 / KB),
           (unsigned long)(now.mem2 / KB), (unsigned long)(peak_low_mem2 / KB),
           (unsigned long)(now.heap / KB), (unsigned long)(stack_used() / KB));
}

void mem_paint_stack(void *stack, size_t bytes)
{
    g_stack = stack;
    g_stack_bytes = bytes;
    memset(stack, STACK_PAINT, bytes);
    printf("WIIPOUT3: G stack at %p, %lu KB\n", stack, (unsigned long)(bytes / KB));
}
