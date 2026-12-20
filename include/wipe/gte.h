/* The PlayStation's GTE (COP2): saturation, overflow flags, the reciprocal-table
 * division and the MVMVA far-colour bug are all reproduced. */
#ifndef WIPE_GTE_H
#define WIPE_GTE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    /* Data registers, held in the shapes the operations use.  The raw-word
     * view MFC2 sees is rebuilt on read. */
    int16_t  v[3][3];       /* VXY0/VZ0 .. VXY2/VZ2 */
    uint8_t  rgbc[4];       /* R, G, B, CODE */
    uint16_t otz;
    int16_t  ir[4];         /* IR0..IR3 */
    int16_t  sxy[3][2];     /* screen XY FIFO */
    uint16_t sz[4];         /* screen Z FIFO */
    uint8_t  rgb[3][4];     /* colour FIFO */
    uint32_t res1;
    int32_t  mac[4];        /* MAC0..MAC3 */
    int32_t  lzcs;
    int32_t  lzcr;

    /* Control registers. */
    int16_t  rt[3][3];      /* rotation matrix */
    int32_t  tr[3];         /* translation */
    int16_t  llm[3][3];     /* light matrix */
    int32_t  bk[3];         /* background colour */
    int16_t  lcm[3][3];     /* colour matrix */
    int32_t  fc[3];         /* far colour */
    int32_t  ofx, ofy;
    uint16_t h;             /* projection plane distance */
    int16_t  dqa;
    int32_t  dqb;
    int16_t  zsf3, zsf4;
    uint32_t flag;

    /* Native undefined CODE provenance: RGBC, then RGB0..2; zero means defined.
     * Kept with the owner so copies and FIFO shifts retain the read guard. */
    uint32_t code_origin[4];
} Gte;

void     gte_reset(Gte *g);
/* Full-word game reads abort if CODE has no native source. */
uint32_t gte_read_data(const Gte *g, unsigned index);
/* Inspection only: does not consume CODE or waive the game-read guard. */
uint32_t gte_peek_data(const Gte *g, unsigned index);
/* Only RGBC/RGB0..2, explicitly excluding the CODE byte. */
uint32_t gte_read_rgb(const Gte *g, unsigned index);
void     gte_write_rgbc_undefined(Gte *g, uint32_t rgb, uint32_t origin);
void     gte_write_data(Gte *g, unsigned index, uint32_t value);
uint32_t gte_read_ctrl(const Gte *g, unsigned index);
void     gte_write_ctrl(Gte *g, unsigned index, uint32_t value);

/* Run one COP2 command word (the full instruction, including the opcode). */
void     gte_execute(Gte *g, uint32_t word);

/* What RTPS (sf = 12, lm = 0) leaves in SXY2 and SZ3, for long vertex lists: no register changes.
 * False when the translation is too large for the short form. */
bool gte_project(const Gte *g, const int16_t vec[3], uint32_t *xy, uint32_t *depth);

/* NCLIP for positions that came from a projection, which stay within 11 bits and cannot overflow. */
static inline void gte_nclip_screen(Gte *g, const int16_t a[2], const int16_t b[2], const int16_t c[2])
{
    const int16_t *const from[3] = {a, b, c};
    for (unsigned i = 0; i < 3; ++i) {
        g->sxy[i][0] = from[i][0];
        g->sxy[i][1] = from[i][1];
    }
    g->flag = 0;
    g->mac[0] = a[0] * (b[1] - c[1]) + b[0] * (c[1] - a[1]) + c[0] * (a[1] - b[1]);
}

/* AVSZ3 or AVSZ4. */
static inline void gte_average_z(Gte *g, unsigned count)
{
    const int32_t total = g->sz[1] + g->sz[2] + g->sz[3] + (count == 4 ? g->sz[0] : 0);
    const int64_t value = (int64_t)(count == 4 ? g->zsf4 : g->zsf3) * total;
    if (value < 0 || value > 0xFFFFFFF) {
        gte_execute(g, count == 4 ? 0x4b68002eu : 0x4b58002du);
        return;
    }
    g->flag = 0;
    g->mac[0] = (int32_t)value;
    g->otz = (uint16_t)((uint32_t)value >> 12);
}

#ifdef __wii__
/* The registers of the projection loops, without a call when the index is a constant. */
static inline uint32_t gte_read_inline(const Gte *g, unsigned index)
{
    if (__builtin_constant_p(index)) {
        if (index >= 12 && index <= 14)
            return (uint16_t)g->sxy[index - 12][0] | (uint32_t)(uint16_t)g->sxy[index - 12][1] << 16;
        if (index >= 16 && index <= 19) return g->sz[index - 16];
        if (index >= 8 && index <= 11) return (uint32_t)(int32_t)g->ir[index - 8];
        if (index == 7) return g->otz;
        if (index >= 24 && index <= 27) return (uint32_t)g->mac[index - 24];
    }
    return gte_read_data(g, index);
}

static inline void gte_write_inline(Gte *g, unsigned index, uint32_t value)
{
    if (__builtin_constant_p(index) && index <= 5) {
        g->v[index / 2][index & 1 ? 2 : 0] = (int16_t)value;
        if (!(index & 1)) g->v[index / 2][1] = (int16_t)(value >> 16);
    } else if (__builtin_constant_p(index) && index >= 12 && index <= 14) {
        g->sxy[index - 12][0] = (int16_t)value;
        g->sxy[index - 12][1] = (int16_t)(value >> 16);
    } else if (__builtin_constant_p(index) && index >= 16 && index <= 19) {
        g->sz[index - 16] = (uint16_t)value;
    } else {
        gte_write_data(g, index, value);
    }
}
#define gte_read_data(g, index) gte_read_inline(g, index)
#define gte_write_data(g, index, value) gte_write_inline(g, index, value)
#endif

#endif /* WIPE_GTE_H */
