/* SPDX-License-Identifier: GPL-3.0-only */

/* Consonant-only input is an articulation token, before dictionary letter names
 * or a reader's automatic vowel. Full words still use their original readers. */
static uint32_t jv_bare_tokens(uint32_t lang,const char *w,uint32_t n,uint8_t *tc,uint8_t *tk) {
    uint32_t letters=0;
    for(uint32_t i=0;i<n;++i){if(strchr("aeiouy",w[i]))return 0;if(w[i]>='a'&&w[i]<='z')++letters;}
    if(!letters)return 0;
    uint32_t code=0;
    if(n==2 && !memcmp(w,"sh",2))code=PH_SH;
    if(n==2 && !memcmp(w,"zh",2))code=PH_ZH;
    if(n==2 && !memcmp(w,"kh",2))code=PH_X;
    if(n==2 && !memcmp(w,"ng",2))code=PH_NG;
    if(n==2 && !memcmp(w,"ts",2))code=PH_TS;
    if(lang==LG_EN && n==2 && !memcmp(w,"th",2))code=PH_TH;
    if(lang==LG_EN && n==2 && !memcmp(w,"dh",2))code=PH_DH;
    if(code){tc[0]=(uint8_t)code;tk[0]=TK_C;return 1;}
    uint32_t m=0;
    if(lang==LG_JA){
        static const uint8_t consonants[26]={0,PH_B,PH_K,PH_D,0,PH_F,PH_G,PH_H,0,PH_J,PH_K,PH_RT,PH_M,PH_NM,0,PH_P,PH_K,PH_RT,PH_S,PH_T,0,PH_V,PH_W,PH_X,0,PH_Z};
        if(n==2 && !memcmp(w,"ch",2)){tc[0]=PH_CH;tk[0]=TK_C;return 1;}
        for(uint32_t i=0;i<n && m<SW_MAX;++i){
            if(w[i]=='z' && i+1<n && w[i+1]=='h'){tc[m++]=PH_ZH;++i;}
            else if(w[i]>='a'&&w[i]<='z' && consonants[w[i]-'a'])tc[m++]=consonants[w[i]-'a'];
        }
    }else if(lang==LG_EN)m=sy_en_rules(w,n,tc,tk);
    else if(lang>=LG_RU)m=sy_ext(lang,w,n,tc,tk);
    else m=sy_es_tok(w,n,tc,tk);
    if(!m && n==1 && w[0]=='h'){tc[0]=PH_H;m=1;}
    for(uint32_t i=0;i<m;++i)tk[i]=TK_C;
    return m;
}

/* A consonant token is a single articulation, never a fabricated vowel. */
static uint32_t jv_consonant_word(const uint8_t *tc,uint32_t m,uint8_t *out,uint32_t *ns) {
    if(!m)return 0;
    for(uint32_t i=0;i<m;++i)if(ph_vowel(tc[i]))return 0;
    for(uint32_t i=0;i<m;++i)out[i]=(uint8_t)(tc[i] | (i ? 0:SYB));
    *ns=1;return m;
}
