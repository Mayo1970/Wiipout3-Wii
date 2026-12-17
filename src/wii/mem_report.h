/* Wii memory budget: free MEM1/MEM2 space, the malloc heap and the G stack's high-water mark. */
#ifndef SHIP_WII_MEM_REPORT_H
#define SHIP_WII_MEM_REPORT_H

#include <stddef.h>

/* Prints one line with the free space now and the lowest free space seen so far. */
void mem_report(const char *phase);
/* Updates the lowest free space seen so far without printing. */
void mem_sample(void);
/* Paints the G stack so its used part can be counted later. */
void mem_paint_stack(void *stack, size_t bytes);

#endif
