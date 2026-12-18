#pragma once
#include <stddef.h>
#include "game_list.h"

#define GT_ID_MAX 32

/* Watches which game is running (title id such as PPSA01234, "" when none). */
void game_title_start(void);
/* title: GT_ID_MAX+1 bytes; name: optional, GC_GAME_NAME_MAX bytes. */
void game_title_get(char *title, char *name, size_t name_n);
