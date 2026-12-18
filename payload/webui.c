/* webui.c — tiny HTTP server for the DualSense remap portal */

#include "webui.h"
#include "ds_remap.h"
#include "game_list.h"
#include "game_title.h"
#include "bridge_probe.h"
#include "game_hooks.h"
#include "webui_html.h"
#include "version.h"
#include "netinfo.h"
#include "tile.h"
#include "lang.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>

void ghostpad_status_log(const char *fmt, ...);   /* ds_main.c: klog + /data/ghostpad/gc_status.log */
void ds_notify(const char *msg);                  /* ds_main.c: PS5 notification */
extern const char *ds_platform;                   /* "ps5" or "ps4" (set by each console's main) */
/* PS4 only: 2 = GoldHEN plugin installed and listed, 1 = plugin file missing, 0 = not in plugins.ini */
__attribute__((weak)) int ds_plugin_state(void) { return -1; }
#define LOG(...) ghostpad_status_log("[DS] " __VA_ARGS__)

#define REQ_MAX (128 * 1024)   /* big enough to receive a whole backup file on restore */

/* case-insensitive header lookup (portable, no strcasestr) */
static const char *find_hdr(const char *h, const char *name) {
    size_t n = strlen(name);
    for (; *h; h++) if (!strncasecmp(h, name, n)) return h + n;
    return NULL;
}

static void send_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t w = send(fd, p, n, 0);
        if (w <= 0) return;
        p += w; n -= (size_t)w;
    }
}

static void reply(int fd, int code, const char *type, const char *body, size_t n) {
    char h[256];
    int hl = snprintf(h, sizeof(h),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        code, code == 200 ? "OK" : code == 404 ? "Not Found" : "Bad Request", type, n);
    send_all(fd, h, (size_t)hl);
    if (n) send_all(fd, body, n);
}
#define REPLY_TXT(fd, code, s) reply(fd, code, "text/plain", s, strlen(s))

/* query param ?id=... (validated): 1 ok, 0 empty, -1 bad */
static int get_id(const char *path, char *out) {
    out[0] = 0;
    const char *q = strstr(path, "id=");
    if (!q) return 0;
    q += 3;
    size_t n = strcspn(q, "& ");
    if (n > GT_ID_MAX) return -1;
    memcpy(out, q, n); out[n] = 0;
    if (n == 0) return 0;
    return dsr_valid_id(out) ? 1 : -1;
}

typedef struct { char *buf; size_t n, cap; } sb_t;
static void sb_put(sb_t *s, const char *t) {
    size_t l = strlen(t);
    if (s->n + l + 1 > s->cap) return;
    memcpy(s->buf + s->n, t, l); s->n += l; s->buf[s->n] = 0;
}
static void json_str(sb_t *s, const char *t) {
    char c[2] = {0};
    sb_put(s, "\"");
    for (; *t; t++) {
        if (*t == '"' || *t == '\\') sb_put(s, "\\");
        if ((unsigned char)*t < 0x20) continue;
        c[0] = *t; sb_put(s, c);
    }
    sb_put(s, "\"");
}

/* {"PPSA01234":"Space Racer",...} for every game that has a layout, read from the console's
 * own title metadata, so the portal can name games that are not (or not yet) in the games list */
static void titles_json(const char *list, sb_t *s) {
    static char seen[128][GT_ID_MAX + 1]; int ns = 0;
    sb_put(s, "{");
    for (const char *p = strchr(list, '"'); p; p = strchr(p, '"')) {
        const char *e = strchr(p + 1, '"'); if (!e) break;
        char id[GT_ID_MAX + 1]; size_t l = (size_t)(e - p - 1);
        p = e + 1;
        if (l == 0 || l > GT_ID_MAX) continue;
        memcpy(id, e - l, l); id[l] = 0;
        if (l > 2 && id[l - 2] == '-' && id[l - 1] >= '2' && id[l - 1] <= '9') id[l - 2] = 0;   /* layout 2..4 -> game */
        if (!gc_is_title_id(id)) continue;                                                     /* "default" etc. */
        int dup = 0; for (int i = 0; i < ns && !dup; i++) dup = !strcmp(seen[i], id);
        if (dup || ns >= 128) continue;
        strcpy(seen[ns++], id);
        char nm[GC_GAME_NAME_MAX];
        if (gc_game_name(id, nm, sizeof(nm)) != 0) continue;                                    /* no name: the id is all we have */
        if (ns > 1 && s->n > 1) sb_put(s, ",");
        json_str(s, id); sb_put(s, ":"); json_str(s, nm);
    }
    sb_put(s, "}");
}


/* after a change in the portal: tell the player what the game in front now uses (only if the
 * change concerns that game's layouts) */
static void notify_reload(const char *id, int players) {
    char t[GT_ID_MAX + 1], tn[GC_GAME_NAME_MAX];
    game_title_get(t, tn, sizeof(tn));
    if (!t[0]) return;
    char lb[48], base[48];
    dsr_layout_base(t, lb, sizeof(lb));
    snprintf(base, sizeof(base), "%s", id ? id : "");
    char *dash = strrchr(base, '-');
    if (dash && dash[1] >= '2' && dash[1] <= '9' && !dash[2]) *dash = 0;
    if (id && strcmp(base, lb) && strcmp(base, t)) return;          /* another game's layouts */
    const char *g = tn[0] ? tn : t;
    char m[260];
    uint32_t pid[16]; int psl[16];
    if (!game_hooks_remap_on())
        snprintf(m, sizeof(m), TR(APP_NAME ": %s\nSaved. Remap is turned off - buttons are normal.",
                                  APP_NAME ": %s\nΑποθηκεύτηκε. Η αντιστοίχιση είναι κλειστή - κανονικά κουμπιά."), g);
    else if (game_hooks_remap_paused())
        snprintf(m, sizeof(m), TR(APP_NAME ": %s\nSaved. Remap is switched off (shortcut) - buttons are normal.",
                                  APP_NAME ": %s\nΑποθηκεύτηκε. Η αντιστοίχιση έκλεισε με τη συντόμευση - κανονικά κουμπιά."), g);
    else if (players || dsr_players_load(lb, pid, psl, 16) >= 0)
        snprintf(m, sizeof(m), TR(APP_NAME ": %s\nReloaded: layout per player.",
                                  APP_NAME ": %s\nΞαναφορτώθηκε: διάταξη ανά παίκτη."), g);
    else {
        dsr_profile_t p; char used[48] = "", lab[48] = "";
        if (dsr_load(t, &p, used, sizeof(used))) {
            dsr_label(used, lab, sizeof(lab));
            snprintf(m, sizeof(m), TR(APP_NAME ": %s\nLayout reloaded: %s", APP_NAME ": %s\nΗ διάταξη ξαναφορτώθηκε: %s"), g, lab);
        } else
            snprintf(m, sizeof(m), TR(APP_NAME ": %s\nNo layout - buttons are normal.",
                                      APP_NAME ": %s\nΧωρίς διάταξη - τα κουμπιά είναι κανονικά."), g);
    }
    ds_notify(m);
}

/* ---- backup / restore ------------------------------------------------------------------
 * One text file holding every layout, the main-layout marks, the co-op players and the two
 * shortcut combos. A newline inside a value is stored as \x01 so each record stays one line. */
#define BK_NL '\x01'
static void bk_enc(sb_t *s, const char *t) {   /* write t, real newlines -> \x01, drop \r */
    char c[2] = { 0, 0 };
    for (; *t; t++) { if (*t == '\r') continue; c[0] = (*t == '\n') ? BK_NL : *t; sb_put(s, c); }
}
static void bk_dec(char *t) { for (; *t; t++) if (*t == BK_NL) *t = '\n'; }
static int bk_is_base(const char *id) {         /* a game id, not one of its -2..-4 slots */
    const char *d = strrchr(id, '-');
    return !(d && d[1] >= '2' && d[1] <= '4' && d[2] == 0);
}
static void backup_build(sb_t *s) {
    char line[160], cs[96];
    sb_put(s, "DSREMAP-BACKUP 1\n");
    snprintf(line, sizeof(line), "ON=%d\n", game_hooks_remap_on() ? 1 : 0); sb_put(s, line);
    snprintf(line, sizeof(line), "COMBOON=%d\n", game_hooks_combo_on() ? 1 : 0); sb_put(s, line);
    dsr_combo_format(game_hooks_remap_combo(), cs, sizeof(cs));
    snprintf(line, sizeof(line), "COMBO=%s\n", cs); sb_put(s, line);
    dsr_combo_format(game_hooks_layout_combo(), cs, sizeof(cs));
    snprintf(line, sizeof(line), "COMBO2=%s\n", cs); sb_put(s, line);
    static char lst[12288]; dsr_list_json(lst, sizeof(lst));
    const char *p = lst;
    while ((p = strchr(p, '"'))) {
        p++; const char *e = strchr(p, '"'); if (!e) break;
        char id[64]; size_t n = (size_t)(e - p); if (n >= sizeof(id)) n = sizeof(id) - 1;
        memcpy(id, p, n); id[n] = 0; p = e + 1;
        if (!id[0]) continue;
        if (bk_is_base(id)) {
            int a = dsr_active_get(id);
            if (a > 1) { snprintf(line, sizeof(line), "A=%s:%d\n", id, a); sb_put(s, line); }
            uint32_t ids[16]; int sl[16];
            int pc = dsr_players_load(id, ids, sl, 16);
            if (pc >= 0) {
                sb_put(s, "P="); sb_put(s, id); sb_put(s, ":");
                for (int i = 0; i < pc; i++) { char one[32]; snprintf(one, sizeof(one), "%s%x=%d", i ? "\x01" : "", ids[i], sl[i]); sb_put(s, one); }
                sb_put(s, "\n");
            }
        }
        char txt[4096]; int tn = dsr_read_text(id, txt, sizeof(txt));
        if (tn > 0) { if (tn >= (int)sizeof(txt)) tn = sizeof(txt) - 1; txt[tn] = 0;
            sb_put(s, "L="); sb_put(s, id); sb_put(s, ":"); bk_enc(s, txt); sb_put(s, "\n"); }
    }
}
/* returns layouts written, or -1 if this is not one of our backups. Rewrites data in place. */
static int backup_apply(char *data) {
    if (strncmp(data, "DSREMAP-BACKUP", 14)) return -1;
    int count = 0; char *save = NULL;
    for (char *ln = strtok_r(data, "\r\n", &save); ln; ln = strtok_r(NULL, "\r\n", &save)) {
        if (!strncmp(ln, "ON=", 3)) game_hooks_set_remap(ln[3] == '1');
        else if (!strncmp(ln, "COMBOON=", 8)) game_hooks_set_combo_on(ln[8] == '1');
        else if (!strncmp(ln, "COMBO2=", 7)) { uint32_t m = dsr_combo_parse(ln + 7); if (m) game_hooks_set_layout_combo(m); }
        else if (!strncmp(ln, "COMBO=", 6))  { uint32_t m = dsr_combo_parse(ln + 6); if (m) game_hooks_set_remap_combo(m); }
        else if (!strncmp(ln, "A=", 2)) { char *c = strchr(ln + 2, ':'); if (c) { *c = 0; if (dsr_valid_id(ln + 2)) dsr_active_set(ln + 2, atoi(c + 1)); } }
        else if (!strncmp(ln, "P=", 2)) { char *c = strchr(ln + 2, ':'); if (c) { *c = 0; if (dsr_valid_id(ln + 2)) { bk_dec(c + 1); dsr_players_save_text(ln + 2, c + 1); } } }
        else if (!strncmp(ln, "L=", 2)) { char *c = strchr(ln + 2, ':'); if (c) { *c = 0; if (dsr_valid_id(ln + 2)) { bk_dec(c + 1); if (dsr_save_text(ln + 2, c + 1) == 0) count++; } } }
    }
    return count;
}

static void handle_req(int fd, char *req, size_t got, char *body, size_t clen);
static pthread_mutex_t g_req_lock = PTHREAD_MUTEX_INITIALIZER;

/* read one request (in its own thread, so a browser's idle pre-opened connection cannot block the
 * others), then answer it under a lock, because the answers share static buffers */
static void handle(int fd) {
    char *req = malloc(REQ_MAX + 1);
    if (!req) return;
    size_t got = 0; ssize_t r;
    char *body = NULL; size_t clen = 0;

    while (got < REQ_MAX && (r = recv(fd, req + got, REQ_MAX - got, 0)) > 0) {
        got += (size_t)r; req[got] = 0;
        char *he = strstr(req, "\r\n\r\n");
        if (he) {
            const char *cl = find_hdr(req, "Content-Length:");
            clen = cl ? (size_t)strtoul(cl, NULL, 10) : 0;
            if (clen > REQ_MAX) clen = REQ_MAX;
            body = he + 4;
            if ((size_t)(req + got - body) >= clen) break;
        }
    }
    if (!got) { free(req); return; }
    req[got] = 0;
    if (body && (size_t)(req + got - body) < clen) clen = (size_t)(req + got - body);
    if (body) body[clen] = 0;
    pthread_mutex_lock(&g_req_lock);
    handle_req(fd, req, got, body, clen);
    pthread_mutex_unlock(&g_req_lock);
    free(req);
}

static void handle_req(int fd, char *req, size_t got, char *body, size_t clen) {
    (void)got; (void)clen;

    char method[8] = {0}, path[256] = {0};
    sscanf(req, "%7s %255s", method, path);
    int is_post = !strcmp(method, "POST");
    char id[GT_ID_MAX + 1];

    if (!strcmp(path, "/") || !strncmp(path, "/index", 6) || !strcmp(path, "/dsremap")) {
        reply(fd, 200, "text/html; charset=utf-8", (const char *)webui_html, webui_html_len);
        return;
    }
    if (!strncmp(path, "/api/status", 11)) {
        char t[GT_ID_MAX + 1], tn[GC_GAME_NAME_MAX];
        game_title_get(t, tn, sizeof(tn));
        static char out[512]; sb_t sb = { out, 0, sizeof(out) }; out[0] = 0;
        sb_put(&sb, "{\"title\":"); json_str(&sb, t);
        sb_put(&sb, ",\"title_name\":"); json_str(&sb, tn);
        char ip[48]; netinfo_ip(ip, sizeof(ip));
        sb_put(&sb, ",\"version\":"); json_str(&sb, DS5REMAP_VERSION);
        sb_put(&sb, ",\"author\":"); json_str(&sb, DS5REMAP_AUTHOR);
        sb_put(&sb, ",\"app\":"); json_str(&sb, APP_NAME);
        sb_put(&sb, ",\"platform\":"); json_str(&sb, ds_platform);
        { char pn[24]; snprintf(pn, sizeof(pn), ",\"plugin\":%d", ds_plugin_state()); sb_put(&sb, pn); }
        sb_put(&sb, ",\"ip\":"); json_str(&sb, ip);
        sb_put(&sb, "}");
        reply(fd, 200, "application/json", out, sb.n);
        return;
    }
    if (!strncmp(path, "/api/icon", 9)) {
        char iid[GT_ID_MAX + 1], ip[256];
        if (get_id(path, iid) != 1 || gc_game_icon_path(iid, ip, sizeof(ip)) != 0) {
            REPLY_TXT(fd, 404, "no icon"); return;
        }
        static char img[2 * 1024 * 1024];
        FILE *f = fopen(ip, "rb");
        if (!f) { REPLY_TXT(fd, 404, "no icon"); return; }
        size_t n = fread(img, 1, sizeof(img), f);
        fclose(f);
        char h[256];
        int hl = snprintf(h, sizeof(h),
            "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: %zu\r\n"
            "Cache-Control: max-age=86400\r\nConnection: close\r\n\r\n", n);
        send_all(fd, h, (size_t)hl);
        send_all(fd, img, n);
        return;
    }
    if (!strncmp(path, "/api/games", 10)) {
        static gc_game_t games[256];
        int n = gc_game_list(games, 256);
        static char out[64 * 1024]; sb_t s = { out, 0, sizeof(out) }; out[0] = 0;
        sb_put(&s, "[");
        for (int i = 0; i < n; i++) {
            if (i) sb_put(&s, ",");
            sb_put(&s, "{\"id\":"); json_str(&s, games[i].id);
            sb_put(&s, ",\"name\":"); json_str(&s, games[i].name);
            sb_put(&s, games[i].has_icon ? ",\"icon\":true" : ",\"icon\":false");
            sb_put(&s, "}");
        }
        sb_put(&s, "]");
        reply(fd, 200, "application/json", out, s.n);
        return;
    }
    if (!strncmp(path, "/api/users", 10)) {                     /* co-op: logged-in PS users */
        static char out[1024];
        int n = game_hooks_users_json(out, sizeof(out));
        reply(fd, 200, "application/json", out, (size_t)n);
        return;
    }
    if (!strncmp(path, "/api/dsremap/players", 20)) {           /* co-op: ?id=<game or default> */
        if (get_id(path, id) != 1) { REPLY_TXT(fd, 400, "bad id"); return; }
        if (is_post) {
            if (dsr_players_save_text(id, body ? body : "") != 0) { REPLY_TXT(fd, 400, "invalid players"); return; }
            game_hooks_remap_reload();
            notify_reload(id, body && strncmp(body, "OFF", 3) ? 1 : 0);
            REPLY_TXT(fd, 200, "saved");
        } else {
            static char out[1024];
            int n = dsr_players_json(id, out, sizeof(out));
            reply(fd, 200, "application/json", out, (size_t)n);
        }
        return;
    }
    if (!strncmp(path, "/api/dsremap/profile", 20)) {
        if (get_id(path, id) != 1) { REPLY_TXT(fd, 400, "bad id"); return; }
        if (is_post) {
            if (dsr_save_text(id, body ? body : "") != 0) { REPLY_TXT(fd, 400, "invalid profile"); return; }
            game_hooks_remap_reload();
            notify_reload(id, 0);
            REPLY_TXT(fd, 200, "saved");
        } else {
            static char out[4096];
            int n = dsr_read_text(id, out, sizeof(out));
            if (n < 0) { REPLY_TXT(fd, 404, "no such profile"); return; }
            reply(fd, 200, "text/plain", out, (size_t)n);
        }
        return;
    }
    if (is_post && !strncmp(path, "/api/dsremap/active", 19)) {   /* ?id=<game or default>&slot=N */
        const char *sl = strstr(path, "slot=");
        int slot = sl ? atoi(sl + 5) : 0;
        if (get_id(path, id) != 1 || dsr_active_set(id, slot) != 0) { REPLY_TXT(fd, 400, "bad layout"); return; }
        game_hooks_remap_reload();
        notify_reload(id, 0);
        REPLY_TXT(fd, 200, "ok");
        return;
    }
    if (is_post && !strncmp(path, "/api/dsremap/delete", 19)) {
        if (get_id(path, id) != 1 || dsr_delete(id) != 0) { REPLY_TXT(fd, 400, "cannot delete"); return; }
        game_hooks_remap_reload();
        notify_reload(id, 0);
        REPLY_TXT(fd, 200, "deleted");
        return;
    }
    if (!strncmp(path, "/api/backup", 11)) {        /* download every layout + settings */
        static char bk[262144]; sb_t s = { bk, 0, sizeof(bk) }; bk[0] = 0;
        backup_build(&s);
        reply(fd, 200, "text/plain", bk, s.n);
        return;
    }
    if (is_post && !strncmp(path, "/api/restore", 12)) {   /* load a backup file back in */
        if (!body || !clen) { REPLY_TXT(fd, 400, "no data"); return; }
        int c = backup_apply(body);
        if (c < 0) { REPLY_TXT(fd, 400, "This is not a backup file."); return; }
        game_hooks_remap_reload();
        char msg[48]; snprintf(msg, sizeof(msg), "ok %d", c);
        REPLY_TXT(fd, 200, msg);
        return;
    }
    if (!strncmp(path, "/api/dsremap", 12)) {
        if (is_post) {
            const char *o = strstr(path, "on="), *p = strstr(path, "paused="), *c = strstr(path, "combo="), *c2 = strstr(path, "combo2=");
            const char *co = strstr(path, "comboon="), *lg = strstr(path, "lang=");
            if (lg) ds_lang_set(!strncmp(lg + 5, "el", 2));
            if (c && c > path && c[-1] == '2') c = NULL;          /* "combo2=" is not "combo=" */
            if (co) game_hooks_set_combo_on(co[8] == '1');        /* "comboon=" has no "combo=" substring, so no clash */
            if (o) {
                int on = o[3] == '1';
                game_hooks_set_remap(on);
                char nm[GC_GAME_NAME_MAX], tt[GT_ID_MAX + 1]; game_title_get(tt, nm, sizeof(nm));
                const char *g = tt[0] ? (nm[0] ? nm : tt) : NULL;
                char m[200];
                if (on && g)   snprintf(m, sizeof(m), TR("Remap is ON\nActive in %s.", "Η αντιστοίχιση είναι ΑΝΟΙΧΤΗ\nΕνεργή στο %s."), g);
                else if (on)   snprintf(m, sizeof(m), "%s", TR("Remap is ON\nStart a game to use your layouts.", "Η αντιστοίχιση είναι ΑΝΟΙΧΤΗ\nΞεκίνα ένα παιχνίδι για τις διατάξεις σου."));
                else           snprintf(m, sizeof(m), "%s", TR("Remap is OFF\nButtons are normal.", "Η αντιστοίχιση είναι ΚΛΕΙΣΤΗ\nΤα κουμπιά είναι κανονικά."));
                ds_notify(m);
            }
            if (p) game_hooks_set_remap_paused(p[7] == '1');
            if (c) {
                char cs[96]; size_t n = strcspn(c + 6, "& "); if (n >= sizeof(cs)) n = sizeof(cs) - 1;
                memcpy(cs, c + 6, n); cs[n] = 0;
                if (game_hooks_set_remap_combo(dsr_combo_parse(cs)) != 0) { REPLY_TXT(fd, 400, "Pick at least two buttons, different from the other shortcut."); return; }
            }
            if (c2) {
                char cs[96]; size_t n = strcspn(c2 + 7, "& "); if (n >= sizeof(cs)) n = sizeof(cs) - 1;
                memcpy(cs, c2 + 7, n); cs[n] = 0;
                if (game_hooks_set_layout_combo(dsr_combo_parse(cs)) != 0) { REPLY_TXT(fd, 400, "Pick at least two buttons, different from the other shortcut."); return; }
            }
        }
        static char lst[12288], act[4096], nms[12288], ttl[16384], out[48000]; char cs[96], cs2[96], why[256];
        dsr_list_json(lst, sizeof(lst)); dsr_combo_format(game_hooks_remap_combo(), cs, sizeof(cs));
        dsr_combo_format(game_hooks_layout_combo(), cs2, sizeof(cs2));
        { sb_t tb = { ttl, 0, sizeof(ttl) }; ttl[0] = 0; titles_json(lst, &tb); }
        dsr_active_json(act, sizeof(act)); dsr_names_json(nms, sizeof(nms));
        int hs = game_hooks_state(why, sizeof(why));
        for (char *w = why; *w; w++) if (*w == '"' || *w == '\\' || (unsigned char)*w < 0x20) *w = ' ';
        int n = snprintf(out, sizeof(out), "{\"lang\":\"%s\",\"on\":%d,\"paused\":%d,\"comboon\":%d,\"combo\":\"%s\",\"combo2\":\"%s\",\"hook\":%d,\"why\":\"%s\",\"profiles\":%s,\"active\":%s,\"names\":%s,\"titles\":%s}",
                         ds_lang_code(), game_hooks_remap_on(), game_hooks_remap_paused(), game_hooks_combo_on(), cs, cs2, hs, why, lst, act, nms, ttl);
        reply(fd, 200, "application/json", out, n > 0 ? (size_t)n : 0);
        return;
    }
    if (!strncmp(path, "/api/tile", 9)) {
        char m[200]; int st;
        if (is_post) st = tile_install(1, m, sizeof(m));
        else         st = tile_last(m, sizeof(m));
        static char out[512]; sb_t sb = { out, 0, sizeof(out) }; out[0] = 0;
        char num[64]; snprintf(num, sizeof(num), "{\"state\":%d,\"installed\":%d,\"msg\":", st, tile_installed());
        sb_put(&sb, num); json_str(&sb, m);
        sb_put(&sb, ",\"url\":"); json_str(&sb, TILE_URL); sb_put(&sb, "}");
        reply(fd, 200, "application/json", out, sb.n);
        return;
    }
    if (!strncmp(path, "/api/bridge", 11)) {
        if (is_post) bridge_probe_request();
        char out[768]; int n = bridge_probe_json(out, sizeof(out));
        reply(fd, 200, "application/json", out, n > 0 ? (size_t)n : 0);
        return;
    }
    if (!strncmp(path, "/api/log", 8)) {
        static char out[48 * 1024];
        size_t n = 0;
        FILE *f = fopen(strstr(path, "prev=1") ? "/data/ghostpad/gc_status.log.prev" : "/data/ghostpad/gc_status.log", "r");
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            if (sz > (long)sizeof(out) - 1) fseek(f, sz - (long)(sizeof(out) - 1), SEEK_SET);
            else fseek(f, 0, SEEK_SET);
            n = fread(out, 1, sizeof(out) - 1, f);
            fclose(f);
        }
        if (!n) { REPLY_TXT(fd, 200, "Log is empty."); return; }
        reply(fd, 200, "text/plain; charset=utf-8", out, n);
        return;
    }
    REPLY_TXT(fd, 404, "not found");
}

static volatile int g_conns = 0;
static void *conn_thread(void *arg) {
    int c = (int)(intptr_t)arg;
    handle(c);
    close(c);
    __sync_sub_and_fetch(&g_conns, 1);
    return NULL;
}

static void *server_thread(void *arg) {
    (void)arg;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { LOG("webui: socket fail %d\n", errno); return NULL; }
    int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a; memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET; a.sin_port = htons(WEBUI_PORT); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 8) != 0) {
        LOG("webui: bind/listen :%d fail errno=%d\n", WEBUI_PORT, errno);
        close(s); return NULL;
    }
    LOG("webui: listening on :%d\n", WEBUI_PORT);
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) { usleep(100000); continue; }
        struct timeval tv = { 5, 0 };
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (__sync_add_and_fetch(&g_conns, 1) > 24) { __sync_sub_and_fetch(&g_conns, 1); close(c); continue; }
        pthread_t th;
        if (pthread_create(&th, NULL, conn_thread, (void *)(intptr_t)c) == 0) pthread_detach(th);
        else { handle(c); close(c); __sync_sub_and_fetch(&g_conns, 1); }
    }
    return NULL;
}

void webui_start(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, server_thread, NULL) == 0) pthread_detach(t);
}
