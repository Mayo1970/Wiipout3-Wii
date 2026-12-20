/* Frame time profiler for the Wii build (WII_PROFILE=1). Each shown picture's time is split into
 * exclusive slots; the rows of a race are printed at its finish. */
#ifndef SHIP_WII_PROFILE_H
#define SHIP_WII_PROFILE_H

#include "../../include/wipe/link.h"

typedef enum {
    PROFILE_GAME, PROFILE_DRAW, PROFILE_GP0, PROFILE_GX_TEXTURE, PROFILE_GX_COPY, PROFILE_GX_WAIT,
    PROFILE_PRESENT, PROFILE_PICTURE, PROFILE_LINK, PROFILE_SPU, PROFILE_MUSIC_READ, PROFILE_SOUND_OUT,
    PROFILE_REPLY, PROFILE_HOST, PROFILE_SCENE, PROFILE_VIEW, PROFILE_IDLE, PROFILE_SLOTS,
} ProfileSlot;

#ifdef WIIPOUT3_PROFILE
/* Charges the time since the last change to the old slot; returns that slot. */
ProfileSlot profile_enter(ProfileSlot slot);
void profile_prim(void);
void profile_field(const LinkFrame *frame);
/* Counts vsyncs that showed no new picture. */
void profile_missed(uint32_t vsyncs);
void profile_worker_begin(void);
void profile_worker_end(void);
/* The calling thread may wait for the SD card; any other wait is logged with its field. */
void profile_background_thread(void);
/* Call it before the SD card is mounted. */
void profile_watch_sd(void);
#else
static inline ProfileSlot profile_enter(ProfileSlot slot) { return slot; }
static inline void profile_prim(void) {}
static inline void profile_field(const LinkFrame *frame) { (void)frame; }
static inline void profile_missed(uint32_t vsyncs) { (void)vsyncs; }
static inline void profile_worker_begin(void) {}
static inline void profile_worker_end(void) {}
static inline void profile_background_thread(void) {}
static inline void profile_watch_sd(void) {}
#endif

#endif
