/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "CommonPhonemeNames.h"
static const char *const sc01_names[] = {
    "EH3", "EH2", "EH1", "PA0", "DT", "A2", "A1", "ZH",
    "AH2", "I3", "I2", "I1", "M", "N", "B", "V",
    "CH", "SH", "Z", "AW1", "NG", "AH1", "OO1", "OO",
    "L", "K", "J", "H", "G", "F", "D", "S",
    "A", "AY", "Y1", "UH3", "AH", "P", "O", "I",
    "U", "Y", "T", "R", "E", "W", "AE", "AE1",
    "AW2", "UH2", "UH1", "UH", "O2", "O1", "IU", "U1",
    "THV", "TH", "ER", "EH", "E1", "AW", "PA1", "STOP",
};
static const char *const sc02_names[] = {
    "PA", "E", "E1", "Y", "YI", "AY", "IE", "I",
    "A", "AI", "EH", "EH1", "AE", "AE1", "AH", "AH1",
    "AW", "O", "OU", "OO", "IU", "IU1", "U", "U1",
    "UH", "UH1", "UH2", "UH3", "ER", "R", "R1", "R2",
    "L", "L1", "LF", "W", "B", "D", "KV", "P",
    "T", "K", "HV", "HVC", "HF", "HFC", "HN", "Z",
    "S", "J", "SCH", "V", "F", "THV", "TH", "M",
    "N", "NG", "LONG_A", "LONG_OH", "LONG_U", "LONG_UH", "E2", "LB",
};

static const char *const *phone_names(int model)
{
    if (model==JV_VTRX_SV01) return sc01_names;
    if (model==JV_VTRX_SV02) return sc02_names;
    return common_names;
}

/* Convert one token, retaining its byte range so the caller can splice the
 * result into the original Unicode line without rewriting tags or punctuation. */
int jv_next_phonemes(const char *text, const uint8_t *languages, int language,
                     int model, int flags, unsigned *at,
                     unsigned *first, unsigned *last, char *out, unsigned capacity)
{
    if (!text || !at || !first || !last || !out || capacity<3 ||
        model<0 || model>=JV_VTRX_COUNT || language<LG_ES || language>=LG_N) return -1;
    double settings[JV_CONTROL_COUNT]={0};
    settings[JV_CTRL_VTRX]=jv_vtrx_normalized(model);
    const double *previous=jv_control_values;
    jv_control_values=settings;
    unsigned mel,ns,n=0,lang=(unsigned)language;
    uint8_t phones[SW_MAX];
    char key[LYR_LEN];
    int found=0;
    jv_lyric_route route=jv_route_before(text,*at);
    while (sy_routed_token(text,*at,first,last,&mel,&route)) {
        *at=*last;
        if (mel) continue;
        lang=languages && languages[*first] ? languages[*first]&127 : (unsigned)language;
        unsigned bytes=*last-*first;
        if ((flags&JV_PHONEMES_MANUAL) && bytes>sy_manual_word_bytes(lang)) bytes=sy_manual_word_bytes(lang);
        unsigned len=sy_norm_lang(lang,text+*first,bytes,key,sizeof key);
        model=lex_route_voice(route);
        /* v27 persisted only the visible string and used the RU letter reader. */
        if (lang==LG_RU && (flags&JV_PHONEMES_STATE_V27)) n=sy_rule_word(lang,key,len,phones,&ns);
        else n=sy_resolve_word(lang,key,len,model,phones,&ns);
        found=1; break;
    }
    jv_control_values=previous;
    if (!found) return 0;
    if (!n) { memcpy(out,"[]",3); return 1; }
    sing_t word={0};
    word.jv_word_lang=(uint8_t)lang;
    word.lexeme=lex_lookup(lang,key,(unsigned)strlen(key));
    word.lex_syllable_count=word.wns=(uint8_t)ns;
    uint32_t ich=sy_ich_mask(lang,key,phones,n,word.lexeme,model);
    /* Native stop/vowel names cannot preserve a palatalized consonant or ы.
     * A shared-phoneme group plays through the same chip articulation as text. */
    int shared = lang==LG_RU && !(flags&JV_PHONEMES_STATE_V27) && (model==JV_VTRX_SV01 || model==JV_VTRX_SV02);
    int alphabet = shared ? JV_VTRX_OFF : model;
    const char *const *names=phone_names(alphabet);
    unsigned used=0, first_phone=0, end=0;
    for (unsigned i=0; i<n; ++i) {
        int start=(phones[i]&SYB)!=0;
        if (start && i) ++word.lex_syllable_index;
        if (i==end) {
            first_phone=i;
            end=sy_word_syllable(&word,phones,NULL,i,n,model,0);
            word.ich_mask=(uint16_t)(ich>>i);
        }
        word.i=(uint8_t)(i-first_phone);
        if (word.i>=word.np) continue;
        unsigned phone=word.ph[word.i],code=phone;
        unsigned pieces=1;
        if (alphabet==JV_VTRX_SV01) {
            code=sc01_map[phone];
            if (sc01_english_affricate(lang,phone)) {
                code=sc01_affricate_stop(phone);
                pieces=2;
            }
        }
        if (alphabet==JV_VTRX_SV02) {
            code=sc02_phone_for(&word,phone);
            if (phone==PH_CH || phone==PH_TS || phone==PH_J) pieces=2;
        }
        for (unsigned part=0; part<pieces; ++part) {
            if (part) code=model==JV_VTRX_SV01 ? sc01_map[phone] :
                           phone==PH_CH ? SC02_SCH : phone==PH_TS ? SC02_S : SC02_J;
            const char *name=names[code];
            const char *sep=!i && !part ? (shared ? "[PH " : "[") : start && !part ? " / " : " ";
            unsigned len=(unsigned)strlen(name),gap=(unsigned)strlen(sep);
            if (used+gap+len+2>capacity) return -1;
            memcpy(out+used,sep,gap); used+=gap;
            memcpy(out+used,name,len); used+=len;
        }
    }
    out[used++]=']'; out[used]=0;
    return 1;
}

static int sc01_hex_digit(char c)
{
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
}

/* [HEX 1C 3B ...] is a sequence of port strobes. Give each write its own
 * lyric token so equal bytes retrigger and long traces cross word limits.
 * Separate pitch digits keep 00, FE and FF out of the lyric framing. */
static int sc01_pack_hex(const char *text, unsigned begin, unsigned end, char *out, unsigned capacity)
{
    unsigned used=0;
    while (begin<end) {
        if (text[begin]==' ' || text[begin]=='\t') { ++begin; continue; }
        if (end-begin<2 || capacity-used<5) return 0;
        int high=sc01_hex_digit(text[begin]), low=sc01_hex_digit(text[begin+1]);
        if (high<0 || low<0) return 0;
        begin+=2;
        if (begin<end && text[begin]!=' ' && text[begin]!='\t') return 0;
        unsigned byte=(unsigned)(high*16+low);
        char model=used ? SC01_HEX_CONTINUATION : '0'+JV_VTRX_SV01;
        out[used++]=(char)PHONE_GROUP;
        out[used++]=model;
        out[used++]=(char)(128+(byte&63));
        out[used++]=(char)('0'+(byte>>6));
        out[used++]=(char)PHONE_END;
    }
    return (int)used;
}

/* [onset nucleus coda / next syllable]. A suffix such as :41 repeats the
 * same model-specific phone with successive duration weights of four and one. */
int jv_pack_phonemes_checked(const char *text, unsigned length, int model, char *out, unsigned capacity,
                            jv_phoneme_range *unknown)
{
    if (unknown) *unknown=(jv_phoneme_range){0,0};
    if (!text || !out || model<0 || model>=JV_VTRX_COUNT || length<2 || text[0]!='[' ||
        text[length-1]!=']' || capacity<4) return 0;
    unsigned begin=1;
    while (begin<length-1 && (text[begin]==' ' || text[begin]=='\t')) ++begin;
    if (model==JV_VTRX_SV01 && length-begin>=5 &&
        (text[begin]|32)=='h' && (text[begin+1]|32)=='e' && (text[begin+2]|32)=='x' &&
        (text[begin+3]==' ' || text[begin+3]=='\t'))
        return sc01_pack_hex(text,begin+3,length-1,out,capacity);
    if (length-begin>=4 && (text[begin]|32)=='p' && (text[begin+1]|32)=='h' &&
        (text[begin+2]==' ' || text[begin+2]=='\t')) {
        model=JV_VTRX_OFF; /* existing packed format for shared phonemes */
        begin+=2;
    }
    const char *const *names=phone_names(model);
    unsigned total=model>=JV_VTRX_SV01 ? 64 : PH_COUNT;
    unsigned used=0,phones=0,syllable=0;
    out[used++]=(char)PHONE_GROUP;
    out[used++]=(char)('0'+model);
    for (unsigned i=begin;i+1<length;) {
        char c=text[i];
        if (c==' ' || c=='\t') {++i;continue;}
        if (c=='/') {
            if (!syllable || used+2>capacity) return 0;
            syllable=0; out[used++]='/'; ++i;continue;
        }
        unsigned begin=i;
        while (i+1<length && text[i]!=' ' && text[i]!='\t' && text[i]!=':' && text[i]!='/') ++i;
        unsigned code=0;
        while (code<total) {
            const char *name=names[code];
            unsigned j=0;
            for (; j<i-begin && name[j]; ++j) {
                char ch=text[begin+j];
                if (ch>='a' && ch<='z') ch=(char)(ch-'a'+'A');
                if (ch!=name[j]) break;
            }
            if (!name[j] && j==i-begin) break;
            ++code;
        }
        if (code==total) {
            if (unknown) *unknown=(jv_phoneme_range){begin,i-begin};
            return 0;
        }
        if (++phones>SW_MAX || ++syllable>SY_N-4 || used+2>capacity) return 0;
        out[used++]=(char)(128+code);
        if (text[i]==':') {
            if (model==JV_VTRX_OFF) return 0;
            /* SC-01 HEX writes already use a bare digit for inflection. */
            if (model!=JV_VTRX_SV02) {
                if (used+2>capacity) return 0;
                out[used++]=':';
            }
            unsigned first=++i;
            while (i+1<length && text[i]>='1' && text[i]<='4') {
                if (i-first==16 || used+2>capacity) return 0;
                out[used++]=text[i++];
            }
            if (i==first) return 0;
        }
    }
    if (!syllable && phones) return 0;
    out[used++]=(char)PHONE_END;
    return (int)used;
}

int jv_pack_phonemes(const char *text, unsigned length, int model, char *out, unsigned capacity)
{
    return jv_pack_phonemes_checked(text,length,model,out,capacity,NULL);
}
