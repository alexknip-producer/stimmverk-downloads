/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

typedef struct {
    uint16_t entry; /* REPEAT_* for a timed sequence; zero for single phonemes */
    uint8_t first, count;
    uint32_t durations; /* Two duration bits per explicit repeat, in playback order. */
} native_span;
enum { NATIVE_FRAME_MS = 32 }; /* Reader frame at the nominal SV02 rate. */
enum { REPEAT_VS6 = UINT16_MAX-2, REPEAT_SC01, REPEAT_SSI };
static int native_model_repeat(native_span span)
{
    return span.entry==REPEAT_SC01 || span.entry==REPEAT_VS6;
}

/* Shared reader articulation for explicitly entered SSI-263 codes. */
static const uint8_t native_phone[64] = {
    PH_SIL, PH_I, PH_I, PH_Y, PH_I, PH_E, PH_I, PH_IH,
    PH_A, PH_E, PH_EH, PH_EH, PH_AE, PH_AE, PH_AH, PH_AH,
    PH_AO, PH_O, PH_O, PH_U, PH_UJ, PH_UJ, PH_U, PH_U,
    PH_UH, PH_UH, PH_UH, PH_AX, PH_ER, PH_RA, PH_RT, PH_RR,
    PH_L, PH_L, PH_L, PH_W, PH_B, PH_D, PH_G, PH_P,
    PH_T, PH_K, PH_H, PH_H, PH_H, PH_H, PH_H, PH_Z,
    PH_S, PH_ZH, PH_SH, PH_V, PH_F, PH_DH, PH_TH, PH_M,
    PH_N, PH_NG, PH_A, PH_O, PH_U, PH_UH, PH_E, PH_L
};

static unsigned native_frames(unsigned command) { return 4-(command>>6); }

/* Explicit runs carry their own 6-bit code and packed durations. */
static unsigned native_byte(native_span span, unsigned index)
{
    return span.first | (((span.durations >> (2 * index)) & 3u) << 6);
}

static unsigned native_weight(native_span span)
{
    unsigned frames=0;
    for (unsigned i=0;i<span.count;++i) frames+=native_frames(native_byte(span,i));
    return frames;
}

typedef struct { unsigned index, start, blocks; } native_interval;

/* Divide the available blocks by the written weights. Even the shortest
 * run must strobe every command. A held nucleus stays on its final write. */
static native_interval native_find_interval(native_span span, unsigned blocks, unsigned age, unsigned index)
{
    unsigned weight=native_weight(span), used=0, start=0;
    if (blocks<span.count) blocks=span.count;
    for (unsigned i=0; ;++i) {
        unsigned byte=native_byte(span,i);
        used+=native_frames(byte);
        unsigned end=(unsigned)(((uint64_t)blocks*used+weight/2)/weight);
        unsigned latest=blocks-(span.count-i-1);
        if (end<=start) end=start+1;
        if (end>latest) end=latest;
        if (age<end || i==index || i+1==span.count)
            return (native_interval){i,start,end-start};
        start=end;
    }
}

static native_interval native_interval_at(native_span span, unsigned blocks, unsigned age)
{
    return native_find_interval(span,blocks,age,UINT32_MAX);
}
