/* One ASND voice fed from a ring of 1024-frame blocks. ASND's callback reads
 * the ring in interrupt context, so counters change only with interrupts off. */
#include "audio_out.h"

#include <asndlib.h>
#include <gccore.h>
#include <ogc/machine/processor.h>
#include <string.h>

#include "music_stream.h"

enum {
    RATE = 44100,
    VOICE = 0,
    BLOCK = 1024,             /* one ASND buffer is longer than one output tick */
    RING = 8192,              /* frames; a multiple of BLOCK */
    MARGIN = 3 * BLOCK,       /* blocks ASND may still hold behind the reader */
    MAX_QUEUE = RING - MARGIN,
    TARGET = 3072,            /* queued frames to hold; playback starts here */
    REPORT_SUBMITS = 500,
};

static int16_t ring[RING * 2] __attribute__((aligned(32)));
static int16_t silence[BLOCK * 2] __attribute__((aligned(32)));
static volatile uint32_t write_frame, read_frame;
static volatile bool primed;
static volatile uint32_t underruns;
static bool started;
static uint32_t pitch = RATE;
static float filtered;
static uint32_t clipped, submits, queue_min, queue_max;

static void flush_bytes(const void *start, uint32_t bytes)
{
    if (!bytes) return;
    const uintptr_t from = (uintptr_t)start & ~(uintptr_t)31;
    const uintptr_t to = ((uintptr_t)start + bytes + 31) & ~(uintptr_t)31;
    DCFlushRange((void *)from, (uint32_t)(to - from));
}

static void voice_callback(s32 voice)
{
    if (primed && write_frame - read_frame >= BLOCK) {
        ASND_AddVoice(voice, &ring[(read_frame & (RING - 1)) * 2], BLOCK * 4);
        read_frame += BLOCK;
        return;
    }
    ASND_AddVoice(voice, silence, BLOCK * 4);
    if (primed) {
        underruns++;
        primed = false;
    }
}

static void copy_in(uint32_t at, const int16_t *pcm, uint32_t frames)
{
    if (!frames) return;
    const uint32_t offset = at & (RING - 1);
    const uint32_t first = frames < RING - offset ? frames : RING - offset;
    int16_t *dst = &ring[offset * 2];
    memcpy(dst, pcm, first * 4);
    flush_bytes(dst, first * 4);
    memcpy(ring, pcm + first * 2, (frames - first) * 4);
    flush_bytes(ring, (frames - first) * 4);
}

bool audio_start(void)
{
    if (started) return true;
    ASND_Init();
    ASND_Pause(0);
    DCFlushRange(silence, sizeof silence);
    write_frame = read_frame = 0;
    primed = false;
    underruns = clipped = submits = 0;
    pitch = RATE;
    filtered = TARGET;
    queue_min = UINT32_MAX;
    queue_max = 0;
    /* The callback voice reports SND_WAITING while it plays, so only a negative status is a failure. */
    if (ASND_SetVoice(VOICE, VOICE_STEREO_16BIT, RATE, 0, silence, sizeof silence, 255, 255, voice_callback) < 0) {
        ASND_End();
        return false;
    }
    started = true;
    return true;
}

void audio_stop(void)
{
    if (!started) return;
    ASND_StopVoice(VOICE);
    ASND_End();
    started = false;
}

void audio_report(void)
{
    u32 cookie;
    _CPU_ISR_Disable(cookie);
    const uint32_t lost = underruns;
    underruns = 0;
    _CPU_ISR_Restore(cookie);
    SYS_Report("WIIPOUT3: audio queue %u-%u frames, %u underruns, %u clipped, %u Hz, music %u starved\n",
               queue_min, queue_max, lost, clipped, pitch, music_stream_starved());
    queue_min = UINT32_MAX;
    queue_max = 0;
    clipped = 0;
    submits = 0;
}

void audio_submit(const int16_t *pcm, uint32_t frames)
{
    if (!started || !frames) return;
    const uint32_t write = write_frame;
    const uint32_t used = write - read_frame;
    const uint32_t room = used < MAX_QUEUE ? MAX_QUEUE - used : 0;
    /* Drop the newest frames when full, so the queue keeps the oldest audio. */
    const uint32_t keep = frames < room ? frames : room;
    clipped += frames - keep;
    copy_in(write, pcm, keep);

    u32 cookie;
    _CPU_ISR_Disable(cookie);
    write_frame = write + keep;
    const uint32_t level = write_frame - read_frame;
    if (!primed && level >= TARGET) primed = true;
    _CPU_ISR_Restore(cookie);

    if (level < queue_min) queue_min = level;
    if (level > queue_max) queue_max = level;
    /* Drift: a queue above target means the output clock is slower than G's, so play faster. */
    if (!primed) filtered = TARGET;
    else filtered += ((float)level - filtered) * (2.0f * frames / RATE);
    float correction = (filtered - TARGET) / (4.0f * RATE);
    if (correction < -0.01f) correction = -0.01f;
    if (correction > 0.01f) correction = 0.01f;
    const uint32_t next = (uint32_t)(RATE * (1.0f + correction) + 0.5f);
    if (next != pitch) {
        pitch = next;
        ASND_ChangePitchVoice(VOICE, (s32)pitch);
    }

    if (++submits == REPORT_SUBMITS) audio_report();
}
