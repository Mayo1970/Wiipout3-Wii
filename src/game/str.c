/* Decodes XA audio and assembles STR frames from extracted movie sectors,
 * paced at the drive's sector rate. */

#include "str.h"
#include "cd.h"
#include "asset.h"
#include "wipe/pal.h"

#include <string.h>

/* A .STR sector: 8-byte subheader, then 2048 bytes of Form 1 video or 2324 of
 * Form 2 XA audio, as the submode byte says. */
#define SUBMODE_AUDIO   0x04
#define STR_HEADER      32u
#define STR_PAYLOAD     (CD_SECTOR - STR_HEADER)   /* 2016 */
#define STR_MAX_CHUNKS  16u

static uint32_t stream_lba;      /* first sector of the stream */
static uint32_t read_pos;        /* next sector to read off the disc */
static uint32_t play_pos;        /* next sector the picture has reached */
static bool     streaming;

/* Sectors are read ahead of the drive clock so audio decodes early; video
 * sectors wait here and are released at drive pace. */
#define READ_AHEAD  48u
#define SECTOR_FIFO 64u

typedef struct {
    uint32_t off;                       /* sectors from the stream's start */
    uint8_t  user[CD_SECTOR];
} StrSector;
static StrSector fifo[SECTOR_FIFO];
static unsigned  fifo_head, fifo_count;

static _Alignas(uint32_t) uint8_t frame_header[STR_HEADER];
static _Alignas(uint32_t) uint8_t frame_data[STR_MAX_CHUNKS * STR_PAYLOAD];
static uint32_t frame_lba;       /* sector the frame's first chunk came from */
static uint32_t frame_sectors;   /* sectors the last frame took, audio included */
static uint32_t frame_due;       /* offset the drive must reach to release it */
static bool     frame_held;      /* assembled, waiting for the drive to catch up */

/* The drive's sector rate is the movie's frame clock. */
static uint64_t stream_start_cycle;
static unsigned stream_serial;
static unsigned sector_rate = CD_SECTORS_PER_SECOND;
static unsigned have_chunks;
static unsigned want_chunks;

#define AUDIO_RING 262144u
static int16_t  audio[AUDIO_RING];
static size_t   audio_head, audio_tail;
static int      audio_rate = 37800;
static int32_t  adpcm_hist[2][2];

/* The CD controller's two-sector ADPCM buffer starts empty, so each stream
 * begins with that much silence.  The game relies on the lag: it hides the
 * second logo's soundtrack behind a fade. */
#define XA_SECTOR_FRAMES 2016u
#define XA_RESERVE_SECTORS 2u
static size_t   audio_hold;             /* frames of silence still owed */
static bool     audio_hold_pending;     /* ...once the movie's rate is known */

/* CdlStop/CdlPause is the only thing that ends a stream: the drive reads
 * across file boundaries, and the two logos rely on it. */
void str_pause(void)
{
    streaming = false;
}

void str_stream_start(uint64_t ticks, uint32_t lba, uint32_t mode)
{
    stream_lba = lba;
    read_pos = play_pos = lba;
    fifo_head = fifo_count = 0;
    frame_held = false;
    audio_hold = 0;
    audio_hold_pending = true;
    streaming = true;
    stream_start_cycle = ticks;
    stream_serial++;
    sector_rate = (mode & CDL_MODE_SPEED) ? 2 * CD_SECTORS_PER_SECOND
                                          : CD_SECTORS_PER_SECOND;
    have_chunks = want_chunks = 0;
    audio_head = audio_tail = 0;
    memset(adpcm_hist, 0, sizeof adpcm_hist);
}

/* ---- XA-ADPCM ---------------------------------------------------------- */

/* The four adaptive filters, in sixty-fourths. */
static const int32_t K0[4] = { 0, 60, 115, 98 };
static const int32_t K1[4] = { 0,  0, -52, -55 };

static int16_t clamp16(int32_t v)
{
    if (v < -32768) return -32768;
    if (v >  32767) return  32767;
    return (int16_t)v;
}

/* Push whole stereo frames only, so the channels never swap. */
static void audio_push_frame(int16_t left, int16_t right)
{
    size_t next = (audio_head + 2) % AUDIO_RING;
    size_t one  = (audio_head + 1) % AUDIO_RING;
    if (one == audio_tail || next == audio_tail) return;
    audio[audio_head] = left;
    audio[one] = right;
    audio_head = next;
}

/* One Form 2 sector: eighteen 128-byte groups of 16 parameter bytes and 28
 * words; block b is the (b&1 ? high : low) nibble of byte b/2 of each word.
 * The SPU's CD input gain is applied by the consumer, not here. */
static void decode_xa(const uint8_t *data, uint8_t coding)
{
    bool stereo = (coding & 0x03) != 0;
    audio_rate = ((coding >> 2) & 0x03) ? 18900 : 37800;
    if ((coding >> 4) & 0x03) return;    /* 8-bit XA; this disc has none */

    for (int group = 0; group < 18; group++) {
        const uint8_t *g = data + group * 128;
        int16_t block[8][28];

        for (int blk = 0; blk < 8; blk++) {
            uint8_t param = g[4 + (blk & 3) + (blk >= 4 ? 8 : 0)];
            int32_t shift = param & 0x0F;
            int32_t filter = (param >> 4) & 0x03;
            /* In stereo, even blocks are left and odd blocks right. */
            int32_t *hist = adpcm_hist[stereo ? (blk & 1) : 0];
            unsigned bit = (unsigned)(blk >> 1) * 8 + (unsigned)(blk & 1) * 4;

            for (int i = 0; i < 28; i++) {
                uint32_t word = ship_asset_u32(g + 16 + i * 4);
                int32_t nibble = (int32_t)((word >> bit) & 0xF);
                /* Shifts of 13..15 behave as 9 on hardware. */
                int32_t s = (int32_t)(int16_t)(nibble << 12) >> (shift > 12 ? 9 : shift);
                s += (hist[0] * K0[filter] + hist[1] * K1[filter] + 32) >> 6;
                int16_t out = clamp16(s);
                hist[1] = hist[0];
                hist[0] = out;
                block[blk][i] = out;
            }
        }

        /* A stereo block pair covers the same 28 sample times. */
        for (int blk = 0; blk < 8; blk += stereo ? 2 : 1)
            for (int i = 0; i < 28; i++)
                audio_push_frame(block[blk][i], block[blk + (stereo ? 1 : 0)][i]);
    }
}

size_t str_take_audio(int16_t *out, size_t frames)
{
    size_t got = 0;

    /* Deferred until the first sector is decoded and the rate is known. */
    if (audio_hold_pending && audio_tail != audio_head) {
        audio_hold = XA_RESERVE_SECTORS * XA_SECTOR_FRAMES;
        audio_hold_pending = false;
    }
    if (audio_hold) {
        size_t n = frames < audio_hold ? frames : audio_hold;
        memset(out, 0, n * 2 * sizeof *out);
        audio_hold -= n;
        return n;
    }
    while (got < frames && audio_tail != audio_head) {
        out[got * 2 + 0] = audio[audio_tail];
        audio_tail = (audio_tail + 1) % AUDIO_RING;
        if (audio_tail == audio_head) { out[got * 2 + 1] = out[got * 2]; got++; break; }
        out[got * 2 + 1] = audio[audio_tail];
        audio_tail = (audio_tail + 1) % AUDIO_RING;
        got++;
    }
    return got;
}

int str_audio_rate(void) { return audio_rate; }

unsigned str_stream_serial(void) { return stream_serial; }

/* ---- frame assembly ---------------------------------------------------- */

/* How many sectors the drive has had time to read since the stream began. */
static uint32_t sectors_arrived(uint64_t ticks)
{
    uint64_t elapsed = ticks - stream_start_cycle;
    return (uint32_t)(elapsed * sector_rate / PSX_CPU_HZ);
}

/* Read ahead of the drive clock, deliberately not bounded by the file the
 * stream started in. */
static void fill_ahead(uint64_t ticks)
{
    uint8_t sector[CD_MODE2_SECTOR];
    uint32_t limit = sectors_arrived(ticks) + READ_AHEAD;

    while (streaming && fifo_count < SECTOR_FIFO &&
           read_pos - stream_lba < limit) {
        if (!cd_is_stream(read_pos)) break;             /* ran off the disc */
        if (!cd_read_mode2(read_pos, 1, sector)) break;
        uint8_t submode = sector[2];
        uint8_t coding  = sector[3];
        const uint8_t *user = sector + CD_SUBHEADER;
        uint32_t off = read_pos - stream_lba;
        read_pos++;

        if (submode & SUBMODE_AUDIO) {
            decode_xa(user, coding);
            continue;
        }
        unsigned slot = (fifo_head + fifo_count) % SECTOR_FIFO;
        fifo[slot].off = off;
        memcpy(fifo[slot].user, user, CD_SECTOR);
        fifo_count++;
    }
}

/* Assemble a frame and release it once the drive clock has passed its last
 * sector.  False while not yet due, and at the end of the stream. */
static bool assemble_frame(uint64_t ticks)
{
    fill_ahead(ticks);

    if (frame_held) {                          /* built early, not due yet */
        if (sectors_arrived(ticks) < frame_due) return false;
        frame_held = false;
        return true;
    }

    while (fifo_count) {
        const StrSector *sec = &fifo[fifo_head];
        const uint8_t *user = sec->user;
        uint32_t off = sec->off;
        fifo_head = (fifo_head + 1) % SECTOR_FIFO;
        fifo_count--;
        play_pos = stream_lba + off + 1;

        unsigned chunk  = (unsigned)user[4] | ((unsigned)user[5] << 8);
        unsigned chunks = (unsigned)user[6] | ((unsigned)user[7] << 8);
        if (chunks == 0 || chunks > STR_MAX_CHUNKS) continue;   /* not a frame */

        if (chunk == 0) {
            memcpy(frame_header, user, STR_HEADER);
            frame_lba = stream_lba + off;
            frame_sectors = 0;
            have_chunks = 0;
            want_chunks = chunks;
        } else if (have_chunks == 0) {
            continue;                                   /* joined mid-frame */
        }
        if (chunk != have_chunks) { have_chunks = 0; continue; }

        memcpy(frame_data + (size_t)chunk * STR_PAYLOAD, user + STR_HEADER, STR_PAYLOAD);
        have_chunks++;
        if (have_chunks == want_chunks) {
            frame_sectors = play_pos - frame_lba;
            frame_due = off + 1;
            if (sectors_arrived(ticks) < frame_due) { frame_held = true; return false; }
            return true;
        }
    }
    return false;
}

bool str_frame_at(uint64_t ticks, StrFrame *frame)
{
    if (!streaming || !assemble_frame(ticks)) return false;
    *frame = (StrFrame){frame_header, frame_data, frame_lba, frame_sectors};
    return true;
}

uint64_t str_next_deadline(uint64_t ticks)
{
    uint64_t sector = (uint64_t)sectors_arrived(ticks) + 1;
    return stream_start_cycle + (sector * PSX_CPU_HZ + sector_rate - 1) / sector_rate;
}
