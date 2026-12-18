/* ps4_glue.c — what the shared portal (payload/webui.c) needs, done on PS4 through files.
 * The in-game GoldHEN plugin (ps4/plugin) reads the same files every half second and writes
 * /data/ghostpad/ds_game once a second while a game runs. by ANANIAS47 — GPL-3.0-or-later. */
#include "game_hooks.h"
#include "game_title.h"
#include "bridge_probe.h"
#include "tile.h"
#include "ds_remap.h"
#include "lang.h"
#include "game_list.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifndef DIR_GP
#define DIR_GP      "/data/ghostpad"
#endif
#define SETTINGS    DIR_GP "/ds_settings.ini"
#define PAUSED_FILE DIR_GP "/ds_paused"
#define GAME_FILE   DIR_GP "/ds_game"
#define FRESH_S     4                          /* heartbeat younger than this = game running */

/* ── settings file (same format the PS5 payload writes) ── */
static int s_on = 1, s_combo_on = 1; static uint32_t s_c1 = DSR_COMBO_DEFAULT, s_c2 = DSR_COMBO2_DEFAULT;
static void settings_read(void) {
    s_on = 1; s_combo_on = 1; s_c1 = DSR_COMBO_DEFAULT; s_c2 = DSR_COMBO2_DEFAULT;
    FILE *f = fopen(SETTINGS, "r"); if (!f) return;
    char l[128];
    while (fgets(l, sizeof(l), f)) {
        if (!strncmp(l, "DS_REMAP=", 9)) s_on = atoi(l + 9) != 0;
        if (!strncmp(l, "DS_COMBO=", 9)) { uint32_t m = dsr_combo_parse(l + 9); if (m) s_c1 = m; }
        if (!strncmp(l, "DS_COMBO_LAYOUT=", 16)) { uint32_t m = dsr_combo_parse(l + 16); if (m) s_c2 = m; }
        if (!strncmp(l, "DS_COMBO_ON=", 12)) s_combo_on = atoi(l + 12) != 0;
    }
    fclose(f);
}
static void settings_write(void) {
    mkdir(DIR_GP, 0777);
    char a[96], b[96]; dsr_combo_format(s_c1, a, sizeof(a)); dsr_combo_format(s_c2, b, sizeof(b));
    FILE *f = fopen(SETTINGS ".tmp", "w"); if (!f) return;
    fprintf(f, "DS_REMAP=%d\nDS_COMBO=%s\nDS_COMBO_LAYOUT=%s\nDS_COMBO_ON=%d\n", s_on ? 1 : 0, a, b, s_combo_on ? 1 : 0);
    fclose(f); rename(SETTINGS ".tmp", SETTINGS);
}

void game_hooks_start(void) { settings_read(); }
void game_hooks_set_remap(int on) { settings_read(); s_on = on ? 1 : 0; settings_write(); }
int  game_hooks_remap_on(void) { settings_read(); return s_on; }
void game_hooks_remap_reload(void) { /* the plugin notices file changes by itself */ }
int  game_hooks_remap_paused(void) {
    char b[4] = "0"; FILE *f = fopen(PAUSED_FILE, "r");
    if (f) { if (!fgets(b, sizeof(b), f)) b[0] = '0'; fclose(f); }
    return b[0] == '1';
}
void game_hooks_set_remap_paused(int p) {
    mkdir(DIR_GP, 0777);
    FILE *f = fopen(PAUSED_FILE, "w"); if (f) { fputs(p ? "1\n" : "0\n", f); fclose(f); }
}
uint32_t game_hooks_remap_combo(void) { settings_read(); return s_c1; }
uint32_t game_hooks_layout_combo(void) { settings_read(); return s_c2; }
int game_hooks_set_remap_combo(uint32_t m) {
    settings_read(); if (__builtin_popcount(m) < 2 || m == s_c2) return -1; s_c1 = m; settings_write(); return 0;
}
int game_hooks_set_layout_combo(uint32_t m) {
    settings_read(); if (__builtin_popcount(m) < 2 || m == s_c1) return -1; s_c2 = m; settings_write(); return 0;
}
int  game_hooks_combo_on(void) { settings_read(); return s_combo_on; }
void game_hooks_set_combo_on(int on) { settings_read(); s_combo_on = on ? 1 : 0; settings_write(); }

/* ── running game, from the plugin's heartbeat ── */
static int game_read(char *title, size_t n) {
    title[0] = 0;
    FILE *f = fopen(GAME_FILE, "r"); if (!f) return 0;
    char t[40] = "", ts[32] = "";
    if (!fgets(t, sizeof(t), f) || !fgets(ts, sizeof(ts), f)) { fclose(f); return 0; }
    fclose(f);
    t[strcspn(t, "\r\n")] = 0;
    long when = atol(ts);
    if (!t[0] || labs((long)time(NULL) - when) > FRESH_S) return 0;
    snprintf(title, n, "%s", t);
    return 1;
}
void game_title_start(void) {}
void game_title_get(char *title, char *name, size_t name_n) {
    char t[GT_ID_MAX + 1];
    if (!game_read(t, sizeof(t))) { title[0] = 0; if (name && name_n) name[0] = 0; return; }
    strcpy(title, t);
    if (name && name_n && gc_game_name(t, name, name_n) != 0) snprintf(name, name_n, "%s", t);
}
/* the plugin is inside the game as soon as it runs: 2 = attached */
int game_hooks_state(char *why, size_t n) {
    char t[GT_ID_MAX + 1]; snprintf(why, n, "%s", "");
    return game_read(t, sizeof(t)) ? 2 : 0;
}

/* ── PS5-only parts of the portal: not used on PS4 ── */
void bridge_probe_start(int32_t uid) { (void)uid; }
void bridge_probe_request(void) {}
int  bridge_probe_json(char *out, size_t n) { return snprintf(out, n, "{\"state\":0}"); }
int  tile_install(int g, char *msg, size_t n) { (void)g; snprintf(msg, n, "Not available on PS4."); return TILE_FAILED; }
int  tile_installed(void) { return 0; }
int  tile_last(char *msg, size_t n) { snprintf(msg, n, "Not available on PS4."); return TILE_FAILED; }
void tile_auto_start(void (*notify)(const char *)) { (void)notify; }

/* ── plugin install state for the portal ── */
static int plug_ok(const char *prx, const char *ini_p) {
    struct stat st;
    if (stat(prx, &st) != 0) return 1;
    static char ini[65536]; size_t len = 0;
    FILE *f = fopen(ini_p, "r");
    if (f) { len = fread(ini, 1, sizeof(ini) - 1, f); fclose(f); }
    ini[len] = 0;
    return strstr(ini, prx) ? 2 : 0;
}
int ds_plugin_state(void) {           /* best of nexHEN and GoldHEN */
    int a = plug_ok("/data/nexHEN/plugins/ds4remap.prx", "/data/nexHEN/plugins.ini");
    int b = plug_ok("/data/GoldHEN/plugins/ds4remap.prx", "/data/GoldHEN/plugins.ini");
    return a > b ? a : b;
}

/* co-op per player is PS5 only for now */
/* ── co-op: logged-in PS users on this PS4 (for /api/users) ── */
typedef struct { int32_t userId[4]; } DsLoginList;
int32_t sceUserServiceInitialize(void *params);
int32_t sceUserServiceGetLoginUserIdList(DsLoginList *list);
int32_t sceUserServiceGetUserName(int32_t userId, char *name, size_t size);
int game_hooks_users_json(char *out, size_t n) {
    static int inited = 0;
    if (!inited) { sceUserServiceInitialize(0); inited = 1; }   /* harmless if already up */
    DsLoginList l; memset(&l, 0, sizeof(l));
    for (int i = 0; i < 4; i++) l.userId[i] = -1;
    size_t w = (size_t)snprintf(out, n, "[");
    int first = 1;
    if (sceUserServiceGetLoginUserIdList(&l) == 0)
        for (int i = 0; i < 4 && w < n; i++) {
            int32_t u = l.userId[i];
            if (u == -1 || u == 0) continue;
            char nm[20] = ""; if (sceUserServiceGetUserName(u, nm, sizeof(nm) - 1) != 0) snprintf(nm, sizeof(nm), "%08x", (uint32_t)u);
            char esc[48]; size_t k = 0;
            for (const char *c = nm; *c && k < sizeof(esc) - 2; c++) { if (*c == '"' || *c == '\\') esc[k++] = '\\'; esc[k++] = *c; }
            esc[k] = 0;
            w += (size_t)snprintf(out + w, n - w, "%s{\"id\":\"%08x\",\"name\":\"%s\"}", first ? "" : ",", (uint32_t)u, esc);
            first = 0;
        }
    if (w < n) w += (size_t)snprintf(out + w, n - w, "]");
    return (int)w;
}
