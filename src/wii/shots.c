#include "shots.h"

#include <string.h>

static bool separator(char c)
{
    return c == ' ' || c == ',' || c == '\n' || c == '\r' || c == '\t';
}

static bool name_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

bool shots_parse(ShotList *list, const char *text)
{
    memset(list, 0, sizeof *list);
    const char *p = text;
    for (;;) {
        while (separator(*p)) p++;
        if (!*p) return list->count > 0;
        if (list->count == SHOTS_MAX) break;
        Shot *shot = &list->list[list->count];
        unsigned n = 0;
        while (name_char(*p) && n < SHOT_NAME_BYTES - 1) shot->name[n++] = *p++;
        if (!n || *p++ != '@' || *p < '0' || *p > '9') break;
        uint64_t frame = 0;
        while (*p >= '0' && *p <= '9' && frame <= UINT32_MAX) frame = frame * 10 + (uint64_t)(*p++ - '0');
        if (frame > UINT32_MAX || (*p && !separator(*p))) break;
        if (list->count && frame <= list->list[list->count - 1].frame) break;
        shot->frame = (uint32_t)frame;
        list->count++;
    }
    memset(list, 0, sizeof *list);
    return false;
}

const Shot *shots_due(ShotList *list, uint32_t frame, bool picture)
{
    if (!picture || list->next >= list->count || frame < list->list[list->next].frame) return NULL;
    return &list->list[list->next++];
}
