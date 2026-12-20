/* Stand-in for SDL3/SDL.h: only the helpers the Wii-linked units use. The Wii
 * sits on libogc LWP and the time base; the POSIX replay tool uses pthreads. */
#ifndef SHIP_WII_SDL_SHIM_H
#define SHIP_WII_SDL_SHIM_H

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef __wii__
#include <ogc/mutex.h>
#include <ogc/cond.h>
#include <ogc/lwp_watchdog.h>
#else
#include <pthread.h>
#include <time.h>
#endif

#define SDL_min(x, y) (((x) < (y)) ? (x) : (y))
#define SDL_max(x, y) (((x) > (y)) ? (x) : (y))
#define SDL_clamp(x, lo, hi) (((x) < (lo)) ? (lo) : (((x) > (hi)) ? (hi) : (x)))
#define SDL_arraysize(array) (sizeof(array) / sizeof((array)[0]))
#define SDL_round(x) round(x)
#define SDL_roundf(x) roundf(x)
#define SDL_pow(x, y) pow((x), (y))
#define SDL_sinf(x) sinf(x)
#define SDL_cosf(x) cosf(x)
#define SDL_atan2f(y, x) atan2f((y), (x))
#define SDL_PI_F 3.141592653589793238462643383279502884F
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

#ifdef __wii__
typedef struct SDL_Mutex { mutex_t mutex; } SDL_Mutex;
typedef struct SDL_Condition { cond_t cond; } SDL_Condition;
#else
typedef struct SDL_Mutex { pthread_mutex_t mutex; } SDL_Mutex;
typedef struct SDL_Condition { pthread_cond_t cond; } SDL_Condition;
#endif

static inline SDL_Mutex *SDL_CreateMutex(void)
{
    SDL_Mutex *m = malloc(sizeof *m);
    if (!m) return NULL;
#ifdef __wii__
    if (LWP_MutexInit(&m->mutex, false)) { free(m); m = NULL; }
#else
    if (pthread_mutex_init(&m->mutex, NULL)) { free(m); m = NULL; }
#endif
    return m;
}

static inline void SDL_LockMutex(SDL_Mutex *m)
{
#ifdef __wii__
    LWP_MutexLock(m->mutex);
#else
    pthread_mutex_lock(&m->mutex);
#endif
}

static inline void SDL_UnlockMutex(SDL_Mutex *m)
{
#ifdef __wii__
    LWP_MutexUnlock(m->mutex);
#else
    pthread_mutex_unlock(&m->mutex);
#endif
}

static inline void SDL_DestroyMutex(SDL_Mutex *m)
{
    if (!m) return;
#ifdef __wii__
    LWP_MutexDestroy(m->mutex);
#else
    pthread_mutex_destroy(&m->mutex);
#endif
    free(m);
}

static inline SDL_Condition *SDL_CreateCondition(void)
{
    SDL_Condition *c = malloc(sizeof *c);
    if (!c) return NULL;
#ifdef __wii__
    if (LWP_CondInit(&c->cond)) { free(c); c = NULL; }
#else
    if (pthread_cond_init(&c->cond, NULL)) { free(c); c = NULL; }
#endif
    return c;
}

static inline void SDL_WaitCondition(SDL_Condition *c, SDL_Mutex *m)
{
#ifdef __wii__
    LWP_CondWait(c->cond, m->mutex);
#else
    pthread_cond_wait(&c->cond, &m->mutex);
#endif
}

static inline void SDL_BroadcastCondition(SDL_Condition *c)
{
#ifdef __wii__
    LWP_CondBroadcast(c->cond);
#else
    pthread_cond_broadcast(&c->cond);
#endif
}

static inline void SDL_DestroyCondition(SDL_Condition *c)
{
    if (!c) return;
#ifdef __wii__
    LWP_CondDestroy(c->cond);
#else
    pthread_cond_destroy(&c->cond);
#endif
    free(c);
}

static inline uint64_t SDL_GetTicksNS(void)
{
#ifdef __wii__
    return ticks_to_nanosecs(gettime());
#else
    struct timespec now;
    timespec_get(&now, TIME_UTC);
    return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
#endif
}

#endif
