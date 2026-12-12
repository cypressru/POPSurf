/* DC99 Web: the handoff block - how another program starts DC99 Web on a given page, and where it goes back to.
 *
 * Whoever starts DC99 Web (the DC99 DreamHub menu today; a patched retail game such as Rez later) loads WEB.BIN
 * into memory, finds the text "DC99HANDOFF1\n" in it, and writes key=value lines right after it (1 KB in all),
 * before jumping to it:
 *
 *     url=http://dc99.net/rez/submit     the page to open first (the start page when there's none)
 *     ret=/cd/HUB.BIN                    an unscrambled program on the disc to go back to ("Back to ..." in the menu)
 *     retname=DreamHub                   what to call it in the menu
 *     p.game=REZ                         anything starting with "p." is added to the first page's address:
 *     p.score=985420                     http://dc99.net/rez/submit?game=REZ&score=985420&player=ENFILADE
 *     p.player=ENFILADE
 *
 * Nothing here runs until main() reads it, and a WEB.BIN started on its own just has the empty block. */
#include <kos.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <arch/exec.h>
#include <dc/pvr.h>
#include <dc/sound/sound.h>
#include "dc99_handoff.h"

#define HANDOFF_SIZE 1024
/* (initialised, so it is in the program file itself where the starter can find and fill it) */
volatile char dc99_handoff_block[HANDOFF_SIZE] __attribute__((used, aligned(4))) = "DC99HANDOFF1\n";

static char g_hand[HANDOFF_SIZE];

void dc99_handoff_init(void)
{
    memcpy(g_hand, (const char *)dc99_handoff_block, HANDOFF_SIZE);
    g_hand[HANDOFF_SIZE - 1] = 0;
    if(strncmp(g_hand, "DC99HANDOFF1\n", 13)) g_hand[0] = 0;
    else printf("dc99web: handoff:\n%s\n", g_hand + 13);
}

const char *dc99_handoff_get(const char *key, char *out, size_t max)
{
    const char *p = g_hand[0] ? g_hand + 13 : ""; size_t kl = strlen(key);
    out[0] = 0;
    while(*p) {
        const char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) : strlen(p);
        if(n > kl && !strncmp(p, key, kl) && p[kl] == '=') { size_t v = n - kl - 1; if(v >= max) v = max - 1; memcpy(out, p + kl + 1, v); out[v] = 0; return out; }
        p += n; if(*p) p++;
    }
    return NULL;
}

int dc99_handoff_start_url(char *out, size_t max)
{
    const char *p = g_hand[0] ? g_hand + 13 : ""; size_t o; int first;
    if(!dc99_handoff_get("url", out, max)) return 0;
    o = strlen(out); first = strchr(out, '?') == NULL;
    while(*p) {   /* p.<name>=<value> -> &name=value (url-encoded) */
        const char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) : strlen(p); const char *eq = memchr(p, '=', n);
        if(n > 2 && p[0] == 'p' && p[1] == '.' && eq) {
            const char *s; static const char hx[] = "0123456789ABCDEF";
            if(o + 2 < max) out[o++] = first ? '?' : '&'; first = 0;
            for(s = p + 2; s < eq && o + 1 < max; s++) out[o++] = *s;
            if(o + 1 < max) out[o++] = '=';
            for(s = eq + 1; s < p + n && o + 4 < max; s++) { unsigned char c = (unsigned char)*s;
                if(isalnum(c) || c == '-' || c == '_' || c == '.') out[o++] = (char)c; else { out[o++] = '%'; out[o++] = hx[c >> 4]; out[o++] = hx[c & 15]; } }
        }
        p += n; if(*p) p++;
    }
    out[o < max ? o : max - 1] = 0;
    return 1;
}

int dc99_handoff_has_return(void) { char b[8]; return dc99_handoff_get("ret", b, sizeof b) != NULL; }

const char *dc99_handoff_return_name(void)
{
    static char b[32];
    if(!dc99_handoff_get("retname", b, sizeof b) || !b[0]) strcpy(b, "DreamHub");
    return b;
}

int dc99_handoff_go_back(void)
{
    char path[128]; file_t f; void *buf; size_t n;
    if(!dc99_handoff_get("ret", path, sizeof path) || !path[0]) return -1;
    f = fs_open(path, O_RDONLY); if(f < 0) { printf("dc99web: can't open %s\n", path); return -1; }
    n = fs_total(f); buf = memalign(32, (n + 31) & ~31u);
    if(!buf) { fs_close(f); printf("dc99web: no room to load %s - restarting the console instead\n", path); arch_reboot(); }   /* (the disc boots straight back into it) */
    if(fs_read(f, buf, n) != (ssize_t)n) { fs_close(f); free(buf); return -1; }
    fs_close(f);
    printf("dc99web: back to %s (%u bytes)\n", path, (unsigned)n);
    snd_shutdown(); pvr_shutdown(); net_shutdown();
    hardware_shutdown(); timer_shutdown(); irq_disable();
    arch_exec(buf, (uint32_t)((n + 3) & ~3u));
    return -1;   /* (not reached) */
}
