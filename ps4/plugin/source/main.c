/* DS5Remap for PS4 — GoldHEN plugin that runs inside every game.
 *
 * Hooks scePadRead / scePadReadState (same method as GoldHEN's gamepad_helper by jocover)
 * and applies the running game's main layout with the same remap code as the PS5 version
 * (remap_core.h is generated from it). Layouts and settings are the same files the PS5
 * version uses, under /data/ghostpad/, so the portal works the same way.
 *
 * by ANANIAS47 — GPL-3.0-or-later. */
#include "plugin_common.h"
#include "Common.h"
#include <Patcher.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include "pad.h"
#include <orbis/_types/net.h>
#include "Syscall.h"
#include "remap_core.h"
#include "ds_remap.h"
#include "lang.h"
#include "game_list.h"
#include "version.h"

attr_public const char *g_pluginName = "ds4remap";
attr_public const char *g_pluginDesc = "Per-game DualShock/DualSense button layouts (" APP_NAME ")";
attr_public const char *g_pluginAuth = "ANANIAS47";
attr_public u32 g_pluginVersion = 0x00004717;

#define DIR_GP      "/data/ghostpad"
#define SETTINGS    DIR_GP "/ds_settings.ini"
#define PAUSED_FILE DIR_GP "/ds_paused"
#define GAME_FILE   DIR_GP "/ds_game"          /* heartbeat for the portal: title, time, layout in use */
#define HOLD_US     700000u                    /* shortcuts: hold for 0.7 s */

HOOK_INIT(scePadRead);
HOOK_INIT(scePadReadState);
static Patcher *g_readExtPatch, *g_readStateExtPatch;

static RmState g_rm;                           /* used by the game's pad reads */
static struct proc_info g_proc;
static char g_title[16], g_game[128], g_used[48];
static volatile int g_on = 1, g_paused = 0, g_found = 0, g_stop = 0, g_combo_on = 1;
static uint32_t g_combo = DSR_COMBO_DEFAULT, g_combo2 = DSR_COMBO2_DEFAULT;
static volatile int g_solo_handle = -1;        /* non-co-op: remap + shortcuts only this (first) controller; -1 = not latched */

uint64_t rm_now(void) { return sceKernelGetProcessTime(); }   /* microseconds */

/* ── co-op: a layout per PS user ── */
#define NUSER 4
/* scePadGetHandle is resolved at run time (like libSceNet below), so the plugin's static import
 * set stays equal to the known-good one. A plugin with extra imports is refused and the game
 * crashes on launch. */
static int (*p_padGetHandle)(int, int, int);
static int coop_ready(void) {
    static int state = 0;                     /* 0 untried, 1 ok, -1 failed */
    if (state) return state > 0;
    state = -1;
    char path[160]; int h = 0;
    snprintf(path, sizeof(path), "/%s/common/lib/libScePad.sprx", sceKernelGetFsSandboxRandomWord());
    if (sys_dynlib_load_prx(path, &h) < 0 || h <= 0) { h = 0; sys_dynlib_load_prx("libScePad.sprx", &h); }
    if (h > 0 && sys_dynlib_dlsym(h, "scePadGetHandle", &p_padGetHandle) == 0 && p_padGetHandle) state = 1;
    return state > 0;
}
static RmState  g_rmu[NUSER];                 /* per-user remap state */
static int32_t  g_uid[NUSER];                 /* user id for each g_rmu slot, -1 = unused */
static int      g_nuser = 0;
static volatile int g_percoop = 0;            /* 1 = per-user layouts active */
static RmState  g_rm_off;                     /* identity (disabled): unknown / unassigned pads */
static int g_hh[8], g_hi[8], g_hn = 0;        /* handle -> user-index cache */
static int32_t g_ask_user = -1;               /* next net_ask carries this user id (per-player cycle) */

static uint32_t hex8(const char *s) {         /* strtoul is not in every game libc */
    uint32_t v = 0;
    for (; *s && *s != ':' && *s != ','; s++) {
        char c = *s; int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = v * 16u + (uint32_t)d;
    }
    return v;
}
static int user_for_handle(int handle) {
    for (int i = 0; i < g_hn; i++) if (g_hh[i] == handle) return g_hi[i];
    int idx = -1;
    if (coop_ready())
        for (int i = 0; i < g_nuser; i++) {
            if (g_uid[i] == -1) continue;
            if (p_padGetHandle(g_uid[i], 0, 0) == handle) { idx = i; break; }
        }
    if (g_hn < 8) { g_hh[g_hn] = handle; g_hi[g_hn] = idx; g_hn++; }
    return idx;
}

/* ── in the game's pad reads ── */
static void frame(int handle, ScePadData *p) {
    RmState *st = &g_rm;
    if (g_percoop) { int i = user_for_handle(handle); st = (i >= 0) ? &g_rmu[i] : &g_rm_off; }
    else {
        /* non-co-op: latch the first controller we see and touch only that one, so remap
         * does not apply to every pad and a second pad can't reset the shortcut timer. */
        if (g_solo_handle == -1) g_solo_handle = handle;
        if (handle != g_solo_handle) return;
    }
    rm_apply(st, (uint8_t *)p);
}

int32_t scePadRead_hook(int32_t handle, ScePadData *data, int32_t num) {
    int r = scePadReadExt(handle, data, num);
    if (r > 0 && data) for (int i = 0; i < r; i++) frame(handle, &data[i]);
    return r;
}
int32_t scePadReadState_hook(int32_t handle, ScePadData *data) {
    int r = scePadReadStateExt(handle, data);
    if (r == 0 && data) frame(handle, data);
    return r;
}

/* ── settings ── */
static void load_settings(void) {
    g_on = 1; g_combo = DSR_COMBO_DEFAULT; g_combo2 = DSR_COMBO2_DEFAULT;
    FILE *f = fopen(SETTINGS, "r");
    if (f) {
        char l[128];
        while (fgets(l, sizeof(l), f)) {
            if (!strncmp(l, "DS_REMAP=", 9)) g_on = atoi(l + 9) != 0;
            if (!strncmp(l, "DS_COMBO=", 9)) { uint32_t m = dsr_combo_parse(l + 9); if (m) g_combo = m; }
            if (!strncmp(l, "DS_COMBO_LAYOUT=", 16)) { uint32_t m = dsr_combo_parse(l + 16); if (m) g_combo2 = m; }
            if (!strncmp(l, "DS_COMBO_ON=", 12)) g_combo_on = atoi(l + 12) != 0;
        }
        fclose(f);
    }
    char b[4] = "0"; f = fopen(PAUSED_FILE, "r");
    if (f) { if (!fgets(b, sizeof(b), f)) b[0] = '0'; fclose(f); }
    g_paused = b[0] == '1';
}

static void set_paused(int p) {
    g_paused = p;
    mkdir(DIR_GP, 0777);
    FILE *f = fopen(PAUSED_FILE, "w"); if (f) { fputs(p ? "1\n" : "0\n", f); fclose(f); }
}

/* load the main layout of this game (or All games) into the remap state */
static void apply_profile(dsr_profile_t pr, int found, const char *used);
static void apply(void) {
    g_percoop = 0;                     /* file mode (no portal) is always a single layout */
    g_solo_handle = -1;                /* re-latch to the controller that is playing now */
    dsr_profile_t pr; char used[48] = ""; dsr_identity(&pr);
    int found = (g_on && !g_paused) ? dsr_load(g_title, &pr, used, sizeof(used)) : 0;
    apply_profile(pr, found, used);
}
/* copy a layout into a remap state (settings first, then enable, so a frame never sees it half-set) */
static void rm_fill(RmState *rm, dsr_profile_t pr, int found) {
    if (!found) dsr_identity(&pr);
    rm->rm_enabled = 0;
    memcpy(rm->rm_dst, pr.dst, sizeof(rm->rm_dst));
    memcpy(rm->rm_ord, pr.ord, sizeof(rm->rm_ord));
    rm->rm_seq_mask = pr.seq_mask; rm->rm_seq_step = pr.seq_ms * 1000u;
    rm->rm_hold = pr.hold_ms * 1000u; rm->rm_tap_mask = dsr_multi_mask(&pr);
    rm->rm_combo[0] = (g_on && g_combo_on) ? g_combo : 0; rm->rm_combo[1] = (g_on && g_combo_on) ? g_combo2 : 0;
    rm->rm_flags = pr.flags;
    rm->rm_enabled = found ? 1u : 0u;
}
static void apply_profile(dsr_profile_t pr, int found, const char *used) {
    rm_fill(&g_rm, pr, found);
    g_solo_handle = -1;                /* re-latch to the controller playing now */
    g_found = found;
    snprintf(g_used, sizeof(g_used), "%s", used);
    final_printf("[ds5remap] %s: %s\n", g_title, found ? used : "buttons normal");
}

/* co-op: build the per-user states from the portal's per-user records (appended after the main
 * layout text, each "userhex:slot:layouttext" separated by \x02, newlines in the text as \x01).
 * recs points at the first record (just past the first \x02). Turns co-op on. */
static void build_percoop(char *recs) {
    g_nuser = 0;
    for (int i = 0; i < NUSER; i++) g_uid[i] = -1;
    char *rec = recs;
    while (rec && *rec && g_nuser < NUSER) {
        char *next = strchr(rec, '\x02'); if (next) *next = 0;
        char *c1 = strchr(rec, ':');
        if (c1) {
            *c1 = 0; char *rest = c1 + 1; char *c2 = strchr(rest, ':');
            int slot = atoi(rest);
            char *text = c2 ? c2 + 1 : (char *)"";
            dsr_profile_t pr; dsr_identity(&pr); int found = 0;
            if (slot > 0 && text[0]) { for (char *q = text; *q; q++) if (*q == '\x01') *q = '\n'; dsr_parse(text, &pr); found = 1; }
            int k = g_nuser++;
            g_uid[k] = (int32_t)hex8(rec);
            rm_fill(&g_rmu[k], pr, found);
        }
        rec = next ? next + 1 : NULL;
    }
    memset(&g_rm_off, 0, sizeof(g_rm_off));      /* disabled: normal buttons for unassigned pads */
    g_hn = 0;                                    /* re-resolve handle -> user */
    g_solo_handle = -1;                          /* re-latch if we fall back to single-layout */
    g_percoop = g_nuser > 0;
}

/* ── talking to the portal (127.0.0.1:8091): inside the game /data is often hidden ── */
#define PLUG_PORT 8091
struct sa_in { uint8_t len, family; uint16_t port; uint32_t addr; char zero[8]; };
static char g_net[16384];
static uint32_t g_net_sig;

/* libSceNet is looked up at run time: a plugin that imports it is refused by nexHEN (0x8002000d) */
static int32_t (*n_socket)(const char *, int32_t, int32_t, int);
static int32_t (*n_close)(OrbisNetId);
static int32_t (*n_connect)(OrbisNetId, const OrbisNetSockaddr *, OrbisNetSocklen_t);
static int32_t (*n_send)(OrbisNetId, const void *, size_t, int);
static int32_t (*n_recv)(OrbisNetId, void *, size_t, int);
static int32_t (*n_setsockopt)(OrbisNetId, int32_t, int32_t, const void *, OrbisNetSocklen_t);
static int net_ready(void) {
    static int state = 0;                              /* 0 untried, 1 ok, -1 failed */
    if (state) return state > 0;
    state = -1;
    char path[160]; int h = 0;
    snprintf(path, sizeof(path), "/%s/common/lib/libSceNet.sprx", sceKernelGetFsSandboxRandomWord());
    if (sys_dynlib_load_prx(path, &h) < 0 || h <= 0) {
        h = 0; if (sys_dynlib_load_prx("libSceNet.sprx", &h) < 0 || h <= 0) { final_printf("[ds5remap] libSceNet not loaded\n"); return 0; }
    }
    if (sys_dynlib_dlsym(h, "sceNetSocket", &n_socket) || sys_dynlib_dlsym(h, "sceNetSocketClose", &n_close) ||
        sys_dynlib_dlsym(h, "sceNetConnect", &n_connect) || sys_dynlib_dlsym(h, "sceNetSend", &n_send) ||
        sys_dynlib_dlsym(h, "sceNetRecv", &n_recv) || sys_dynlib_dlsym(h, "sceNetSetsockopt", &n_setsockopt) ||
        !n_socket || !n_close || !n_connect || !n_send || !n_recv || !n_setsockopt) {
        final_printf("[ds5remap] libSceNet symbols missing\n"); return 0;
    }
    state = 1;
    return 1;
}

/* one request; returns answer length or -1 */
static int net_ask(const char *act) {
    if (!net_ready()) return -1;
    int s = n_socket("ds5remap", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_STREAM, 0);
    if (s < 0) return -1;
    int tmo = 800000;
    n_setsockopt(s, 0xffff, 0x1006, &tmo, sizeof(tmo));   /* SO_RCVTIMEO, µs */
    n_setsockopt(s, 0xffff, 0x1005, &tmo, sizeof(tmo));   /* SO_SNDTIMEO */
    struct sa_in a; memset(&a, 0, sizeof(a));
    a.len = sizeof(a); a.family = ORBIS_NET_AF_INET; a.port = (uint16_t)((PLUG_PORT >> 8) | ((PLUG_PORT & 0xff) << 8)); a.addr = 0x0100007f;
    if (n_connect(s, (OrbisNetSockaddr *)&a, sizeof(a)) < 0) { n_close(s); return -1; }
    char req[80];
    int rl = g_ask_user != -1 ? snprintf(req, sizeof(req), "T=%s A=%s U=%08x\n", g_title, act ? act : "", (uint32_t)g_ask_user)
                              : snprintf(req, sizeof(req), "T=%s A=%s\n", g_title, act ? act : "");
    g_ask_user = -1;
    if (n_send(s, req, (size_t)rl, 0) != rl) { n_close(s); return -1; }
    int n = 0;
    for (;;) {
        int r = n_recv(s, g_net + n, sizeof(g_net) - 1 - (size_t)n, 0);
        if (r <= 0) break;
        n += r; if (n >= (int)sizeof(g_net) - 1) break;
    }
    n_close(s);
    g_net[n] = 0;
    return strstr(g_net, "\n---\n") ? n : -1;
}

static const char *kv(const char *key) {
    static char v[400];
    size_t kl = strlen(key);
    for (const char *p = g_net; p && *p && strncmp(p, "---\n", 4); p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            p += kl + 1; size_t k = strcspn(p, "\n"); if (k >= sizeof(v)) k = sizeof(v) - 1;
            memcpy(v, p, k); v[k] = 0; return v;
        }
    return "";
}

/* apply an answer; shows its message, if any */
static void net_apply(void) {
    char *body = strstr(g_net, "\n---\n");
    if (!g_title[0]) {                                  /* no param.sfo: the portal knows the running game */
        const char *t = kv("TITLE");
        if (strlen(t) == 9) snprintf(g_title, sizeof(g_title), "%s", t);
    }
    const char *m = kv("MSG");
    if (m[0]) { char t[400], b[440]; snprintf(t, sizeof(t), "%s", m); for (char *q = t; *q; q++) if (*q == '\x01') *q = '\n'; ds_brand(t, b, sizeof(b)); NotifyStatic(TEX_ICON_SYSTEM, b); }
    const char *mp = strstr(g_net, "MSG=");            /* everything but MSG decides a re-apply */
    uint32_t h = 2166136261u;
    for (const char *p = g_net; *p; p++) {
        if (p == mp) { while (*p && *p != '\n') p++; if (!*p) break; continue; }
        h = (h ^ (uint8_t)*p) * 16777619u;
    }
    if (h == g_net_sig) return;
    g_net_sig = h;
    g_on = atoi(kv("ON")) != 0; g_paused = atoi(kv("PAUSED")) != 0;
    { const char *co = kv("COMBOON"); g_combo_on = co[0] ? (atoi(co) != 0) : 1; }   /* older portals omit it: shortcuts on */
    uint32_t c1 = (uint32_t)atoi(kv("C1")), c2 = (uint32_t)atoi(kv("C2"));   /* atoi: strtoul is not in every game libc */
    if (c1) g_combo = c1;
    if (c2) g_combo2 = c2;
    int found = atoi(kv("FOUND")) != 0;
    /* the main layout text ends at the first \x02; per-user records (if any) follow it */
    char *recs = body ? strchr(body + 5, '\x02') : NULL;
    if (recs) *recs = 0;
    dsr_profile_t pr; dsr_identity(&pr);
    if (found && body) dsr_parse(body + 5, &pr);
    apply_profile(pr, found, kv("USED"));
    if (recs) build_percoop(recs + 1); else g_percoop = 0;
}

/* sum of size+mtime of every file that can change what applies to this game */
static uint64_t files_sig(void) {
    char p[160], id[48]; struct stat st; uint64_t s = 0;
    const char *fixed[] = { SETTINGS, PAUSED_FILE, DIR_GP "/ds_lang", DIR_GP "/dsremap/active.txt" };
    for (unsigned i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++)
        if (stat(fixed[i], &st) == 0) s = s * 31 + (uint64_t)st.st_mtime * 7 + (uint64_t)st.st_size + i;
    const char *bases[2] = { g_title, "default" };
    for (int b = 0; b < 2; b++)
        for (int n = 1; n <= DSR_SLOTS; n++) {
            dsr_slot_id(bases[b], n, id, sizeof(id));
            snprintf(p, sizeof(p), DIR_GP "/dsremap/%s.ini", id);
            if (stat(p, &st) == 0) s = s * 31 + (uint64_t)st.st_mtime * 7 + (uint64_t)st.st_size + 100 + b * 10 + n;
        }
    return s;
}

static void heartbeat(void) {
    mkdir(DIR_GP, 0777);
    FILE *f = fopen(GAME_FILE ".tmp", "w");
    if (!f) return;
    fprintf(f, "%s\n%ld\n%s\n%d\n", g_title, (long)time(NULL), g_used, g_found);
    fclose(f);
    rename(GAME_FILE ".tmp", GAME_FILE);
}

static void say(const char *m) { char b[440]; ds_brand(m, b, sizeof(b)); NotifyStatic(TEX_ICON_SYSTEM, b); }

/* same texts as the PS5 version */
static void announce(void) {
    char m[300], lab[48];
    { dsr_profile_t pr; if (!dsr_load(g_title, &pr, NULL, 0)) return; }   /* no layout for this game: stay quiet */
    if (!g_on)          snprintf(m, sizeof(m), TR(APP_NAME ": %s\nRemap is turned off - buttons are normal.",
                                                 APP_NAME ": %s\nΗ αντιστοίχιση είναι κλειστή - τα κουμπιά είναι κανονικά."), g_game);
    else if (g_paused)  snprintf(m, sizeof(m), TR(APP_NAME ": %s\nRemap is switched off (shortcut) - buttons are normal.",
                                                 APP_NAME ": %s\nΗ αντιστοίχιση έκλεισε με τη συντόμευση - τα κουμπιά είναι κανονικά."), g_game);
    else if (!g_found)  snprintf(m, sizeof(m), TR(APP_NAME ": %s\nNo layout - buttons are normal.",
                                                 APP_NAME ": %s\nΧωρίς διάταξη - τα κουμπιά είναι κανονικά."), g_game);
    else {
        size_t tl = strlen(g_title);
        int own = !strncmp(g_used, g_title, tl) && (g_used[tl] == 0 || g_used[tl] == '-');
        dsr_label(g_used, lab, sizeof(lab));
        if (own) snprintf(m, sizeof(m), TR(APP_NAME ": %s\nLayout: %s%s", APP_NAME ": %s\nΔιάταξη: %s%s"), g_game, lab,
                          dsr_layout_count(g_title) > 1 ? TR(" (more layouts: hold the next-layout shortcut)",
                                                             " (υπάρχουν κι άλλες: κράτα τη συντόμευση επόμενης διάταξης)") : "");
        else     snprintf(m, sizeof(m), TR(APP_NAME ": %s\nNo own layout - using All games: %s",
                                           APP_NAME ": %s\nΧωρίς δική του διάταξη - από «Όλα τα παιχνίδια»: %s"), g_game, lab);
    }
    say(m);
}

/* background: reload on file changes, time the shortcuts, heartbeat for the portal */
/* on/off shortcut held on any pad */
static int combo0_held(void) {
    if (!g_percoop) return g_rm.rm_combo_down[0];
    for (int i = 0; i < g_nuser; i++) if (g_rmu[i].rm_combo_down[0]) return 1;
    return 0;
}
/* who is holding the next-layout shortcut: -1 none, -2 global (single layout), else a user index */
static int combo1_user(void) {
    if (!g_percoop) return (g_rm.rm_combo_down[1] && !g_rm.rm_combo_down[0]) ? -2 : -1;
    for (int i = 0; i < g_nuser; i++) if (g_rmu[i].rm_combo_down[1] && !g_rmu[i].rm_combo_down[0]) return i;
    return -1;
}
static void *worker(void *arg) {
    (void)arg;
    uint64_t sig = 0, c1_since = 0, c2_since = 0, next_files = 0, next_beat = 0, announce_at = rm_now() + 3000000u;
    int c1_fired = 0, c2_fired = 0, net = 0, net_fail = 0;
    while (!g_stop) {
        uint64_t now = rm_now();
        if (now >= next_files) {
            next_files = now + 500000u;
            if (net_ask("") > 0) {                       /* portal running: it does the file work */
                if (!net) final_printf("[ds5remap] talking to the portal\n");
                net = 1; net_fail = 0; net_apply();
            } else if (!net || ++net_fail >= 3) {          /* no portal: read the files ourselves */
                if (net) { final_printf("[ds5remap] portal gone, using files\n"); sig = ~0ull; }
                net = 0; g_net_sig = 0;
                uint64_t s = files_sig();
                if (s != sig) { sig = s; ds_lang_reload(); load_settings(); apply(); }
            }
        }
        if (announce_at && now >= announce_at) {
            announce_at = 0;
            if (net && net_ask("hello") > 0) net_apply(); else announce();
        }
        if (!net && now >= next_beat) { next_beat = now + 1000000u; heartbeat(); }

        if (g_on && combo0_held()) {                           /* on/off */
            if (!c1_since) c1_since = now;
            else if (!c1_fired && now - c1_since >= HOLD_US) {
                c1_fired = 1;
                if (net && net_ask("toggle") > 0) net_apply();
                else { set_paused(!g_paused); apply(); sig = files_sig();
                say(g_paused ? TR(CTRL_NAME " remap: OFF\nHold the same buttons again to turn it back on.",
                                  "Αντιστοίχιση " CTRL_NAME ": ΚΛΕΙΣΤΗ\nΚράτα ξανά τα ίδια κουμπιά για να ανοίξει.")
                    : g_found ? TR(CTRL_NAME " remap: ON", "Αντιστοίχιση " CTRL_NAME ": ΑΝΟΙΧΤΗ")
                    : TR(CTRL_NAME " remap: ON, but this game has no layout yet.\nCreate one in the portal.",
                         "Αντιστοίχιση " CTRL_NAME ": ΑΝΟΙΧΤΗ, αλλά το παιχνίδι δεν έχει ακόμα διάταξη.\nΦτιάξε μία στο portal.")); }
            }
        } else { c1_since = 0; c1_fired = 0; }

        int wu = g_on ? combo1_user() : -1;
        if (wu != -1) {                                        /* next layout (whole game, or one player) */
            if (!c2_since) c2_since = now;
            else if (!c2_fired && now - c2_since >= HOLD_US) {
                c2_fired = 1;
                if (net) { if (wu >= 0) g_ask_user = g_uid[wu]; if (net_ask("cycle") > 0) { net_apply(); goto cycled; } }
                char base[48] = "", nm[48] = "", m[300]; int pos = 0;
                int count = dsr_cycle(g_title, base, sizeof(base), &pos, nm, sizeof(nm));
                if (count >= 2) {
                    apply(); sig = files_sig();
                    snprintf(m, sizeof(m), TR("Layout: %s (%d/%d)\n%s%s", "Διάταξη: %s (%d/%d)\n%s%s"), nm, pos, count,
                             strcmp(base, "default") ? g_game : TR("All games", "Όλα τα παιχνίδια"),
                             g_paused ? TR("\nRemap is off: hold the on/off shortcut to use it.",
                                           "\nΗ αντιστοίχιση είναι κλειστή: κράτα τη συντόμευση on/off.") : "");
                } else if (count == 1)
                    snprintf(m, sizeof(m), TR(APP_NAME ": only one layout (%s).\nAdd more in the portal: + New layout.",
                                              APP_NAME ": μόνο μία διάταξη (%s).\nΠρόσθεσε κι άλλες στο portal: + Νέα διάταξη."), nm);
                else
                    snprintf(m, sizeof(m), "%s", TR(APP_NAME ": no layouts for this game yet.\nCreate one in the portal.",
                                                    APP_NAME ": δεν υπάρχουν ακόμα διατάξεις για αυτό το παιχνίδι.\nΦτιάξε μία στο portal."));
                say(m);
            cycled:;
            }
        } else { c2_since = 0; c2_fired = 0; }

        sceKernelUsleep(10000);
    }
    return NULL;
}

/* TITLE_ID from /app0/sce_sys/param.sfo (visible inside the game) */
static int sfo_title(char *out, size_t n) {
    static uint8_t b[16384];
    FILE *f = fopen("/app0/sce_sys/param.sfo", "rb");
    if (!f) return -1;
    size_t len = fread(b, 1, sizeof(b), f); fclose(f);
    if (len < 20 || memcmp(b, "\0PSF", 4)) return -1;
    uint32_t kt = b[8] | b[9] << 8 | b[10] << 16 | (uint32_t)b[11] << 24;
    uint32_t dt = b[12] | b[13] << 8 | b[14] << 16 | (uint32_t)b[15] << 24;
    uint32_t ne = b[16] | b[17] << 8 | b[18] << 16 | (uint32_t)b[19] << 24;
    for (uint32_t i = 0; i < ne && 20 + i * 16 + 16 <= len; i++) {
        const uint8_t *e = b + 20 + i * 16;
        uint32_t ko = e[0] | e[1] << 8, dl = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
        uint32_t dof = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
        if (kt + ko + 9 > len || strncmp((const char *)b + kt + ko, "TITLE_ID", 9)) continue;
        if (dt + dof + dl > len || dl < 9) return -1;
        snprintf(out, n, "%.9s", (const char *)b + dt + dof);
        return 0;
    }
    return -1;
}

static volatile int g_started = 0;

/* Everything that touches the game waits until the game is up and running. GoldHEN loads
 * plugins at the very start of a game; hooking the pad (and loading libraries, opening files,
 * sending messages) that early froze the whole PS4 on 12.52. nexHEN loads plugins later, so
 * there this costs nothing. */
#ifndef LATE_START_US
#define LATE_START_US 30000000ull   /* GoldHEN build: 30 s after the game process started */
#endif                              /* nexHEN build: 0 (nexHEN loads plugins later by itself) */
static void plugin_init(void);
static void *late_start(void *arg) {
    (void)arg;
    while ((uint64_t)sceKernelGetProcessTime() < LATE_START_US && !g_stop) sceKernelUsleep(250000);
    if (!g_stop) plugin_init();
    return NULL;
}

s32 attr_public plugin_load(s32 argc, const char *argv[]) {
    (void)argc; (void)argv;
    if (!__sync_bool_compare_and_swap(&g_started, 0, 1)) return 0;
    OrbisPthread th;
    scePthreadCreate(&th, NULL, late_start, NULL, "ds5remap_late");
    return 0;
}

static int g_inited = 0;
static void plugin_init(void) {
    final_printf("[GoldHEN] <%s\\Ver.0x%08x> %s\n", g_pluginName, g_pluginVersion, __func__);
    /* title id from the game's own param.sfo (works on GoldHEN and nexHEN); GoldHEN's call only as
     * a fallback, because on nexHEN the GoldHEN syscall does not exist */
    if (sfo_title(g_title, sizeof(g_title)) != 0 && sys_sdk_proc_info(&g_proc) == 0)
        snprintf(g_title, sizeof(g_title), "%s", g_proc.titleid);
    if (gc_game_name(g_title, g_game, sizeof(g_game)) != 0) snprintf(g_game, sizeof(g_game), "%s", g_title);
    memset(&g_rm, 0, sizeof(g_rm));
    load_settings(); apply();

    char module[256];
    snprintf(module, sizeof(module), "/%s/common/lib/%s", sceKernelGetFsSandboxRandomWord(), "libScePad.sprx");
    int h = 0; sys_dynlib_load_prx(module, &h);

    /* same patch as gamepad_helper: the Ext variants become plain reads we can call */
    g_readExtPatch = (Patcher *)malloc(sizeof(Patcher));
    g_readStateExtPatch = (Patcher *)malloc(sizeof(Patcher));
    Patcher_Construct(g_readExtPatch); Patcher_Construct(g_readStateExtPatch);
    uint8_t xor_ecx_ecx[5] = {0x31, 0xC9, 0x90, 0x90, 0x90};
    Patcher_Install_Patch(g_readExtPatch, (uint64_t)scePadReadExt, xor_ecx_ecx, sizeof(xor_ecx_ecx));
    uint8_t xor_edx_edx[5] = {0x31, 0xD2, 0x90, 0x90, 0x90};
    Patcher_Install_Patch(g_readStateExtPatch, (uint64_t)scePadReadStateExt, xor_edx_edx, sizeof(xor_edx_edx));
    HOOK32(scePadRead);
    HOOK32(scePadReadState);

    OrbisPthread th;
    scePthreadCreate(&th, NULL, worker, NULL, "ds5remap");
    final_printf("[ds5remap] %s loaded for %s (%s)\n", DS5REMAP_VERSION, g_title, g_game);
    g_inited = 1;
}

s32 attr_public plugin_unload(s32 argc, const char *argv[]) {
    (void)argc; (void)argv;
    g_stop = 1;
    if (!g_inited) return 0;
    UNHOOK(scePadRead);
    UNHOOK(scePadReadState);
    Patcher_Destroy(g_readExtPatch); Patcher_Destroy(g_readStateExtPatch);
    free(g_readExtPatch); free(g_readStateExtPatch);
    return 0;
}

s32 attr_module_hidden module_start(s64 argc, const void *args) { (void)argc; (void)args; return 0; }
s32 attr_module_hidden module_stop(s64 argc, const void *args) { (void)argc; (void)args; return 0; }
