/* Movie (XA) sound: resampled from its own rate and added to the SPU mix of the same reply. */
#include "movie_sound.h"

#include <string.h>

enum { RATE = 44100, FIFO = 8192, PRIME = 64 };

static int16_t fifo[FIFO * 2];
static uint32_t head, tail;   /* frames; they wrap freely */
static uint32_t phase;        /* 16.16 position between the frames at tail and tail + 1 */
static uint32_t stream;
static bool playing;

void movie_sound_put(const int16_t *pcm, uint32_t frames, uint32_t serial)
{
    if (serial != stream) {
        stream = serial;
        head = tail = phase = 0;
        playing = false;
    }
    for (uint32_t i = 0; i < frames && head - tail < FIFO; i++, head++)
        memcpy(&fifo[(head % FIFO) * 2], &pcm[i * 2], 4);
}

static int16_t clamp16(int32_t v)
{
    return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}

void movie_sound_mix(int16_t *pcm, uint32_t frames, uint32_t rate)
{
    /* The two sources of a reply can differ by a frame or two, so a short lead keeps the fifo from running dry. */
    if (!playing && head - tail < PRIME) return;
    playing = true;
    const uint32_t step = (uint32_t)(((uint64_t)rate << 16) / RATE);
    for (uint32_t i = 0; i < frames; i++) {
        if (head - tail < 2) {
            playing = false;
            return;
        }
        const int16_t *a = &fifo[(tail % FIFO) * 2], *b = &fifo[((tail + 1) % FIFO) * 2];
        for (int c = 0; c < 2; c++) {
            const int32_t s = a[c] + (((b[c] - a[c]) * (int32_t)(phase >> 2)) >> 14);
            pcm[i * 2 + c] = clamp16(pcm[i * 2 + c] + s);
        }
        phase += step;
        tail += phase >> 16;
        phase &= 0xffff;
    }
}
