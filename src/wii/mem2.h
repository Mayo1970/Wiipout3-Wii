/* A heap in MEM2 for the host thread's scene copy, which is too large for MEM1. */
#ifndef SHIP_WII_MEM2_H
#define SHIP_WII_MEM2_H

#include <stddef.h>
#include <stdlib.h>

void *mem2_malloc(size_t bytes);
void *mem2_calloc(size_t count, size_t bytes);
void *mem2_realloc(void *old, size_t bytes);
void mem2_free(void *p);

/* The build defines this for units whose own malloc calls must land here. */
#ifdef WIIPOUT3_MEM2_HEAP
#define malloc mem2_malloc
#define calloc mem2_calloc
#define realloc mem2_realloc
#define free mem2_free
#endif

#endif
