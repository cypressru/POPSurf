/* POPSurf (DC99 edition): uploading VMU saves from web pages.
 * A page's <input type="file"> opens a list of the saves on every VMU (a page of the menu); the chosen save goes into
 * the form, and the form is sent as multipart/form-data - exactly what a PC browser sends, so a site reads it from
 * PHP's $_FILES like any upload (filename NAME.VMS, the raw VMU file).
 * The body is binary, and the page loader only carries text bodies, so the page hands the real body over here and the
 * loader picks it up when it sees DC99_UPLOAD_BODY. */
#include <kos.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dc/vmufs.h>
#include <dc/maple.h>
#include "dc99_upload.h"

static mutex_t g_mx = MUTEX_INITIALIZER;
static char *g_body; static size_t g_len; static char g_ct[128];

void dc99_upload_set(const char *data, size_t len, const char *ct)
{
    char *b = malloc(len ? len : 1);
    if(!b) return;
    memcpy(b, data, len);
    mutex_lock(&g_mx); free(g_body); g_body = b; g_len = len; snprintf(g_ct, sizeof g_ct, "%s", ct); mutex_unlock(&g_mx);
}
int dc99_upload_take(char **data, size_t *len, char *ct, size_t ctmax)
{
    int ok;
    mutex_lock(&g_mx);
    ok = g_body != NULL;
    if(ok) { *data = g_body; *len = g_len; snprintf(ct, ctmax, "%s", g_ct); g_body = NULL; g_len = 0; }
    mutex_unlock(&g_mx);
    return ok;
}

#define MAXF 200
static struct { maple_device_t *dev; char port; int unit; char name[13]; int blocks; vmu_dir_t de; } g_f[MAXF];
static char  g_lab[MAXF][48];
static const char *g_labp[MAXF];
static int   g_n;

int dc99_vmu_list(void)
{
    int v, i; g_n = 0;
    for(v = 0; v < 8; v++) {
        maple_device_t *d = maple_enum_type(v, MAPLE_FUNC_MEMCARD); vmu_dir_t *dir = NULL; int cnt = 0;
        if(!d) break;
        if(vmufs_readdir(d, &dir, &cnt) != 0 || !dir) continue;
        for(i = 0; i < cnt && g_n < MAXF; i++) {
            if(!dir[i].filetype) continue;
            g_f[g_n].dev = d; g_f[g_n].port = (char)('A' + d->port); g_f[g_n].unit = d->unit;
            memcpy(g_f[g_n].name, dir[i].filename, 12); g_f[g_n].name[12] = 0;
            { int k; for(k = 11; k >= 0 && (g_f[g_n].name[k] == ' ' || !g_f[g_n].name[k]); k--) g_f[g_n].name[k] = 0; }
            g_f[g_n].blocks = dir[i].filesize; g_f[g_n].de = dir[i];
            snprintf(g_lab[g_n], sizeof g_lab[g_n], "%c%d  %s  (%d block%s)", g_f[g_n].port, g_f[g_n].unit, g_f[g_n].name, g_f[g_n].blocks, g_f[g_n].blocks == 1 ? "" : "s");
            g_labp[g_n] = g_lab[g_n]; g_n++;
        }
        free(dir);
    }
    return g_n;
}
const char *const *dc99_vmu_labels(void) { return g_labp; }

static int bcd(uint8_t b) { return (b >> 4) * 10 + (b & 15); }
void dc99_vmu_dpheader(int i, char *out, size_t max)
{
    const vmu_dir_t *d; const vmu_timestamp_t *t;
    if(i < 0 || i >= g_n) { out[0] = 0; return; }
    d = &g_f[i].de; t = &d->timestamp;
    /* tm: YYYYMMDDhhmmss + day of week, Sunday = 0 (the VMU counts from Monday) */
    snprintf(out, max, "filename=%s&fs=%d&bl=%d&tp=%d&fl=%d&of=%d&tm=%02d%02d%02d%02d%02d%02d%02d%d",
             g_f[i].name, d->filesize * 512, d->filesize, d->filetype, d->copyprotect, d->hdroff,
             bcd(t->cent), bcd(t->year), bcd(t->month), bcd(t->day), bcd(t->hour), bcd(t->min), bcd(t->sec), (bcd(t->dow) + 1) % 7);
}

int dc99_vmu_read(int i, char *name, size_t nmax, char **data, size_t *len)
{
    void *buf = NULL; int sz = 0;
    if(i < 0 || i >= g_n) return -1;
    if(vmufs_read(g_f[i].dev, g_f[i].name, &buf, &sz) != 0 || !buf) return -1;
    snprintf(name, nmax, "%s", g_f[i].name); *data = buf; *len = (size_t)sz;
    return 0;
}
