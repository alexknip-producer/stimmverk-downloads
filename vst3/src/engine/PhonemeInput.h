/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* Private byte format shared by the two lyric readers. The editor validates
 * named phones once, off the audio thread. Ordinary transliteration is ASCII. */
enum { PHONE_GROUP = 0xfe, PHONE_END = 0xff };
enum { SC01_HEX_CONTINUATION = '+' }; /* model byte on later writes of one HEX group */

/* For entry == 0, count normally identifies the model of a named allophone.
 * A literal SC-01 port write keeps all eight bits in first. */
enum { SC01_PORT_WRITE = JV_VTRX_COUNT };
static int sc01_is_port_write(native_span span)
{
    return !span.entry && span.count==SC01_PORT_WRITE;
}

static const uint8_t sc01_articulation[64] = {
    PH_EH,PH_EH,PH_EH,PH_SIL,PH_D,PH_E,PH_E,PH_ZH,
    PH_AH,PH_IH,PH_IH,PH_IH,PH_M,PH_N,PH_B,PH_V,
    PH_CH,PH_SH,PH_Z,PH_AO,PH_NG,PH_AH,PH_U,PH_U,
    PH_L,PH_K,PH_J,PH_H,PH_G,PH_F,PH_D,PH_S,
    PH_E,PH_E,PH_Y,PH_UH,PH_A,PH_P,PH_O,PH_IH,
    PH_U,PH_Y,PH_T,PH_RA,PH_I,PH_W,PH_AE,PH_AE,
    PH_AO,PH_AX,PH_UH,PH_UH,PH_O,PH_O,PH_UJ,PH_U,
    PH_DH,PH_TH,PH_ER,PH_EH,PH_I,PH_AO,PH_SIL,PH_SIL
};

static unsigned explicit_word(const char *text, unsigned length, uint8_t *phones,
                              native_span *spans, uint32_t *syllables)
{
    unsigned n=0, start=1;
    *syllables=0;
    if (length<4 || (uint8_t)text[length-1]!=PHONE_END) return 0;
    int model=text[1]==SC01_HEX_CONTINUATION ? JV_VTRX_SV01 : text[1]-'0';
    for (unsigned i=2; i+1<length;) {
        unsigned c=(uint8_t)text[i++];
        if (c=='/') { start=1; continue; }
        if (c<128 || c>=192 || n>=SW_MAX) return 0;
        unsigned code=c-128, phone=code;
        native_span span={0};
        if (model==JV_VTRX_SV02 || model==JV_VTRX_SV01) {
            phone=model==JV_VTRX_SV02 ? native_phone[code] : sc01_articulation[code];
            span.first=(uint8_t)code;
            span.count=(uint8_t)model; /* With entry zero, a direct chip allophone. */
            if (model==JV_VTRX_SV01 && text[i]>='0' && text[i]<='3') {
                span.first |= (uint8_t)((text[i++]-'0') << 6);
                span.count=SC01_PORT_WRITE;
            } else if (model==JV_VTRX_SV01 && i+1<length &&
                       ((code==sc01_map[PH_T] && (uint8_t)text[i]==128+sc01_map[PH_CH]) ||
                        (code==sc01_map[PH_D] && (uint8_t)text[i]==128+sc01_map[PH_J]))) {
                /* In a spelled-out affricate the next command opens the stop. */
                span.count=SC01_PORT_WRITE;
            }
        }
        int ssi_digits=model==JV_VTRX_SV02 && text[i]>='1' && text[i]<='4';
        if (ssi_digits || ((model==JV_VTRX_SV01 || model==JV_VTRX_VT06 || model==JV_VTRX_VT06HF) && text[i]==':')) {
            if (!ssi_digits) ++i;
            span.entry=ssi_digits ? REPEAT_SSI : model==JV_VTRX_SV01 ? REPEAT_SC01 : REPEAT_VS6;
            span.first=(uint8_t)code;
            span.count=0;
            while (i+1<length && text[i]>='1' && text[i]<='4') {
                if (span.count==16) return 0;
                span.durations|=(uint32_t)('4'-text[i++])<<(span.count++*2);
            }
            if (!span.count) return 0;
        }
        if (phone>=PH_COUNT) return 0;
        if (spans) spans[n]=span;
        phones[n++]=(uint8_t)(phone|(start ? SYB : 0));
        *syllables+=start;
        start=0;
    }
    return n;
}
