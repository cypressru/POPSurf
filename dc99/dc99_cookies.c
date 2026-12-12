/* DC99 Web: cookies, so sites keep you signed in - and kept on the VMU so you stay signed in after the console is off.
 *
 * What a browser of 2000 did, minus the parts that need JavaScript: Set-Cookie with Domain, Path, Expires, Max-Age,
 * Secure; host-only cookies; deletion by an expiry in the past. Time comes from the server's own Date header (many
 * Dreamcasts have a flat clock battery), kept as an offset from the console clock.
 *
 * The jar is touched by the loader thread (requests) and the main thread (saving), so one mutex guards it.
 * Saving happens on the main thread, a few seconds after the last change, never during a page load. */
#include <kos.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include <dc/vmufs.h>
#include <dc/vmu_pkg.h>
#include <dc/maple.h>
#include "dc99_cookies.h"

#define CK_MAX     64
#define CK_NAME    64
#define CK_VAL     400
#define CK_DOM     64
#define CK_PATH    64
#define CK_FILE    "POPSURFCOOKS"
#define CK_SAVE_MAX 6144   /* 12 VMU blocks at most; the newest cookies win if there are more */

typedef struct {
    char     dom[CK_DOM], path[CK_PATH], name[CK_NAME], val[CK_VAL];
    long     exp;          /* unix time (server clock), 0 = until the browser forgets it (kept: "stay signed in") */
    uint8_t  host_only, secure, used;
    uint32_t seq;          /* newer = larger */
} ck_t;

static ck_t     g_ck[CK_MAX];
static uint32_t g_seq;
static long     g_toff;            /* server time - console time */
static int      g_toff_ok;
static int      g_dirty;
static uint64_t g_dirty_ms;
static mutex_t  g_mx = MUTEX_INITIALIZER;

static long now_server(void) { return (long)time(NULL) + g_toff; }

/* "Sun, 06 Nov 1994 08:49:37 GMT", "Sunday, 06-Nov-94 08:49:37 GMT", "Sun Nov  6 08:49:37 1994" -> unix time, or -1 */
static long days_from_civil(int y, int m, int d) { y -= m <= 2; { long era = (y >= 0 ? y : y - 399) / 400; long yoe = y - era * 400; long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; return era * 146097 + doe - 719468; } }
static long parse_date(const char *s)
{
    static const char *mon = "janfebmaraprmayjunjulaugsepoctnovdec";
    int d = -1, m = -1, y = -1, hh = 0, mm = 0, ss = 0; const char *p = s;
    while(*p) {
        if(isdigit((unsigned char)*p)) {
            int n = 0, len = 0; const char *q = p; while(isdigit((unsigned char)*q)) { n = n * 10 + (*q - '0'); q++; len++; }
            if(*q == ':') { sscanf(p, "%d:%d:%d", &hh, &mm, &ss); while(*p && *p != ' ') p++; continue; }
            if(len >= 3 || (d >= 0 && m >= 0 && y < 0 && len == 2 && n > 31)) y = n; else if(d < 0) d = n; else if(y < 0) y = n;
            p = q; continue;
        }
        if(isalpha((unsigned char)*p)) {
            char w[4] = { 0 }; int i;
            for(i = 0; i < 3 && isalpha((unsigned char)p[i]); i++) w[i] = (char)tolower((unsigned char)p[i]);
            { const char *f = strstr(mon, w); if(i == 3 && f && (f - mon) % 3 == 0 && m < 0) m = (int)(f - mon) / 3 + 1; }
            while(isalpha((unsigned char)*p)) p++; continue;
        }
        p++;
    }
    if(d < 1 || m < 1 || y < 0) return -1;
    if(y < 70) y += 2000; else if(y < 100) y += 1900;
    return days_from_civil(y, m, d) * 86400L + hh * 3600L + mm * 60L + ss;
}

void dc99_cookies_server_date(const char *date)
{
    long t = parse_date(date);
    if(t > 946684800L) { g_toff = t - (long)time(NULL); g_toff_ok = 1; }   /* (after 2000: a real clock) */
}

static int dom_match(const char *host, const ck_t *c)
{
    size_t hl = strlen(host), dl = strlen(c->dom);
    if(!strcasecmp(host, c->dom)) return 1;
    if(c->host_only || hl <= dl) return 0;
    return !strcasecmp(host + hl - dl, c->dom) && host[hl - dl - 1] == '.';
}
static int path_match(const char *path, const char *cp)
{
    size_t n = strlen(cp);
    if(strncmp(path, cp, n)) return 0;
    return cp[n - 1] == '/' || path[n] == 0 || path[n] == '/' || path[n] == '?';
}

/* Whether d is a registry-level name that no site may set a cookie for, so
 * that "Domain=co.uk" cannot plant one cookie on every .co.uk site. The full
 * Public Suffix List is ~250 KB; this covers its common shapes: a bare TLD,
 * <generic word>.<two-letter country> (co.uk, com.au, ne.jp...), and the big
 * shared hosting domains where every subdomain is someone else. */
static int is_public_suffix(const char *d)
{
    static const char *const generic[] = { "co", "com", "net", "org", "edu", "gov", "ac", "ne", "or", "go",
                                           "ltd", "plc", "me", "nom", "sch", "mil", "gob", "gen", "biz", "info", 0 };
    static const char *const hosted[]  = { "github.io", "gitlab.io", "blogspot.com", "appspot.com",
                                           "herokuapp.com", "neocities.org", "netlify.app", "vercel.app",
                                           "pages.dev", "workers.dev", "web.app", "firebaseapp.com",
                                           "azurewebsites.net", "cloudfront.net", "s3.amazonaws.com", 0 };
    const char *dot = strchr(d, '.'), *tld;
    int i;

    if(!dot) return strcasecmp(d, "localhost") != 0;
    for(i = 0; hosted[i]; i++) if(!strcasecmp(d, hosted[i])) return 1;
    if(strchr(dot + 1, '.')) return 0;               /* three or more labels: a registrable name */
    tld = dot + 1;
    if(strlen(tld) != 2) return 0;                   /* e.g. example.com */
    for(i = 0; generic[i]; i++)
        if((size_t)(dot - d) == strlen(generic[i]) && !strncasecmp(d, generic[i], (size_t)(dot - d))) return 1;
    return 0;
}

void dc99_cookies_set(const char *host, const char *path, int secure_origin, const char *line)
{
    ck_t c; const char *p = line, *eq, *semi; long exp = 0; int expired = 0, have_maxage = 0;
    (void)secure_origin;
    memset(&c, 0, sizeof c);
    while(*p == ' ') p++;
    eq = strchr(p, '='); semi = strchr(p, ';');
    if(!eq || (semi && semi < eq) || eq == p) return;
    snprintf(c.name, sizeof c.name, "%.*s", (int)(eq - p), p);
    { const char *v = eq + 1, *e = semi ? semi : v + strlen(v); if((size_t)(e - v) >= sizeof c.val) return; snprintf(c.val, sizeof c.val, "%.*s", (int)(e - v), v); }
    snprintf(c.dom, sizeof c.dom, "%s", host); c.host_only = 1;
    {   /* default path: the directory of the request */
        const char *q = strchr(path, '?'), *ls; size_t n = q ? (size_t)(q - path) : strlen(path); char tmp[CK_PATH];
        snprintf(tmp, sizeof tmp, "%.*s", (int)(n < sizeof tmp ? n : sizeof tmp - 1), path);
        ls = strrchr(tmp, '/'); if(!ls || ls == tmp) strcpy(c.path, "/"); else snprintf(c.path, sizeof c.path, "%.*s", (int)(ls - tmp), tmp);
    }
    while(semi) {
        char k[16], v[160]; const char *a = semi + 1, *ae, *aeq; size_t kl;
        semi = strchr(a, ';'); ae = semi ? semi : a + strlen(a);
        while(a < ae && *a == ' ') a++;
        aeq = memchr(a, '=', (size_t)(ae - a));
        kl = (size_t)((aeq ? aeq : ae) - a); while(kl && a[kl - 1] == ' ') kl--;
        snprintf(k, sizeof k, "%.*s", (int)(kl < sizeof k ? kl : sizeof k - 1), a);
        v[0] = 0; if(aeq) { const char *vs = aeq + 1; while(vs < ae && *vs == ' ') vs++; snprintf(v, sizeof v, "%.*s", (int)(ae - vs < (long)sizeof v ? ae - vs : (long)sizeof v - 1), vs); }
        if(!strcasecmp(k, "domain") && v[0]) {
            const char *d = v[0] == '.' ? v + 1 : v;
            if(is_public_suffix(d)) return;   /* never a whole registry (com, co.uk, github.io): the cookie is refused, as browsers do */
            { size_t hl = strlen(host), dl = strlen(d); if(strcasecmp(host, d) && !(hl > dl && !strcasecmp(host + hl - dl, d) && host[hl - dl - 1] == '.')) return; }   /* a site can't set cookies for someone else */
            snprintf(c.dom, sizeof c.dom, "%s", d); c.host_only = 0;
        }
        else if(!strcasecmp(k, "path") && v[0] == '/') snprintf(c.path, sizeof c.path, "%s", v);
        else if(!strcasecmp(k, "max-age")) { long s = atol(v); have_maxage = 1; if(s <= 0) expired = 1; else exp = now_server() + s; }
        else if(!strcasecmp(k, "expires") && !have_maxage) { long t = parse_date(v); if(t > 0) { if(g_toff_ok && t <= now_server()) expired = 1; else exp = t; } }
        else if(!strcasecmp(k, "secure")) c.secure = 1;
    }
    c.exp = exp; c.used = 1;
    mutex_lock(&g_mx);
    {   int i, slot = -1, oldest = -1; uint32_t os = 0xFFFFFFFF;
        for(i = 0; i < CK_MAX; i++) {
            ck_t *o = &g_ck[i];
            if(o->used && !strcmp(o->name, c.name) && !strcasecmp(o->dom, c.dom) && !strcmp(o->path, c.path)) { slot = i; break; }
            if(!o->used && slot < 0) slot = -2 - i;   /* remember a free one */
            if(o->used && o->seq < os) { os = o->seq; oldest = i; }
        }
        if(expired) { if(slot >= 0) { g_ck[slot].used = 0; g_dirty = 1; g_dirty_ms = timer_ms_gettime64(); } mutex_unlock(&g_mx); return; }
        if(slot <= -2) slot = -2 - slot; else if(slot < 0) slot = oldest;   /* full: the oldest goes */
        if(slot >= 0) { c.seq = ++g_seq; g_ck[slot] = c; g_dirty = 1; g_dirty_ms = timer_ms_gettime64(); }
    }
    mutex_unlock(&g_mx);
}

int dc99_cookies_header(const char *host, const char *path, int secure, char *out, size_t max)
{
    int i, n = 0; long now = now_server(); size_t used = 0;
    out[0] = 0;
    mutex_lock(&g_mx);
    for(i = 0; i < CK_MAX; i++) {
        ck_t *c = &g_ck[i]; size_t need;
        if(!c->used || !dom_match(host, c) || !path_match(path, c->path) || (c->secure && !secure)) continue;
        if(c->exp && g_toff_ok && c->exp <= now) { c->used = 0; g_dirty = 1; continue; }
        need = strlen(c->name) + strlen(c->val) + 3;
        if(used + need + 12 >= max) break;
        used += (size_t)snprintf(out + used, max - used, "%s%s=%s", n ? "; " : "Cookie: ", c->name, c->val); n++;
    }
    mutex_unlock(&g_mx);
    if(n && used + 3 < max) { strcpy(out + used, "\r\n"); used += 2; }
    return n;
}

int dc99_cookies_count(void) { int i, n = 0; mutex_lock(&g_mx); for(i = 0; i < CK_MAX; i++) n += g_ck[i].used; mutex_unlock(&g_mx); return n; }

void dc99_cookies_clear(void)
{
    mutex_lock(&g_mx); memset(g_ck, 0, sizeof g_ck); g_dirty = 1; g_dirty_ms = 0; mutex_unlock(&g_mx);
}

/* ---- on the VMU: one text line per cookie (newest first), inside a normal VMU file with an icon ---- */
static maple_device_t *ck_card(void) { return maple_enum_type(0, MAPLE_FUNC_MEMCARD); }

void dc99_cookies_load(void)
{
    maple_device_t *d = ck_card(); void *buf = NULL; int len = 0; vmu_pkg_t pkg; char *t, *line, *save;
    if(!d || vmufs_read(d, CK_FILE, &buf, &len) != 0 || !buf) return;
    if(vmu_pkg_parse(buf, len, &pkg) != 0 || pkg.data_len <= 4 || memcmp(pkg.data, "CK1\n", 4)) { free(buf); return; }
    t = malloc(pkg.data_len + 1); if(!t) { free(buf); return; }
    memcpy(t, pkg.data, pkg.data_len); t[pkg.data_len] = 0; free(buf);
    mutex_lock(&g_mx);
    for(line = strtok_r(t + 4, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *f[6]; int k = 0; char *q = line, *s2; ck_t c;
        for(f[k++] = strtok_r(q, "\t", &s2); k < 6 && (f[k] = strtok_r(NULL, "\t", &s2)); k++) ;
        if(k < 6) continue;
        memset(&c, 0, sizeof c);
        snprintf(c.dom, sizeof c.dom, "%s", f[0]); snprintf(c.path, sizeof c.path, "%s", f[1]); snprintf(c.name, sizeof c.name, "%s", f[2]);
        snprintf(c.val, sizeof c.val, "%s", f[3]); c.exp = atol(f[4]); c.host_only = f[5][0] == '1'; c.secure = f[5][1] == '1'; c.used = 1;
        { int i; for(i = 0; i < CK_MAX; i++) if(!g_ck[i].used) { c.seq = 1000000 - i; g_ck[i] = c; break; } }
    }
    g_seq = 2000000;
    mutex_unlock(&g_mx);
    free(t);
}

static int ck_save(void)
{
    maple_device_t *d = ck_card(); char *t; size_t used = 4; int i, rc = -1; uint8_t *out = NULL; int olen = 0; vmu_pkg_t pkg;
    static uint8_t icon[512]; static uint16_t pal[16];
    if(!d) return -1;
    t = calloc(1, CK_SAVE_MAX + 512); if(!t) return -1;   /* (zeroed: no stray memory ends up on the VMU) */
    memcpy(t, "CK1\n", 4);
    mutex_lock(&g_mx);
    for(;;) {   /* newest first, until the file would be too big */
        int best = -1; uint32_t bs = 0;
        for(i = 0; i < CK_MAX; i++) if(g_ck[i].used && g_ck[i].seq > bs && !(g_ck[i].seq & 0x80000000u)) { bs = g_ck[i].seq; best = i; }
        if(best < 0) break;
        {   ck_t *c = &g_ck[best]; char ln[700]; int n = snprintf(ln, sizeof ln, "%s\t%s\t%s\t%s\t%ld\t%d%d\n", c->dom, c->path, c->name, c->val, c->exp, c->host_only, c->secure);
            c->seq |= 0x80000000u;   /* (marks it as written for this pass) */
            if(n > 0 && used + (size_t)n < CK_SAVE_MAX) { memcpy(t + used, ln, (size_t)n); used += (size_t)n; } }
    }
    for(i = 0; i < CK_MAX; i++) g_ck[i].seq &= 0x7FFFFFFFu;
    g_dirty = 0;
    mutex_unlock(&g_mx);
    memset(icon, 0x11, sizeof icon); pal[0] = 0x0000; pal[1] = 0xF213; for(i = 2; i < 16; i++) pal[i] = 0xFF70;
    for(i = 0; i < 32 * 32; i++) { int x = i % 32, y = i / 32, dx = x - 16, dy = y - 16; if(dx * dx + dy * dy < 100 && dx * dx + dy * dy > 36) icon[i / 2] = (uint8_t)((i & 1) ? ((icon[i / 2] & 0xF0) | 2) : ((icon[i / 2] & 0x0F) | 0x20)); }   /* an orange ring: a cookie */
    memset(&pkg, 0, sizeof pkg);
    snprintf(pkg.desc_short, sizeof pkg.desc_short, "POPSurf"); snprintf(pkg.desc_long, sizeof pkg.desc_long, "Sign-ins (cookies)"); snprintf(pkg.app_id, sizeof pkg.app_id, "POPSURF");
    pkg.icon_cnt = 1; pkg.icon_data = icon; memcpy(pkg.icon_pal, pal, sizeof pal); pkg.eyecatch_type = VMUPKG_EC_NONE;
    pkg.data = (const uint8_t *)t; pkg.data_len = (int)((used + 511) & ~(size_t)511);
    if(used <= 4) { free(t); vmufs_delete(d, CK_FILE); return 0; }   /* nothing left: no file */
    if(vmu_pkg_build(&pkg, &out, &olen) == 0 && out) { rc = vmufs_write(d, CK_FILE, out, olen, VMUFS_OVERWRITE); free(out); }
    free(t);
    return rc;
}

int dc99_cookies_pump(int busy)
{
    if(!g_dirty || busy) return 0;
    if(timer_ms_gettime64() - g_dirty_ms < 4000) return 0;   /* a login sets several cookies in a row: save once */
    return ck_save() == 0 ? 1 : -1;
}
