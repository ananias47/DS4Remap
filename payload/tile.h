#pragma once
#include <stddef.h>
/* Home screen icon (PS5 Media tab) that opens the portal in the PS5 browser.
 * Metadata only: /user/app/DSRM00001/sce_sys/{param.json,icon0.png}, no code runs. */
#define TILE_ID  "DSRM00001"
#define TILE_URL "http://127.0.0.1:8090/"

enum { TILE_DONE = 0, TILE_FAILED = -1, TILE_NEEDS_GLOBAL = -2, TILE_FOREIGN = -3 };

/* Install or refresh the icon. allow_global: also allow the console-wide installer
 * (only used when the per-title one is missing; it may register other apps staged
 * in /user/app). Returns TILE_*; msg gets a one-line explanation. */
int  tile_install(int allow_global, char *msg, size_t n);
/* 1 = our files are in place and were registered before */
int  tile_installed(void);
/* last result: state TILE_* (or 1 = never tried), msg */
int  tile_last(char *msg, size_t n);
/* background: wait a little, then install if missing (system-wide installer allowed) */
void tile_auto_start(void (*notify)(const char *));
