/* MDEC codec: dequantises run-length data, runs the IDCT and converts colour
 * using the tables the game uploads. The game handles Huffman decoding. */

#include "mdec.h"
#include "asset.h"

#include <stdbool.h>
#include <string.h>

/* Zigzag order: the k'th coefficient in the stream belongs at ZIGZAG[k] of the
 * 8x8 block. */
static const uint8_t ZIGZAG[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63,
};

/* Uploaded by the game with MDEC commands 2 and 3. */
static uint8_t quant_luma[64], quant_chroma[64];
static int16_t scale[64];

/* Decoded pixels, waiting for the DMA out. */
#define MDEC_FIFO (1u << 20)
static uint8_t  fifo[MDEC_FIFO];
static size_t   fifo_len, fifo_read;

/* ---- one block --------------------------------------------------------- */

/* The stream is 16-bit codes.  The first code of a block carries the quant
 * scale and the DC coefficient; the rest are (run, level) pairs, and 0xFE00 --
 * run 63, level 0 -- ends the block. */
typedef struct {
    const uint16_t *code;
    size_t          len, at;
} Bits;

static void idct_pass(const int32_t *src, int32_t *dst)
{
    for (int x = 0; x < 8; x++)
        for (int y = 0; y < 8; y++) {
            int32_t sum = 0;
            for (int z = 0; z < 8; z++)
                sum += src[y + z * 8] * ((int32_t)scale[x + z * 8] / 8);
            dst[x + y * 8] = (sum + 0x0FFF) / 0x2000;
        }
}

static bool decode_block(Bits *b, const uint8_t *qt, int32_t *out)
{
    int32_t blk[64];
    memset(blk, 0, sizeof blk);

    if (b->at >= b->len) return false;
    uint16_t first = b->code[b->at++];
    int32_t qscale = first >> 10;
    int32_t value = (int32_t)((first & 0x3FFu) ^ 0x200u) - 0x200;
    blk[0] = value * (int32_t)qt[0];

    int k = 0;
    while (b->at < b->len) {
        uint16_t rl = b->code[b->at++];
        if (rl == 0xFE00) break;
        k += (rl >> 10) + 1;
        if (k > 63) break;
        value = (int32_t)((rl & 0x3FFu) ^ 0x200u) - 0x200;
        blk[ZIGZAG[k]] = qscale == 0 ? value * 2
                                     : (value * (int32_t)qt[k] * qscale + 4) >> 3;
    }

    /* Separable IDCT; the scale table is in eighths, the accumulator /0x2000. */
    int32_t tmp[64];
    idct_pass(blk, tmp);
    idct_pass(tmp, blk);
    memcpy(out, blk, sizeof blk);
    return true;
}

/* ---- one macroblock ---------------------------------------------------- */

static uint8_t clamp8(int32_t v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }

static void emit(const uint8_t *px, size_t n)
{
    if (fifo_len + n > MDEC_FIFO) return;
    memcpy(fifo + fifo_len, px, n);
    fifo_len += n;
}

/* Cr, Cb at half resolution, then four luma quadrants; output is the 16x16
 * macroblock in raster order. */
static void decode_macroblock(Bits *b, int depth, bool stp)
{
    int32_t cr[64], cb[64], y[4][64];
    if (!decode_block(b, quant_chroma, cr)) return;
    if (!decode_block(b, quant_chroma, cb)) return;
    for (int i = 0; i < 4; i++)
        if (!decode_block(b, quant_luma, y[i])) return;

    uint8_t out[16 * 16 * 3];
    size_t at = 0;
    for (int py = 0; py < 16; py++) {
        for (int px = 0; px < 16; px++) {
            int32_t c = cb[(py / 2) * 8 + (px / 2)];
            int32_t r = cr[(py / 2) * 8 + (px / 2)];
            int32_t l = y[(py >= 8 ? 2 : 0) + (px >= 8 ? 1 : 0)][(py & 7) * 8 + (px & 7)] + 128;

            int32_t red   = l + ((91881 * r) >> 16);
            int32_t green = l - ((22554 * c + 46802 * r) >> 16);
            int32_t blue  = l + ((116130 * c) >> 16);
            uint8_t R = clamp8(red), G = clamp8(green), B = clamp8(blue);

            if (depth == 3) {                 /* 15-bit, five bits a channel */
                uint16_t p = (uint16_t)((R >> 3) | ((G >> 3) << 5) | ((B >> 3) << 10));
                if (stp) p |= 0x8000;
                out[at++] = (uint8_t)(p & 0xFF);
                out[at++] = (uint8_t)(p >> 8);
            } else {
                out[at++] = R; out[at++] = G; out[at++] = B;
            }
        }
    }
    emit(out, at);
}

/* ---- the calls --------------------------------------------------------- */

static uint32_t out_callback;   /* what the game wants run when a frame lands */

void ship_mdec_in(uint32_t cmd, const uint16_t *param, uint32_t halfwords)
{
    switch (cmd >> 29) {
    case 2:     /* set quantisation tables; bit 0 says the colour one follows */
        for (int i = 0; i < 32; i++) {
            quant_luma[i * 2 + 0] = (uint8_t)(param[i] & 0xFF);
            quant_luma[i * 2 + 1] = (uint8_t)(param[i] >> 8);
        }
        if (cmd & 1)
            for (int i = 0; i < 32; i++) {
                quant_chroma[i * 2 + 0] = (uint8_t)(param[32 + i] & 0xFF);
                quant_chroma[i * 2 + 1] = (uint8_t)(param[32 + i] >> 8);
            }
        else
            memcpy(quant_chroma, quant_luma, sizeof quant_chroma);
        break;

    case 3:     /* set the inverse-DCT cosine matrix */
        for (int i = 0; i < 64; i++) scale[i] = (int16_t)param[i];
        break;

    case 1: {   /* decode macroblocks */
        int depth = (int)((cmd >> 27) & 3);
        bool stp  = (cmd >> 25) & 1;
        Bits b = { param, halfwords, 0 };
        fifo_len = fifo_read = 0;
        while (b.at < b.len) decode_macroblock(&b, depth, stp);
        break;
    }

    default:
        break;
    }
}

void ship_mdec_out(uint32_t *dst, uint32_t words)
{
    size_t want = (size_t)words * 4;
    for (size_t i = 0; i < want; i += 4) {
        uint32_t w = 0;
        for (int b = 0; b < 4; b++) {
            size_t at = fifo_read + i + (size_t)b;
            w |= (uint32_t)(at < fifo_len ? fifo[at] : 0) << (b * 8);
        }
        ship_asset_put32(dst + i / 4, w); /* PS1 memory for LoadImage */
    }
    fifo_read += want;
}

void ship_mdec_out_callback(uint32_t fn) { out_callback = fn; }
uint32_t ship_mdec_out_callback_get(void) { return out_callback; }

uint32_t ship_mdec_buf_size(const uint16_t *bs) { return bs[0]; }
