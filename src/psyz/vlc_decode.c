#include "vlc_decode.h"

#define VLC_RETURN_FRESH 0x8015beacu

static uint32_t leading_bits(uint32_t value)
{
    uint32_t sign = value >> 31;
    uint32_t count = 0;
    for (int bit = 31; bit >= 0; bit--) {
        if ((value >> bit & 1) != sign)
            break;
        count++;
    }
    return count;
}

static uint32_t swap16(uint32_t w) { return (w << 16) | (w >> 16); }
static uint32_t sllv(uint32_t w, uint32_t n) { return w << (n & 31); }
static uint32_t srlv(uint32_t w, uint32_t n) { return w >> (n & 31); }

static uint32_t lw(const uint32_t *p) { return p[0]; }
static void sw(uint32_t *p, uint32_t v) { p[0] = v; }
/* The bitstream and the scratchpad table are PS1 memory (little-endian); output is host halfwords. */
static uint32_t lw_le(const uint32_t *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}
static uint16_t lh(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void sh(uint16_t *p, uint16_t v) { p[0] = v; }
static void sh_le(uint16_t *p, uint16_t v)
{
    uint8_t *b = (uint8_t *)p;
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
}

void ship_vlc_build_table(const ShipVlc *vlc)
{
    const uint16_t *a1 = vlc->coefficients;
    uint16_t *a0 = vlc->scratch;
    for (int32_t t0 = 0xd6; t0 >= 0; t0 -= 2) {
        uint32_t t1 = a1[0] & 0xff;
        uint32_t t2 = a1[0] >> 8;
        uint32_t t3 = (0 - t2) & 0x3ff;
        t2 = (t1 << 10) | t2;
        sh_le(a0, (uint16_t)t2);
        t3 |= t1 << 10;
        sh_le(a0 + 1, (uint16_t)t3);
        a1 += 1;
        a0 += 2;
    }
}

uint32_t ship_vlc_decode(const ShipVlc *vlc, const uint32_t *bs, uint32_t *out)
{
    uint8_t *scratch = (uint8_t *)vlc->scratch; /* PSX scratchpad at 0x1f800000; lh() offsets below are bytes from here */
    enum {
        RET_FRESH,     /* 8015beac, after the first emit */
        RET_C1D0,      /* 8015c1d8, after the t7 header emit */
        RET_C23C,      /* 8015c244, after the t8 header emit */
        RET_C0CC_1,    /* 8015c34c, after the first t9 delta */
        RET_C0CC_2,    /* 8015c350 */
        RET_C0CC_3,    /* 8015c354 */
        RET_C0CC_4     /* 8015c358, then the macroblock-end check */
    } ra;
    uint32_t v0, v1, t0, t1, t2, t3, t6, t7, t8, t9, a2, at;
    uintptr_t a0, a1, t4, t5;

    t4 = lw(vlc->limit) << 1; /* delay slot of the bne a0 */
    if (bs) {
        a1 = (uintptr_t)out;
        a1 += t4;
        t4 = a1;
        a1 = (uintptr_t)out;
        t0 = lw_le(bs);
        t3 = lw_le(bs + 1);
        v0 = lw_le(bs + 2);
        v1 = lw_le(bs + 3);
        a2 = lw_le(bs + 4);
        t2 = t7 = t8 = t9 = 0;
        v0 = swap16(v0);
        v1 = swap16(v1);
        sw(out, t0);
        a1 += 4;
        a0 = (uintptr_t)bs + 20;
        t0 = (t0 & 0xffff) << 2;
        t5 = a1 + t0;
        at = (t3 >> 16) ^ 3;
        t3 = (t3 & 0x3f) << 10; /* delay slot of the beq */
        if (!at)
            goto L8015c178;
        t0 = v0 >> 22;
        t0 |= t3;
        t1 = 10;
        ra = RET_FRESH;
        goto L8015bf50;
    }
    v0 = vlc->saved->v0;
    v1 = vlc->saved->v1;
    t0 = vlc->saved->t0;
    a0 = (uintptr_t)vlc->saved->input;
    a1 = (uintptr_t)vlc->saved->output;
    a2 = vlc->saved->a2;
    t2 = vlc->saved->t2;
    t3 = vlc->saved->t3;
    t5 = (uintptr_t)vlc->saved->end;
    t7 = vlc->saved->t7;
    t8 = vlc->saved->t8;
    t9 = vlc->saved->t9;
    at = vlc->saved->continuation;
    t4 += a1; /* the bne's delay slot: only the limit moves, not the cursor */
    if (at) {
        ra = RET_FRESH;
        goto L8015bf14;
    }
    goto L8015c278;

L8015bf14:
    t1 = 12;
    goto L8015bf50;

L8015bf1c:
    if (!(v0 >> 31))
        goto L8015bfac;
    at = v0 << 1; /* delay slot */
    if (at >> 31)
        goto L8015bf40;
    /* End of block: emit 0xfe00 and return to the active jal site. */
    sh((uint16_t *)(uintptr_t)a1, 0xfe00);
    a1 += 2;
    t0 = v0 << 2; /* jr $ra delay slot */
    switch (ra) {
    case RET_FRESH:  goto L8015beac;
    case RET_C1D0:   goto L8015c1d8;
    case RET_C23C:   goto L8015c244;
    case RET_C0CC_1: goto L8015c34c;
    case RET_C0CC_2: goto L8015c350;
    case RET_C0CC_3: goto L8015c354;
    default:         goto L8015c358;
    }

L8015bf40:
    at = v0 << 2; /* delay slot of the bltz that jumped here */
    t1 = 3;
    if (!(at >> 31)) {
        t0 = 1; /* delay slot */
        goto L8015bf50;
    }
    t0 = 0x3ff;
    goto L8015bf50;

L8015bf50:
    sh((uint16_t *)(uintptr_t)a1, (uint16_t)t0);
    a1 += 2;
    v0 = sllv(v0, t1) | srlv(v1, 0 - t1);
    t2 += t1;
    v1 = sllv(v1, t1); /* delay slot of the bltz, always executed */
    if ((int32_t)(t2 - 32) < 0)
        goto L8015bf1c;
    t2 -= 32;
    t0 = a2 << 16; /* sll $t0, $a2, 0x10 on the raw word, before the rotate */
    uint32_t refill = (a2 >> 16) | (a2 << 16);
    at = t2 ? srlv(refill, 0 - t2) : 0;
    v1 = sllv(refill, t2);
    a2 = lw_le((const uint32_t *)(uintptr_t)a0);
    v0 |= at;
    a0 += 4;
    goto L8015bf1c;

L8015bfac:
    at = v0 << 1;
    if (!(at >> 31))
        goto L8015bffc;
    at = v0 << 2; /* delay slot */
    if (!(at >> 31))
        goto L8015bfd0;
    at = v0 << 3; /* delay slot of the taken bgez */
    t1 = 4;
    if (!(at >> 31)) {
        t0 = 0x401;
        goto L8015bf50;
    }
    t0 = 0x7ff;
    goto L8015bf50;

L8015bfd0:
    at = v0 << 3; /* delay slot of the taken bgez */
    t1 = 5;
    if (at >> 31)
        goto L8015bfec; /* bltz tests v0<<3 */
    at = v0 << 4; /* bltz delay slot, always executed */
    if (!(at >> 31)) {
        t0 = 2; /* bgez delay slot */
        goto L8015bf50;
    }
    t0 = 0x3fe; /* bgez zero fall */
    goto L8015bf50;

L8015bfec:
    at = v0 << 4; /* delay slot of the taken bltz */
    if (!(at >> 31)) {
        t0 = 0x801; /* bgez delay slot */
        goto L8015bf50;
    }
    t0 = 0xbff; /* bgez zero fall */
    goto L8015bf50;

L8015bffc:
    at = v0 << 2; /* delay slot of the taken bgez */
    if (!(at >> 31))
        goto L8015c03c;
    at = (v0 << 3) >> 30; /* delay slot of bffc's test, always executed */
    if (!at)
        goto L8015c024;
    at = (v0 >> 25) & 0xe;
    t0 = lh(scratch + 412 + at);
    t1 = 6;
    goto L8015bf50;

L8015c024:
    at = (v0 >> 22) & 0x1e;
    t0 = lh(scratch + 384 + at);
    t1 = 9;
    goto L8015bf50;

L8015c03c:
    t1 = leading_bits(v0); /* mfc2 t1,$31 is the beq delay, always executed */
    at = (v0 >> 26) - 1;
    if (at == 0)
        goto L8015c0bc;
    if (at >> 31) /* the bltz still tests (v0>>26)-1 */
        goto L8015c07c;
    at = sllv(v0, t1); /* delay slot of the bltz, always executed */
    at = (at >> 27) & 0xe;
    t0 = (t1 - 3) << 4;
    at += t0;
    t0 = lh(scratch + at);
    t1 += 4;
    goto L8015bf50;

L8015c07c:
    t0 = t1 - 6;
    if ((int32_t)t0 > 0) {
        at = sllv(v0, t1) >> 25 & 0x3e;
        at += t0 << 6;
        t0 = lh(scratch + at);
        t1 += 6;
        goto L8015bf50;
    }
    /* c0a4: entry `at` = v0 << lzcr. */
    at = sllv(v0, t1) >> 26 & 0x1e;
    t0 = lh(scratch + 32 + at);
    t1 = 11;
    goto L8015bf50;

L8015c0bc:
    t0 = (v0 >> 10) & 0xffff;
    t1 = 22;
    goto L8015bf50;

L8015c0cc:
    if (t0 >> 31) {
        at = t0 << 1; /* delay slot of the bltz */
        goto L8015c108;
    }
    at = t0 << 1; /* delay slot */
    if (!(at >> 31)) {
        at = t0 << 2; /* delay slot of the taken bgez */
        goto L8015c0f4;
    }
    at = t0 << 2; /* delay slot of the fall-through bgez */
    t1 = 6;
    t0 = at >> 30;
    t9 += t0; /* bltz delay, executed either way */
    if (at >> 31)
        goto L8015c168;
    t9 -= 3; /* bgez zero delay */
    goto L8015c168;

L8015c0f4:
    t1 = 5;
    t9 += 1; /* bltz delay, executed either way */
    if (at >> 31)
        goto L8015c168;
    t9 -= 2; /* bgez zero delay */
    goto L8015c168;

L8015c108:
    if (!(at >> 31)) {
        t6 = at << 1; /* delay slot of the bltz */
        if (!(t6 >> 31)) {
            t1 = 5; /* delay slot of the bgez */
            goto L8015c168;
        }
        t1 = 8;
        at = t0 << 3;
        t0 = at >> 29;
        if (at >> 31) {
            t9 += t0; /* delay slot */
            goto L8015c168;
        }
        t9 += t0;
        t9 -= 7; /* delay slot */
        goto L8015c168;
    }
    /* c138: lzcr of the mtc2 t0,$30 at c108's entry. */
    t1 = leading_bits(t0);
    t6 = 0 - 2;
    at = sllv(at, t1);
    t1 = t6 - t1;
    t0 = srlv(at, t1); /* bltz delay, executed either way */
    if (!(at >> 31)) {
        uint32_t at2 = srlv(t6, t1);
        t0 -= at2;
    }
    t1 = 0 - t1;
    t1 = t1 + t1 + 1;
    t9 += t0;
    goto L8015c168;

L8015c168:
    t0 = (t9 << 2) & 0x3ff;
    t0 |= t3; /* j bf50 delay slot */
    goto L8015bf50;

L8015c178:
    t1 = leading_bits(v0); /* mtc2 v0,$30 */
    if (!(v0 >> 31)) {
        at = v0 << 1; /* delay slot of the bltz */
        if (!(at >> 31)) {
            t1 = 2; /* delay slot of the bgez */
            goto L8015c1d0;
        }
        at = at << 1;
        t1 = 3;
        if (at >> 31) {
            t7 += 1; /* delay slot of the bltz */
            goto L8015c1d0;
        }
        t7 += 1;
        t7 -= 2; /* delay slot */
        goto L8015c1d0;
    }
    /* c1a4: negative t7 delta via lzcr. */
    at = v0 << 1; /* delay slot */
    t1 = leading_bits(v0); /* mfc2 t1,$31 */
    t6 = 0 - 1;
    at = sllv(at, t1);
    t1 = t6 - t1;
    t0 = srlv(at, t1); /* bltz delay, executed either way */
    if (!(at >> 31)) {
        uint32_t at2 = srlv(t6, t1);
        t0 -= at2;
    }
    t1 = 0 - t1;
    t1 = t1 + t1;
    t7 += t0;
    goto L8015c1d0;

L8015c1d0:
    t0 = (t7 << 2) & 0x3ff;
    t0 |= t3;
    ra = RET_C1D0;
    goto L8015bf50;

L8015c1d8:
    /* t8 delta, dispatched on the post-EOB t0. mtc2 t0,$30 precedes the
     * bltz; t1 is only read on the negative path. */
    if (!(t0 >> 31)) {
        at = t0 << 1; /* delay slot of the bltz */
        if (!(at >> 31)) {
            t1 = 4; /* delay slot of the bgez */
            goto L8015c23c;
        }
        at = at << 1;
        t1 = 5;
        if (at >> 31) {
            t8 += 1; /* delay slot of the bltz */
            goto L8015c23c;
        }
        t8 += 1;
        t8 -= 2; /* delay slot */
        goto L8015c23c;
    }
    /* c20c: negative t8 delta via lzcr. */
    at = t0 << 1; /* delay slot */
    t1 = leading_bits(t0); /* mfc2 t1,$31 */
    t6 = 0 - 1;
    at = sllv(at, t1);
    t1 = t6 - t1;
    t0 = srlv(at, t1); /* bltz delay, executed either way */
    if (!(at >> 31)) {
        uint32_t at2 = srlv(t6, t1);
        t0 -= at2;
    }
    t1 = 0 - t1;
    t1 = t1 + t1 + 2;
    t8 += t0;
    goto L8015c23c;

L8015c23c:
    t0 = (t8 << 2) & 0x3ff;
    t0 |= t3;
    ra = RET_C23C;
    goto L8015bf50;

L8015c244:
    /* First AC: t0 is the post-EOB code (the jr $ra delay slot's v0<<2). */
    ra = RET_C0CC_1;
    goto L8015c0cc;

L8015c34c:
    ra = RET_C0CC_2;
    goto L8015c0cc;

L8015c350:
    ra = RET_C0CC_3;
    goto L8015c0cc;

L8015c354:
    ra = RET_C0CC_4;
    goto L8015c0cc;

L8015c358:
    t0 >>= 22; /* delay slot of the bgez, always executed */
    if (a1 >= t4)
        goto L8015c2c8;
    /* c278: macroblock end-of-frame check. */
    t0 ^= 0x3ff;
    v0 = (v0 << 2) | (v1 >> 30);
    v1 <<= 2;
    t2 += 2; /* bne delay slot, executed either way */
    if (t0)
        goto L8015c178;
    goto L8015c294;

L8015beac:
    t0 >>= 22;
    at = t0 ^ 0x1ff;
    if (!at)
        goto L8015c294;
    /* The beq delay slot compares the output cursor with its limit. */
    t0 |= t3;     /* delay slot of the bgez, always executed */
    if (a1 >= t4)
        goto L8015c2c0;
    goto L8015bf14;

L8015c278:
    /* Resume with saved $at == 0: no limit check, straight to the check. */
    t0 ^= 0x3ff;
    v0 = (v0 << 2) | (v1 >> 30);
    v1 <<= 2;
    t2 += 2; /* bne delay slot, executed either way */
    if (t0)
        goto L8015c178;
    goto L8015c294;

L8015c294:
    t0 = 0xfe00;
    while (a1 < t5) {
        sh((uint16_t *)(uintptr_t)a1, (uint16_t)t0);
        a1 += 2;
    }
    return 0;

L8015c2c0:
    at = VLC_RETURN_FRESH; /* saved $at/$ra (fresh path) */
    goto L8015c2cc;

L8015c2c8:
    at = 0;

L8015c2cc:
    *vlc->saved = (ShipVlcState){
        .v0 = v0, .v1 = v1, .t0 = t0,
        .input = (const uint32_t *)a0,
        .output = (uint16_t *)a1,
        .a2 = a2, .t2 = t2, .t3 = t3,
        .end = (uint16_t *)t5,
        .t7 = t7, .t8 = t8, .t9 = t9, .continuation = at,
    };
    return 1;
}
