/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stdint.h>
#include "VoiceControlIds.h"

typedef struct { uint8_t f1, f2, f3, va, fa, fc, f2q, cld, vd, closure, duration; } sc01_phone;
typedef uint8_t ssi_row[8];

#ifdef __cplusplus
extern "C" {
#endif
/* Immutable, module-lifetime buffers. These accessors never perform I/O. */
const sc01_phone *jv_sc01_rows(void);
const ssi_row *jv_ssi_rows(void);
int jv_voice_available(int model);
/* Non-real-time calls. Import copies a validated local file into user storage. */
void jv_find_voice_data(void);
const char *jv_import_voice_data(int model, const char *path_utf8, int directory);
#ifdef __cplusplus
}
#endif
