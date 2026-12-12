/* DC99 Web: VMU downloads - game saves and VMU games from web pages, the way Dream Passport did it.
 *
 *   .VMI  the small "info" file Dream Passport used: names the .VMS beside it, the name to give it on the VMU,
 *         its description and whether it is a VMU game. The usual way saves were offered on Dreamcast sites.
 *   .VMS  the file itself (when linked on its own, its VMU name comes from the address).
 *   .DCI  a save copied off a VMU by a PC tool (Nexus / DC save archives): a VMU directory entry + the data.
 *
 * The download happens on the main thread with the page loader idle (one network connection), after a frame showing
 * "Downloading..." is on screen; then a page asks which VMU to save it to. */
#include <kos.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <dc/vmufs.h>
#include <dc/maple.h>
#include "../net/ps_http.h"
#include "../net/ps_url.h"
#include "dc99_vmu.h"

static uint8_t *g_data; static int g_len; static char g_name[13]; static char g_desc[64]; static int g_game;

static const char *ext_of(const char *url)
{
    static char e[5]; const char *q = strchr(url, '?'), *end = q ? q : url + strlen(url), *dot = end;
    while(dot > url && *dot != '.' && *dot != '/') dot--;
    e[0] = 0; if(*dot != '.' || end - dot > 4) return e;
    { int i; for(i = 0; dot + 1 + i < end && i < 3; i++) e[i] = (char)tolower((unsigned char)dot[1 + i]); e[i] = 0; }
    return e;
}
int dc99_vmu_is_download(const char *url)
{
    const char *e = ext_of(url);
    return !strcmp(e, "vmi") || !strcmp(e, "vms") || !strcmp(e, "dci");
}

static int fetch(const char *url, uint8_t **out, int *len, char *err, size_t errmax)
{
    ps_url u; ps_http_response r; ps_http_result rc;
    if(ps_url_parse(&u, url) != 0) { snprintf(err, errmax, "That address doesn't look right."); return -1; }
    rc = ps_http_get(&u, &r);
    if(rc != PS_HTTP_OK) { snprintf(err, errmax, "%s", ps_http_strerror(rc)); return -1; }
    if(r.status != 200 || !r.body) { snprintf(err, errmax, "The site answered with error %d.", r.status); ps_http_response_free(&r); return -1; }
    *out = (uint8_t *)r.body; *len = (int)r.body_len; r.body = NULL; ps_http_response_free(&r);
    return 0;
}
static void clean_name(char *s)   /* VMU file names: upper-case letters, digits and _ */
{
    for(; *s; s++) { unsigned char c = (unsigned char)toupper((unsigned char)*s); *s = (char)((isalnum(c) || c == '_' || c == '-') ? c : '_'); }
}

void dc99_vmu_cancel(void) { free(g_data); g_data = NULL; g_len = 0; }

static void html_text(char *out, size_t max, const char *s)   /* (only plain characters into the page) */
{
    size_t o = 0; for(; *s && o + 7 < max; s++) { unsigned char c = (unsigned char)*s;
        if(c == '<') { memcpy(out + o, "&lt;", 4); o += 4; } else if(c == '&') { memcpy(out + o, "&amp;", 5); o += 5; }
        else if(c >= 32 && c < 127) out[o++] = (char)c; }
    out[o] = 0;
}

int dc99_vmu_prepare(const char *url, const char *head, char *page, size_t max)
{
    char err[96] = ""; const char *e = ext_of(url); uint8_t *d = NULL; int n = 0, i, nv = 0;
    dc99_vmu_cancel(); g_name[0] = 0; g_desc[0] = 0; g_game = 0;
    if(!strcmp(e, "vmi")) {
        char res[9], vms[PS_URL_MAX]; ps_url base, full;
        if(fetch(url, &d, &n, err, sizeof err) < 0) goto fail;
        if(n < 0x6C) { snprintf(err, sizeof err, "That .VMI file is too short."); free(d); goto fail; }
        memcpy(res, d + 0x50, 8); res[8] = 0; for(i = 7; i >= 0 && (res[i] == ' ' || !res[i]); i--) res[i] = 0;
        memcpy(g_name, d + 0x58, 12); g_name[12] = 0; for(i = 11; i >= 0 && (g_name[i] == ' ' || !g_name[i]); i--) g_name[i] = 0;
        memcpy(g_desc, d + 0x04, 32); g_desc[32] = 0;
        g_game = (d[0x64] & 2) != 0;
        free(d); d = NULL;
        {   char ref[16]; snprintf(ref, sizeof ref, "%s.VMS", res);
            if(ps_url_parse(&base, url) != 0 || ps_url_resolve(&full, &base, ref) != 0 || ps_url_format(&full, vms, sizeof vms) < 0) { snprintf(err, sizeof err, "Could not find the .VMS file."); goto fail; }
            if(fetch(vms, &d, &n, err, sizeof err) < 0) {   /* (some sites used a lower-case name) */
                char low[16]; int k; for(k = 0; ref[k]; k++) low[k] = (char)tolower((unsigned char)ref[k]); low[k] = 0;
                if(ps_url_resolve(&full, &base, low) != 0 || ps_url_format(&full, vms, sizeof vms) < 0 || fetch(vms, &d, &n, err, sizeof err) < 0) goto fail; }
        }
        g_data = d; g_len = n;
    } else if(!strcmp(e, "dci")) {
        if(fetch(url, &d, &n, err, sizeof err) < 0) goto fail;
        if(n < 32 + 512) { snprintf(err, sizeof err, "That .DCI file is too short."); free(d); goto fail; }
        g_game = d[0] == 0xCC;
        memcpy(g_name, d + 4, 12); g_name[12] = 0; for(i = 11; i >= 0 && (g_name[i] == ' ' || !g_name[i]); i--) g_name[i] = 0;
        {   int blocks = d[0x18] | (d[0x19] << 8), len = blocks * 512; uint8_t *v;
            if(blocks <= 0 || 32 + len > n) { snprintf(err, sizeof err, "That .DCI file is damaged."); free(d); goto fail; }
            v = malloc(len); if(!v) { free(d); snprintf(err, sizeof err, "Out of memory."); goto fail; }
            for(i = 0; i < len; i += 4) { v[i] = d[32 + i + 3]; v[i + 1] = d[32 + i + 2]; v[i + 2] = d[32 + i + 1]; v[i + 3] = d[32 + i]; }   /* DCI stores each 4 bytes back to front */
            free(d); g_data = v; g_len = len; }
        snprintf(g_desc, sizeof g_desc, "%s", g_name);
    } else {   /* a .VMS on its own: its name comes from the address */
        const char *q = strchr(url, '?'), *end = q ? q : url + strlen(url), *s = end;
        if(fetch(url, &d, &n, err, sizeof err) < 0) goto fail;
        while(s > url && s[-1] != '/') s--;
        snprintf(g_name, sizeof g_name, "%.*s", (int)((end - s) - 4 > 12 ? 12 : (end - s) - 4), s);
        g_data = d; g_len = n; snprintf(g_desc, sizeof g_desc, "%s", g_name);
    }
    clean_name(g_name);
    if(!g_name[0]) strcpy(g_name, "DOWNLOAD");
    {   char dsc[96], nm[32]; size_t o; int blocks = (g_len + 511) / 512;
        html_text(dsc, sizeof dsc, g_desc); html_text(nm, sizeof nm, g_name);
        o = (size_t)snprintf(page, max, "%s<div class='card'><h1>Save to your VMU?</h1><p><b style='color:#ece8e1'>%s</b></p><p>%s - %d block%s%s</p><p>",
                             head, dsc[0] ? dsc : nm, nm, blocks, blocks == 1 ? "" : "s", g_game ? " - VMU game" : "");
        for(i = 0; i < 8 && o + 160 < max; i++) {
            maple_device_t *v = maple_enum_type(i, MAPLE_FUNC_MEMCARD); int fr; void *x = NULL; int xs = 0, have;
            if(!v) break;
            fr = vmufs_free_blocks(v); have = vmufs_read(v, g_name, &x, &xs) == 0; free(x);
            o += (size_t)snprintf(page + o, max - o, "<a class='btn' href='dc99:vmusave%d'>Save to VMU %c%d</a> <span>(%d free%s)</span><br><br>",
                                  i, 'A' + v->port, v->unit, fr, have ? ", replaces the copy there" : "");
            nv++;
        }
        if(!nv) o += (size_t)snprintf(page + o, max - o, "No VMU found - plug one into a controller and try again.<br><br>");
        snprintf(page + o, max - o, "<a href='dc99:vmucancel'>Cancel</a></p></div></body></html>");
    }
    return 0;
fail:
    snprintf(page, max, "%s<div class='card'><h1>Could not download this file</h1><p>%s</p><p><a href='dc99:vmucancel'>Back</a></p></div></body></html>", head, err);
    return -1;
}

int dc99_vmu_save(int which, const char *head, char *page, size_t max)
{
    maple_device_t *v = maple_enum_type(which, MAPLE_FUNC_MEMCARD); int rc;
    if(!g_data || !v) { snprintf(page, max, "%s<div class='card'><h1>Nothing to save</h1><p><a href='dc99:vmucancel'>Back</a></p></div></body></html>", head); return -1; }
    rc = vmufs_write(v, g_name, g_data, g_len, VMUFS_OVERWRITE | (g_game ? VMUFS_VMUGAME : 0));
    if(rc == 0) snprintf(page, max, "%s<div class='card'><h1>Saved!</h1><p>%s is on VMU %c%d.</p><p><a class='btn' href='dc99:vmucancel'>Back to the page</a></p></div></body></html>", head, g_name, 'A' + v->port, v->unit);
    else snprintf(page, max, "%s<div class='card'><h1>Could not save</h1><p>The VMU may be full (%d blocks free, this needs %d).</p><p><a href='dc99:vmucancel'>Back</a></p></div></body></html>", head, vmufs_free_blocks(v), (g_len + 511) / 512);
    if(rc == 0) dc99_vmu_cancel();
    return rc;
}
