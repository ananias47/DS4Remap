/* SPDX-License-Identifier: GPL-3.0-or-later
 * DS5Remap — per-game DualSense button remapping for a jailbroken PS5.
 * Built on PoorDS4's game bridge (ItsBlurf) and the Ghostcontrol / Puckbridge payload layout.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>

#ifdef __PROSPERO__
#include <ps5/kernel.h>
#include <ps5/klog.h>
#endif

#include "game_hooks.h"
#include "game_title.h"
#include "bridge_probe.h"
#include "webui.h"
#include "version.h"
#include "netinfo.h"
#include "tile.h"
#include "lang.h"

const char *ds_platform = "ps5";

#define LOG_DIR  "/data/ghostpad"
#define LOG_PATH "/data/ghostpad/gc_status.log"
#define PID_PATH "/data/ghostpad/gc_main.pid"
#define LOG_MAX  480

static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_log_fd = -1;

static void log_reset(void) {
    pthread_mutex_lock(&g_log_lock);
    if (g_log_fd >= 0) { close(g_log_fd); g_log_fd = -1; }
    mkdir(LOG_DIR, 0755);
    rename(LOG_PATH, LOG_PATH ".prev");      /* keep the previous run (e.g. after a crash) */
    g_log_fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    pthread_mutex_unlock(&g_log_lock);
}

void ghostpad_status_log(const char *fmt, ...) {
    char buf[LOG_MAX]; va_list ap;
    va_start(ap, fmt); vsnprintf(buf, sizeof(buf) - 1, fmt, ap); va_end(ap);
    buf[LOG_MAX - 1] = '\0';
#ifdef __PROSPERO__
    klog_printf("%s", buf);
#endif
    pthread_mutex_lock(&g_log_lock);
    if (g_log_fd >= 0) {
        size_t n = strnlen(buf, sizeof(buf));
        if (write(g_log_fd, buf, n) < 0) { /* ignore */ }
        if (n && buf[n - 1] != '\n' && write(g_log_fd, "\n", 1) < 0) { /* ignore */ }
    }
    pthread_mutex_unlock(&g_log_lock);
}
#define LOG(...) ghostpad_status_log("[DS] " __VA_ARGS__)

extern int32_t sceUserServiceInitialize(void *params);
extern int32_t sceUserServiceGetInitialUser(int32_t *outUserId);
extern int32_t sceUserServiceGetForegroundUser(int32_t *outUserId);
extern int32_t scePadInit(void);
extern int32_t scePadSetProcessPrivilege(int32_t privilege);
extern int32_t sceKernelSendNotificationRequest(int unk0, void *req, size_t size, int unk1);

typedef struct { char _unk[45]; char message[3075]; } NotifyRequest;
void ds_notify(const char *m) {                       /* PS5 on-screen notification */
    NotifyRequest req;
    memset(&req, 0, sizeof(req));
    ds_brand(m, req.message, sizeof(req.message));
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static void elevate_credentials(void) {
#ifdef __PROSPERO__
    pid_t p = getpid();
    uint8_t caps[16]; memset(caps, 0xff, sizeof(caps));
    kernel_set_ucred_authid(p, 0x3800000000010003l);
    kernel_set_ucred_caps(p, caps);
#endif
}

/* start-up message: version + the address to open; waits up to 30 s for the network */
static void *announce_thread(void *arg) {
    (void)arg;
    char ip[48] = "";
    for (int i = 0; i < 30 && netinfo_ip(ip, sizeof(ip)) != 0; i++) sleep(1);
    char m[256];
    if (ip[0]) snprintf(m, sizeof(m), TR("Version %s is running\nPortal: http://%s:%d",
                                         "Έκδοση %s - τρέχει\nPortal: http://%s:%d"), DS5REMAP_VERSION, ip, WEBUI_PORT);
    else       snprintf(m, sizeof(m), TR("Version %s is running\nNo network yet. Portal on port %d",
                                         "Έκδοση %s - τρέχει\nΔεν υπάρχει ακόμα δίκτυο. Portal στη θύρα %d"), DS5REMAP_VERSION, WEBUI_PORT);
    LOG("%s\n", m);
    ds_notify(m);
    return NULL;
}

int main(void) {
    int32_t userId = -1, fgUser = -1;

    log_reset();
    LOG(APP_NAME " %s by %s starting\n", DS5REMAP_VERSION, DS5REMAP_AUTHOR);

    { int pfd = open(PID_PATH, O_RDONLY);             /* stop the previous instance */
      if (pfd >= 0) {
          char pb[16] = {0};
          if (read(pfd, pb, 15) < 0) pb[0] = 0;
          close(pfd);
          pid_t old = (pid_t)atoi(pb);
          if (old > 0 && old != getpid()) { LOG("killing previous pid=%d\n", old); kill(old, SIGTERM); usleep(600000); }
      }
      int pfd2 = open(PID_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0600);
      if (pfd2 >= 0) { char pb[16]; snprintf(pb, sizeof(pb), "%d", getpid()); if (write(pfd2, pb, strlen(pb)) < 0) { /* ignore */ } close(pfd2); }
    }

    sceUserServiceInitialize(NULL);
    sceUserServiceGetInitialUser(&userId);
    sceUserServiceGetForegroundUser(&fgUser);
    int32_t uid = (fgUser > 0) ? fgUser : userId;
    LOG("userId=0x%08x fgUser=0x%08x\n", (uint32_t)userId, (uint32_t)fgUser);

    elevate_credentials();
    LOG("scePadInit: 0x%08x\n", scePadInit());
    LOG("scePadSetProcessPrivilege: 0x%08x\n", scePadSetProcessPrivilege(1));

    game_title_start();
    bridge_probe_start(uid);
    game_hooks_start();
    webui_start();
    { pthread_t t; if (pthread_create(&t, NULL, announce_thread, NULL) == 0) pthread_detach(t); }
    tile_auto_start(ds_notify);

    for (;;) sleep(60);
    return 0;
}
