/* ds_remap.c — profile storage and parsing for the DualSense remap. */
#include "ds_remap.h"
#include "lang.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef DSR_DIR
#define DSR_DIR "/data/ghostpad/dsremap"
#endif

static const struct { const char *name; int bit; } k_btn[] = {
    {"SHARE", 0}, {"L3", 1}, {"R3", 2}, {"OPTIONS", 3}, {"UP", 4}, {"RIGHT", 5}, {"DOWN", 6}, {"LEFT", 7},
    {"L2", 8}, {"R2", 9}, {"L1", 10}, {"R1", 11}, {"TRIANGLE", 12}, {"CIRCLE", 13}, {"CROSS", 14},
    {"SQUARE", 15}, {"TOUCHPAD", 20},
};
#define N_BTN (sizeof(k_btn) / sizeof(k_btn[0]))

static int bit_of(const char *s, size_t n) {
    for (size_t i = 0; i < N_BTN; i++)
        if (strlen(k_btn[i].name) == n && !strncasecmp(k_btn[i].name, s, n)) return k_btn[i].bit;
    return -1;
}

void dsr_identity(dsr_profile_t *p) {
    memset(p, 0, sizeof(*p));
    for (int i = 0; i < DSR_BITS; i++) p->dst[i] = 1u << i;
    p->seq_ms = DSR_SEQ_MS_DEF;
}

uint32_t dsr_multi_mask(const dsr_profile_t *p) {
    uint32_t m = 0;
    for (int i = 0; i < DSR_BITS; i++) if (__builtin_popcount(p->dst[i]) >= 2) m |= 1u << i;
    return m;
}

/* lines: SRC=TARGET[+TARGET...] (together) | SRC=TARGET>TARGET... (one after another, up to 4)
 *        | SRC=NONE | SEQ_MS=n | HOLD_MS=n | TOUCH_OFF=0/1 | SWAP_STICKS=0/1 | INVERT_LY=0/1 | INVERT_RY=0/1 ; '#' comments */
int dsr_parse(const char *text, dsr_profile_t *p) {
    dsr_identity(p);
    int bad = 0;
    const char *l = text;
    while (*l) {
        const char *e = strchr(l, '\n'); size_t n = e ? (size_t)(e - l) : strlen(l);
        char line[96]; if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, l, n); line[n] = 0;
        l += e ? (size_t)(e - l) + 1 : n;
        char *c = strchr(line, '#'); if (c) *c = 0;
        char *eq = strchr(line, '='); if (!eq) { for (char *q = line; *q; q++) if (*q > ' ') { bad = 1; break; } continue; }
        *eq = 0;
        char *k = line, *v = eq + 1;
        while (*k && *k <= ' ') k++;
        for (char *q = k + strlen(k); q > k && q[-1] <= ' '; q--) q[-1] = 0;
        while (*v && *v <= ' ') v++;
        for (char *q = v + strlen(v); q > v && q[-1] <= ' '; q--) q[-1] = 0;
        if (!strcasecmp(k, "SWAP_STICKS")) { if (atoi(v)) p->flags |= DSR_SWAP_STICKS; continue; }
        if (!strcasecmp(k, "INVERT_LY"))   { if (atoi(v)) p->flags |= DSR_INV_LY;      continue; }
        if (!strcasecmp(k, "INVERT_RY"))   { if (atoi(v)) p->flags |= DSR_INV_RY;      continue; }
        if (!strcasecmp(k, "TOUCH_OFF"))   { if (atoi(v)) p->flags |= DSR_TOUCH_OFF;   continue; }
        if (!strcasecmp(k, "HOLD_MS"))     { int ms = atoi(v); if (ms < 0 || ms > 1000 || (!ms && strcmp(v, "0"))) bad = 1; else p->hold_ms = (uint32_t)ms; continue; }
        if (!strcasecmp(k, "SEQ_MS"))      { int ms = atoi(v); if (ms < 10 || ms > 1000) bad = 1; else p->seq_ms = (uint32_t)ms; continue; }
        int sb = bit_of(k, strlen(k));
        if (sb < 0) { bad = 1; continue; }
        uint32_t m = 0; int seq = strchr(v, '>') != NULL, no = 0; uint8_t ord[DSR_SEQ_MAX] = {0};
        if (seq && strchr(v, '+')) { bad = 1; continue; }          /* one kind per button */
        if (strcasecmp(v, "NONE")) {
            const char *t = v; int ok = 1;
            while (*t) {
                size_t tn = strcspn(t, "+>");
                int tb = bit_of(t, tn);
                if (tb < 0 || (seq && no >= DSR_SEQ_MAX)) { ok = 0; break; }
                if (!(m & (1u << tb))) { m |= 1u << tb; if (seq) ord[no++] = (uint8_t)(tb + 1); }
                t += tn; if (*t == '+' || *t == '>') t++;
            }
            if (!ok) { bad = 1; continue; }
        }
        p->dst[sb] = m;
        if (seq && no >= 2) { p->seq_mask |= 1u << sb; memcpy(p->ord[sb], ord, sizeof(ord)); }
        else { p->seq_mask &= ~(1u << sb); memset(p->ord[sb], 0, sizeof(p->ord[sb])); }
    }
    return bad ? -1 : 0;
}

int dsr_valid_id(const char *id) {
    size_t n = strlen(id);
    if (n == 0 || n > 31) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = id[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}

int dsr_read_text(const char *id, char *out, size_t n) {
    if (!dsr_valid_id(id) || n < 2) return -1;
    char path[160]; snprintf(path, sizeof(path), DSR_DIR "/%s.ini", id);
    FILE *f = fopen(path, "r"); if (!f) return -1;
    size_t r = fread(out, 1, n - 1, f); out[r] = 0; fclose(f);
    return (int)r;
}

#define DSR_ACTIVE DSR_DIR "/active.txt"

void dsr_slot_id(const char *base, int slot, char *out, size_t n) {
    if (slot <= 1) snprintf(out, n, "%s", base);
    else snprintf(out, n, "%s-%d", base, slot);
}

/* parse "<base>-N" (N = 2..DSR_SLOTS): returns N and writes the base, or 1 for a base id */
static int split_slot(const char *id, char *base, size_t n) {
    size_t l = strlen(id);
    if (l > 2 && id[l - 2] == '-' && id[l - 1] >= '2' && id[l - 1] <= '0' + DSR_SLOTS) {
        snprintf(base, n, "%.*s", (int)(l - 2), id);
        return id[l - 1] - '0';
    }
    snprintf(base, n, "%s", id);
    return 1;
}

static int read_active_file(char *buf, size_t n) {
    FILE *f = fopen(DSR_ACTIVE, "r"); if (!f) { buf[0] = 0; return 0; }
    size_t r = fread(buf, 1, n - 1, f); buf[r] = 0; fclose(f);
    return (int)r;
}

int dsr_active_get(const char *base) {
    char buf[4096]; read_active_file(buf, sizeof(buf));
    size_t bl = strlen(base);
    for (const char *l = buf; *l; ) {
        const char *e = strchr(l, '\n'); size_t ln = e ? (size_t)(e - l) : strlen(l);
        if (ln > bl + 1 && !strncmp(l, base, bl) && l[bl] == '=') {
            int v = atoi(l + bl + 1);
            return (v >= 1 && v <= DSR_SLOTS) ? v : 1;
        }
        l += ln + (e ? 1 : 0);
    }
    return 1;
}

int dsr_active_set(const char *base, int slot) {
    if (!dsr_valid_id(base) || slot < 1 || slot > DSR_SLOTS) return -1;
    char buf[4096], out[4200]; size_t w = 0; read_active_file(buf, sizeof(buf));
    size_t bl = strlen(base);
    for (const char *l = buf; *l; ) {                  /* keep every other game's line */
        const char *e = strchr(l, '\n'); size_t ln = e ? (size_t)(e - l) : strlen(l);
        if (ln && !(ln > bl && !strncmp(l, base, bl) && l[bl] == '=') && w + ln + 2 < sizeof(out)) {
            memcpy(out + w, l, ln); w += ln; out[w++] = '\n';
        }
        l += ln + (e ? 1 : 0);
    }
    if (slot != 1) w += (size_t)snprintf(out + w, sizeof(out) - w, "%s=%d\n", base, slot);
    mkdir("/data/ghostpad", 0777); mkdir(DSR_DIR, 0777);
    FILE *f = fopen(DSR_ACTIVE ".tmp", "w"); if (!f) return -1;
    fwrite(out, 1, w, f); fclose(f);
    return rename(DSR_ACTIVE ".tmp", DSR_ACTIVE);
}

int dsr_active_json(char *out, size_t n) {
    char buf[4096]; read_active_file(buf, sizeof(buf));
    size_t w = 0; out[w++] = '{'; int first = 1;
    for (const char *l = buf; *l; ) {
        const char *e = strchr(l, '\n'); size_t ln = e ? (size_t)(e - l) : strlen(l);
        const char *eq = memchr(l, '=', ln);
        if (eq) {
            char base[40]; size_t bl = (size_t)(eq - l);
            int v = atoi(eq + 1);
            if (bl < sizeof(base)) {
                memcpy(base, l, bl); base[bl] = 0;
                if (dsr_valid_id(base) && v >= 2 && v <= DSR_SLOTS && w + bl + 12 < n) {
                    w += (size_t)snprintf(out + w, n - w, "%s\"%s\":%d", first ? "" : ",", base, v); first = 0;
                }
            }
        }
        l += ln + (e ? 1 : 0);
    }
    out[w++] = '}'; out[w] = 0;
    return (int)w;
}

int dsr_name_of(const char *id, char *out, size_t n) {
    char buf[160]; out[0] = 0;
    if (dsr_read_text(id, buf, sizeof(buf)) < 0 || strncmp(buf, "#NAME=", 6)) return -1;
    size_t k = 0;
    for (const char *p = buf + 6; *p && *p != '\n' && *p != '\r' && k + 1 < n && k < 32; p++)
        if ((unsigned char)*p >= 0x20 && *p != '"' && *p != '\\') out[k++] = *p;
    out[k] = 0;
    return k ? 0 : -1;
}

static int dsr_exists(const char *id) {
    char path[160]; struct stat st;
    snprintf(path, sizeof(path), DSR_DIR "/%s.ini", id);
    return stat(path, &st) == 0;
}

int dsr_layout_count(const char *base) {
    int c = 0; char id[48];
    for (int n = 1; n <= DSR_SLOTS; n++) { dsr_slot_id(base, n, id, sizeof(id)); c += dsr_exists(id); }
    return c;
}

void dsr_label(const char *id, char *out, size_t n) {
    if (dsr_name_of(id, out, n) == 0) return;
    char base[48]; int slot = split_slot(id, base, sizeof(base));
    snprintf(out, n, TR("Layout %d", "Διάταξη %d"), slot);
}

int dsr_cycle(const char *title, char *base, size_t base_n, int *pos, char *name, size_t name_n) {
    const char *bases[2] = { title, "default" };
    for (int i = 0; i < 2; i++) {
        if (!bases[i] || !bases[i][0]) continue;
        int have[DSR_SLOTS + 1] = {0}, count = 0;
        char id[48];
        for (int n = 1; n <= DSR_SLOTS; n++) { dsr_slot_id(bases[i], n, id, sizeof(id)); if ((have[n] = dsr_exists(id))) count++; }
        if (!count) continue;
        snprintf(base, base_n, "%s", bases[i]);
        int cur = dsr_active_get(bases[i]);
        if (!have[cur]) { cur = 0; for (int n = 1; n <= DSR_SLOTS && !cur; n++) if (have[n]) cur = n; }   /* main = layout dsr_load uses */
        int next = cur;
        if (count > 1) {
            for (int k = 1; k <= DSR_SLOTS; k++) { int n = (cur - 1 + k) % DSR_SLOTS + 1; if (have[n]) { next = n; break; } }
            if (dsr_active_set(bases[i], next) != 0) return -1;
        }
        int p = 0; for (int n = 1; n <= next; n++) if (have[n]) p++;
        if (pos) *pos = p;
        dsr_slot_id(bases[i], next, id, sizeof(id));
        if (name && name_n && dsr_name_of(id, name, name_n) != 0) snprintf(name, name_n, TR("Layout %d", "Διάταξη %d"), next);
        return count;
    }
    return 0;
}

int dsr_load(const char *title, dsr_profile_t *out, char *used, size_t used_n) {
    static char buf[4096];
    const char *bases[2] = { title, "default" };
    for (int i = 0; i < 2; i++) {
        if (!bases[i] || !bases[i][0]) continue;
        char id[48]; int slot = dsr_active_get(bases[i]);
        dsr_slot_id(bases[i], slot, id, sizeof(id));
        if (dsr_read_text(id, buf, sizeof(buf)) < 0) {          /* main layout gone: the first one that exists */
            int found = 0;
            for (int n = 1; n <= DSR_SLOTS && !found; n++) {
                dsr_slot_id(bases[i], n, id, sizeof(id));
                found = dsr_read_text(id, buf, sizeof(buf)) >= 0;
            }
            if (!found) continue;
        }
        dsr_parse(buf, out);                       /* a bad line is skipped, the rest still applies */
        if (used && used_n) snprintf(used, used_n, "%s", id);
        return 1;
    }
    dsr_identity(out);
    return 0;
}

int dsr_save_text(const char *id, const char *text) {
    if (!dsr_valid_id(id) || strlen(text) > 3000) return -1;
    dsr_profile_t tmp; if (dsr_parse(text, &tmp) != 0) return -1;
    mkdir("/data/ghostpad", 0777); mkdir(DSR_DIR, 0777);
    char path[160]; snprintf(path, sizeof(path), DSR_DIR "/%s.ini", id);
    FILE *f = fopen(path, "w"); if (!f) return -1;
    fputs(text, f); fclose(f);
    return 0;
}

int dsr_delete(const char *id) {
    if (!dsr_valid_id(id)) return -1;
    char path[160]; snprintf(path, sizeof(path), DSR_DIR "/%s.ini", id);
    int r = unlink(path);
    if (r == 0) {                                     /* deleted the main layout: layout 1 becomes main */
        char base[48]; int slot = split_slot(id, base, sizeof(base));
        if (slot == dsr_active_get(base)) dsr_active_set(base, 1);
    }
    return r;
}

int dsr_names_json(char *out, size_t n) {
    size_t w = 0; out[w++] = '{';
    DIR *d = opendir(DSR_DIR);
    if (d) {
        struct dirent *e; int first = 1;
        while ((e = readdir(d))) {
            size_t l = strlen(e->d_name);
            if (l < 5 || strcmp(e->d_name + l - 4, ".ini")) continue;
            char id[40], nm[40]; if (l - 4 >= sizeof(id)) continue;
            memcpy(id, e->d_name, l - 4); id[l - 4] = 0;
            if (!dsr_valid_id(id) || dsr_name_of(id, nm, sizeof(nm)) != 0) continue;
            if (w + strlen(id) + strlen(nm) + 8 >= n) continue;
            w += (size_t)snprintf(out + w, n - w, "%s\"%s\":\"%s\"", first ? "" : ",", id, nm);
            first = 0;
        }
        closedir(d);
    }
    out[w++] = '}'; out[w] = 0;
    return (int)w;
}

int dsr_list_json(char *out, size_t n) {
    size_t w = 0; out[w++] = '[';
    DIR *d = opendir(DSR_DIR);
    if (d) {
        struct dirent *e; int first = 1;
        while ((e = readdir(d))) {
            size_t l = strlen(e->d_name);
            if (l < 5 || strcmp(e->d_name + l - 4, ".ini")) continue;
            char id[40]; if (l - 4 >= sizeof(id)) continue;
            memcpy(id, e->d_name, l - 4); id[l - 4] = 0;
            if (!dsr_valid_id(id) || w + strlen(id) + 6 >= n) continue;
            w += (size_t)snprintf(out + w, n - w, "%s\"%s\"", first ? "" : ",", id);
            first = 0;
        }
        closedir(d);
    }
    out[w++] = ']'; out[w] = 0;
    return (int)w;
}

uint32_t dsr_combo_parse(const char *s) {
    uint32_t m = 0;
    while (*s) {
        size_t n = strcspn(s, ",+ \t\r\n");               /* a line read from a file ends in a newline */
        if (n) { int b = bit_of(s, n); if (b < 0) return 0; m |= 1u << b; }
        s += n; while (*s == ',' || *s == '+' || *s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    }
    return m;
}

int dsr_combo_format(uint32_t mask, char *out, size_t n) {
    size_t w = 0; out[0] = 0;
    for (size_t i = 0; i < N_BTN; i++)
        if (mask & (1u << k_btn[i].bit)) w += (size_t)snprintf(out + w, n - w, "%s%s", w ? "," : "", k_btn[i].name);
    return (int)w;
}

/* ── co-op: a layout per player ──────────────────────────────────────────────
 * <DSR_DIR>/<base>.players, one line per PS user: "<user id hex>=<slot>" (slot 0 = normal
 * buttons). The file exists only while "layout per player" is on for that game. */
/* hex user id, parsed by hand: the PS4 plugin must not import strtoul (nexHEN refuses it) */
static uint32_t hex_id(const char *s, const char **end) {
    uint32_t v = 0; int n = 0;
    for (; *s && n < 8; s++, n++) {
        char c = *s; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) break;
        v = v << 4 | (uint32_t)d;
    }
    if (end) *end = n ? s : NULL;
    return v;
}
static void players_path(const char *base, char *out, size_t n) { snprintf(out, n, DSR_DIR "/%s.players", base); }

int dsr_players_load(const char *base, uint32_t *ids, int *slots, int max) {
    if (!dsr_valid_id(base)) return -1;
    char path[160]; players_path(base, path, sizeof(path));
    FILE *f = fopen(path, "r"); if (!f) return -1;
    char l[64]; int n = 0;
    while (fgets(l, sizeof(l), f) && n < max) {
        char *eq = strchr(l, '=');
        if (!eq) continue;
        *eq = 0;
        const char *end = NULL; uint32_t id = hex_id(l, &end);
        if (!end || !id) continue;
        int s = atoi(eq + 1);
        if (s < 0 || s > DSR_SLOTS) continue;
        ids[n] = (uint32_t)id; slots[n] = s; n++;
    }
    fclose(f);
    return n;                                          /* -1: per player is off */
}

int dsr_players_save(const char *base, const uint32_t *ids, const int *slots, int n) {
    if (!dsr_valid_id(base)) return -1;
    char path[160]; players_path(base, path, sizeof(path));
    if (n < 0) { unlink(path); return 0; }             /* per player off */
    mkdir("/data/ghostpad", 0777); mkdir(DSR_DIR, 0777);
    FILE *f = fopen(path, "w"); if (!f) return -1;
    for (int i = 0; i < n; i++)
        if (ids[i] && slots[i] >= 0 && slots[i] <= DSR_SLOTS) fprintf(f, "%08x=%d\n", ids[i], slots[i]);
    fclose(f);
    return 0;
}

/* "1229f9da=2\n..." from the portal; empty or "OFF" = per player off */
int dsr_players_save_text(const char *base, const char *text) {
    if (!text || !text[0] || !strncmp(text, "OFF", 3)) return dsr_players_save(base, NULL, NULL, -1);
    uint32_t ids[16]; int slots[16], n = 0;
    const char *p = text;
    while (*p && n < 16) {
        char l[64]; size_t k = strcspn(p, "\n");
        if (k >= sizeof(l)) return -1;
        memcpy(l, p, k); l[k] = 0; p += k; if (*p) p++;
        if (!l[0] || l[0] == '\r' || l[0] == '#') continue;     /* "#ON": on, nobody set yet */
        char *eq = strchr(l, '='); if (!eq) return -1;
        *eq = 0;
        const char *end = NULL; uint32_t id = hex_id(l, &end);
        if (!end || *end || !id) return -1;
        int s = atoi(eq + 1);
        if (s < 0 || s > DSR_SLOTS) return -1;
        ids[n] = (uint32_t)id; slots[n] = s; n++;
    }
    return dsr_players_save(base, ids, slots, n);
}

int dsr_players_json(const char *base, char *out, size_t n) {
    uint32_t ids[16]; int slots[16];
    int c = dsr_players_load(base, ids, slots, 16);
    if (c < 0) return snprintf(out, n, "null");
    size_t w = (size_t)snprintf(out, n, "{");
    for (int i = 0; i < c && w < n; i++) w += (size_t)snprintf(out + w, n - w, "%s\"%08x\":%d", i ? "," : "", ids[i], slots[i]);
    if (w < n) w += (size_t)snprintf(out + w, n - w, "}");
    return (int)w;
}

/* load one layout of a game; 1 = it exists */
int dsr_load_slot(const char *base, int slot, dsr_profile_t *out, char *used, size_t used_n) {
    static char buf[4096];
    char id[48]; dsr_slot_id(base, slot, id, sizeof(id));
    dsr_identity(out);
    if (slot < 1 || dsr_read_text(id, buf, sizeof(buf)) < 0) return 0;
    dsr_parse(buf, out);
    if (used && used_n) snprintf(used, used_n, "%s", id);
    return 1;
}

/* the game whose layouts (and player file) apply to a title: itself if it has layouts, else All games */
void dsr_layout_base(const char *title, char *out, size_t n) {
    snprintf(out, n, "%s", title && title[0] && dsr_layout_count(title) > 0 ? title : "default");
}

/* co-op shortcut: the next choice for one player, normal → layouts that exist → normal.
 * Returns the new slot (0 normal), or -1. */
int dsr_players_cycle(const char *base, uint32_t user) {
    uint32_t ids[16]; int slots[16];
    int c = dsr_players_load(base, ids, slots, 16);
    if (c < 0) return -1;
    int at = -1;
    for (int i = 0; i < c; i++) if (ids[i] == user) at = i;
    if (at < 0) { if (c >= 16) return -1; at = c++; ids[at] = user; slots[at] = 0; }
    char id[48]; int cur = slots[at], next = 0;
    for (int k = 1; k <= DSR_SLOTS; k++) {
        int s = cur + k; if (s > DSR_SLOTS) break;
        dsr_slot_id(base, s, id, sizeof(id));
        if (dsr_exists(id)) { next = s; break; }
    }
    slots[at] = next;
    if (dsr_players_save(base, ids, slots, c) != 0) return -1;
    return next;
}
