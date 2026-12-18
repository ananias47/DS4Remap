/* tile.c — home screen icon that opens the DS5Remap portal.
 * Approach from kvnhrt/ps5-browser-app and MNeroba/SteamController-PS5 (both GPL-3.0):
 * a title with only param.json (deeplinkUri) and icon0.png, registered with
 * sceAppInstUtilAppInstallTitleDir. Symbols resolve by NID first, then by name. */
#include "tile.h"
#include "version.h"
#include "lang.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __PROSPERO__
#include <ps5/kernel.h>
#endif

void ghostpad_status_log(const char *fmt, ...);
#define LOG(...) ghostpad_status_log("[DS] " __VA_ARGS__)

#define APP_DIR   "/user/app/" TILE_ID
#define SYS_DIR   APP_DIR "/sce_sys"
#define PARAM     SYS_DIR "/param.json"
#define ICON      SYS_DIR "/icon0.png"
#define MARKER    "/data/ghostpad/tile_registered"
#define OWN_TAG   "DS5REMAPPORTAL01"            /* in contentId: proves the folder is ours */

#define NID_INIT  "540lotO7oHE"
#define NID_TERM  "kLLazhNh6d4"
#define NID_TITLE "Wudg3Xe3heE"
#define NID_ALL   "+scQA5stvjs"

#ifndef TILE_TEST
__asm__(".section .rodata\n.global tile_icon\n.global tile_icon_end\n.align 16\n"
        "tile_icon:\n.incbin \"assets/icon0.png\"\ntile_icon_end:\n.previous\n");
extern const uint8_t tile_icon[], tile_icon_end[];
#define ICON_DATA tile_icon
#define ICON_SIZE ((size_t)(tile_icon_end - tile_icon))
#else
extern const uint8_t tile_test_icon[]; extern const size_t tile_test_icon_size;
#define ICON_DATA tile_test_icon
#define ICON_SIZE tile_test_icon_size
const char *tile_test_root = "";
#endif

static const char k_param[] =
"{\n"
"  \"ageLevel\": {\"US\": 0, \"default\": 0},\n"
"  \"applicationCategoryType\": 65536,\n"
"  \"applicationDrmType\": \"free\",\n"
"  \"attribute\": 0,\n"
"  \"attribute2\": 0,\n"
"  \"attribute3\": 0,\n"
"  \"conceptId\": \"0\",\n"
"  \"contentBadgeType\": 2,\n"
"  \"contentId\": \"IV9999-" TILE_ID "_00-" OWN_TAG "\",\n"
"  \"contentVersion\": \"01.000.000\",\n"
"  \"deeplinkUri\": \"" TILE_URL "\",\n"
"  \"localizedParameters\": {\n"
"    \"defaultLanguage\": \"en-US\",\n"
"    \"en-US\": {\"titleName\": \"DS5Remap\"}\n"
"  },\n"
"  \"masterVersion\": \"01.00\",\n"
"  \"requiredSystemSoftwareVersion\": \"0x0000000000000000\",\n"
"  \"sdkVersion\": \"0x0000000000000000\",\n"
"  \"titleId\": \"" TILE_ID "\"\n"
"}\n";

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int  g_state = 1;
static char g_msg[200] = "Not tried yet.";

static void set_last(int st, char *msg, size_t n, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
#include <stdarg.h>
static void set_last(int st, char *msg, size_t n, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vsnprintf(g_msg, sizeof(g_msg), fmt, ap); va_end(ap);
    g_state = st;
    if (msg && n) snprintf(msg, n, "%s", g_msg);
    LOG("tile: %s\n", g_msg);
}

#ifdef TILE_TEST
static char tp_buf[4][512]; static int tp_i;
static const char *P(const char *p) { char *b = tp_buf[tp_i++ & 3]; snprintf(b, 512, "%s%s", tile_test_root, p); return b; }
#else
#define P(p) (p)
#endif

/* file equals the given bytes? 1 yes, 0 no / missing */
static int same(const char *path, const void *data, size_t size) {
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || (size_t)st.st_size != size) return 0;
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    int eq = 1; uint8_t buf[4096]; size_t off = 0;
    while (off < size) {
        size_t want = size - off > sizeof(buf) ? sizeof(buf) : size - off;
        if (fread(buf, 1, want, f) != want || memcmp(buf, (const uint8_t *)data + off, want)) { eq = 0; break; }
        off += want;
    }
    fclose(f);
    return eq;
}

/* the title folder is ours (or empty): 1 ours/absent, 0 someone else's */
static int folder_is_ours(void) {
    struct stat st;
    if (lstat(P(APP_DIR), &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return 0;
    if (lstat(P(PARAM), &st) != 0) {
        if (errno != ENOENT) return 0;
        return lstat(P(SYS_DIR), &st) != 0 || S_ISDIR(st.st_mode);   /* folder without metadata yet */
    }
    if (!S_ISREG(st.st_mode) || st.st_size > 8192) return 0;
    char buf[8193]; FILE *f = fopen(P(PARAM), "rb"); if (!f) return 0;
    size_t r = fread(buf, 1, sizeof(buf) - 1, f); fclose(f); buf[r] = 0;
    return strstr(buf, OWN_TAG) != NULL;
}

static int write_file(const char *path, const void *data, size_t size) {
    if (same(path, data, size)) return 0;
    char tmp[256]; snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) return -1;
    const uint8_t *p = data; size_t left = size;
    while (left) { ssize_t w = write(fd, p, left); if (w <= 0) { close(fd); unlink(tmp); return -1; } p += w; left -= (size_t)w; }
    if (fsync(fd) != 0 || close(fd) != 0) { unlink(tmp); return -1; }
    if (rename(tmp, path) != 0) { unlink(tmp); return -1; }
    return 0;
}

static int marker_ok(void) {
    char buf[64] = ""; FILE *f = fopen(P(MARKER), "r"); if (!f) return 0;
    size_t r = fread(buf, 1, sizeof(buf) - 1, f); fclose(f); buf[r] = 0;
    char want[64]; snprintf(want, sizeof(want), "%zu:%zu\n", sizeof(k_param) - 1, ICON_SIZE);
    return !strcmp(buf, want);
}
static void marker_write(void) {
    FILE *f = fopen(P(MARKER), "w"); if (!f) return;
    fprintf(f, "%zu:%zu\n", sizeof(k_param) - 1, ICON_SIZE); fclose(f);
}

int tile_installed(void) {
    return marker_ok() && same(P(PARAM), k_param, sizeof(k_param) - 1) && same(P(ICON), ICON_DATA, ICON_SIZE);
}

/* ── installer ABI ── */
typedef int32_t (*fn_void)(void);
typedef int32_t (*fn_title)(const char *, const char *, void *);
typedef int32_t (*fn_all)(void *);

#ifndef TILE_TEST
static void *resolve(void *mod, const char *nid, const char *name) {
#ifdef __PROSPERO__
    uint32_t h = 0;
    if (kernel_dynlib_handle(-1, "libSceAppInstUtil.sprx", &h) == 0) {
        intptr_t a = kernel_dynlib_resolve(-1, h, nid);
        if (a) return (void *)a;
    }
#else
    (void)nid;
#endif
    return mod ? dlsym(mod, name) : NULL;
}
#else
void *tile_test_resolve(const char *nid);
static void *resolve(void *mod, const char *nid, const char *name) { (void)mod; (void)name; return tile_test_resolve(nid); }
#endif

int tile_install(int allow_global, char *msg, size_t n) {
    pthread_mutex_lock(&g_lock);
    int rc;

    if (tile_installed()) { set_last(TILE_DONE, msg, n, "The icon is already on the home screen (Media)."); rc = TILE_DONE; goto out; }
    if (!folder_is_ours()) {
        set_last(TILE_FOREIGN, msg, n, "Another app already uses %s; nothing was changed.", TILE_ID);
        rc = TILE_FOREIGN; goto out;
    }

#ifndef TILE_TEST
    void *mod = dlopen("libSceAppInstUtil.sprx", RTLD_NOW | RTLD_LOCAL);
#else
    void *mod = NULL;
#endif
    fn_void  init  = (fn_void) resolve(mod, NID_INIT,  "sceAppInstUtilInitialize");
    fn_void  term  = (fn_void) resolve(mod, NID_TERM,  "sceAppInstUtilTerminate");
    fn_title title = (fn_title)resolve(mod, NID_TITLE, "sceAppInstUtilAppInstallTitleDir");
    fn_all   all   = NULL;
    if (!init || !term) {
        set_last(TILE_FAILED, msg, n, "The console's app installer is not available; nothing was changed.");
        rc = TILE_FAILED; goto close_mod;
    }
    if (!title) {
        if (!allow_global) {
            set_last(TILE_NEEDS_GLOBAL, msg, n, "This firmware lacks the per-app installer. Confirm in the portal (Help) to use the system-wide one.");
            rc = TILE_NEEDS_GLOBAL; goto close_mod;
        }
        all = (fn_all)resolve(mod, NID_ALL, "sceAppInstUtilAppInstallAll");
        if (!all) { set_last(TILE_FAILED, msg, n, "No app installer found on this firmware; nothing was changed."); rc = TILE_FAILED; goto close_mod; }
    }

    int32_t e = init();
    if (e) { set_last(TILE_FAILED, msg, n, "App installer start failed (0x%08x); nothing was changed.", (unsigned)e); rc = TILE_FAILED; goto close_mod; }

    if ((mkdir(P(APP_DIR), 0755) && errno != EEXIST) || (mkdir(P(SYS_DIR), 0755) && errno != EEXIST)) {
        set_last(TILE_FAILED, msg, n, "Could not create the icon folder (errno %d).", errno);
        rc = TILE_FAILED; term(); goto close_mod;
    }
    if (write_file(P(PARAM), k_param, sizeof(k_param) - 1) || write_file(P(ICON), ICON_DATA, ICON_SIZE)) {
        set_last(TILE_FAILED, msg, n, "Could not write the icon files (errno %d).", errno);
        rc = TILE_FAILED; term(); goto close_mod;
    }
    e = title ? title(TILE_ID, P("/user/app/"), NULL) : all(NULL);
    term();
    if (e) {
        set_last(TILE_FAILED, msg, n, "The console refused the icon (0x%08x). Files kept; you can retry.", (unsigned)e);
        rc = TILE_FAILED; goto close_mod;
    }
    marker_write();
    set_last(TILE_DONE, msg, n, "Icon added: Media -> DS5Remap%s.", title ? "" : " (system-wide installer used)");
    rc = TILE_DONE;

close_mod:
#ifndef TILE_TEST
    if (mod) dlclose(mod);
#endif
out:
    pthread_mutex_unlock(&g_lock);
    return rc;
}

int tile_last(char *msg, size_t n) {
    pthread_mutex_lock(&g_lock);
    int st = g_state;
    if (st == 1 && tile_installed()) { st = TILE_DONE; snprintf(msg, n, "The icon is on the home screen (Media)."); }
    else snprintf(msg, n, "%s", g_msg);
    pthread_mutex_unlock(&g_lock);
    return st;
}

#ifndef TILE_TEST
static void (*g_notify)(const char *);
static void *auto_thread(void *arg) {
    (void)arg;
    sleep(6);                                        /* let the start-up message show first */
    if (tile_installed()) { LOG("tile: already installed\n"); return NULL; }
    char m[200];
    int r = tile_install(1, m, sizeof(m));          /* default: add it, with the system-wide installer if needed */
    if (g_notify) {
        char t[260];
        if (r == TILE_DONE) snprintf(t, sizeof(t), "%s", TR("DS5Remap icon added to the home screen.\nFind it in Media.",
                                                            "Το εικονίδιο DS5Remap μπήκε στην αρχική οθόνη.\nΘα το βρεις στα Πολυμέσα (Media)."));
        else snprintf(t, sizeof(t), TR("DS5Remap icon not added:\n%s", "Το εικονίδιο DS5Remap δεν προστέθηκε:\n%s"), m);
        g_notify(t);
    }
    return NULL;
}
void tile_auto_start(void (*notify)(const char *)) {
    g_notify = notify;
    pthread_t t;
    if (pthread_create(&t, NULL, auto_thread, NULL) == 0) pthread_detach(t);
}
#endif
