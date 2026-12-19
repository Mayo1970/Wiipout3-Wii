/* Wii sound: one ASND voice fed from a ring that the host's SPU mix fills. */
#ifndef SHIP_WII_AUDIO_OUT_H
#define SHIP_WII_AUDIO_OUT_H

#include <stdbool.h>
#include <stdint.h>

/* False when ASND cannot start; the game then runs silent. */
bool audio_start(void);
/* Stereo s16 frames at 44.1 kHz in native (big-endian) order. */
void audio_submit(const int16_t *pcm, uint32_t frames);
void audio_stop(void);
/* One log line with the counters since the last one. */
void audio_report(void);

#endif
