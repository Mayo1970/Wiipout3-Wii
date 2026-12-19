#ifndef SHIP_WII_MOVIE_SOUND_H
#define SHIP_WII_MOVIE_SOUND_H

#include <stdbool.h>
#include <stdint.h>

/* Queues one reply's XA frames; a new stream serial drops what the old stream left. */
void movie_sound_put(const int16_t *pcm, uint32_t frames, uint32_t serial);
/* Adds the queued sound, at `rate` Hz, to `frames` frames of 44.1 kHz stereo. */
void movie_sound_mix(int16_t *pcm, uint32_t frames, uint32_t rate);

#endif
