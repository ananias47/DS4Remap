/* DS5Remap for PS4 — portal payload (ELF). Serves the same portal as the PS5 version on port 8090
 * and installs the in-game GoldHEN plugin (embedded) into /data/GoldHEN. by ANANIAS47 — GPL-3.0-or-later. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <sys/stat.h>
#include "webui.h"
#include "version.h"
#include "netinfo.h"
#include "lang.h"
#include "game_hooks.h"
void ds_inject_start(void);
void ds_plug_start(void);

const char *ds_platform = "ps4";

#ifndef LOG_DIR
#define LOG_DIR  "/data/ghostpad"
#endif
#define LOG_PATH LOG_DIR "/gc_status.log"
#define PID_PATH LOG_DIR "/ps4_portal.pid"
#ifndef GH_DIR
#define GH_DIR   "/data/GoldHEN"
#endif
#ifndef NX_DIR
#define NX_DIR   "/data/nexHEN"
#endif

/* the plugin, built by ps4/plugin and embedded at link time */
__asm__(".section .rodata\n.global prx_data\n.global prx_end\n.align 16\nprx_data:\n.incbin \"" PRX_FILE "\"\nprx_end:\n.previous\n");
extern const uint8_t prx_data[], prx_end[];
#ifdef PRX_NX_FILE   /* nexHEN copy: starts at once (the GoldHEN one waits 30 s, see the plugin) */
__asm__(".section .rodata\n.global prx_nx_data\n.global prx_nx_end\n.align 16\nprx_nx_data:\n.incbin \"" PRX_NX_FILE "\"\nprx_nx_end:\n.previous\n");
extern const uint8_t prx_nx_data[], prx_nx_end[];
#else
#define prx_nx_data prx_data
#define prx_nx_end prx_end
#endif

static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_log_fd = -1;

void ghostpad_status_log(const char *fmt, ...) {
    char buf[480]; va_list ap;
    va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    pthread_mutex_lock(&g_log_lock);
    if (g_log_fd >= 0) {
        size_t n = strnlen(buf, sizeof(buf));
        if (write(g_log_fd, buf, n) < 0) {}
        if (n && buf[n - 1] != '\n' && write(g_log_fd, "\n", 1) < 0) {}
    }
    pthread_mutex_unlock(&g_log_lock);
}
#define LOG(...) ghostpad_status_log("[DS] " __VA_ARGS__)

/* PS4 notification (layout as in GoldHEN's plugin_common / OpenOrbis) */
typedef struct {
    int type, reqId, priority, msgId, targetId, userId, unk1, unk2, appId, errorNum, unk3;
    unsigned char useIconImageUri;
    char message[1024];
    char iconUri[1024];
    char unk[1024];
} NotifyRequest;
int sceKernelSendNotificationRequest(int dev, NotifyRequest *req, size_t size, int blocking);
void ds_notify(const char *m) {
    NotifyRequest r; memset(&r, 0, sizeof(r));
    r.type = 0; r.targetId = -1; r.useIconImageUri = 1;
    ds_brand(m, r.message, sizeof(r.message));
    snprintf(r.iconUri, sizeof(r.iconUri), "%s", "cxml://psnotification/tex_icon_system");
    sceKernelSendNotificationRequest(0, &r, sizeof(r), 0);
}

static int same_file(const char *path, const uint8_t *d, size_t n) {
    struct stat st; if (stat(path, &st) != 0 || (size_t)st.st_size != n) return 0;
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    uint8_t b[4096]; size_t off = 0; int eq = 1;
    while (off < n) { size_t k = n - off > sizeof(b) ? sizeof(b) : n - off;
        if (fread(b, 1, k, f) != k || memcmp(b, d + off, k)) { eq = 0; break; } off += k; }
    fclose(f); return eq;
}

static char *find_section(char *ini, const char *sec) {
    for (char *p = strstr(ini, sec); p; p = strstr(p + 1, sec))
        if (p == ini || p[-1] == '\n') return p;
    return NULL;
}

/* copy the plugin into one HEN's folder and list it in that HEN's plugins.ini, under the
 * all-games section. GoldHEN: [default] + path. nexHEN: [DEFAULT] + path?autoload.
 * Returns 0 nothing to do, 1 installed/updated, -1 failed. plugins.ini is backed up once. */
#ifndef PRX_NAME
#define PRX_NAME "ds4remap.prx"
#endif
/* the plugin used to be called ds5remap.prx: take it and its plugins.ini line away, so the
 * game does not get the plugin twice */
static void drop_old_plugin(const char *dir) {
    char old[160], ini_p[160];
    snprintf(old, sizeof(old), "%s/plugins/ds5remap.prx", dir);
    snprintf(ini_p, sizeof(ini_p), "%s/plugins.ini", dir);
    unlink(old);
    static char ini[65536], out[65536];
    FILE *f = fopen(ini_p, "r"); if (!f) return;
    size_t len = fread(ini, 1, sizeof(ini) - 1, f); fclose(f); ini[len] = 0;
    if (!strstr(ini, "/plugins/ds5remap.prx")) return;
    size_t w = 0;
    for (char *l = ini; *l;) {
        char *e = strchr(l, '\n'); size_t k = e ? (size_t)(e - l) + 1 : strlen(l);
        char save = l[k - (e ? 1 : 0)]; l[k - (e ? 1 : 0)] = 0;          /* look at this line only */
        int old_line = strstr(l, "/plugins/ds5remap.prx") != NULL;
        l[k - (e ? 1 : 0)] = save;
        if (!old_line) { memcpy(out + w, l, k); w += k; }
        l += k;
    }
    FILE *o = fopen(ini_p, "w"); if (!o) return;
    fwrite(out, 1, w, o); fclose(o);
    LOG("removed the old ds5remap.prx from %s\n", dir);
}

static int install_one(const char *dir, const char *sec, int autoload, const uint8_t *data, const uint8_t *end, char *why, size_t wn) {
    drop_old_plugin(dir);
    size_t n = (size_t)(end - data);
    char prx[160], tmp[176], ini_p[160], line[192];
    snprintf(prx, sizeof(prx), "%s/plugins/" PRX_NAME, dir);
    snprintf(ini_p, sizeof(ini_p), "%s/plugins.ini", dir);
    snprintf(line, sizeof(line), "%s%s", prx, autoload ? "?autoload" : "");
    int changed = 0;
    mkdir(dir, 0777);
    { char d[170]; snprintf(d, sizeof(d), "%s/plugins", dir); mkdir(d, 0777); }
    if (!same_file(prx, data, n)) {
        snprintf(tmp, sizeof(tmp), "%s.tmp", prx);
        FILE *f = fopen(tmp, "wb");
        if (!f || fwrite(data, 1, n, f) != n) { if (f) fclose(f); snprintf(why, wn, "cannot write %s", prx); return -1; }
        fclose(f);
        if (rename(tmp, prx) != 0) { snprintf(why, wn, "cannot replace %s", prx); return -1; }
        changed = 1;
    }
    chmod(prx, 0777);                       /* the game (not root) must be able to read it */
    static char ini[65536]; size_t len = 0;
    FILE *f = fopen(ini_p, "r");
    if (f) { len = fread(ini, 1, sizeof(ini) - 1, f); fclose(f); }
    ini[len] = 0;
    char *have = strstr(ini, prx);
    if (have && (!autoload || !strncmp(have + strlen(prx), "?autoload", 9))) return changed;

    struct stat st; char bak[180];
    snprintf(bak, sizeof(bak), "%s.ds4remap.bak", ini_p);
    if (len && stat(bak, &st) != 0) { FILE *b = fopen(bak, "w"); if (b) { fwrite(ini, 1, len, b); fclose(b); } }
    static char out[66000]; size_t w = 0;
    if (have) {                                                      /* listed without ?autoload: add it */
        size_t head = (size_t)(have - ini) + strlen(prx);
        memcpy(out, ini, head); w = head;
        w += (size_t)snprintf(out + w, sizeof(out) - w, "?autoload");
        memcpy(out + w, ini + head, len - head); w += len - head;
    } else {
        char *secp = find_section(ini, sec);             /* exact, at a line start (not in a ; comment) */
        if (secp) {                                                  /* add right under the section */
            char *eol = strchr(secp, '\n');
            size_t head = eol ? (size_t)(eol - ini) + 1 : len;
            memcpy(out, ini, head); w = head;
            if (!eol) out[w++] = '\n';
            w += (size_t)snprintf(out + w, sizeof(out) - w, "%s\n", line);
            memcpy(out + w, ini + head, len - head); w += len - head;
        } else {
            memcpy(out, ini, len); w = len;
            if (w && out[w - 1] != '\n') out[w++] = '\n';
            w += (size_t)snprintf(out + w, sizeof(out) - w, "%s\n%s\n", sec, line);
        }
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", ini_p);
    FILE *o = fopen(tmp, "w");
    if (!o || fwrite(out, 1, w, o) != w) { if (o) fclose(o); snprintf(why, wn, "cannot write %s", ini_p); return -1; }
    fclose(o);
    if (rename(tmp, ini_p) != 0) { snprintf(why, wn, "cannot replace %s", ini_p); return -1; }
    return 1;
}

static int dir_exists(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }

/* install for every HEN that is on the console (nexHEN and/or GoldHEN); none found: both */
static int install_plugin(char *why, size_t wn) {
    int nx = dir_exists(NX_DIR), gh = dir_exists(GH_DIR), res = 0;
    if (!nx && !gh) nx = gh = 1;
    if (nx) { int r = install_one(NX_DIR, "[DEFAULT]", 1, prx_nx_data, prx_nx_end, why, wn); LOG("nexHEN plugin install: %d %s\n", r, why); if (r) res = r < 0 ? -1 : (res < 0 ? res : 1); }
    if (gh) { char w2[160] = ""; int r = install_one(GH_DIR, "[default]", 0, prx_data, prx_end, w2, sizeof(w2)); LOG("GoldHEN plugin install: %d %s\n", r, w2);
              if (r < 0 && !nx) { snprintf(why, wn, "%s", w2); res = -1; } else if (r > 0 && res >= 0) res = 1; }
    return res;
}

int main(void) {
    mkdir(LOG_DIR, 0755);
    rename(LOG_PATH, LOG_PATH ".prev");
    g_log_fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    LOG(APP_NAME " %s (PS4) by %s starting\n", DS5REMAP_VERSION, DS5REMAP_AUTHOR);

    { int pfd = open(PID_PATH, O_RDONLY);                               /* stop an earlier copy */
      if (pfd >= 0) { char pb[16] = {0}; if (read(pfd, pb, 15) < 0) pb[0] = 0; close(pfd);
          pid_t old = (pid_t)atoi(pb); if (old > 0 && old != getpid()) { kill(old, SIGTERM); usleep(600000); } }
      int p2 = open(PID_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0600);
      if (p2 >= 0) { char pb[16]; snprintf(pb, sizeof(pb), "%d", getpid()); if (write(p2, pb, strlen(pb)) < 0) {} close(p2); } }

    char why[160] = "";
    int inst = install_plugin(why, sizeof(why));

    game_hooks_start();
    webui_start();
    ds_plug_start();
    ds_inject_start();

    char ip[48] = "";
    for (int i = 0; i < 30 && netinfo_ip(ip, sizeof(ip)) != 0; i++) sleep(1);
    char m[400];
    snprintf(m, sizeof(m), TR("Version %s is running\nPortal: http://%s:%d",
                              "Έκδοση %s - τρέχει\nPortal: http://%s:%d"), DS5REMAP_VERSION, ip[0] ? ip : "<PS4 IP>", WEBUI_PORT);
    if (inst == 1) strncat(m, TR("\nGame plugin installed. Restart your game to use it.",
                                 "\nΤο plugin εγκαταστάθηκε. Ξεκίνα ξανά το παιχνίδι για να ενεργοποιηθεί."), sizeof(m) - strlen(m) - 1);
    if (inst < 0)  { size_t l = strlen(m); snprintf(m + l, sizeof(m) - l, TR("\nCould not install the game plugin: %s", "\nΤο plugin δεν εγκαταστάθηκε: %s"), why); }
    LOG("%s\n", m);
    ds_notify(m);

    for (;;) sleep(60);
    return 0;
}
