/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "VoiceControlIds.h"

#ifdef __cplusplus
#define JV_ROUTE_CONSTEXPR constexpr
#else
#define JV_ROUTE_CONSTEXPR
#endif

/* The model field stores the renderer ID plus one. Zero inherits the panel. */
enum { JV_SOURCE_PANEL, JV_SOURCE_INT, JV_SOURCE_EXT };
typedef struct { uint8_t model, source; } jv_lyric_route;

/* F5..FB cannot occur in UTF-8, a packed phone (80..BF), or the
 * explicit-word delimiters (FE, FF). */
enum { JV_TAG_MODEL = 0xf5, JV_TAG_INT = JV_TAG_MODEL + JV_VTRX_COUNT, JV_TAG_EXT };
static JV_ROUTE_CONSTEXPR const struct { const char *name; unsigned code; } jv_route_tags[] = {
    {"VOICE", JV_TAG_MODEL + JV_VTRX_OFF}, {"VT06", JV_TAG_MODEL + JV_VTRX_VT06},
    {"VT06HF", JV_TAG_MODEL + JV_VTRX_VT06HF},
    {"SV01", JV_TAG_MODEL + JV_VTRX_SV01}, {"SV02", JV_TAG_MODEL + JV_VTRX_SV02},
    {"INT", JV_TAG_INT}, {"EXT", JV_TAG_EXT}
};

static inline JV_ROUTE_CONSTEXPR int jv_route_identifier(unsigned c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static inline JV_ROUTE_CONSTEXPR unsigned jv_named_route_tag(const char *name, size_t length)
{
    for (size_t i=0; i<sizeof jv_route_tags/sizeof jv_route_tags[0]; ++i) {
        size_t j=0;
        while (j<length && jv_route_tags[i].name[j]) {
            unsigned c=(unsigned char)name[j];
            if (c>='a' && c<='z') c-='a'-'A';
            if (c!=(unsigned char)jv_route_tags[i].name[j]) break;
            ++j;
        }
        if (j==length && !jv_route_tags[i].name[j]) return jv_route_tags[i].code;
    }
    return 0;
}

static inline JV_ROUTE_CONSTEXPR int jv_apply_route_tag(jv_lyric_route *route, unsigned tag)
{
    if (tag>=JV_TAG_MODEL && tag<JV_TAG_INT) route->model=(uint8_t)(tag-JV_TAG_MODEL+1);
    else if (tag==JV_TAG_EXT || tag==JV_TAG_INT) route->source=tag==JV_TAG_EXT ? JV_SOURCE_EXT : JV_SOURCE_INT;
    else return 0;
    return 1;
}

static inline JV_ROUTE_CONSTEXPR int jv_route_model(jv_lyric_route route, int panel)
{
    return route.model ? route.model-1 : panel;
}

static inline JV_ROUTE_CONSTEXPR int jv_route_external(jv_lyric_route route, int panel)
{
    return route.source ? route.source==JV_SOURCE_EXT : panel;
}

/* The plugin passes compiled markers. The public engine also accepts ASCII
 * lyrics directly, with the same names and token boundaries. */
static inline JV_ROUTE_CONSTEXPR unsigned jv_read_route_tag(const char *text, unsigned pos, unsigned limit, jv_lyric_route *route)
{
    unsigned tag=(unsigned char)text[pos];
    if (tag=='\n' || tag=='\r') { route->model=route->source=0; return 1; }
    if (jv_apply_route_tag(route,tag)) return 1;
    if (tag!='#' || (pos && text[pos-1]=='#')) return 0;
    unsigned first=pos+1, end=first;
    while (end<limit && jv_route_identifier((unsigned char)text[end])) ++end;
    tag=jv_named_route_tag(text+first,end-first);
    return jv_apply_route_tag(route,tag) ? end-pos : 0;
}

static inline JV_ROUTE_CONSTEXPR jv_lyric_route jv_route_before(const char *text, unsigned end)
{
    jv_lyric_route route={0,0};
    for (unsigned pos=0; pos<end && text[pos];) {
        unsigned n=jv_read_route_tag(text,pos,end,&route);
        pos+=n ? n : 1;
    }
    return route;
}

#undef JV_ROUTE_CONSTEXPR
