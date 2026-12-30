/* IPU (MPEG decoder) emulation: commands BCLR/IDEC/BDEC/VDEC/FDEC/SETIQ/SETVQ/CSC/PACK/SETTH, the registers at
 * 0x10002000-0x1000203C and the FIFOs, fed by the toIPU DMA and drained by fromIPU (ps2_memory.cpp).
 * From the Ace Combat 5 static recompilation (https://github.com/sal063/Ace-Combat-5-Static-recompilation,
 * runtime/src/ps2_ipu.c and ps2_ipu_dct.inc), Copyright its authors, Apache License 2.0 (compatible with this project's GPL-3.0; the license text is in
 * docs/licenses/AC5-Recomp-APACHE-2.0.txt). Changes: the two includes replaced by ps2_ipu_compat.h; ReUnite
 * (2026-10-24) added the PS2X_IPU_MBLOG macroblock-level log (mblog) in cmd_vdec/cmd_fdec/cmd_bdec.
 * Modified by ReUnite (2026-10-28): ps2_ipu_vdec_count, the VDEC commands run so far (PCSX2's FMV detection).
 * Modified by ReUnite (2026-10-30): IPU_BP of a command waiting for input reports where it stalled, as PCSX2.
 * Modified by ReUnite (2026-10-30): a command keeps the IPU busy for the EE cycles PCSX2's timing gives it.
 * Modified by ReUnite (2026-10-30): the decoding is PCSX2's: its VLC tables (ps2_ipu_vlc.h), macroblock modes,
 *   address increment, motion codes, DC and AC coefficient decoding with its inverse quantisation, integer IDCT, colour
 *   conversion, dithering and VQ, the BDEC/IDEC slice and start code handling, VDEC/FDEC/SETIQ/SETVQ/CSC/PACK and the
 *   IPU_CMD/IPU_CTRL register semantics, replacing AC5's; a command waiting for input resumes from where PCSX2's
 *   would (cmd_stage), so output already decoded goes to the fromIPU DMA meanwhile. The bit reader, the FIFO and DMA
 *   model, the logs and the self-test stay AC5's. That code is from PCSX2 (https://github.com/PCSX2/pcsx2):
 *   pcsx2/IPU/IPU_MultiISA.cpp (SPDX-License-Identifier: GPL-2.0+; parts based on the mpeg2dec library, Copyright (C)
 *   2000-2002 Michel Lespinasse <walken@zoy.org> and Copyright (C) 1999-2000 Aaron Holtzman
 *   <aholtzma@ess.engr.uvic.ca>, under the GPL), IPU.cpp, yuv2rgb.cpp and IPUdither.cpp (GPL-3.0+),
 *   SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team. With it this file is distributed under GPL-3.0; the parts from
 *   the AC5 recompilation may also be used under their Apache-2.0 terms. */
#include "ps2_ipu_compat.h"
#include "ps2_ipu_vlc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IPU_BCLR   0u
#define IPU_IDEC   1u
#define IPU_BDEC   2u
#define IPU_VDEC   3u
#define IPU_FDEC   4u
#define IPU_SETIQ  5u
#define IPU_SETVQ  6u
#define IPU_CSC    7u
#define IPU_PACK   8u
#define IPU_SETTH  9u

static u8  *in_buf;
static u64 ipu_in_bytes;
static long mblog_left = -1;   /* PS2X_IPU_MBLOG lines left (ReUnite) */
static u64  mblog_base;        /* bits dropped by in_compact, for absolute positions in the log */
static int ipu_starved;
static int ipu_cmd_active;
static u32  in_cap, in_len;
static u64  in_bit;
/* ReUnite: where a command that ran out of input stopped (the first read it could not satisfy). A suspended command is
 * rerun from its last resume point when data arrives, but IPU_BP reports this position, as the hardware's BP stands
 * where decoding stalled (PCSX2 tIPU_BP::Advance/FillBuffer, IPU.h). */
static u64  ipu_stall_bit;

static u8  *out_buf;
static u32  out_cap, out_len, out_pos;

static u32 ipu_ctrl;    /* IPU_CTRL IDP, AS, IVF, QST, MP1, PCT; the rest is computed when read */
static u32 ipu_data;    /* IPU_CMD DATA */
static u32 ipu_cbp;     /* IPU_CTRL CBP (PCSX2's coded_block_pattern) */
static int ipu_scd, ipu_ecd;

/* PCSX2's decoder_t (IPU_MultiISA.h): the state that lasts from one command to the next. */
typedef struct {
    s16 dc_dct_pred[3];
    int quantizer_scale;
    int coding_type;
    int intra_dc_precision;
    int frame_pred_frame_dct;
    int q_scale_type;
    int intra_vlc_format;
    int scantype;
    int mpeg1;
    int sgn, dte, ofm;
    int macroblock_modes;
    int dcr;
    int coded_block_pattern;
    u8  iq[64], niq[64];    /* in the order SETIQ reads them, indexed by scan position (PCSX2) */
    u16 vqclut[16];         /* rgb16_t: r 0-4, g 5-9, b 10-14, a 15 */
    u16 thresh[2];
} ipu_decoder;
static ipu_decoder dec;
/* PCSX2 resets picture_structure to FRAME_PICTURE and never changes it. */
#define PICTURE_STRUCTURE FRAME_PICTURE

/* One macroblock's working buffers (decoder_t's DCTblock, mb8, mb16, rgb32, rgb16 and g_ipu_indx4). */
typedef struct { u8 Y[16][16]; u8 Cb[8][8]; u8 Cr[8][8]; } ipu_mb8;
typedef struct { s16 Y[16][16]; s16 Cb[8][8]; s16 Cr[8][8]; } ipu_mb16;
typedef struct { u8 r, g, b, a; } ipu_rgba;
static s16 dct_block[64];
static ipu_mb8 mb8;
static ipu_mb16 mb16;
static ipu_rgba rgb32[16][16];
static u16 rgb16[16][16];
static u8 indx4[16 * 16 / 2];

/* The command being run (PCSX2's ipu_cmd.current) and where it resumes after waiting for input (ipu_cmd.pos[0], .index
 * and mbaCount). */
static u32 ipu_cur_cmd = 0xFFFFFFFFu;
static int cmd_stage, cmd_index, mba_count;
static u32 fdec_pre;    /* the bits an FDEC skips, for the macroblock log */

/* ReUnite: how long a command keeps the IPU busy, in EE cycles, as PCSX2's event timing makes it: its fixed
 * IPU_INT_PROCESS(64) delays (BDEC: one at the command write and one before the output; IDEC: one at the write and one
 * per macroblock) plus BIAS cycles per quadword through the FIFOs (IPU1dma/IPU0dma). The data is decoded at once; IPU_CTRL
 * BUSY and the TOP busy bit stay set until the EE clock passes the command's cost, so code that works while the IPU
 * does (the movie player's demux in libmpeg's background callback, 0x101740) gets the time it gets on hardware. */
#define IPU_BIAS 2u   /* PCSX2 Common.h: the bus runs at half the EE clock */
static u64 (*ipu_clock)(void);
static u64 ipu_busy_from, ipu_busy_until;
static u64 ipu_issue_cycle, ipu_issue_bit;
static u32 ipu_issue_out, ipu_fixed_cycles;

static u64 stat_cmd[16], stat_mb, stat_err;
/* ReUnite: VDEC commands since start, never reset (stat_cmd is, and is saved with states). Written by the thread
 * running the IPU and read by the GS thread at each vsync (gs_pcsx2_backend.cpp): an aligned 32-bit value, so a read sees
 * either the old or the new count; a late one only moves the movie state by a field. */
static volatile u32 vdec_count;

u32 ps2_ipu_vdec_count(void) { return vdec_count; }
static u64 stat_starve, stat_resume;

typedef struct {
    u64 in_bit;
    u32 in_len, out_len;
    u32 ipu_data, ipu_cbp, ipu_ctrl;
    int ipu_scd, ipu_ecd;
    int cmd_stage, cmd_index, mba_count;
    u32 fixed_cycles;
    ipu_decoder dec;
    u64 stat_mb;
} ipu_snap;

static ipu_snap cmd_snap;
static int ipu_pending;
static int ipu_in_command;
static int ipu_said_eos;
static int ipu_said_err;
static int ipu_said_bp;
static u32 ipu_need_qw;

#define IPU_BP_MAX_QW 18u

static void snap_save(ipu_snap *k) {
    k->in_bit = in_bit; k->in_len = in_len;
    k->out_len = out_len;
    k->ipu_data = ipu_data; k->ipu_cbp = ipu_cbp; k->ipu_ctrl = ipu_ctrl;
    k->ipu_scd = ipu_scd; k->ipu_ecd = ipu_ecd;
    k->cmd_stage = cmd_stage; k->cmd_index = cmd_index; k->mba_count = mba_count;
    k->fixed_cycles = ipu_fixed_cycles;
    k->dec = dec;
    k->stat_mb = stat_mb;
}

/* Output the fromIPU DMA already took stays taken: out_pos only moves forward. */
static void snap_restore(const ipu_snap *k) {
    in_bit = k->in_bit; in_len = k->in_len;
    out_len = k->out_len;
    if (out_pos > out_len) out_pos = out_len;
    ipu_data = k->ipu_data; ipu_cbp = k->ipu_cbp; ipu_ctrl = k->ipu_ctrl;
    ipu_scd = k->ipu_scd; ipu_ecd = k->ipu_ecd;
    cmd_stage = k->cmd_stage; cmd_index = k->cmd_index; mba_count = k->mba_count;
    ipu_fixed_cycles = k->fixed_cycles;
    dec = k->dec;
    stat_mb = k->stat_mb;
}

static void in_reserve(u32 n) {
    u32 cap;
    u8 *p;
    if (in_buf && in_len + n <= in_cap) return;
    cap = in_cap ? in_cap : 1u << 16;
    while (cap < in_len + n) cap *= 2u;
    p = (u8 *)realloc(in_buf, cap);
    if (!p) return;
    in_buf = p;
    in_cap = cap;
}

static void in_compact(void) {
    u32 qw = (u32)(in_bit >> 7);
    u32 drop;
    if (ipu_starved) return;
    if (qw < 8u) return;
    drop = qw * 16u;
    if (drop > in_len) drop = in_len;
    if (in_len - drop > 65536u && qw < 256u) return;
    if (in_buf && in_len > drop)
        memmove(in_buf, in_buf + drop, in_len - drop);
    in_len -= drop;
    in_bit -= (u64)drop * 8u;
    mblog_base += (u64)drop * 8u;
}

static u32 bit_avail(void) {
    u64 total = (u64)in_len * 8u;
    return in_bit >= total ? 0u : (u32)(total - in_bit);
}

static u32 bit_peek(u32 n) {
    u32 byte = (u32)(in_bit >> 3);
    u32 sh = (u32)(in_bit & 7u);
    u64 v;
    int i;
    if (!n) return 0;
    v = 0;
    for (i = 0; i < 5; i++)
        v = (v << 8) | (u64)(byte + (u32)i < in_len ? in_buf[byte + (u32)i] : 0u);
    if (ipu_cmd_active && bit_avail() < n) {
        if (!ipu_starved) ipu_stall_bit = in_bit;
        ipu_starved = 1;
    }
    return (u32)((v >> (40u - sh - n)) & ((1ull << n) - 1ull));
}

static void bit_skip(u32 n) { in_bit += n; }
static u32  bit_get(u32 n) { u32 v = bit_peek(n); bit_skip(n); return v; }
static s32  bit_peek_signed(u32 n) { return (s32)(bit_peek(n) << (32u - n)) >> (32u - n); }

static void bit_read_bytes(u8 *dst, u32 n) {
    u32 i;
    if (!(in_bit & 7u) && (u64)(in_bit >> 3) + n <= in_len) {
        memcpy(dst, in_buf + (in_bit >> 3), n);
        in_bit += (u64)n * 8u;
        return;
    }
    for (i = 0; i < n; i++) dst[i] = (u8)bit_get(8);
}

/* PCSX2's bitstream reader, on ours. */
#define UBITS(n)    bit_peek(n)
#define SBITS(n)    bit_peek_signed(n)
#define DUMPBITS(n) bit_skip(n)
#define GETBITS(n)  bit_get(n)

/* PCSX2's g_BP.FillBuffer(bits) checks: the command waits until that many bits are in the FIFO. */
static int need(u32 bits) {
    if (bit_avail() >= bits) return 1;
    if (!ipu_starved) ipu_stall_bit = in_bit;
    ipu_starved = 1;
    return 0;
}

/* A new command's output follows what the fromIPU DMA has not taken yet (PCSX2's output FIFO keeps it). */
static void out_begin(void) {
    if (out_pos >= out_len) { out_len = out_pos = 0; return; }
    if (out_pos) {
        memmove(out_buf, out_buf + out_pos, out_len - out_pos);
        out_len -= out_pos;
        out_pos = 0;
    }
}

static void out_push(const void *p, u32 n) {
    if (n > UINT32_MAX - out_len) ps2_fatal("IPU output size overflow");
    if (out_len + n > out_cap) {
        if (!out_cap) out_cap = 1u << 20;
        while (out_cap < out_len + n) {
            if (out_cap > UINT32_MAX / 2u) { out_cap = out_len + n; break; }
            out_cap *= 2u;
        }
        u8 *grown = (u8 *)realloc(out_buf, out_cap);
        if (!grown) ps2_fatal("IPU output allocation failed");
        out_buf = grown;
    }
    memcpy(out_buf + out_len, p, n);
    out_len += n;
}

void ps2_ipu_set_clock(u64 (*now)(void)) { ipu_clock = now; }

static u64 ipu_now(void) { return ipu_clock ? ipu_clock() : 0u; }

/* A finished command's cost: it keeps the IPU busy from its write on. A command that waited for input has
 * usually spent its cost by the time the input came. */
static void ipu_set_busy(void) {
    u64 qw_in, qw_out, cost;
    if (!ipu_clock) return;
    qw_in = in_bit > ipu_issue_bit ? (in_bit - ipu_issue_bit) / 128u : 0u;
    qw_out = out_len > ipu_issue_out ? (out_len - ipu_issue_out) / 16u : 0u;
    cost = ipu_fixed_cycles + IPU_BIAS * (qw_in + qw_out);
    if (cost > (1u << 24)) cost = 1u << 24;
    ipu_busy_from = ipu_issue_cycle;
    ipu_busy_until = ipu_issue_cycle + cost;
}

/* The busy period of the last command (a clock that went backwards, after a state load, ends it). */
static int ipu_timed_busy(void) {
    u64 now;
    if (!ipu_busy_until) return 0;
    now = ipu_now();
    if (now < ipu_busy_from || now >= ipu_busy_until) {
        ipu_busy_until = 0;
        return 0;
    }
    return 1;
}

/* A point a command waiting for input resumes from (PCSX2's ipu_cmd.pos): what it decoded before stands, and its
 * output so far is the fromIPU DMA's to take. */
static void cmd_commit(int stage) {
    cmd_stage = stage;
    snap_save(&cmd_snap);
    ps2_dmac_ipu_drain();
}

#define IPU_CTRL_RW  0x07F30000u   /* PCSX2 tIPU_CTRL::write, without RST */

#define CTRL_IDP(c)  (((c) >> 16) & 3u)
#define CTRL_AS(c)   (((c) >> 20) & 1u)
#define CTRL_IVF(c)  (((c) >> 21) & 1u)
#define CTRL_QST(c)  (((c) >> 22) & 1u)
#define CTRL_MP1(c)  (((c) >> 23) & 1u)
#define CTRL_PCT(c)  (((c) >> 24) & 7u)

/* ---- PCSX2 IPU.cpp / IPU_MultiISA.cpp ---- */

static const int non_linear_quantizer_scale[32] = {
     0,  1,  2,  3,  4,  5,  6,  7,
     8, 10, 12, 14, 16, 18, 20, 22,
    24, 28, 32, 36, 40, 44, 48, 52,
    56, 64, 72, 80, 88, 96, 104, 112
};

/* make_scan_pack: the zigzag and alternate scans, permuted for the IDCT's coefficient order. */
static u8 scan_norm[64], scan_alt[64];
static int tables_ready;

static void tables_init(void) {
    static const u8 mpeg2_scan_norm[64] = {
        /* Zig-Zag scan pattern */
         0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
        12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
        35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
        58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
    };
    static const u8 mpeg2_scan_alt[64] = {
        /* Alternate scan pattern */
         0,  8, 16, 24,  1,  9,  2, 10, 17, 25, 32, 40, 48, 56, 57, 49,
        41, 33, 26, 18,  3, 11,  4, 12, 19, 27, 34, 42, 50, 58, 35, 43,
        51, 59, 20, 28,  5, 13,  6, 14, 21, 29, 36, 44, 52, 60, 37, 45,
        53, 61, 22, 30,  7, 15, 23, 31, 38, 46, 54, 62, 39, 47, 55, 63
    };
    int i;
    if (tables_ready) return;
    for (i = 0; i < 64; i++) {
        int j = mpeg2_scan_norm[i];
        scan_norm[i] = (u8)(((j & 0x36) >> 1) | ((j & 0x09) << 2));
        j = mpeg2_scan_alt[i];
        scan_alt[i] = (u8)(((j & 0x36) >> 1) | ((j & 0x09) << 2));
    }
    tables_ready = 1;
}

#define W1 2841 /* 2048*sqrt (2)*cos (1*pi/16) */
#define W2 2676 /* 2048*sqrt (2)*cos (2*pi/16) */
#define W3 2408 /* 2048*sqrt (2)*cos (3*pi/16) */
#define W5 1609 /* 2048*sqrt (2)*cos (5*pi/16) */
#define W6 1108 /* 2048*sqrt (2)*cos (6*pi/16) */
#define W7 565  /* 2048*sqrt (2)*cos (7*pi/16) */

/*
 * In legal streams, the IDCT output should be between -384 and +384.
 * In corrupted streams, it is possible to force the IDCT output to go
 * to +-3826 - this is the worst case for a column IDCT where the
 * column inputs are 16-bit values.
 */

static void butterfly(int *t0, int *t1, int w0, int w1, int d0, int d1) {
    int tmp = w0 * (d0 + d1);
    *t0 = tmp + (w1 - w0) * d1;
    *t1 = tmp - (w1 + w0) * d0;
}

static void idct_block(s16 *block) {
    int i;
    for (i = 0; i < 8; i++) {
        s16 *const rblock = block + 8 * i;
        int a0, a1, a2, a3, b0, b1, b2, b3;
        if (!(rblock[1] | rblock[2] | rblock[3] | rblock[4] | rblock[5] | rblock[6] | rblock[7])) {
            const s16 tmp = (s16)(u16)(rblock[0] * 8);
            int k;
            for (k = 0; k < 8; k++) rblock[k] = tmp;
            continue;
        }
        {
            const int d0 = rblock[0] * 2048 + 128;
            const int d1 = rblock[1];
            const int d2 = rblock[2] * 2048;
            const int d3 = rblock[3];
            int t0 = d0 + d2;
            int t1 = d0 - d2;
            int t2, t3;
            butterfly(&t2, &t3, W6, W2, d3, d1);
            a0 = t0 + t2;
            a1 = t1 + t3;
            a2 = t1 - t3;
            a3 = t0 - t2;
        }
        {
            const int d0 = rblock[4];
            const int d1 = rblock[5];
            const int d2 = rblock[6];
            const int d3 = rblock[7];
            int t0, t1, t2, t3;
            butterfly(&t0, &t1, W7, W1, d3, d0);
            butterfly(&t2, &t3, W3, W5, d1, d2);
            b0 = t0 + t2;
            b3 = t1 + t3;
            t0 -= t2;
            t1 -= t3;
            b1 = ((t0 + t1) * 181) >> 8;
            b2 = ((t0 - t1) * 181) >> 8;
        }
        rblock[0] = (s16)((a0 + b0) >> 8);
        rblock[1] = (s16)((a1 + b1) >> 8);
        rblock[2] = (s16)((a2 + b2) >> 8);
        rblock[3] = (s16)((a3 + b3) >> 8);
        rblock[4] = (s16)((a3 - b3) >> 8);
        rblock[5] = (s16)((a2 - b2) >> 8);
        rblock[6] = (s16)((a1 - b1) >> 8);
        rblock[7] = (s16)((a0 - b0) >> 8);
    }

    for (i = 0; i < 8; i++) {
        s16 *const cblock = block + i;
        int a0, a1, a2, a3, b0, b1, b2, b3;
        {
            const int d0 = cblock[8 * 0] * 2048 + 65536;
            const int d1 = cblock[8 * 1];
            const int d2 = cblock[8 * 2] * 2048;
            const int d3 = cblock[8 * 3];
            const int t0 = d0 + d2;
            const int t1 = d0 - d2;
            int t2, t3;
            butterfly(&t2, &t3, W6, W2, d3, d1);
            a0 = t0 + t2;
            a1 = t1 + t3;
            a2 = t1 - t3;
            a3 = t0 - t2;
        }
        {
            const int d0 = cblock[8 * 4];
            const int d1 = cblock[8 * 5];
            const int d2 = cblock[8 * 6];
            const int d3 = cblock[8 * 7];
            int t0, t1, t2, t3;
            butterfly(&t0, &t1, W7, W1, d3, d0);
            butterfly(&t2, &t3, W3, W5, d1, d2);
            b0 = t0 + t2;
            b3 = t1 + t3;
            t0 = (t0 - t2) >> 8;
            t1 = (t1 - t3) >> 8;
            b1 = (t0 + t1) * 181;
            b2 = (t0 - t1) * 181;
        }
        cblock[8 * 0] = (s16)((a0 + b0) >> 17);
        cblock[8 * 1] = (s16)((a1 + b1) >> 17);
        cblock[8 * 2] = (s16)((a2 + b2) >> 17);
        cblock[8 * 3] = (s16)((a3 + b3) >> 17);
        cblock[8 * 4] = (s16)((a3 - b3) >> 17);
        cblock[8 * 5] = (s16)((a2 - b2) >> 17);
        cblock[8 * 6] = (s16)((a1 - b1) >> 17);
        cblock[8 * 7] = (s16)((a0 - b0) >> 17);
    }
}

/* IDCT_Copy: clipped to 0..255 (PCSX2's g_idct_clip_lut, which covers -384..639; clamped here outside that too). */
static void idct_copy(s16 *block, u8 *dest, int stride) {
    int i, k;
    idct_block(block);
    for (i = 0; i < 8; i++) {
        for (k = 0; k < 8; k++) {
            const int v = block[k];
            dest[k] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
        memset(block, 0, 16);
        dest += stride;
        block += 8;
    }
}

/* IDCT_Add (stride in s16 units). Its DC-only path needs last == 129, which get_non_intra_block never returns. */
static void idct_add(s16 *block, s16 *dest, int stride) {
    int i;
    idct_block(block);
    for (i = 0; i < 8; i++) {
        memcpy(dest, block, 16);
        memset(block, 0, 16);
        dest += stride;
        block += 8;
    }
}

static int get_macroblock_modes(void) {
    int macroblock_modes;
    const MBtab *tab;

    switch (dec.coding_type) {
    case I_TYPE:
        macroblock_modes = (int)UBITS(2);
        if (macroblock_modes == 0) return 0;   /* error */
        tab = MB_I + (macroblock_modes >> 1);
        DUMPBITS(tab->len);
        macroblock_modes = tab->modes;
        if (!dec.frame_pred_frame_dct && PICTURE_STRUCTURE == FRAME_PICTURE)
            macroblock_modes |= (int)GETBITS(1) * DCT_TYPE_INTERLACED;
        return macroblock_modes;

    case P_TYPE:
        macroblock_modes = (int)UBITS(6);
        if (macroblock_modes == 0) return 0;   /* error */
        tab = MB_P + (macroblock_modes >> 1);
        DUMPBITS(tab->len);
        macroblock_modes = tab->modes;
        if (PICTURE_STRUCTURE != FRAME_PICTURE) {
            if (macroblock_modes & MACROBLOCK_MOTION_FORWARD)
                macroblock_modes |= (int)GETBITS(2) * MOTION_TYPE_BASE;
            return macroblock_modes;
        } else if (dec.frame_pred_frame_dct) {
            if (macroblock_modes & MACROBLOCK_MOTION_FORWARD)
                macroblock_modes |= MC_FRAME;
            return macroblock_modes;
        } else {
            if (macroblock_modes & MACROBLOCK_MOTION_FORWARD)
                macroblock_modes |= (int)GETBITS(2) * MOTION_TYPE_BASE;
            if (macroblock_modes & (MACROBLOCK_INTRA | MACROBLOCK_PATTERN))
                macroblock_modes |= (int)GETBITS(1) * DCT_TYPE_INTERLACED;
            return macroblock_modes;
        }

    case B_TYPE:
        macroblock_modes = (int)UBITS(6);
        if (macroblock_modes == 0) return 0;   /* error */
        tab = MB_B + macroblock_modes;
        DUMPBITS(tab->len);
        macroblock_modes = tab->modes;
        if (PICTURE_STRUCTURE != FRAME_PICTURE) {
            if (!(macroblock_modes & MACROBLOCK_INTRA))
                macroblock_modes |= (int)GETBITS(2) * MOTION_TYPE_BASE;
            return macroblock_modes | (tab->len << 16);
        } else if (dec.frame_pred_frame_dct) {
            macroblock_modes |= MC_FRAME;
            return macroblock_modes | (tab->len << 16);
        } else {
            if (!(macroblock_modes & MACROBLOCK_INTRA))
                macroblock_modes |= (int)GETBITS(2) * MOTION_TYPE_BASE;
            if (macroblock_modes & (MACROBLOCK_INTRA | MACROBLOCK_PATTERN))
                macroblock_modes |= (int)GETBITS(1) * DCT_TYPE_INTERLACED;
            return macroblock_modes | (tab->len << 16);
        }

    case D_TYPE:
        macroblock_modes = (int)GETBITS(1);
        if (macroblock_modes == 0) return 0;   /* error */
        return MACROBLOCK_INTRA | (1 << 16);

    default:
        return 0;
    }
}

static int get_macroblock_address_increment(void) {
    const MBAtab *mba;
    const u32 code = UBITS(16);

    if (code >= 4096)
        mba = MBA.mba5 + (UBITS(5) - 2);
    else if (code >= 768)
        mba = MBA.mba11 + (UBITS(11) - 24);
    else switch (UBITS(11)) {
        case 8:  /* macroblock_escape */
            DUMPBITS(11);
            return 0xb0023;
        case 15: /* macroblock_stuffing (MPEG1 only) */
            if (dec.mpeg1) {
                DUMPBITS(11);
                return 0xb0022;
            }
            /* fallthrough */
        default:
            return 0;   /* error */
    }

    DUMPBITS(mba->len);
    return (mba->mba + 1) | (mba->len << 16);
}

static int get_luma_dc_dct_diff(void) {
    int size, dc_diff;
    u32 code = UBITS(5);
    if (code < 31) {
        size = DCtable.lum0[code].size;
        DUMPBITS(DCtable.lum0[code].len);
    } else {
        code = UBITS(9) - 0x1f0;
        size = DCtable.lum1[code].size;
        DUMPBITS(DCtable.lum1[code].len);
    }
    if (size == 0)
        dc_diff = 0;
    else {
        dc_diff = (int)GETBITS((u32)size);
        if ((dc_diff & (1 << (size - 1))) == 0)
            dc_diff -= (1 << size) - 1;
    }
    return dc_diff;
}

static int get_chroma_dc_dct_diff(void) {
    int size, dc_diff;
    u32 code = UBITS(5);
    if (code < 31) {
        size = DCtable.chrom0[code].size;
        DUMPBITS(DCtable.chrom0[code].len);
    } else {
        code = UBITS(10) - 0x3e0;
        size = DCtable.chrom1[code].size;
        DUMPBITS(DCtable.chrom1[code].len);
    }
    if (size == 0)
        dc_diff = 0;
    else {
        dc_diff = (int)GETBITS((u32)size);
        if ((dc_diff & (1 << (size - 1))) == 0)
            dc_diff -= (1 << size) - 1;
    }
    return dc_diff;
}

static int saturate(int val) {
    if ((u32)(val + 2048) > 4095u)
        val = (val >> 31) ^ 2047;
    return val;
}

/* The DCT coefficient table entry for the 16 bits at the cursor (NULL: below 16, the end of the block). */
static const DCTtab *dct_entry(u32 code, int first, int b15) {
    if (code >= 16384 && !b15)
        return first ? &DCT.first[(code >> 12) - 4] : &DCT.next[(code >> 12) - 4];
    if (code >= 1024)
        return b15 ? &DCT.tab0a[(code >> 8) - 4] : &DCT.tab0[(code >> 8) - 4];
    if (code >= 512)
        return b15 ? &DCT.tab1a[(code >> 6) - 8] : &DCT.tab1[(code >> 6) - 8];
    if (code >= 256) return &DCT.tab2[(code >> 4) - 16];
    if (code >= 128) return &DCT.tab3[(code >> 3) - 16];
    if (code >= 64)  return &DCT.tab4[(code >> 2) - 16];
    if (code >= 32)  return &DCT.tab5[(code >> 1) - 16];
    if (code >= 16)  return &DCT.tab6[code - 16];
    return NULL;
}

/* Returns 0 when it ran out of input (the command reruns from its resume point). */
static int get_intra_block(void) {
    const u8 *scan = dec.scantype ? scan_alt : scan_norm;
    const u8 *quant_matrix = dec.iq;
    const int quantizer_scale = dec.quantizer_scale;
    const int b15 = dec.intra_vlc_format && !dec.mpeg1;
    s16 *dest = dct_block;
    int i;

    /* decode AC coefficients */
    for (i = 1; ; i++) {
        const DCTtab *tab;
        u32 j;
        int val;

        if (!need(16)) return 0;
        tab = dct_entry(UBITS(16), 0, b15);
        if (!tab) return 1;
        DUMPBITS(tab->len);
        if (tab->run == 64) /* end_of_block */
            return 1;
        i += (tab->run == 65) ? (int)GETBITS(6) : tab->run;
        if (i >= 64)
            return 1;

        if (!need(16)) return 0;
        j = scan[i];
        if (tab->run == 65) { /* escape */
            if (!dec.mpeg1) {
                val = (SBITS(12) * quantizer_scale * quant_matrix[i]) >> 4;
                DUMPBITS(12);
            } else {
                val = SBITS(8);
                DUMPBITS(8);
                if (!(val & 0x7f))
                    val = (int)GETBITS(8) + 2 * val;
                val = (val * quantizer_scale * quant_matrix[i]) >> 4;
                val = (val + ~(val >> 31)) | 1;
            }
        } else {
            int bit1;
            val = (tab->level * quantizer_scale * quant_matrix[i]) >> 4;
            if (dec.mpeg1) /* oddification */
                val = (val - 1) | 1;
            /* if (bitstream_get (1)) val = -val; */
            bit1 = SBITS(1);
            val = (val ^ bit1) - bit1;
            DUMPBITS(1);
        }
        dest[j] = (s16)saturate(val);
    }
}

static int get_non_intra_block(void) {
    const u8 *scan = dec.scantype ? scan_alt : scan_norm;
    const u8 *quant_matrix = dec.niq;
    const int quantizer_scale = dec.quantizer_scale;
    s16 *dest = dct_block;
    int i;

    /* decode AC coefficients */
    for (i = 0; ; i++) {
        const DCTtab *tab;
        u32 j;
        int val;

        if (!need(16)) return 0;
        tab = dct_entry(UBITS(16), i == 0, 0);
        if (!tab) return 1;
        DUMPBITS(tab->len);
        if (tab->run == 64) /* end_of_block */
            return 1;
        i += (tab->run == 65) ? (int)GETBITS(6) : tab->run;
        if (i >= 64)
            return 1;

        if (!need(16)) return 0;
        j = scan[i];
        if (tab->run == 65) { /* escape */
            if (!dec.mpeg1) {
                val = ((2 * (SBITS(12) + SBITS(1)) + 1) * quantizer_scale * quant_matrix[i]) >> 5;
                DUMPBITS(12);
            } else {
                val = SBITS(8);
                DUMPBITS(8);
                if (!(val & 0x7f))
                    val = (int)GETBITS(8) + 2 * val;
                val = ((2 * (val + (val >> 31)) + 1) * quantizer_scale * quant_matrix[i]) / 32;
                val = (val + ~(val >> 31)) | 1;
            }
        } else {
            const int bit1 = SBITS(1);
            val = ((2 * tab->level + 1) * quantizer_scale * quant_matrix[i]) >> 5;
            val = (val ^ bit1) - bit1;
            DUMPBITS(1);
        }
        dest[j] = (s16)saturate(val);
    }
}

/* slice_intra_DCT. A command rerun after waiting for input decodes the block again from its start, so the block is
 * cleared first (PCSX2 resumes inside it). */
static int slice_intra_dct(int cc, u8 *dest, int stride) {
    memset(dct_block, 0, sizeof dct_block);
    if (!need(16)) return 0;
    /* Get the intra DC coefficient and inverse quantize it */
    if (cc == 0)
        dec.dc_dct_pred[0] = (s16)(dec.dc_dct_pred[0] + get_luma_dc_dct_diff());
    else
        dec.dc_dct_pred[cc] = (s16)(dec.dc_dct_pred[cc] + get_chroma_dc_dct_diff());
    dct_block[0] = (s16)(dec.dc_dct_pred[cc] * (1 << (3 - dec.intra_dc_precision)));
    if (!get_intra_block() || ipu_starved) return 0;
    idct_copy(dct_block, dest, stride);
    return 1;
}

static int slice_non_intra_dct(s16 *dest, int stride) {
    memset(dct_block, 0, sizeof dct_block);
    if (!get_non_intra_block() || ipu_starved) return 0;
    idct_add(dct_block, dest, stride);
    return 1;
}

/* yuv2rgb_reference (yuv2rgb.cpp, "the precise documented integer method used by the hardware"; PCSX2's SSE2 version
 * gives the same values) and ipu_csc's thresholds and sign. */
static void ipu_csc(int sgn) {
    int x, y;
    for (y = 0; y < 16; y++)
        for (x = 0; x < 16; x++) {
            const int Y = mb8.Y[y][x], Cb = mb8.Cb[y >> 1][x >> 1], Cr = mb8.Cr[y >> 1][x >> 1];
            const int lum = (0x95 * (Y > 16 ? Y - 16 : 0)) >> 6;
            const int rcr = (0xcc * (Cr - 128)) >> 6;
            const int gcr = (-0x68 * (Cr - 128)) >> 6;
            const int gcb = (-0x32 * (Cb - 128)) >> 6;
            const int bcb = (0x102 * (Cb - 128)) >> 6;
            int r = (lum + rcr + 1) >> 1, g = (lum + gcr + gcb + 1) >> 1, b = (lum + bcb + 1) >> 1;
            rgb32[y][x].r = (u8)(r < 0 ? 0 : r > 255 ? 255 : r);
            rgb32[y][x].g = (u8)(g < 0 ? 0 : g > 255 ? 255 : g);
            rgb32[y][x].b = (u8)(b < 0 ? 0 : b > 255 ? 255 : b);
            rgb32[y][x].a = 0x80;
        }

    if (dec.thresh[0] > 0) {
        for (y = 0; y < 16; y++)
            for (x = 0; x < 16; x++) {
                ipu_rgba *p = &rgb32[y][x];
                if (p->r < dec.thresh[0] && p->g < dec.thresh[0] && p->b < dec.thresh[0])
                    p->r = p->g = p->b = p->a = 0;
                else if (p->r < dec.thresh[1] && p->g < dec.thresh[1] && p->b < dec.thresh[1])
                    p->a = 0x40;
            }
    } else if (dec.thresh[1] > 0) {
        for (y = 0; y < 16; y++)
            for (x = 0; x < 16; x++) {
                ipu_rgba *p = &rgb32[y][x];
                if (p->r < dec.thresh[1] && p->g < dec.thresh[1] && p->b < dec.thresh[1])
                    p->a = 0x40;
            }
    }
    /* PCSX2's sign loop continues the threshold loop's pointer (past the macroblock when a threshold is set); every
     * pixel gets the sign here. */
    if (sgn)
        for (y = 0; y < 16; y++)
            for (x = 0; x < 16; x++) {
                rgb32[y][x].r ^= 0x80;
                rgb32[y][x].g ^= 0x80;
                rgb32[y][x].b ^= 0x80;
            }
}

/* ipu_dither_reference (IPUdither.cpp); the SSE2 version gives the same values. */
static void ipu_dither(int dte) {
    static const int dither_coefficient[4][4] = {
        {-4, 0, -3, 1},
        {2, -2, 3, -1},
        {-3, 1, -4, 0},
        {3, -1, 2, -2},
    };
    int i, j;
    for (i = 0; i < 16; ++i)
        for (j = 0; j < 16; ++j) {
            const int dither = dte ? dither_coefficient[i & 3][j & 3] : 0;
            int r = rgb32[i][j].r + dither, g = rgb32[i][j].g + dither, b = rgb32[i][j].b + dither;
            r = r < 0 ? 0 : r > 255 ? 255 : r;
            g = g < 0 ? 0 : g > 255 ? 255 : g;
            b = b < 0 ? 0 : b > 255 ? 255 : b;
            rgb16[i][j] = (u16)((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | (rgb32[i][j].a == 0x40 ? 0x8000u : 0u));
        }
}

static u8 vq_closest(int i, int j) {
    const int r = rgb16[i][j] & 0x1F, g = (rgb16[i][j] >> 5) & 0x1F, b = (rgb16[i][j] >> 10) & 0x1F;
    int min_distance = 0x7FFFFFFF, k;
    u8 index = 0;
    for (k = 0; k < 16; ++k) {
        const int dr = r - (dec.vqclut[k] & 0x1F);
        const int dg = g - ((dec.vqclut[k] >> 5) & 0x1F);
        const int db = b - ((dec.vqclut[k] >> 10) & 0x1F);
        const int distance = dr * dr + dg * dg + db * db;
        /* XXX: If two distances are the same which index is used? */
        if (min_distance > distance) {
            index = (u8)k;
            min_distance = distance;
        }
    }
    return index;
}

static void ipu_vq(void) {
    int i, j;
    for (i = 0; i < 16; ++i)
        for (j = 0; j < 8; ++j)
            indx4[i * 8 + j] = (u8)(vq_closest(i, 2 * j + 1) << 4 | vq_closest(i, 2 * j));
}

static void reset_dc_pred(void) {
    dec.dc_dct_pred[0] = dec.dc_dct_pred[1] = dec.dc_dct_pred[2] = (s16)(128 << dec.intra_dc_precision);
}

/* PS2X_IPU_MBLOG=<n>: the first n macroblock-level events (each VDEC with its table, value and code length, each
 * FDEC with the bits skipped and the 32 bits returned, each BDEC) with the absolute bit position of the stream, so a
 * script can rebuild the slice/macroblock sequence and the motion vectors the bitstream encodes. */
static int mblog_on(void) {
    if (mblog_left < 0) {
        const char *v = getenv("PS2X_IPU_MBLOG");
        mblog_left = v ? atol(v) : 0;
    }
    if (mblog_left <= 0) return 0;
    mblog_left--;
    return 1;
}

/* After a macroblock (PCSX2 mpeg2_slice cases 4-5, mpeg2sliceIDEC cases 3-4): a zero byte at the cursor means a start
 * code should follow: align, skip zero bytes, SCD at 00 00 01 and ECD at anything else; then the 32 bits for TOP. */
static int slice_tail(void) {
    if (!need(8)) return 0;
    if (UBITS(8) == 0) {
        in_bit = (in_bit + 7u) & ~7ull;   /* g_BP.Align() */
        for (;;) {
            u32 start_check;
            if (!need(24)) return 0;
            start_check = UBITS(24);
            if (start_check != 0) {
                if (start_check == 1) ipu_scd = 1;
                else ipu_ecd = 1;
                break;
            }
            DUMPBITS(8);
        }
    }
    return need(32);
}

static void emit_mb16_once(void) {
    static int shown;
    if (shown) return;
    shown = 1;
    ps2_log("ipu: bdec out y[0..7]=%d %d %d %d %d %d %d %d  "
            "cb[0..3]=%d %d %d %d  cr[0..3]=%d %d %d %d",
            mb16.Y[0][0], mb16.Y[0][1], mb16.Y[0][2], mb16.Y[0][3], mb16.Y[0][4], mb16.Y[0][5], mb16.Y[0][6],
            mb16.Y[0][7], mb16.Cb[0][0], mb16.Cb[0][1], mb16.Cb[0][2], mb16.Cb[0][3], mb16.Cr[0][0], mb16.Cr[0][1],
            mb16.Cr[0][2], mb16.Cr[0][3]);
}

/* mpeg2_slice: one macroblock. Stage 0 decodes it, stage 1 is the start code check and TOP. */
static void cmd_bdec(void) {
    int DCT_offset, DCT_stride;

    if (cmd_stage == 0) {
        if (dec.dcr) reset_dc_pred();
        ipu_ecd = 0;
        memset(&mb8, 0, sizeof mb8);
        memset(&mb16, 0, sizeof mb16);
        if (!need(32)) return;   /* BitstreamInit */

        if (dec.macroblock_modes & DCT_TYPE_INTERLACED) {
            DCT_offset = 16;
            DCT_stride = 16 * 2;
        } else {
            DCT_offset = 16 * 8;
            DCT_stride = 16;
        }

        if (dec.macroblock_modes & MACROBLOCK_INTRA) {
            u8 *y = &mb8.Y[0][0];
            const u8 *s = (const u8 *)&mb8;
            s16 *d = (s16 *)&mb16;
            int k;
            dec.coded_block_pattern = 0x3F;
            if (!slice_intra_dct(0, y, DCT_stride)) return;
            if (!slice_intra_dct(0, y + 8, DCT_stride)) return;
            if (!slice_intra_dct(0, y + DCT_offset, DCT_stride)) return;
            if (!slice_intra_dct(0, y + DCT_offset + 8, DCT_stride)) return;
            if (!slice_intra_dct(1, &mb8.Cb[0][0], 16 >> 1)) return;
            if (!slice_intra_dct(2, &mb8.Cr[0][0], 16 >> 1)) return;
            /* Copy macroblock8 to macroblock16 - without sign extension. */
            for (k = 0; k < 256 + 64 + 64; k++) d[k] = s[k];
        } else if (dec.macroblock_modes & MACROBLOCK_PATTERN) {
            s16 *y = &mb16.Y[0][0];
            /* Get coded block pattern */
            const CBPtab *tab;
            const u32 code = UBITS(16);
            if (code >= 0x2000)
                tab = CBP_7 + (UBITS(7) - 16);
            else
                tab = CBP_9 + UBITS(9);
            DUMPBITS(tab->len);
            dec.coded_block_pattern = tab->cbp;

            if ((dec.coded_block_pattern & 0x20) && !slice_non_intra_dct(y, DCT_stride)) return;
            if ((dec.coded_block_pattern & 0x10) && !slice_non_intra_dct(y + 8, DCT_stride)) return;
            if ((dec.coded_block_pattern & 0x08) && !slice_non_intra_dct(y + DCT_offset, DCT_stride)) return;
            if ((dec.coded_block_pattern & 0x04) && !slice_non_intra_dct(y + DCT_offset + 8, DCT_stride)) return;
            if ((dec.coded_block_pattern & 0x02) && !slice_non_intra_dct(&mb16.Cb[0][0], 16 >> 1)) return;
            if ((dec.coded_block_pattern & 0x01) && !slice_non_intra_dct(&mb16.Cr[0][0], 16 >> 1)) return;
        } else {
            ps2_log("ipu: BDEC without a macroblock mode");
        }
        if (ipu_starved) return;

        /* Send The MacroBlock via DmaIpuFrom */
        ipu_scd = 0;
        ipu_cbp = (u32)dec.coded_block_pattern;
        emit_mb16_once();
        out_push(&mb16, sizeof mb16);
        stat_mb++;
        cmd_commit(1);
    }

    if (!slice_tail()) return;
    if (mblog_on()) {
        const u32 opt = ipu_cur_cmd;
        ps2_log("mb: bdec mbi=%d dcr=%d dt=%d cbp=%02X qsc=%u scd=%d pos=%llu", (int)((opt >> 27) & 1u),
                (int)((opt >> 26) & 1u), (int)((opt >> 25) & 1u), ipu_cbp, (opt >> 16) & 0x1Fu, ipu_scd,
                (unsigned long long)(mblog_base + in_bit));
    }
}

/* mpeg2sliceIDEC: a slice of intra macroblocks to RGB. Stage 0 starts it, stage 1 decodes a macroblock, stage 2 reads
 * the next address increment, stage 3 is the start code check and TOP. */
static void cmd_idec(void) {
    for (;;) {
        switch (cmd_stage) {
        case 0:
            reset_dc_pred();
            ipu_ecd = 0;
            if (!need(32)) return;   /* BitstreamInit */
            cmd_stage = 1;
            /* fallthrough */
        case 1: {
            int DCT_offset, DCT_stride;
            u8 *y = &mb8.Y[0][0];
            dec.macroblock_modes = get_macroblock_modes();
            if (dec.macroblock_modes & MACROBLOCK_QUANT) { /* only IDEC */
                const int quantizer_scale_code = (int)GETBITS(5);
                if (dec.q_scale_type)
                    dec.quantizer_scale = non_linear_quantizer_scale[quantizer_scale_code];
                else
                    dec.quantizer_scale = quantizer_scale_code << 1;
            }
            dec.coded_block_pattern = 0x3F; /* all 6 blocks */
            memset(&mb8, 0, sizeof mb8);
            memset(rgb32, 0, sizeof rgb32);

            if (dec.macroblock_modes & DCT_TYPE_INTERLACED) {
                DCT_offset = 16;
                DCT_stride = 16 * 2;
            } else {
                DCT_offset = 16 * 8;
                DCT_stride = 16;
            }
            if (!slice_intra_dct(0, y, DCT_stride)) return;
            if (!slice_intra_dct(0, y + 8, DCT_stride)) return;
            if (!slice_intra_dct(0, y + DCT_offset, DCT_stride)) return;
            if (!slice_intra_dct(0, y + DCT_offset + 8, DCT_stride)) return;
            if (!slice_intra_dct(1, &mb8.Cb[0][0], 16 >> 1)) return;
            if (!slice_intra_dct(2, &mb8.Cr[0][0], 16 >> 1)) return;
            if (ipu_starved) return;

            /* Send The MacroBlock via DmaIpuFrom */
            ipu_csc(dec.sgn);
            if (dec.ofm == 0)
                out_push(rgb32, sizeof rgb32);
            else {
                ipu_dither(dec.dte);
                out_push(rgb16, sizeof rgb16);
            }
            stat_mb++;
            mba_count = 0;
            ipu_fixed_cycles += 64u;   /* mpeg2sliceIDEC's IPU_INT_PROCESS(64) before each macroblock's output */
            cmd_commit(2);
        }
            /* fallthrough */
        case 2: {
            const MBAtab *mba;
            for (;;) {
                u32 code;
                if (!need(16)) return;
                code = UBITS(16);
                if (code >= 0x1000) {
                    mba = MBA.mba5 + (UBITS(5) - 2);
                    break;
                } else if (code >= 0x0300) {
                    mba = MBA.mba11 + (UBITS(11) - 24);
                    break;
                } else switch (UBITS(11)) {
                    case 8:  /* macroblock_escape */
                        mba_count += 33;
                        /* fallthrough */
                    case 15: /* macroblock_stuffing (MPEG1 only) */
                        DUMPBITS(11);
                        continue;
                    default: /* end of slice/frame, or error? */
                        goto finish_idec;
                }
            }
            DUMPBITS(mba->len);
            mba_count += mba->mba;
            if (mba_count) reset_dc_pred();
            if (!need(16)) return;
            if (ipu_starved) return;
            cmd_commit(1);
            continue;
        }
        case 3:
            slice_tail();
            return;
        default:
            return;
        }
    finish_idec:
        ipu_scd = 0;
        ipu_cbp = (u32)dec.coded_block_pattern;
        cmd_commit(3);
        slice_tail();
        return;
    }
}

static void cmd_vdec(u32 cmd) {
    const u32 tbl = (cmd >> 26) & 3u;
    if (cmd_stage == 0) {
        const u64 before = in_bit;
        if (!need(32)) return;   /* BitstreamInit */
        switch (tbl) {
        case 0: /* Macroblock Address Increment */
            dec.mpeg1 = (int)CTRL_MP1(ipu_ctrl);
            ipu_data = (u32)get_macroblock_address_increment();
            break;
        case 1: /* Macroblock Type */
            dec.frame_pred_frame_dct = 1;
            /* Kaiketsu Zorro Mezase doesn't set a Picture type, seems happy with I */
            dec.coding_type = CTRL_PCT(ipu_ctrl) > 0 ? (int)CTRL_PCT(ipu_ctrl) : 1;
            ipu_data = (u32)get_macroblock_modes();
            break;
        case 2: { /* Motion Code */
            const u32 code = UBITS(16);
            if (code & 0x8000) {
                DUMPBITS(1);
                ipu_data = 0x00010000u;
            } else {
                const MVtab *tab;
                int delta, sign;
                if ((code & 0xf000) || ((code & 0xfc00) == 0x0c00))
                    tab = MV_4 + UBITS(4);
                else
                    tab = MV_10 + UBITS(10);
                delta = tab->delta + 1;
                DUMPBITS(tab->len);
                sign = SBITS(1);
                DUMPBITS(1);
                ipu_data = (u32)(((delta ^ sign) - sign) | (tab->len << 16));
            }
            break;
        }
        default: { /* DMVector */
            const DMVtab *tab = DMV_2 + UBITS(2);
            DUMPBITS(tab->len);
            ipu_data = (u32)((int)tab->dmv | (tab->len << 16));
            break;
        }
        }
        /* The upper bits are the "length" of the decoded command, where the lower is the address (PCSX2). */
        ipu_ecd = ipu_data == 0;
        if (ipu_starved) return;
        if (mblog_on())
            ps2_log("mb: vdec tbl=%u val=%d len=%u pct=%u pos=%llu", tbl,
                    tbl >= 2u ? (int)(s16)(ipu_data & 0xFFFFu) : (int)(ipu_data & 0xFFFFu), (unsigned)(in_bit - before),
                    CTRL_PCT(ipu_ctrl), (unsigned long long)(mblog_base + in_bit));
        cmd_commit(1);
    }
    need(32);   /* TOP */
}

static void cmd_fdec(u32 cmd) {
    if (!need(32)) return;
    ipu_data = UBITS(32);
    if (mblog_on())
        ps2_log("mb: fdec skip=%u pre=%08X top=%08X pos=%llu", cmd & 0x3Fu, fdec_pre, ipu_data,
                (unsigned long long)(mblog_base + in_bit));
}

static void cmd_setiq(u32 cmd) {
    u8 *m = ((cmd >> 27) & 1u) ? dec.niq : dec.iq;
    int k;
    for (k = 0; k < 64; k += 8) {
        if (!need(64)) return;
        bit_read_bytes(m + k, 8);
    }
}

static void cmd_setvq(void) {
    u8 b[32];
    int k;
    for (k = 0; k < 32; k += 8) {
        if (!need(64)) return;
        bit_read_bytes(b + k, 8);
    }
    for (k = 0; k < 16; k++) dec.vqclut[k] = (u16)(b[2 * k] | (b[2 * k + 1] << 8));
}

static int need_mb(u32 bytes) {
    if (need(bytes * 8u)) return 1;
    ipu_need_qw = (bytes * 8u - bit_avail() + 127u) / 128u;
    return 0;
}

/* ipuCSC: YCbCr macroblocks (384 bytes each) to RGB32 or dithered RGB16, one resume point per macroblock. */
static void cmd_csc(u32 cmd) {
    const u32 mbc = cmd & 0x7FFu;
    const int dte = (int)((cmd >> 26) & 1u);
    const int ofm = (int)((cmd >> 27) & 1u);
    while ((u32)cmd_index < mbc) {
        if (!need_mb(sizeof mb8)) return;
        bit_read_bytes((u8 *)&mb8, sizeof mb8);
        {   static int shown;
            if (!shown) {
                shown = 1;
                ps2_log("ipu: csc in  y[0..7]=%d %d %d %d %d %d %d %d  "
                        "cb[0..3]=%d %d %d %d  cr[0..3]=%d %d %d %d",
                        mb8.Y[0][0], mb8.Y[0][1], mb8.Y[0][2], mb8.Y[0][3], mb8.Y[0][4], mb8.Y[0][5], mb8.Y[0][6],
                        mb8.Y[0][7], mb8.Cb[0][0], mb8.Cb[0][1], mb8.Cb[0][2], mb8.Cb[0][3], mb8.Cr[0][0],
                        mb8.Cr[0][1], mb8.Cr[0][2], mb8.Cr[0][3]);
            }
        }
        ipu_csc(0);
        if (ofm) {
            ipu_dither(dte);
            out_push(rgb16, sizeof rgb16);
        } else {
            out_push(rgb32, sizeof rgb32);
        }
        cmd_index++;
        cmd_commit(0);
    }
}

/* ipuPACK: RGB32 macroblocks to dithered RGB16, or to INDX4 through the VQ CLUT. */
static void cmd_pack(u32 cmd) {
    const u32 mbc = cmd & 0x7FFu;
    const int dte = (int)((cmd >> 26) & 1u);
    const int ofm = (int)((cmd >> 27) & 1u);
    while ((u32)cmd_index < mbc) {
        if (!need_mb(sizeof rgb32)) return;
        bit_read_bytes((u8 *)rgb32, sizeof rgb32);
        ipu_dither(dte);
        if (!ofm) {
            ipu_vq();
            out_push(indx4, sizeof indx4);
        } else {
            out_push(rgb16, sizeof rgb16);
        }
        cmd_index++;
        cmd_commit(0);
    }
}

/* ipuIDEC / ipuBDEC: the decoder settings a command takes from IPU_CTRL and its own fields when it is written. */
static void idec_setup(u32 cmd) {
    ipu_ctrl = (ipu_ctrl & ~(7u << 24)) | ((u32)I_TYPE << 24);   /* Intra DECoding */
    dec.coding_type = I_TYPE;
    dec.mpeg1 = (int)CTRL_MP1(ipu_ctrl);
    dec.q_scale_type = (int)CTRL_QST(ipu_ctrl);
    dec.intra_vlc_format = (int)CTRL_IVF(ipu_ctrl);
    dec.scantype = (int)CTRL_AS(ipu_ctrl);
    dec.intra_dc_precision = (int)CTRL_IDP(ipu_ctrl);
    /* PCSX2 takes IDEC's QSC as the scale itself; it is a quantiser scale code as in BDEC (the field and the macroblock
     * quantiser_scale_code map through QST the same way). */
    dec.quantizer_scale = dec.q_scale_type ? non_linear_quantizer_scale[(cmd >> 16) & 0x1Fu]
                                           : (int)(((cmd >> 16) & 0x1Fu) << 1);
    dec.frame_pred_frame_dct = !((cmd >> 24) & 1u);
    dec.sgn = (int)((cmd >> 25) & 1u);
    dec.dte = (int)((cmd >> 26) & 1u);
    dec.ofm = (int)((cmd >> 27) & 1u);
    dec.dcr = 1; /* resets DC prediction value */
}

static void bdec_setup(u32 cmd) {
    dec.coding_type = I_TYPE;
    dec.mpeg1 = (int)CTRL_MP1(ipu_ctrl);
    dec.q_scale_type = (int)CTRL_QST(ipu_ctrl);
    dec.intra_vlc_format = (int)CTRL_IVF(ipu_ctrl);
    dec.scantype = (int)CTRL_AS(ipu_ctrl);
    dec.intra_dc_precision = (int)CTRL_IDP(ipu_ctrl);
    dec.quantizer_scale = dec.q_scale_type ? non_linear_quantizer_scale[(cmd >> 16) & 0x1Fu]
                                           : (int)(((cmd >> 16) & 0x1Fu) << 1);
    dec.macroblock_modes = ((cmd >> 25) & 1u) ? DCT_TYPE_INTERLACED : 0;
    dec.dcr = (int)((cmd >> 26) & 1u);
    dec.macroblock_modes |= ((cmd >> 27) & 1u) ? MACROBLOCK_INTRA : MACROBLOCK_PATTERN;
}

static void ipu_run(u32 cmd) {
    switch (cmd >> 28) {
    case IPU_IDEC:  cmd_idec(); break;
    case IPU_BDEC:  cmd_bdec(); break;
    case IPU_VDEC:  cmd_vdec(cmd); break;
    case IPU_FDEC:  cmd_fdec(cmd); break;
    case IPU_SETIQ: cmd_setiq(cmd); break;
    case IPU_SETVQ: cmd_setvq(); break;
    case IPU_CSC:   cmd_csc(cmd); break;
    case IPU_PACK:  cmd_pack(cmd); break;
    default: break;
    }
}

u32 ps2_ipu_want(void) { return ipu_need_qw; }

u32 ps2_ipu_out_pos(void) { return out_pos; }

u32 ps2_ipu_out_avail(void) {
    return out_len > out_pos ? (out_len - out_pos) / 16u : 0u;
}

u32 ps2_ipu_in_space(void) {
    u32 have = in_len / 16u;
    u32 used = (u32)(in_bit >> 7);
    u32 held = have > used ? have - used : 0u;
    if (ipu_pending) return 8u;
    return held >= 8u ? 0u : 8u - held;
}

#define IPU_CMD_LOG 48
static struct { u32 cmd, in_len, chcr, madr, qwc; u64 in_bit; int resumed; } cmd_log[IPU_CMD_LOG];
static u32 cmd_log_n;

static void cmd_log_push(u32 cmd, int resumed) {
    u32 i = cmd_log_n++ % IPU_CMD_LOG, tadr;
    cmd_log[i].cmd = cmd;
    cmd_log[i].in_len = in_len;
    cmd_log[i].in_bit = in_bit;
    cmd_log[i].resumed = resumed;
    ps2_dmac_ipu_report(&cmd_log[i].chcr, &cmd_log[i].madr,
                        &cmd_log[i].qwc, &tadr);
}

static void cmd_log_report(void) {
    static const char *nm[10] = { "BCLR", "IDEC", "BDEC", "VDEC", "FDEC",
                                  "SETIQ", "SETVQ", "CSC", "PACK", "SETTH" };
    u32 have = cmd_log_n < IPU_CMD_LOG ? cmd_log_n : IPU_CMD_LOG;
    u32 first = cmd_log_n - have, k;
    if (!have) return;
    ps2_log("ipu: last %u commands, oldest first "
            "(toIPU state as each was issued or resumed):", have);
    for (k = 0; k < have; k++) {
        u32 i = (first + k) % IPU_CMD_LOG, code = cmd_log[i].cmd >> 28;
        ps2_log("   %-5s cmd=%08X%s  in %u bytes, cursor byte %u | "
                "toIPU chcr=%08X mod=%u madr=%08X qwc=%u",
                code < 10u ? nm[code] : "?", cmd_log[i].cmd, cmd_log[i].resumed ? " (resumed)" : "",
                cmd_log[i].in_len, (u32)(cmd_log[i].in_bit >> 3),
                cmd_log[i].chcr, (cmd_log[i].chcr >> 2) & 3u,
                cmd_log[i].madr, cmd_log[i].qwc);
    }
}

/* Runs the current command, or resumes it, until it ends or waits for input. */
static void ipu_execute(void) {
    const u32 cmd = ipu_cur_cmd;
    ipu_in_command = 1;
    for (;;) {
        u32 before;
        snap_save(&cmd_snap);
        ipu_starved = 0;
        ipu_need_qw = 0;
        ipu_cmd_active = 1;
        ipu_run(cmd);
        ipu_cmd_active = 0;
        if (!ipu_starved) {
            if (ipu_ecd) stat_err++;
            if (ipu_ecd && ipu_said_err && ipu_said_err < 16) {   /* ReUnite: the next ones, one line each */
                ipu_said_err++;
                ps2_log("ipu: cmd %08X decode error at bit %llu (byte %u of %u), error %llu", cmd,
                        (unsigned long long)in_bit, (u32)(in_bit >> 3), in_len, (unsigned long long)stat_err);
            }
            if (ipu_ecd && !ipu_said_err) {
                u32 at = (u32)(in_bit >> 3), i, lo, hi;
                char hex[3 * 24 + 1];
                ipu_said_err = 1;
                lo = at > 8u ? at - 8u : 0u;
                hi = lo + 24u < in_len ? lo + 24u : in_len;
                for (i = lo; i < hi; i++)
                    snprintf(hex + (i - lo) * 3, 4, "%02X ", in_buf[i]);
                hex[(hi > lo ? (hi - lo) * 3 - 1 : 0)] = 0;
                ps2_log("ipu: cmd %08X decode error at bit %llu (byte %u of "
                        "%u); bytes %u..%u: %s", cmd,
                        (unsigned long long)in_bit, at, in_len, lo, hi, hex);
                cmd_log_report(); /* ReUnite: the commands that led there */
            }
            ipu_pending = 0; ipu_in_command = 0;
            ipu_set_busy();
            in_compact();
            ps2_dmac_ipu_drain();
            return;
        }
        snap_restore(&cmd_snap);
        ipu_pending = 1;
        before = in_len;
        ps2_dmac_ipu_pull();
        if (in_len == before) {
            if (!ipu_said_eos) {
                u32 chcr, madr, qwc, tadr;
                u32 i, lo, n = 0;
                char hex[3 * 32 + 1];
                ipu_said_eos = 1;
                lo = in_len > 32u ? in_len - 32u : 0u;
                for (i = lo; i < in_len && n < 32u; i++, n++)
                    snprintf(hex + n * 3, 4, "%02X ", in_buf[i]);
                hex[n ? n * 3 - 1 : 0] = 0;
                ps2_dmac_ipu_report(&chcr, &madr, &qwc, &tadr);
                ps2_log("ipu: dry -- cmd %08X, %u bytes in, cursor byte %u, "
                        "%u bits left, toIPU chcr=%08X qwc=%u; last bytes "
                        "%u..%u: %s", cmd, in_len, (u32)(in_bit >> 3),
                        bit_avail(), chcr, qwc, lo, in_len, hex);
            }
            break;
        }
    }
    ipu_in_command = 0;
    ipu_pending = 1;
    stat_starve++;
    if (stat_starve == 1) {
        static const char *nm[10] = { "BCLR", "IDEC", "BDEC", "VDEC", "FDEC",
                                      "SETIQ", "SETVQ", "CSC", "PACK",
                                      "SETTH" };
        u32 code = cmd >> 28;
        u32 chcr, madr, qwc, tadr;
        ps2_dmac_ipu_report(&chcr, &madr, &qwc, &tadr);
        ps2_log("ipu: %s (cmd %08X) suspended -- %u bytes in, %llu bits "
                "consumed, %u bits left",
                code < 10u ? nm[code] : "?", cmd, in_len,
                (unsigned long long)in_bit, bit_avail());
        ps2_log("ipu: toIPU at that moment: chcr=%08X %s madr=%08X qwc=%u "
                "tadr=%08X -- %s", chcr,
                (chcr & 0x100u) ? "running" : "STOPPED", madr, qwc, tadr,
                (chcr & 0x100u) ? "channel had more to give"
                : qwc ? "STOPPED WITH DATA STILL QUEUED"
                      : "genuinely out of data");
        ps2_dmac_ipu_history();
        ps2_dump_trace("ipu-starve");
    }
}

/* A write to IPU_CMD (PCSX2 IPUCMD_WRITE): BCLR and SETTH act at once; the others skip their FB bits, take their
 * settings and run. */
static void ipu_command(u32 cmd) {
    const u32 code = cmd >> 28;
    const u32 fb = cmd & 0x3Fu;
    tables_init();
    cmd_log_push(cmd, 0);
    ipu_pending = 0;
    ipu_cur_cmd = cmd;
    cmd_stage = cmd_index = mba_count = 0;
    ipu_ecd = ipu_scd = 0;
    stat_cmd[code]++;
    /* a command write starts the IPU afresh (PCSX2 IPUCMD_WRITE); its cost counts from here. */
    ipu_busy_until = 0;
    ipu_issue_cycle = ipu_now();
    ipu_issue_bit = in_bit;
    ipu_fixed_cycles = (code == IPU_BDEC) ? 128u : (code == IPU_IDEC) ? 64u : 0u;   /* IPU_INT_PROCESS(64) */
    switch (code) {
    case IPU_BCLR:
        in_len = 0;
        in_bit = cmd & 0x7Fu;
        mblog_base = 0;
        if (mblog_on()) ps2_log("mb: bclr bp=%u", cmd & 0x7Fu);
        return;
    case IPU_SETTH:
        dec.thresh[0] = (u16)(cmd & 0x1FFu);
        dec.thresh[1] = (u16)((cmd >> 16) & 0x1FFu);
        return;
    case IPU_IDEC:
        bit_skip(fb);
        idec_setup(cmd);
        out_begin();
        break;
    case IPU_BDEC:
        bit_skip(fb);
        bdec_setup(cmd);
        out_begin();
        break;
    case IPU_VDEC:
        bit_skip(fb);
        vdec_count = vdec_count + 1u;
        break;
    case IPU_FDEC:
        fdec_pre = (fb && mblog_left != 0) ? bit_peek(32) : 0u;   /* the bits being skipped, for the log */
        bit_skip(fb);
        break;
    case IPU_SETIQ:
        bit_skip(fb);
        break;
    case IPU_SETVQ:
        break;
    case IPU_CSC:
    case IPU_PACK:
        out_begin();
        break;
    default:
        return;
    }
    ipu_issue_out = out_len;
    ipu_execute();
}

void ps2_ipu_init(void) {
    int i;
    tables_init();
    in_len = 0; in_bit = 0;
    out_len = out_pos = 0;
    ipu_ctrl = 0; ipu_data = 0; ipu_cbp = 0;
    ipu_scd = ipu_ecd = 0;
    memset(&dec, 0, sizeof dec);
    dec.dc_dct_pred[0] = dec.dc_dct_pred[1] = dec.dc_dct_pred[2] = 128;
    for (i = 0; i < 64; i++) { dec.iq[i] = 16; dec.niq[i] = 16; }
    memset(stat_cmd, 0, sizeof stat_cmd);
    stat_mb = stat_err = 0;
    stat_starve = stat_resume = 0;
    ipu_pending = 0; ipu_cur_cmd = 0xFFFFFFFFu;
    cmd_stage = cmd_index = mba_count = 0;
    ipu_starved = 0; ipu_cmd_active = 0;
}

/* IPU_CTRL RST (PCSX2 ipuSoftReset): both FIFOs, BP, CBP, the thresholds, TOP and the command. */
static void ipu_soft_reset(void) {
    in_len = 0; in_bit = 0;
    mblog_base = 0;
    out_len = out_pos = 0;
    ipu_cbp = 0;
    dec.thresh[0] = dec.thresh[1] = 0;
    if (!dec.intra_dc_precision) reset_dc_pred();
    ipu_scd = ipu_ecd = 0;
    ipu_pending = 0;
    ipu_cur_cmd = 0xFFFFFFFFu;
    cmd_stage = cmd_index = mba_count = 0;
    ipu_data = 0;
    ipu_busy_until = 0;
}

static u32 ipu_bp_reg(void) {
    /* While a command waits for input, BP stands where it stalled: fewer bits than it needs are left in the FIFO, so
     * libmpeg's _sceMpegWaitIpuIdle (0x3DE450) calls its no-data callback at once instead of polling IPU_CTRL 5000
     * times first, which it did when BP showed the command's start. */
    const u64 bit = ipu_pending ? ipu_stall_bit : in_bit;
    u32 qw = (u32)(bit >> 7);
    u32 have = in_len / 16u;
    u32 held = have > qw ? have - qw : 0u;
    u32 ifc = held > 15u ? 15u : held;
    u32 fp  = held - ifc > 3u ? 3u : held - ifc;
    if (held > IPU_BP_MAX_QW && !ipu_said_bp) {
        ipu_said_bp = 1;
        ps2_log("ipu: IPU_BP cannot state a %u-quadword backlog (IFC+FP reach "
                "%u); a BCLR restart from here would be short by %u qw",
                held, IPU_BP_MAX_QW, held - IPU_BP_MAX_QW);
    }
    return (u32)(bit & 0x7Full) | (ifc << 8) | (fp << 16);
}

static u32 ipu_ctrl_reg(void) {
    u32 ifc = (ipu_bp_reg() >> 8) & 0xFu;
    u32 ofc = (out_len - out_pos) / 16u;
    if (ofc > 15u) ofc = 15u;
    return ifc | (ofc << 4) | ((ipu_cbp & 0x3Fu) << 8)
         | ((u32)ipu_ecd << 14) | ((u32)ipu_scd << 15)
         | (ipu_ctrl & IPU_CTRL_RW)
         | ((ipu_pending || ipu_timed_busy()) ? 0x80000000u : 0u);
}

u32 ps2_ipu_read32(u32 a) {
    switch (a & 0x3Cu) {
    case 0x00: {
        /* PCSX2 ipuRead32: after a command other than FDEC/VDEC, DATA shows the next 32 bits of the stream. */
        const u32 code = ipu_cur_cmd >> 28;
        if (code != IPU_FDEC && code != IPU_VDEC && bit_avail() >= 32u) ipu_data = bit_peek(32);
        return ipu_data;
    }
    case 0x04: return ipu_pending ? 0x80000000u : 0u;
    case 0x10: return ipu_ctrl_reg();
    case 0x14: return 0;
    case 0x20: return ipu_bp_reg();
    case 0x24: return 0;
    case 0x30: return bit_peek(32);
    case 0x34: {
        /* PCSX2 sets the TOP busy bit for IDEC and BDEC (SetTopBusy), not for CSC/PACK. */
        const u32 code = ipu_cur_cmd >> 28;
        const int timed = (code == IPU_BDEC || code == IPU_IDEC) && ipu_timed_busy();
        return (ipu_pending || bit_avail() < 32u || timed) ? 0x80000000u : 0u;
    }
    default: return 0;
    }
}

void ps2_ipu_write32(u32 a, u32 v) {
    switch (a & 0x3Cu) {
    case 0x00: ipu_command(v); return;
    case 0x10:
        ipu_ctrl = (ipu_ctrl & ~IPU_CTRL_RW) | (v & IPU_CTRL_RW);
        if (CTRL_IDP(ipu_ctrl) == 3u)   /* PCSX2: invalid intra DC precision, switching to 9 bits */
            ipu_ctrl = (ipu_ctrl & ~(3u << 16)) | (1u << 16);
        if (v & (1u << 30)) ipu_soft_reset();
        return;
    default: return;
    }
}

static int sc_on = -1;
static u32 sc_carry, sc_want;
static u64 sc_pos, sc_slices, sc_pics, sc_lines;

static void sc_scan(const u8 *b, u32 n) {
    u32 i;
    if (sc_on < 0) sc_on = PS2_ENV("PS2_TRACE_MPEG") ? 1 : 0;
    if (!sc_on) { sc_pos += n; return; }
    for (i = 0; i < n; i++) {
        u32 byte = b[i];
        if (sc_want) {
            const char *nm;
            sc_want = 0;
            if (byte && byte <= 0xAFu) { sc_slices++; goto shift; }
            switch (byte) {
            case 0x00: nm = "picture";         sc_pics++; break;
            case 0xB2: nm = "user_data";                  break;
            case 0xB3: nm = "SEQUENCE_HEADER";            break;
            case 0xB5: nm = "extension";                  break;
            case 0xB7: nm = "SEQUENCE_END";               break;
            case 0xB8: nm = "GOP";                        break;
            default:   nm = "reserved";                   break;
            }
            if (sc_lines < 4000u) {
                sc_lines++;
                ps2_log("mpeg: @%llu  00 00 01 %02X  %s%s",
                        (unsigned long long)(sc_pos + i - 3u), byte, nm,
                        byte == 0xB7u ? "   <<<< the decoder's exit" : "");
            }
        }
    shift:
        sc_carry = ((sc_carry << 8) | byte) & 0xFFFFFFu;
        if (sc_carry == 0x000001u) sc_want = 1;
    }
    sc_pos += n;
}

void ps2_ipu_dma_in(const void *qw, u32 n) {
    in_reserve(n * 16u);
    if (!in_buf) return;
    ipu_in_bytes += (u64)n * 16u;
    memcpy(in_buf + in_len, qw, n * 16u);
    sc_scan((const u8 *)qw, n * 16u);
    if (ipu_in_bytes <= (u64)n * 16u) {
        const u8 *b = (const u8 *)qw;
        u32 i, k = n * 16u < 32u ? n * 16u : 32u;
        char hex[3 * 32 + 1];
        for (i = 0; i < k; i++) snprintf(hex + i * 3, 4, "%02X ", b[i]);
        ps2_log("ipu: first bytes in: %s", hex);
    }
    in_len += n * 16u;
    if (ipu_pending && !ipu_in_command) {
        stat_resume++;
        cmd_log_push(ipu_cur_cmd, 1);
        ipu_execute();
    }
}

void ps2_ipu_dma_out(void *dst, u32 n) {
    u32 want = n * 16u;
    u32 have = out_len > out_pos ? out_len - out_pos : 0u;
    u32 take = want < have ? want : have;
    memcpy(dst, out_buf + out_pos, take);
    if (take < want) memset((u8 *)dst + take, 0, want - take);
    out_pos += take;
}

void ps2_ipu_state_save(ps2_state_put put, void *ud) {
    struct {
        u64 in_bit;
        u32 in_len, out_len, out_pos;
        u32 ctrl, data, cbp, th0, th1, need_qw, pending_cmd;
        int scd, ecd, pending, stage, index, mba_count;
    } s;
    memset(&s, 0, sizeof s);
    s.in_bit = in_bit;
    s.in_len = in_len;
    s.out_len = out_len;
    s.out_pos = out_pos;
    s.ctrl = ipu_ctrl;
    s.data = ipu_data;
    s.cbp = ipu_cbp;
    s.th0 = dec.thresh[0];
    s.th1 = dec.thresh[1];
    s.need_qw = ipu_need_qw;
    s.pending_cmd = ipu_cur_cmd;
    s.scd = ipu_scd;
    s.ecd = ipu_ecd;
    s.pending = ipu_pending;
    s.stage = cmd_stage;
    s.index = cmd_index;
    s.mba_count = mba_count;
    put(ud, "ipu", &s, sizeof s);
    put(ud, "ipu_in", in_buf, in_buf ? in_len : 0u);
    put(ud, "ipu_out", out_buf, out_buf ? out_len : 0u);
    put(ud, "ipu_dec", &dec, sizeof dec);
}

void ps2_ipu_report(void) {
    static const char *nm[10] = { "BCLR", "IDEC", "BDEC", "VDEC", "FDEC",
                                  "SETIQ", "SETVQ", "CSC", "PACK", "SETTH" };
    char line[256];
    int n = 0, i;
    u64 total = 0;
    for (i = 0; i < 10; i++) total += stat_cmd[i];
    if (!total) { ps2_log("ipu: idle, in %llu bytes", (unsigned long long)ipu_in_bytes); return; }
    for (i = 0; i < 10; i++)
        if (stat_cmd[i])
            n += snprintf(line + n, sizeof line - (size_t)n, " %s:%llu",
                          nm[i], (unsigned long long)stat_cmd[i]);
    ps2_log("ipu:%s | in %llu bytes, %llu macroblocks, %llu decode errors,"
            " %llu stalls, %llu resumes%s",
            line, (unsigned long long)ipu_in_bytes,
            (unsigned long long)stat_mb, (unsigned long long)stat_err,
            (unsigned long long)stat_starve, (unsigned long long)stat_resume,
            ipu_pending ? ", SUSPENDED" : "");
    cmd_log_report();
    ps2_dmac_ipu_history();
    if (sc_on > 0) {
        ps2_log("mpeg: stream fed %llu bytes: %llu pictures, %llu slices, "
                "%llu start codes named", (unsigned long long)sc_pos,
                (unsigned long long)sc_pics, (unsigned long long)sc_slices,
                (unsigned long long)sc_lines);
        ps2_dmac_ipu_out_history();
        ps2_gs_trx_history();
    }
}

int ps2_ipu_selftest(const char *path, int max_frames) {
    FILE *fp = fopen(path, "rb");
    u8 *data;
    long size;
    u32 w, h, nframes, mbx, mby, f;
    u32 *frame;
    int bad = 0;
    if (!fp) { ps2_log("ipu-test: cannot open %s", path); return 1; }
    fseek(fp, 0, SEEK_END);
    size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    data = (u8 *)malloc((size_t)size);
    if (!data || fread(data, 1, (size_t)size, fp) != (size_t)size) {
        ps2_log("ipu-test: cannot read %s", path);
        fclose(fp);
        free(data);
        return 1;
    }
    fclose(fp);
    if (memcmp(data, "ipum", 4)) {
        ps2_log("ipu-test: %s is not an .ipu stream", path);
        free(data);
        return 1;
    }
    w = (u32)data[8] | ((u32)data[9] << 8);
    h = (u32)data[10] | ((u32)data[11] << 8);
    nframes = (u32)data[12] | ((u32)data[13] << 8)
            | ((u32)data[14] << 16) | ((u32)data[15] << 24);
    mbx = w / 16u; mby = h / 16u;
    ps2_log("ipu-test: %s  %ux%u, %u frames, %ux%u macroblocks",
            path, w, h, nframes, mbx, mby);

    ps2_ipu_init();
    ps2_ipu_write32(0x10002010u, 1u << 30);
    ps2_ipu_write32(0x10002000u, 0u);
    ps2_ipu_dma_in(data + 16, (u32)((size - 16) / 16));

    frame = (u32 *)malloc((size_t)mbx * mby * 256u * 4u);
    if (!frame) { free(data); return 1; }

    if (max_frames <= 0 || (u32)max_frames > nframes) max_frames = (int)nframes;
    for (f = 0; f < (u32)max_frames; f++) {
        u32 flags, mb;
        char name[64];
        FILE *out;
        ps2_ipu_write32(0x10002000u, 0x40000000u);
        flags = (ps2_ipu_read32(0x10002000u) >> 24) & 0xFFu;
        ps2_ipu_write32(0x10002000u, 0x40000008u);
        ps2_ipu_write32(0x10002010u, (flags & ~0x04u) << 16);
        ps2_ipu_write32(0x10002000u,
                        0x10000000u | (((flags >> 2) & 1u) << 24) | (1u << 16));
        ps2_ipu_dma_out(frame, mbx * mby * 64u);
        ps2_ipu_write32(0x10002000u, 0x40000020u);

        if (f >= 3u && f != (u32)max_frames - 1u) continue;
        snprintf(name, sizeof name, "ipu_test_%03u.ppm", f);
        out = fopen(name, "wb");
        if (!out) continue;
        fprintf(out, "P6\n%u %u\n255\n", w, h);
        for (mb = 0; mb < h; mb++) {
            u32 x;
            for (x = 0; x < w; x++) {
                u32 p = frame[((mb / 16u) * mbx + (x / 16u)) * 256u
                            + (mb % 16u) * 16u + (x % 16u)];
                fputc((int)(p & 0xFFu), out);
                fputc((int)((p >> 8) & 0xFFu), out);
                fputc((int)((p >> 16) & 0xFFu), out);
            }
        }
        fclose(out);
        ps2_log("ipu-test: frame %u -> %s", f, name);
    }
    ps2_ipu_report();
    free(frame);
    free(data);
    return bad;
}
