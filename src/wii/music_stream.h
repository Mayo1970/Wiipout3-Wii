/* FLAC music for the Wii: a worker thread decodes, the game thread reads the ring. */
#ifndef SHIP_WII_MUSIC_STREAM_H
#define SHIP_WII_MUSIC_STREAM_H

#include <stdint.h>

/* Frames the game thread had to fill with silence since the last call. */
uint32_t music_stream_starved(void);

#endif
