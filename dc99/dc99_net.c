/* DC99 Web: DC99's own connection code (net99.c, shared with the DreamHub menu) in a browser build.
   The few things net99.c borrows from the menu are stood in for here. */
#include <kos.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dc/vmufs.h>
#include <dc/maple.h>
#include "dc99_net.h"
static maple_device_t *vmus[8]; static int nvmu = 0, curvmu = 0;
static unsigned frames = 0; static int sd_ok = 0;   /* (no SD card use in the browser: the W5500 may have the SPI bus) */
static volatile int ui_poke = 0;
static void netlog_add(const char *s) { printf("dc99net: %s\n", s); }
static int vmu_write_chime(maple_device_t *d, const char *fn, void *buf, int len, int fl) { return vmufs_write(d, fn, buf, len, fl); }
static void scan_vmus(void) { int i; maple_device_t *d; nvmu = 0; for(i = 0; i < 8; i++) { d = maple_enum_type(i, MAPLE_FUNC_MEMCARD); if(!d) break; vmus[nvmu++] = d; } }
#include "net99.c"
/* ---- what the browser calls ---- */
const char *dc99_net_stage(void) { return (const char *)net_stage; }
const char *dc99_net_error(void) { return net_err; }
const char *dc99_net_how(void) { return net_how; }
int dc99_net_up(void) { return net_up; }
int dc99_net_connect(void) { scan_vmus(); net_load(); read_flash_net(); return net_connect_now(); }
int dc99_net_resolve(const char *host, struct in_addr *out) { return net_resolve(host, out, 0) < 0 ? -1 : 0; }
