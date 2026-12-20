/* The link between the host and G on the Wii: each side reads straight from the other's buffer.
 * The two never run at the same time, so a ring between them would only add copies. */
#ifndef SHIP_WII_HANDOFF_H
#define SHIP_WII_HANDOFF_H

#include <stdbool.h>
#include <stddef.h>

typedef struct Handoff Handoff;

Handoff *handoff_create(void);
/* Moves all `bytes`, blocking; `machine` names the calling side. A read into NULL drops them.
 * False once closed. */
bool handoff_transfer(Handoff *h, bool machine, void *data, size_t bytes, bool writing);
/* Host side: the next `bytes` in G's own buffer, valid until the next ask, or NULL when
 * closed or when G sent them in more than one piece. */
const void *handoff_borrow(Handoff *h, size_t bytes);
void handoff_close(Handoff *h);
void handoff_destroy(Handoff *h);

#endif
