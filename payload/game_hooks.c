/* game_hooks.c — attaches to the running game and keeps its DualSense remap current.
 * Settings persist in /data/ghostpad/ds_settings.ini. */
#include "game_hooks.h"
#include "version.h"
#include "game_title.h"
#include "ds_remap.h"
#include "bridge/wireless_ds4.h"
#include "lang.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>
#include <signal.h>

void ghostpad_status_log(const char *fmt, ...);
void ds_notify(const char *msg);
#define LOG(...) ghostpad_status_log("[DS] " __VA_ARGS__)
#define SETTINGS "/data/ghostpad/ds_settings.ini"
#define HOLD_MS 700

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_remap_on = 1, g_paused = 0, g_combo_on = 1;   /* g_combo_on: controller shortcuts enabled (else on/off only from web) */
static volatile uint32_t g_gen = 1, g_combo = DSR_COMBO_DEFAULT, g_combo2 = DSR_COMBO2_DEFAULT;
static struct { int state; char why[96]; pid_t pid; intptr_t args; } g = { 0, "", -1, 0 };

/* TSC ticks per millisecond, measured once: the in-game stub times sequences with rdtsc */
static uint64_t g_tsc_per_ms;
static void tsc_calibrate(void) {
    struct timespec a, b; uint64_t t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &a); t0 = __builtin_ia32_rdtsc();
    usleep(120000);
    clock_gettime(CLOCK_MONOTONIC, &b); t1 = __builtin_ia32_rdtsc();
    int64_t ns = (int64_t)(b.tv_sec - a.tv_sec) * 1000000000LL + (b.tv_nsec - a.tv_nsec);
    g_tsc_per_ms = ns > 0 ? (uint64_t)((t1 - t0) * 1000000ULL / (uint64_t)ns) : 0;
    LOG("tsc: %llu ticks per ms\n", (unsigned long long)g_tsc_per_ms);
}
static uint32_t seq_step(uint32_t ms) {
    uint64_t s = g_tsc_per_ms * ms;
    return s > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)s;
}

static int64_t now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void load_settings(void) {
    FILE *f = fopen(SETTINGS, "r"); if (!f) return;
    char l[128];
    while (fgets(l, sizeof(l), f)) {
        if (!strncmp(l, "DS_REMAP=", 9)) g_remap_on = atoi(l + 9) != 0;
        if (!strncmp(l, "DS_COMBO=", 9)) { uint32_t m = dsr_combo_parse(l + 9); if (m) g_combo = m; }
        if (!strncmp(l, "DS_COMBO_LAYOUT=", 16)) { uint32_t m = dsr_combo_parse(l + 16); if (m) g_combo2 = m; }
        if (!strncmp(l, "DS_COMBO_ON=", 12)) g_combo_on = atoi(l + 12) != 0;
    }
    fclose(f);
}
static void save_settings(void) {
    FILE *f = fopen(SETTINGS, "w"); if (!f) return;
    char cs[96], cs2[96]; dsr_combo_format(g_combo, cs, sizeof(cs)); dsr_combo_format(g_combo2, cs2, sizeof(cs2));
    fprintf(f, "DS_REMAP=%d\nDS_COMBO=%s\nDS_COMBO_LAYOUT=%s\nDS_COMBO_ON=%d\n", g_remap_on ? 1 : 0, cs, cs2, g_combo_on ? 1 : 0);
    fclose(f);
}
static void set_state(int st, const char *why) {
    pthread_mutex_lock(&g_lock);
    g.state = st; snprintf(g.why, sizeof(g.why), "%s", why ? why : "");
    pthread_mutex_unlock(&g_lock);
}

/* ── co-op: logged-in PS users (up to 4) ── */
typedef struct { int32_t userId[4]; } LoginList;
int32_t sceUserServiceGetLoginUserIdList(LoginList *list);
int32_t sceUserServiceGetUserName(int32_t userId, char *name, size_t size);
static int32_t g_users[4] = { -1, -1, -1, -1 };
static char g_unames[4][20];
static int64_t g_users_at;
static void users_refresh(void) {
    LoginList l; int32_t u[4] = { -1, -1, -1, -1 }; char nm[4][20];
    memset(nm, 0, sizeof(nm));
    if (sceUserServiceGetLoginUserIdList(&l) == 0)
        for (int i = 0; i < 4; i++) {
            u[i] = (l.userId[i] == -1 || l.userId[i] == 0) ? -1 : l.userId[i];
            if (u[i] != -1 && sceUserServiceGetUserName(u[i], nm[i], sizeof(nm[i]) - 1) != 0) snprintf(nm[i], sizeof(nm[i]), "%08x", (uint32_t)u[i]);
        }
    pthread_mutex_lock(&g_lock);
    int changed = memcmp(u, g_users, sizeof(u)) != 0;
    memcpy(g_users, u, sizeof(u)); memcpy(g_unames, nm, sizeof(nm));
    pthread_mutex_unlock(&g_lock);
    if (changed) { g_gen++; LOG("players: %d %d %d %d\n", u[0], u[1], u[2], u[3]); }
}
/* for the portal: logged-in users as JSON [{"id":"1229f9da","name":"BLUE"},...] */
int game_hooks_users_json(char *out, size_t n) {
    if (now_ms() - g_users_at > 1500) { users_refresh(); g_users_at = now_ms(); }
    pthread_mutex_lock(&g_lock);
    size_t w = (size_t)snprintf(out, n, "[");
    int first = 1;
    for (int i = 0; i < 4 && w < n; i++) {
        if (g_users[i] == -1) continue;
        char esc[48]; size_t k = 0;
        for (const char *c = g_unames[i]; *c && k < sizeof(esc) - 2; c++) { if (*c == '"' || *c == '\\') esc[k++] = '\\'; esc[k++] = *c; }
        esc[k] = 0;
        w += (size_t)snprintf(out + w, n - w, "%s{\"id\":\"%08x\",\"name\":\"%s\"}", first ? "" : ",", (uint32_t)g_users[i], esc);
        first = 0;
    }
    if (w < n) w += (size_t)snprintf(out + w, n - w, "]");
    pthread_mutex_unlock(&g_lock);
    return (int)w;
}
static const char *uname_of(int i) { return g_unames[i][0] ? g_unames[i] : "?"; }

/* co-op: the player choices that apply to this game; -1 = per player is off */
static int players_apply(const char *cur, int want, int paused, char *summary, size_t sn) {
    char lb[48]; dsr_layout_base(cur, lb, sizeof(lb));
    uint32_t ids[16]; int slots[16];
    int np = (want && !paused) ? dsr_players_load(lb, ids, slots, 16) : -1;
    if (np < 0) { pb_hooks_set_players(g.pid, g.args, 0, NULL, NULL, 0); return -1; }
    static PbPlayerLayout lay[4]; int32_t users[4]; int any = 0;
    memset(lay, 0, sizeof(lay));
    size_t w = 0; if (sn) summary[0] = 0;
    for (int i = 0; i < 4; i++) {
        users[i] = g_users[i];
        if (users[i] == -1) continue;
        int slot = 0;
        for (int k = 0; k < np; k++) if (ids[k] == (uint32_t)users[i]) slot = slots[k];
        dsr_profile_t pp; char used[48] = "", lab[48] = "";
        if (slot > 0 && dsr_load_slot(lb, slot, &pp, used, sizeof(used))) {
            lay[i].en = 1; lay[i].flags = pp.flags; memcpy(lay[i].dst, pp.dst, sizeof(lay[i].dst));
            lay[i].seq_mask = pp.seq_mask; lay[i].seq_step = seq_step(pp.seq_ms);
            memcpy(lay[i].ord, pp.ord, sizeof(lay[i].ord));
            lay[i].hold = seq_step(pp.hold_ms); lay[i].tap_mask = dsr_multi_mask(&pp);
            dsr_label(used, lab, sizeof(lab)); any = 1;
        } else snprintf(lab, sizeof(lab), "%s", TR("normal buttons", "κανονικά κουμπιά"));
        if (w < sn) w += (size_t)snprintf(summary + w, sn - w, "%s%s: %s", w ? "\n" : "", uname_of(i), lab);
    }
    /* the shared layout stays off; the shortcuts keep working */
    pb_hooks_set_remap(g.pid, g.args, 0, 0, NULL, (want && g_combo_on) ? g_combo : 0, (want && g_combo_on) ? g_combo2 : 0, 0, 0, NULL, 0, 0);
    int wr = pb_hooks_set_players(g.pid, g.args, 1, users, lay, g_tsc_per_ms * 1000u);
    LOG("per player for %s (%s): write %d\n", cur, lb, wr);
    return any;
}

/* PS5 message once per game launch: which layout is in use, or that the buttons are normal */
static void announce(const char *cur, int want, int paused, int found, const char *used) {
    { dsr_profile_t pr; if (!dsr_load(cur, &pr, NULL, 0)) return; }  /* no layout for this game: no message */
    char tn[GC_GAME_NAME_MAX] = "", t[GT_ID_MAX + 1], m[260], lab[48];
    game_title_get(t, tn, sizeof(tn));
    const char *game = tn[0] ? tn : cur;
    if (!want)        snprintf(m, sizeof(m), TR(APP_NAME ": %s\nRemap is turned off - buttons are normal.",
                                                APP_NAME ": %s\nΗ αντιστοίχιση είναι κλειστή - τα κουμπιά είναι κανονικά."), game);
    else if (paused)  snprintf(m, sizeof(m), TR(APP_NAME ": %s\nRemap is switched off (shortcut) - buttons are normal.",
                                                APP_NAME ": %s\nΗ αντιστοίχιση έκλεισε με τη συντόμευση - τα κουμπιά είναι κανονικά."), game);
    else if (!found)  snprintf(m, sizeof(m), TR(APP_NAME ": %s\nNo layout - buttons are normal.",
                                                APP_NAME ": %s\nΧωρίς διάταξη - τα κουμπιά είναι κανονικά."), game);
    else {
        char base[48]; snprintf(base, sizeof(base), "%s", used);
        int own = !strncmp(used, cur, strlen(cur)) && (used[strlen(cur)] == 0 || used[strlen(cur)] == '-');
        snprintf(base, sizeof(base), "%s", own ? cur : "default");
        int count = dsr_layout_count(base);
        dsr_label(used, lab, sizeof(lab));
        if (own) snprintf(m, sizeof(m), TR(APP_NAME ": %s\nLayout: %s%s", APP_NAME ": %s\nΔιάταξη: %s%s"), game, lab,
                          count > 1 ? TR(" (more layouts: hold the next-layout shortcut)",
                                         " (υπάρχουν κι άλλες: κράτα τη συντόμευση επόμενης διάταξης)") : "");
        else     snprintf(m, sizeof(m), TR(APP_NAME ": %s\nNo own layout - using All games: %s",
                                           APP_NAME ": %s\nΧωρίς δική του διάταξη - από «Όλα τα παιχνίδια»: %s"), game, lab);
    }
    ds_notify(m);
}

static void *hooks_thread(void *arg) {
    (void)arg;
    char cur[GT_ID_MAX + 1] = "";
    int64_t title_since = 0, next_try = 0, combo_since = 0, combo2_since = 0;
    int tries = 0, combo_fired = 0, combo2_fired = 0, last_paused = -1, last_on = -1;
    uint32_t applied_gen = 0; pid_t applied_pid = -1, announced_pid = -1; int fail_told = 0;

    for (;;) {
        char t[GT_ID_MAX + 1];
        game_title_get(t, NULL, 0);
        int64_t now = now_ms();

        if (strcmp(t, cur)) {                               /* a different game (or none) */
            snprintf(cur, sizeof(cur), "%s", t);
            title_since = now; tries = 0; next_try = 0; combo_since = 0; combo_fired = 0; combo2_since = 0; combo2_fired = 0;
            g.pid = -1; g.args = 0; applied_pid = -1; announced_pid = -1; fail_told = 0;
            set_state(0, "");
        }
        if (!cur[0]) { set_state(0, "no game running"); usleep(250000); continue; }

        if (g.state != 2) {
            if (g.state == 3 && tries >= 12) {
                if (!fail_told) {                            /* stopped retrying: tell the player once */
                    fail_told = 1;
                    dsr_profile_t fp;
                    if (dsr_load(cur, &fp, NULL, 0)) {       /* only if this game has a custom layout (match PS4): otherwise stay silent (e.g. ProsperoSunshine) */
                        char tn[GC_GAME_NAME_MAX] = "", tt[GT_ID_MAX + 1], m[260], why[96];
                        game_title_get(tt, tn, sizeof(tn)); game_hooks_state(why, sizeof(why));
                        snprintf(m, sizeof(m), TR(APP_NAME " could not attach to %s\nButtons are normal. (%s)",
                                                  "Το " APP_NAME " δεν μπόρεσε να συνδεθεί στο %s\nΤα κουμπιά είναι κανονικά. (%s)"), tn[0] ? tn : cur, why);
                        ds_notify(m);
                    }
                }
                usleep(250000); continue;
            }
            if (tries >= 40) { set_state(3, "gave up: the game never finished loading its pad library"); tries = 12; continue; }
            if (now - title_since < 1500 || now < next_try) {
                if (g.state != 1) set_state(1, "waiting for the game to finish loading");
                usleep(100000); continue;
            }
            pid_t pid; intptr_t args; char why[96];
            int r = pb_hooks_install(1, 0, 0, &pid, &args, why, sizeof(why));
            tries++;
            LOG("hook install on %s -> %d (%s)\n", cur, r, why);
            if (r == 1) {
                pthread_mutex_lock(&g_lock);
                g.pid = pid; g.args = args; g.state = 2;
                snprintf(g.why, sizeof(g.why), "%s", why);
                pthread_mutex_unlock(&g_lock);
            } else {
                set_state(r == -4 ? 1 : 3, why);
                next_try = now + (r == -4 ? 1000 : 5000);
            }
            continue;
        }

        if (kill(g.pid, 0) != 0) {                          /* game process gone */
            g.pid = -1; title_since = now; tries = 0; applied_pid = -1;
            set_state(1, "game restarted, hooking again");
            continue;
        }

        int want = g_remap_on, paused = g_paused;
        if (now - g_users_at > 2000) { g_users_at = now; users_refresh(); }
        if (applied_pid != g.pid || applied_gen != g_gen || last_on != want || last_paused != paused) {
            char summary[200];
            int per = players_apply(cur, want, paused, summary, sizeof(summary));
            if (per >= 0) {
                applied_pid = g.pid; applied_gen = g_gen; last_on = want; last_paused = paused;
                if (announced_pid != g.pid) {
                    announced_pid = g.pid;
                    char tn[GC_GAME_NAME_MAX] = "", tt[GT_ID_MAX + 1], m[300];
                    game_title_get(tt, tn, sizeof(tn));
                    snprintf(m, sizeof(m), TR(APP_NAME ": %s\nLayout per player:\n%s", APP_NAME ": %s\nΔιάταξη ανά παίκτη:\n%s"),
                             tn[0] ? tn : cur, summary[0] ? summary : TR("no players", "κανένας παίκτης"));
                    ds_notify(m);
                }
                goto shortcuts;
            }
            dsr_profile_t pr; char used[40] = "";
            int found = (want && !paused) ? dsr_load(cur, &pr, used, sizeof(used)) : 0;
            if (!found) dsr_identity(&pr);
            int wr = pb_hooks_set_remap(g.pid, g.args, found, pr.flags, pr.dst, (want && g_combo_on) ? g_combo : 0, (want && g_combo_on) ? g_combo2 : 0,
                                        pr.seq_mask, seq_step(pr.seq_ms), &pr.ord[0][0],
                                        seq_step(pr.hold_ms), dsr_multi_mask(&pr));
            LOG("remap %s for %s (%s, write %d)\n", found ? "on" : "off", cur,
                found ? used : !want ? "disabled" : paused ? "paused by shortcut" : "no profile", wr);
            applied_pid = g.pid; applied_gen = g_gen; last_on = want; last_paused = paused;
            if (announced_pid != g.pid) { announced_pid = g.pid; announce(cur, want, paused, found, used); }
        }

    shortcuts:;
        PbStatus st;
        if (want && g_combo_on && pb_hooks_read(g.pid, g.args, &st) == 0) {   /* the stub reports "shortcut held"; we time it */
            if (st.rm_combo_down) {
                if (!combo_since) combo_since = now;
                else if (!combo_fired && now - combo_since >= HOLD_MS) {
                    combo_fired = 1;
                    g_paused = !g_paused; g_gen++;
                    dsr_profile_t tp; int has = dsr_load(cur, &tp, NULL, 0);
                    ds_notify(g_paused ? TR(CTRL_NAME " remap: OFF\nHold the same buttons again to turn it back on.",
                                            "Αντιστοίχιση " CTRL_NAME ": ΚΛΕΙΣΤΗ\nΚράτα ξανά τα ίδια κουμπιά για να ανοίξει.")
                              : has ? TR(CTRL_NAME " remap: ON", "Αντιστοίχιση " CTRL_NAME ": ΑΝΟΙΧΤΗ")
                              : TR(CTRL_NAME " remap: ON, but this game has no layout yet.\nCreate one in the portal.",
                                   "Αντιστοίχιση " CTRL_NAME ": ΑΝΟΙΧΤΗ, αλλά το παιχνίδι δεν έχει ακόμα διάταξη.\nΦτιάξε μία στο portal."));
                    LOG("shortcut: remap now %s\n", g_paused ? "off" : "on");
                }
            } else { combo_since = 0; combo_fired = 0; }

            if (st.rm_combo2_down && !st.rm_combo_down) {         /* next layout (ignored while the on/off one is held) */
                if (!combo2_since) combo2_since = now;
                else if (!combo2_fired && now - combo2_since >= HOLD_MS) {
                    combo2_fired = 1;
                    char lb[48]; uint32_t pi_[16]; int ps_[16];
                    dsr_layout_base(cur, lb, sizeof(lb));
                    if (!g_paused && dsr_players_load(lb, pi_, ps_, 16) >= 0) {   /* per player: only who pressed it */
                        unsigned sl = st.rm_combo_slot; char m[200];
                        if (sl < 4 && g_users[sl] != -1) {
                            int ns = dsr_players_cycle(lb, (uint32_t)g_users[sl]);
                            char id[48], lab[48];
                            if (ns > 0) { dsr_slot_id(lb, ns, id, sizeof(id)); dsr_label(id, lab, sizeof(lab)); }
                            else snprintf(lab, sizeof(lab), "%s", TR("normal buttons", "κανονικά κουμπιά"));
                            snprintf(m, sizeof(m), TR(APP_NAME " - %s:\n%s", APP_NAME " - %s:\n%s"), uname_of((int)sl), lab);
                            g_gen++;
                            LOG("shortcut: player %u (%s) -> slot %d\n", sl, uname_of((int)sl), ns);
                        } else
                            snprintf(m, sizeof(m), "%s", TR(APP_NAME ": could not tell which player pressed it.",
                                                             APP_NAME ": δεν βρέθηκε ποιος παίκτης το πάτησε."));
                        ds_notify(m);
                        goto next_done;
                    }
                    char base[48] = "", nm[48] = "", tn[GC_GAME_NAME_MAX] = "", m[240]; int pos = 0;
                    int count = dsr_cycle(cur, base, sizeof(base), &pos, nm, sizeof(nm));
                    game_title_get(t, tn, sizeof(tn));
                    if (count >= 2) {
                        g_gen++;
                        snprintf(m, sizeof(m), TR("Layout: %s (%d/%d)\n%s%s", "Διάταξη: %s (%d/%d)\n%s%s"), nm, pos, count,
                                 strcmp(base, "default") ? (tn[0] ? tn : cur) : TR("All games", "Όλα τα παιχνίδια"),
                                 g_paused ? TR("\nRemap is off: hold the on/off shortcut to use it.",
                                               "\nΗ αντιστοίχιση είναι κλειστή: κράτα τη συντόμευση on/off.") : "");
                    } else if (count == 1)
                        snprintf(m, sizeof(m), TR(APP_NAME ": only one layout (%s).\nAdd more in the portal: + New layout.",
                                                  APP_NAME ": μόνο μία διάταξη (%s).\nΠρόσθεσε κι άλλες στο portal: + Νέα διάταξη."), nm);
                    else
                        snprintf(m, sizeof(m), TR(APP_NAME ": no layouts for this game yet.\nCreate one in the portal.",
                                                  APP_NAME ": δεν υπάρχουν ακόμα διατάξεις για αυτό το παιχνίδι.\nΦτιάξε μία στο portal."));
                    ds_notify(m);
                    LOG("shortcut: next layout -> %s slot pos %d/%d (%s)\n", base, pos, count, nm);
                next_done:;
                }
            } else { combo2_since = 0; combo2_fired = 0; }
        }
        usleep(8000);
    }
    return NULL;
}

void game_hooks_start(void) {
    load_settings();
    tsc_calibrate();
    pthread_t th;
    if (pthread_create(&th, NULL, hooks_thread, NULL) == 0) pthread_detach(th);
}

void game_hooks_set_remap(int on) {
    g_remap_on = on ? 1 : 0; save_settings(); g_gen++;
    LOG("remap %s\n", g_remap_on ? "enabled" : "disabled");
}
int  game_hooks_remap_on(void) { return g_remap_on; }
void game_hooks_remap_reload(void) { g_gen++; }
int  game_hooks_remap_paused(void) { return g_paused; }
void game_hooks_set_remap_paused(int p) { g_paused = p ? 1 : 0; g_gen++; }
uint32_t game_hooks_remap_combo(void) { return g_combo; }
uint32_t game_hooks_layout_combo(void) { return g_combo2; }
int  game_hooks_set_remap_combo(uint32_t m) {
    if (__builtin_popcount(m) < 2 || m == g_combo2) return -1;
    g_combo = m; save_settings(); g_gen++; return 0;
}
int  game_hooks_set_layout_combo(uint32_t m) {
    if (__builtin_popcount(m) < 2 || m == g_combo) return -1;
    g_combo2 = m; save_settings(); g_gen++; return 0;
}
int  game_hooks_combo_on(void) { return g_combo_on; }
void game_hooks_set_combo_on(int on) { g_combo_on = on ? 1 : 0; save_settings(); g_gen++;
    LOG("controller shortcuts %s\n", g_combo_on ? "enabled" : "disabled"); }
int game_hooks_state(char *why, size_t n) {
    pthread_mutex_lock(&g_lock);
    int st = g.state; snprintf(why, n, "%s", g.why);
    pthread_mutex_unlock(&g_lock);
    return st;
}
