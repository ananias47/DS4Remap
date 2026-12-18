/* game_title.c — which game is running right now. */
#include "game_title.h"
#include "ds_remap.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void ghostpad_status_log(const char *fmt, ...);
#define LOG(...) ghostpad_status_log("[DS] " __VA_ARGS__)

int sceLncUtilGetAppIdOfRunningBigApp(void);
int sceLncUtilGetAppTitleId(uint32_t app_id, char *title_id);

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_title[GT_ID_MAX + 1] = "", g_name[GC_GAME_NAME_MAX] = "";

static void current_title(char *out) {
    out[0] = 0;
    int app = sceLncUtilGetAppIdOfRunningBigApp();
    if (app <= 0) return;
    char tid[32]; memset(tid, 0, sizeof(tid));
    if (sceLncUtilGetAppTitleId((uint32_t)app, tid) != 0) return;
    tid[sizeof(tid) - 1] = 0;
    if (dsr_valid_id(tid)) strcpy(out, tid);
}

static void *watch_thread(void *arg) {
    (void)arg;
    for (;;) {
        char t[GT_ID_MAX + 1];
        current_title(t);
        pthread_mutex_lock(&g_lock);
        int changed = strcmp(t, g_title) != 0;
        if (changed) strcpy(g_title, t);
        pthread_mutex_unlock(&g_lock);
        if (changed) {
            char nm[GC_GAME_NAME_MAX] = "";
            if (t[0]) gc_game_name(t, nm, sizeof(nm));
            pthread_mutex_lock(&g_lock);
            snprintf(g_name, sizeof(g_name), "%s", nm);
            pthread_mutex_unlock(&g_lock);
            LOG("running title '%s' (%s)\n", t[0] ? t : "(none)", nm);
        }
        sleep(2);
    }
    return NULL;
}

void game_title_start(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, watch_thread, NULL) == 0) pthread_detach(t);
}

void game_title_get(char *title, char *name, size_t name_n) {
    pthread_mutex_lock(&g_lock);
    strcpy(title, g_title);
    if (name && name_n) snprintf(name, name_n, "%s", g_name);
    pthread_mutex_unlock(&g_lock);
}
