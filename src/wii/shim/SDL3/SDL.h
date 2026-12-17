/* Wii stand-in for SDL3/SDL.h: only the helpers the Wii-linked units use.
 * Mutexes and conditions sit on libogc LWP; ticks come from the time base. */
#ifndef SHIP_WII_SDL_SHIM_H
#define SHIP_WII_SDL_SHIM_H

#include <ogc/mutex.h>
#include <ogc/cond.h>
#include <ogc/lwp_watchdog.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SDL_min(x, y) (((x) < (y)) ? (x) : (y))
#define SDL_max(x, y) (((x) > (y)) ? (x) : (y))
#define SDL_clamp(x, lo, hi) (((x) < (lo)) ? (lo) : (((x) > (hi)) ? (hi) : (x)))
#define SDL_arraysize(array) (sizeof(array) / sizeof((array)[0]))
#define SDL_round(x) round(x)
#define SDL_roundf(x) roundf(x)
#define SDL_pow(x, y) pow((x), (y))
#define SDL_malloc malloc
#define SDL_calloc calloc
#define SDL_realloc realloc
#define SDL_free free
#define SDL_strcasecmp strcasecmp
#define SDL_strncasecmp strncasecmp
#define SDL_snprintf snprintf

static inline int SDL_asprintf(char **out, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    const int length = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (length < 0) return -1;
    *out = malloc((size_t)length + 1);
    if (!*out) return -1;
    va_start(args, format);
    vsnprintf(*out, (size_t)length + 1, format, args);
    va_end(args);
    return length;
}

typedef struct SDL_Mutex { mutex_t mutex; } SDL_Mutex;
typedef struct SDL_Condition { cond_t cond; } SDL_Condition;

static inline SDL_Mutex *SDL_CreateMutex(void)
{
    SDL_Mutex *m = malloc(sizeof *m);
    if (m && LWP_MutexInit(&m->mutex, false)) { free(m); m = NULL; }
    return m;
}

static inline void SDL_LockMutex(SDL_Mutex *m) { LWP_MutexLock(m->mutex); }
static inline void SDL_UnlockMutex(SDL_Mutex *m) { LWP_MutexUnlock(m->mutex); }

static inline void SDL_DestroyMutex(SDL_Mutex *m)
{
    if (!m) return;
    LWP_MutexDestroy(m->mutex);
    free(m);
}

static inline SDL_Condition *SDL_CreateCondition(void)
{
    SDL_Condition *c = malloc(sizeof *c);
    if (c && LWP_CondInit(&c->cond)) { free(c); c = NULL; }
    return c;
}

static inline void SDL_WaitCondition(SDL_Condition *c, SDL_Mutex *m) { LWP_CondWait(c->cond, m->mutex); }
static inline void SDL_BroadcastCondition(SDL_Condition *c) { LWP_CondBroadcast(c->cond); }

static inline void SDL_DestroyCondition(SDL_Condition *c)
{
    if (!c) return;
    LWP_CondDestroy(c->cond);
    free(c);
}

static inline uint64_t SDL_GetTicksNS(void) { return ticks_to_nanosecs(gettime()); }

#endif
