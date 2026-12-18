/* lang.c — English / Greek switch, saved on the console. */
#include "lang.h"
#include "version.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#ifndef DS_LANG_FILE
#define DS_LANG_FILE "/data/ghostpad/ds_lang"
#endif

static int g_el = -1;                  /* -1 = not read yet */

int ds_lang_el(void) {
    if (g_el < 0) {
        char b[8] = ""; FILE *f = fopen(DS_LANG_FILE, "r");
        if (f) { if (!fgets(b, sizeof(b), f)) b[0] = 0; fclose(f); }
        g_el = !strncmp(b, "el", 2);
    }
    return g_el;
}

void ds_lang_set(int el) {
    g_el = el ? 1 : 0;
    mkdir("/data/ghostpad", 0777);
    FILE *f = fopen(DS_LANG_FILE, "w");
    if (f) { fputs(g_el ? "el\n" : "en\n", f); fclose(f); }
}

const char *ds_lang_code(void) { return ds_lang_el() ? "el" : "en"; }

void ds_lang_reload(void) { g_el = -1; }

/* Every console message starts with the line "DS5Remap by ANANIAS47" (DS4Remap on PS4), then
 * the message. A message that already begins with the name ("DS5Remap: Game ...") loses that
 * prefix; one whose first line already says "by ANANIAS47" stays as it is. */
void ds_brand(const char *in, char *out, size_t n) {
    static const char hdr[] = APP_NAME " by " DS5REMAP_AUTHOR;
    if (!n) return;
    const char *nl = strchr(in, '\n');
    size_t fl = nl ? (size_t)(nl - in) : strlen(in);
    for (size_t i = 0; i + sizeof(" by " DS5REMAP_AUTHOR) - 1 <= fl; i++)
        if (!strncmp(in + i, " by " DS5REMAP_AUTHOR, sizeof(" by " DS5REMAP_AUTHOR) - 1)) { snprintf(out, n, "%s", in); return; }
    const char *rest = in;
    size_t al = sizeof(APP_NAME) - 1;
    if (!strncmp(in, APP_NAME, al)) {
        rest = in + al;
        if (!strncmp(rest, ": ", 2)) rest += 2;
        else if (!strncmp(rest, " - ", 3)) rest += 3;
        else if (*rest == ':' || *rest == ' ') rest++;
    }
    snprintf(out, n, "%s\n%s", hdr, rest);
}
