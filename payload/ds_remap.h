#pragma once
/* ds_remap — per-game button remapping for the native DualSense.
 * Profiles are plain text in /data/ghostpad/dsremap/<TITLE_ID>.ini (or default.ini).
 * A game can have up to DSR_SLOTS layouts: <ID>.ini, <ID>-2.ini ... <ID>-4.ini; an optional
 * first line "#NAME=..." names it. /data/ghostpad/dsremap/active.txt says which one is main.
 * The remap itself runs inside the game's own scePadRead* hook (bridge/wireless_ds4.c). */
#include <stdint.h>
#include <stddef.h>

#define DSR_BITS        32
#define DSR_SWAP_STICKS 1u
#define DSR_INV_LY      2u
#define DSR_INV_RY      4u
#define DSR_TOUCH_OFF   8u              /* the game sees no touchpad fingers / swipes */

#define DSR_SEQ_MAX     4               /* buttons in a one-after-another sequence */
#define DSR_SEQ_MS_DEF  50
typedef struct {
    uint32_t dst[DSR_BITS];             /* per source bit: every button it presses */
    uint32_t flags;
    uint32_t seq_mask;                  /* sources whose buttons go down one after another ("R1=L1>L2") */
    uint32_t seq_ms;                    /* delay between them (SEQ_MS=, 10..1000) */
    uint32_t hold_ms;                   /* minimum time multi-button presses stay down (HOLD_MS=, 0..1000) */
    uint8_t  ord[DSR_BITS][DSR_SEQ_MAX];/* that order, as bit+1 (0 = end) */
} dsr_profile_t;

void dsr_identity(dsr_profile_t *p);
uint32_t dsr_multi_mask(const dsr_profile_t *p);              /* sources that press two or more buttons */
int  dsr_parse(const char *text, dsr_profile_t *p);           /* 0 ok, -1 bad syntax */
int  dsr_load(const char *title, dsr_profile_t *out, char *used, size_t used_n); /* 1 = profile found */
int  dsr_valid_id(const char *id);                              /* title ids and "default": letters, digits, _ - */
int  dsr_read_text(const char *id, char *out, size_t n);      /* bytes, or -1 */
int  dsr_save_text(const char *id, const char *text);         /* validates, then writes; 0 ok */
int  dsr_delete(const char *id);
int  dsr_list_json(char *out, size_t n);                      /* ["default","PPSA01234","PPSA01234-2",...] */
#define DSR_SLOTS 4
void dsr_slot_id(const char *base, int slot, char *out, size_t n); /* slot 1 -> base, else base-N */
int  dsr_active_get(const char *base);                        /* main layout of a game: 1..DSR_SLOTS */
int  dsr_active_set(const char *base, int slot);              /* 0 ok */
int  dsr_active_json(char *out, size_t n);                    /* {"PPSA01234":2,...} (only non-1 entries) */
int  dsr_names_json(char *out, size_t n);                     /* {"PPSA01234-2":"Racing",...} */
int  dsr_name_of(const char *id, char *out, size_t n);        /* 0 if the layout has a name */
/* Make the next layout of the running game main (or of All games if the game has none).
 * Returns the number of layouts (0 none, 1 nothing to switch); *pos = new main's position
 * 1..count; name = its name or "Layout N"; base = the game id or "default". */
int  dsr_layout_count(const char *base);                      /* saved layouts of a game (0..DSR_SLOTS) */
/* Short description of a layout id for messages: its name or "Layout N" */
void dsr_label(const char *id, char *out, size_t n);
int  dsr_cycle(const char *title, char *base, size_t base_n, int *pos, char *name, size_t name_n);
uint32_t dsr_combo_parse(const char *s);                      /* "L1,R1,L3,R3" (or +) -> button mask; 0 = none/invalid */
int  dsr_combo_format(uint32_t mask, char *out, size_t n);    /* mask -> "L1,R1,L3,R3" */
#define DSR_COMBO_DEFAULT 0x00000A04u                          /* R3 + R1 + R2: remap on/off */
#define DSR_COMBO2_DEFAULT 0x00000808u                         /* R1 + OPTIONS: next layout */

/* co-op: a layout per player (PS user account). <base>.players holds "<user hex>=<slot>"
 * lines (slot 0 = normal buttons); no file = everyone uses the main layout. */
int  dsr_players_load(const char *base, uint32_t *ids, int *slots, int max);   /* count, -1 = off */
int  dsr_players_save(const char *base, const uint32_t *ids, const int *slots, int n); /* n < 0: off */
int  dsr_players_save_text(const char *base, const char *text);   /* "1229f9da=2\n..."; "" or OFF = off */
int  dsr_players_json(const char *base, char *out, size_t n);       /* {"1229f9da":2} or null */
int  dsr_load_slot(const char *base, int slot, dsr_profile_t *out, char *used, size_t used_n);
void dsr_layout_base(const char *title, char *out, size_t n);       /* title if it has layouts, else "default" */
int  dsr_players_cycle(const char *base, uint32_t user);             /* next slot for one player (0 = normal) */

