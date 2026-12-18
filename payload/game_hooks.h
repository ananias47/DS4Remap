#pragma once
#include <stddef.h>
#include <stdint.h>
/* DualSense remap: hooks the running game's pad reads and applies its profile. */
void game_hooks_start(void);
void game_hooks_set_remap(int on);        /* master switch (saved) */
int  game_hooks_remap_on(void);
void game_hooks_remap_reload(void);       /* a profile file changed */
int  game_hooks_remap_paused(void);       /* switched off with the shortcut (or the portal) */
void game_hooks_set_remap_paused(int p);
uint32_t game_hooks_remap_combo(void);    /* buttons held together to toggle */
int  game_hooks_set_remap_combo(uint32_t mask);   /* -1: fewer than 2 buttons or same as the other shortcut */
uint32_t game_hooks_layout_combo(void);   /* buttons held together to switch to the next layout */
int  game_hooks_combo_on(void);           /* controller shortcuts enabled (else on/off only from the web) */
void game_hooks_set_combo_on(int on);
int  game_hooks_set_layout_combo(uint32_t mask);
/* 0 no game, 1 waiting for the game to load, 2 hooked, 3 failed (why = reason) */
int  game_hooks_state(char *why, size_t n);
int game_hooks_users_json(char *out, size_t n);   /* co-op: logged-in users [{id,name}] */
