#pragma once
/* Language of the portal and the PS5 messages: English (default) or Greek.
 * Saved on the console in /data/ghostpad/ds_lang ("en" or "el"). */
int  ds_lang_el(void);                 /* 1 = Greek */
void ds_lang_set(int el);
const char *ds_lang_code(void);        /* "en" / "el" */
void ds_lang_reload(void);             /* read the file again (another process changed it) */
#define TR(en, el) (ds_lang_el() ? (el) : (en))
#ifndef CTRL_NAME
#define CTRL_NAME "DualSense"   /* the controller's name in messages; PS4 builds define "DualShock 4" */
#endif
#include <stddef.h>
void ds_brand(const char *in, char *out, size_t n);   /* "DS5Remap by ANANIAS47\n" + message */
