/* DC99 Web: DC99's own connection code (net99.c, shared with the DreamHub menu) in a browser build.
   The few things net99.c borrows from the menu are stood in for here; the menu's own parts (its settings
   screen, the dc99.net feed client) are left out with DC99_NET_LINK_ONLY. */
#define DC99_NET_LINK_ONLY
#include <kos.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dc/vmufs.h>
#include <dc/maple.h>
#include "dc99_net.h"
static maple_device_t *vmus[8]; static int nvmu = 0;   /* (net99.c reads the settings file; with DC99_NET_LINK_ONLY it never writes one) */
static int sd_ok = 0;   /* (no SD card use in the browser: the W5500 may have the SPI bus) */
static volatile int ui_poke = 0;
static void netlog_add(const char *s) { printf("dc99net: %s\n", s); }
static void scan_vmus(void) { int i; maple_device_t *d; nvmu = 0; for(i = 0; i < 8; i++) { d = maple_enum_type(i, MAPLE_FUNC_MEMCARD); if(!d) break; vmus[nvmu++] = d; } }
#include "net99.c"
/* ---- what the browser calls ---- */
const char *dc99_net_stage(void) { return (const char *)net_stage; }
const char *dc99_net_error(void) { return net_err; }
const char *dc99_net_how(void) { return net_how; }
int dc99_net_up(void) { return net_up; }
/* The DC99 settings file also holds the DC99 app's IRC password and KosNet sign-in token. The browser needs
   neither, so they are wiped from memory as soon as the file is read. */
static void scrub_app_secrets(void) {
    memset(ncfg.irc_pass, 0, sizeof ncfg.irc_pass); memset(ncfg.k_token, 0, sizeof ncfg.k_token);
    memset(ncfg.k_name, 0, sizeof ncfg.k_name); memset(ncfg.irc_nick, 0, sizeof ncfg.irc_nick);
}
int dc99_net_connect(void) { int rc; net_up = 0; scan_vmus(); net_load(); scrub_app_secrets(); read_flash_net(); rc = net_connect_now(); return rc; }
int dc99_net_link_ok(void) { if(net_up && !net_link_ok()) { net_up = 0; strcpy(net_err, "The modem line dropped."); } return net_up; }
int dc99_net_resolve(const char *host, struct in_addr *out) { return net_resolve(host, out, 0) < 0 ? -1 : 0; }
