/* Named picture shots at G frames, for the renderer smoke: the Wii shows them to
 * Dolphin's frame dump, wiipout3-replay writes the same frames as references. */
#ifndef SHIP_WII_SHOTS_H
#define SHIP_WII_SHOTS_H

#include <stdbool.h>
#include <stdint.h>

enum { SHOTS_MAX = 64, SHOT_NAME_BYTES = 16 };

typedef struct {
    char name[SHOT_NAME_BYTES];
    uint32_t frame;
} Shot;

typedef struct {
    Shot list[SHOTS_MAX];
    unsigned count, next;
} ShotList;

/* Parses NAME@FRAME items split by spaces, commas or newlines; frames must rise.
 * Names are [a-z0-9-]. False, with *list empty, on a bad list. */
bool shots_parse(ShotList *list, const char *text);

/* The next shot once G reaches its frame on a field with a picture, else NULL. */
const Shot *shots_due(ShotList *list, uint32_t frame, bool picture);

static inline bool shots_finished(const ShotList *list)
{
    return list->count && list->next == list->count;
}

#endif
