/* DC99 app: network connection + tiny HTTP client.
   Included from dmgr.c (single translation unit).
   Connection order for "Auto": Ethernet (BBA / W5500 / LAN) using the settings the browsers saved in flash,
   then DHCP; a static IP typed in the app overrides both.  Modem and serial dial a DreamPi over PPP.  */
#ifndef SIM
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <kos/net.h>
#include <dc/flashrom.h>
#include <dc/vmu_pkg.h>
#include <ppp/ppp.h>
#include <dc/scif.h>
#include <kos/dbgio.h>
#include <dc/net/broadband_adapter.h>
#include <dc/net/lan_adapter.h>
#include <dc/net/w5500_adapter.h>
#include <dc/modem/modem.h>
extern netif_t w5500_if;
extern int net_dhcp_request(uint32_t required_address);
#else
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#endif

#include <ctype.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#ifndef DC99_HOST
#define DC99_HOST "dc99.net"
#endif
#ifndef DC99_PORT
#define DC99_PORT 80
#endif
#define DC99_PATH "/online/app.php"
#define DCNET_DNS { 46, 101, 91, 123 }

enum { NM_AUTO, NM_DHCP, NM_STATIC, NM_MODEM, NM_SERIAL, NM_COUNT };
/* DC99_NET_LINK_ONLY: a program that only needs the connection (POPSurf) leaves out the DC99 app's own
   pieces - the settings screen's names, saving settings, and the dc99.net feed client. */
#ifndef DC99_NET_LINK_ONLY
static const char *nm_names[NM_COUNT] = { "Auto", "Ethernet (DHCP)", "Ethernet (static IP)", "Modem (DreamPi)", "Serial (DreamPi)" };
#endif
typedef struct { char magic[4]; int mode; uint8_t ip[4], nm[4], gw[4], dns[4]; int baud; char phone[20]; int blind; int theme;
    char irc_nick[24], irc_pass[40]; int irc_hue, irc_sound, irc_ts, irc_sys; char irc_ignore[8][24];   /* IRC (#dc99) */
    char k_token[200], k_name[32]; char irc_host[40]; } netcfg_t;                                                      /* KosNet sign-in */
static netcfg_t ncfg = { { 'D', 'C', '9', '9' }, NM_AUTO, { 192, 168, 0, 99 }, { 255, 255, 255, 0 }, { 192, 168, 0, 1 }, DCNET_DNS, 115200, "1111111", 0, 0, "", "", -1, 1, 0, 1 };
static int net_up = 0, eth_tried = 0, ppp_up = 0, ppp_on = 0, ppp_serial = 0;
static char net_how[64] = "", net_err[96] = "";

/* ---------- flash (settings saved by Dream Passport / Broadband Passport / XDP / PlanetWeb) ---------- */
typedef struct { int ok, method; uint8_t ip[4], nm[4], gw[4], dns[4]; char phone[28]; char user[30], pass[21]; int blind; } flashnet_t;
static flashnet_t flashnet;
static void read_flash_net(void) {
    memset(&flashnet, 0, sizeof flashnet);
#ifndef SIM
    {   flashrom_ispcfg_t isp;
        if(flashrom_get_ispcfg(&isp) == 0) {
            flashnet.ok = 1; flashnet.method = isp.method;
            if(isp.valid_fields & FLASHROM_ISP_IP) memcpy(flashnet.ip, isp.ip, 4);
            if(isp.valid_fields & FLASHROM_ISP_NETMASK) memcpy(flashnet.nm, isp.nm, 4);
            if(isp.valid_fields & FLASHROM_ISP_GATEWAY) memcpy(flashnet.gw, isp.gw, 4);
            if(isp.valid_fields & FLASHROM_ISP_DNS) memcpy(flashnet.dns, isp.dns[0], 4);
            if(isp.valid_fields & FLASHROM_ISP_PHONE1) snprintf(flashnet.phone, sizeof flashnet.phone, "%s%s", isp.p1_areacode, isp.phone1);
            if(isp.valid_fields & FLASHROM_ISP_PPP_USER) snprintf(flashnet.user, sizeof flashnet.user, "%s", isp.ppp_login);
            if(isp.valid_fields & FLASHROM_ISP_PPP_PASS) snprintf(flashnet.pass, sizeof flashnet.pass, "%s", isp.ppp_passwd);
            flashnet.blind = (isp.flags & FLASHROM_ISP_BLIND_DIAL) != 0;
        }
    }
#endif
}
#define NETFILE "DC99NET"
#ifndef DC99_NET_LINK_ONLY
static const char *flash_desc(void) {
    static char b[64];
    if(!flashnet.ok) return "No settings saved by a browser";
    switch(flashnet.method) {
        case 0: return "Dial-up (modem)";
        case 1: return "Ethernet, DHCP";
        case 2: return "Ethernet, PPPoE";
        case 3: sprintf(b, "Static %d.%d.%d.%d", flashnet.ip[0], flashnet.ip[1], flashnet.ip[2], flashnet.ip[3]); return b;
    }
    return "Unknown";
}

/* ---------- settings file on the VMU ---------- */
static const uint8_t net_icon_pal[16][2] = { { 0, 0 } };
static void net_icon(uint8_t *ico, uint16_t *pal) {   /* 32x32 4bpp: an orange "99" on navy */
    static const char *art[10] = {
        "................................",
        "...######..........######.......",
        "..##....##........##....##......",
        "..##....##........##....##......",
        "...#######.........#######......",
        ".........##..............##.....",
        "..##....##........##....##......",
        "...######..........######.......", 0, 0 };
    int x, y; memset(ico, 0x11, 512);
    pal[0] = 0x0000; pal[1] = 0xF213; pal[2] = 0xFF90; pal[3] = 0xFFFF;
    for(y = 0; y < 8; y++) for(x = 0; x < 32; x++) if(art[y][x] == '#') {
        int yy = 12 + y, i = (yy * 32 + x) / 2; if(x & 1) ico[i] = (ico[i] & 0xF0) | 2; else ico[i] = (ico[i] & 0x0F) | (2 << 4);
    }
    (void)net_icon_pal;
}
static int net_save(void) {
    if(!nvmu) return -1;
#ifndef SIM
    {   vmu_pkg_t pkg; uint8_t *out = NULL, ico[512]; int len = 0, rc;
        memset(&pkg, 0, sizeof pkg);
        strcpy(pkg.desc_short, "DC99 network"); strcpy(pkg.desc_long, "DC99 app connection settings"); strcpy(pkg.app_id, "DC99");
        pkg.icon_cnt = 1; pkg.icon_anim_speed = 0; pkg.eyecatch_type = VMUPKG_EC_NONE; net_icon(ico, pkg.icon_pal); pkg.icon_data = ico;
        pkg.data_len = sizeof ncfg; pkg.data = (const uint8_t *)&ncfg;
        if(vmu_pkg_build(&pkg, &out, &len) < 0 || !out) return -1;
        rc = vmu_write_chime(vmus[curvmu], NETFILE, out, len, VMUFS_OVERWRITE); free(out); return rc;
    }
#else
    return vmu_write_chime(vmus[curvmu], NETFILE, &ncfg, sizeof ncfg, VMUFS_OVERWRITE);
#endif
}
#endif
static int net_load(void) {
    int i;
    for(i = 0; i < nvmu; i++) {
        void *fb = NULL; int sz = 0;
        if(vmufs_read(vmus[i], NETFILE, &fb, &sz) != 0 || !fb) continue;
#ifndef SIM
        {   vmu_pkg_t pkg; if(vmu_pkg_parse(fb, sz, &pkg) == 0 && pkg.data_len >= (int)sizeof ncfg && !memcmp(pkg.data, "DC99", 4)) { memcpy(&ncfg, pkg.data, sizeof ncfg); free(fb); return 0; } }
#else
        if(sz >= (int)sizeof ncfg && !memcmp(fb, "DC99", 4)) { memcpy(&ncfg, fb, sizeof ncfg); free(fb); return 0; }
#endif
        free(fb);
    }
    return -1;
}

/* ---------- connecting ---------- */
static volatile const char *net_stage = "";
static void arp_warm(void);
#ifndef SIM
static void apply_static(const uint8_t *ip, const uint8_t *nm, const uint8_t *gw, const uint8_t *dns) {
    int k; memcpy(net_default_dev->ip_addr, ip, 4); memcpy(net_default_dev->netmask, nm, 4); memcpy(net_default_dev->gateway, gw, 4);
    if(dns && dns[0]) memcpy(net_default_dev->dns, dns, 4);
    for(k = 0; k < 4; k++) net_default_dev->broadcast[k] = (ip[k] & nm[k]) | (uint8_t)~nm[k];
}
static int connect_ethernet(int mode) {
    static const uint8_t dcnet_dns[4] = DCNET_DNS;
    net_stage = "Looking for a network adapter";
    if(!eth_tried) {   /* BBA, LAN adapter, and the W5500 on the serial port - unless an SD card adapter is using that port */
        eth_tried = 1; { int found = bba_init() >= 0; if(!found) found = la_init() >= 0; if(!found && !sd_ok) w5500_adapter_init(NULL, true); } net_init(0);   /* only look further when there's no BBA */   /* net_init uses the flash static IP, or asks DHCP */
    }
    if(!net_default_dev) { strcpy(net_err, sd_ok ? "No BBA or LAN adapter found. (A W5500 can't be used while DreamSpace is using the SD card.)" : "No network adapter found (BBA, W5500 or LAN)."); return -1; }
    if(mode == NM_STATIC) apply_static(ncfg.ip, ncfg.nm, ncfg.gw, ncfg.dns);
    else if(!net_default_dev->ip_addr[0]) {
        if(flashnet.ok && flashnet.method == FLASHROM_ISP_STATIC && flashnet.ip[0]) apply_static(flashnet.ip, flashnet.nm, flashnet.gw, flashnet.dns);
        else { net_stage = "Asking the router for an address (DHCP)"; if(net_dhcp_request(0) < 0 || !net_default_dev->ip_addr[0]) { strcpy(net_err, "No address from DHCP. Set a static IP in Network setup."); return -1; } }
    }
    if(!net_default_dev->dns[0]) memcpy(net_default_dev->dns, dcnet_dns, 4);
    {   uint8_t *m = net_default_dev->netmask, *ip = net_default_dev->ip_addr; int k;   /* a netmask of 255.255.255.255 (or 0) means "nothing is local", so */
        if((m[0] == 255 && m[1] == 255 && m[2] == 255 && m[3] == 255) || !m[0]) {          /* home-network machines like the DreamPi were unreachable: fix it */
            m[0] = 255; m[1] = ip[0] == 10 ? 0 : 255; m[2] = (ip[0] == 10 || (ip[0] == 172 && ip[1] >= 16 && ip[1] < 32)) ? 0 : 255; m[3] = 0;
            for(k = 0; k < 4; k++) net_default_dev->broadcast[k] = (ip[k] & m[k]) | (uint8_t)~m[k];
        } }
    snprintf(net_how, sizeof net_how, "%s  %d.%d.%d.%d", net_default_dev->descr ? net_default_dev->descr : "Ethernet",
             net_default_dev->ip_addr[0], net_default_dev->ip_addr[1], net_default_dev->ip_addr[2], net_default_dev->ip_addr[3]);
    return 0;
}
/* Serial: if the far end behaves like a modem (answers "AT" with "OK"), dial it and wait for CONNECT before PPP.
   If nothing answers, the far end is plain pppd: go straight to PPP. Returns 0 to carry on, -1 on a clear failure. */
static int serial_modem_chat(void) {
    char buf[96]; int n = 0; uint64_t t; const char *s; char dial[40];
    for(s = "AT\r"; *s; s++) scif_write(*s);
    scif_flush(); t = timer_ms_gettime64(); buf[0] = 0;
    while(timer_ms_gettime64() - t < 1500) { int c = scif_read(); if(c < 0) { thd_sleep(5); continue; } if(n < 95) { buf[n++] = (char)c; buf[n] = 0; } if(strstr(buf, "OK")) break; }
    if(!strstr(buf, "OK")) return 0;   /* plain pppd on the other end */
    net_stage = "Dialling over the serial cable";
    snprintf(dial, sizeof dial, "ATDT%s\r", ncfg.phone[0] ? ncfg.phone : "1111111");
    for(s = dial; *s; s++) scif_write(*s);
    scif_flush(); t = timer_ms_gettime64(); n = 0; buf[0] = 0;
    while(timer_ms_gettime64() - t < 45000) {
        int c = scif_read(); if(c < 0) { thd_sleep(5); continue; }
        if(n < 95) { buf[n++] = (char)c; buf[n] = 0; } else { memmove(buf, buf + 48, 48); n = 47; buf[n] = 0; }
        if(strstr(buf, "CONNECT")) { thd_sleep(200); while(scif_read() >= 0) ; return 0; }
        if(strstr(buf, "NO CARRIER") || strstr(buf, "BUSY") || strstr(buf, "ERROR")) { strcpy(net_err, "The serial link answered but did not connect."); return -1; }
    }
    strcpy(net_err, "The serial link answered but never said CONNECT."); return -1;
}
static const char *modem_err(int rc) {   /* ppp_modem_init's return codes, in words */
    switch(rc) {
        case -1: return "No modem found in the console.";
        case -2: return "No dial tone. Is the phone cable in the DreamPi (or the wall)?";
        case -3: return "The modem could not dial.";
        case -4: return "No answer. Is the DreamPi switched on and ready?";
    }
    return "The modem did not connect.";
}
/* Dial-up, after WoWDC's dial_up(): a failed or dropped link is shut down so the next try dials again
   (there used to be one attempt per power-on), a DreamPi is dialled blind if it gives no dial tone,
   and the stack gets a few seconds on the new link before the first request. */
static int connect_ppp(int serial) {
    int rc, rate = 0; netif_t *cur;
    if(ppp_on) { ppp_shutdown(); ppp_on = 0; ppp_up = 0; }   /* a dropped or failed link: start clean */
    if((rc = ppp_init()) < 0) { sprintf(net_err, "PPP failed to start (code %d).", rc); return -1; }
    ppp_on = 1; ppp_serial = serial;
    if(serial) {
        net_stage = "Opening the serial port";
        dbgio_dev_select("null");   /* KOS logs to the serial port by default: those lines would land inside the PPP stream */
        rc = ppp_scif_init(ncfg.baud); if(rc < 0) { sprintf(net_err, "Serial port failed (code %d).", rc); goto fail; }
        /* Match the community serial patches (eaudunord's dreamcast_serial_ppp, Adam's PlanetWeb 2.62 serial patch):
           - KOS rounds the baud divider down (115200 -> 12 = ~120,200 baud, 4% fast: the Pi's pppd sees garbage).
             Round to the nearest instead (115200 -> 13 = ~111,600, the value those patches use; 57600 -> 26).
           - Turn on RTS/CTS hardware flow control (SCFCR2 MCE bit), as those patches do. */
        {   volatile uint16_t *scscr2 = (volatile uint16_t *)0xffe80008, *scfcr2 = (volatile uint16_t *)0xffe80018; volatile uint8_t *scbrr2 = (volatile uint8_t *)0xffe80004;
            uint16_t scr = *scscr2; int n = (int)(50000000.0 / (32.0 * ncfg.baud) + 0.5) - 1;
            *scscr2 = scr & ~0x30; *scbrr2 = (uint8_t)n; thd_sleep(2); *scfcr2 = (*scfcr2 & ~0x06) | 0x08; *scscr2 = scr; }
        if(serial_modem_chat() < 0) goto fail;
        net_stage = "Logging in over the serial cable";
    }
    else {
        const char *num = ncfg.phone[0] ? ncfg.phone : (flashnet.phone[0] ? flashnet.phone : "1111111");
        int blind = ncfg.blind || flashnet.blind;
        net_stage = "Dialling the DreamPi"; rc = ppp_modem_init(num, blind, &rate);
        if(rc == -2 && !blind) { net_stage = "No dial tone: dialling blind"; rc = ppp_modem_init(num, 1, &rate); }   /* (a DreamPi line may have none) */
        if(rc < 0) { snprintf(net_err, sizeof net_err, "%s", modem_err(rc)); goto fail; }
    }
    ppp_set_login(flashnet.user[0] ? flashnet.user : "dream", flashnet.pass[0] ? flashnet.pass : "dream");
    net_stage = "Logging in"; rc = ppp_connect();
    if(rc < 0) { sprintf(net_err, "PPP login failed (code %d).", rc); goto fail; }
    /* With no adapter at boot, KOS never set up sockets and TCP; the PPP link is a device now (IPCP gave it its
       address), so start the stack on it. A no-op when networking was already up. */
    if(net_init(0) < 0) { strcpy(net_err, "The network stack did not start on the modem link."); goto fail; }
    LIST_FOREACH(cur, net_get_if_list(), if_list) if(!strcmp(cur->name, "ppp")) net_set_default(cur);
    if(net_default_dev && !net_default_dev->dns[0]) { static const uint8_t d[4] = DCNET_DNS; memcpy(net_default_dev->dns, d, 4); }
    net_stage = "Connected: letting the link settle";
    thd_sleep(3000);   /* (WoWDC and SwimGym found the first requests on a fresh PPP link get lost without this) */
    if(serial) snprintf(net_how, sizeof net_how, "Serial PPP %d bps", ncfg.baud); else snprintf(net_how, sizeof net_how, "Modem %d bps", rate);
    ppp_up = 1;
    return 0;
fail:
    ppp_shutdown(); ppp_on = 0;
    return -1;
}
/* 0 when the dial-up link that was up has dropped (carrier lost); 1 otherwise. */
static int net_link_ok(void) {
    if(!ppp_up || ppp_serial) return 1;   /* (a serial cable has no carrier to lose) */
    return modem_is_connected() ? 1 : 0;
}
#else
static int net_link_ok(void) { return 1; }
#endif
static int net_connect_now(void) {
    int mode = ncfg.mode, rc;
    net_err[0] = 0; read_flash_net();
#ifdef SIM
    thd_sleep(300); strcpy(net_how, "Simulator (PC network)"); net_up = 1; (void)mode; (void)rc; return 0;
#else
    /* Auto: a network adapter (BBA, LAN adapter, W5500) always wins; the modem is only used when there is none.
       (It used to go straight to the modem whenever a browser had saved dial-up settings in the console - Flycast saves
       those by default, and so does any console that was once set up for a DreamPi - so a BBA was never even tried.) */
    if(mode == NM_AUTO) mode = ppp_on ? NM_MODEM : NM_DHCP;   /* (Auto that ended up dialling: dial again, the "adapter" now is the old PPP link) */
    if(mode == NM_MODEM) rc = connect_ppp(0);
    else if(mode == NM_SERIAL) rc = connect_ppp(1);
    else {
        rc = connect_ethernet(mode);
        if(rc == 0) { net_stage = "Saying hello to the router"; arp_warm(); }
        if(rc < 0 && ncfg.mode == NM_AUTO && !net_default_dev) rc = connect_ppp(0);   /* no adapter at all: try the modem */
    }
    if(rc == 0) net_up = 1;
    return rc;
#endif
}

/* ---------- name lookups (and, in the DC99 app, an HTTP/1.0 GET of the feed) ---------- */
#ifndef DC99_NET_LINK_ONLY
static char http_err[96];
static uint64_t net_ms(void) {
#ifdef SIM
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#else
    return timer_ms_gettime64();
#endif
}
#endif
/* Name lookups that survive a slow modem. KOS asks one DNS server 4 times, 0.5 s apart, then gives up - a DreamPi on a
   busy 33.6k line often answers later than that. So: ask again (3 rounds), then try public DNS servers, and remember every
   address that worked so a later failed lookup (or a dropped connection) can still use it. */
typedef struct { char host[64]; struct in_addr a; } dnsc_t;
static dnsc_t dns_cache[6]; static int dns_ncache = 0;
#ifndef SIM
static mutex_t dns_mx = MUTEX_INITIALIZER;
#endif
static int dns_try(const char *host, struct in_addr *out) {
    struct addrinfo hints, *ai = NULL; memset(&hints, 0, sizeof hints); hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if(getaddrinfo(host, NULL, &hints, &ai) != 0 || !ai) return -1;
    *out = ((struct sockaddr_in *)ai->ai_addr)->sin_addr; freeaddrinfo(ai); return 0;
}
static struct in_addr *dns_cached(const char *host) { int i; for(i = 0; i < dns_ncache; i++) if(!strcmp(dns_cache[i].host, host)) return &dns_cache[i].a; return NULL; }
static void arp_warm(void) {
#ifndef SIM
    /* Before the Dreamcast can send anything through the router it must learn the router's hardware address (ARP).
       KOS asks once; if that first answer is missed, every send fails instantly for ~5 s until it asks again - which
       is why the first page used to stay empty until Y. So: keep asking until the router (and a local DNS server) answers. */
    netif_t *d = net_default_dev; const uint8_t *t[2]; int k, i; uint8_t mac[6];
    if(!d) return;
    t[0] = d->gateway;
    t[1] = ((d->dns[0] ^ d->ip_addr[0]) | (d->dns[1] ^ d->ip_addr[1]) | (d->dns[2] ^ d->ip_addr[2])) == 0 ? d->dns : NULL;   /* a DNS server on the home network */
    for(k = 0; k < 2; k++) {
        if(!t[k] || !(t[k][0] | t[k][1] | t[k][2] | t[k][3])) continue;
        for(i = 0; i < 30; i++) {   /* up to ~6 s */
            if(net_arp_lookup(d, t[k], mac, NULL, NULL, 0) == 0) break;
            if(i % 3 == 2) net_arp_query(d, t[k]);   /* no answer yet: ask again (KOS itself would wait 5 s) */
            thd_sleep(200);
        }
        { char b[48]; snprintf(b, sizeof b, "router %d.%d.%d.%d %s", t[k][0], t[k][1], t[k][2], t[k][3], i < 30 ? "found" : "no answer"); netlog_add(b); }
    }
#endif
}
static int net_resolve(const char *host, struct in_addr *out, int fresh) {   /* fresh = 0: a remembered address is fine */
    struct in_addr *c, a; int ok = -1, r;
    if(inet_aton(host, out)) return 0;   /* already a number */
#ifndef SIM
    mutex_lock(&dns_mx);
#endif
    c = dns_cached(host);
    if(c && !fresh) { *out = *c; ok = 0; }
    if(!(c && !fresh)) arp_warm();   /* (instant when the router is already known) */
    for(r = 0; ok < 0 && r < 3; r++) { if(r) thd_sleep(300); if(dns_try(host, &a) == 0) ok = 0; }
#ifndef SIM
    if(ok < 0 && net_default_dev) {   /* the network's own DNS didn't answer: try well-known public ones */
        static const uint8_t pub[2][4] = { { 1, 1, 1, 1 }, { 8, 8, 8, 8 } }; uint8_t keep[4]; int k;
        memcpy(keep, net_default_dev->dns, 4);
        for(k = 0; ok < 0 && k < 2; k++) { memcpy(net_default_dev->dns, pub[k], 4); if(dns_try(host, &a) == 0) ok = 0; }
        if(ok < 0) memcpy(net_default_dev->dns, keep, 4);   /* one worked: keep using it (DCPlaya is handed this one too) */
    }
#endif
    if(ok == 0 && !(c && !fresh)) {   /* a new answer: remember it */
        *out = a;
        if(c) *c = a; else { int i = dns_ncache < 6 ? dns_ncache++ : 5; snprintf(dns_cache[i].host, sizeof dns_cache[i].host, "%s", host); dns_cache[i].a = a; }
    } else if(ok < 0 && c) { *out = *c; ok = 0; }   /* no answer at all, but it worked before */
#ifndef SIM
    mutex_unlock(&dns_mx);
#endif
    return ok;
}

#ifndef DC99_NET_LINK_ONLY
static char *http_req2_(const char *hname, int port, const char *path, const char *query, const char *post, int plen, const char *ctype, int *outlen) {   /* GET (post == NULL) or POST; returns malloc'd body or NULL. Never hangs: 20 s limit. */
    static int stale = 0; struct sockaddr_in sa; int is_dc = !strcmp(hname, DC99_HOST) && port == DC99_PORT;
    char hdr[700], host[80]; int s, n, cap = 32768, tot = 0, hl, sent; char *buf; uint64_t deadline;
    http_err[0] = 0;
    memset(&sa, 0, sizeof sa); sa.sin_family = AF_INET; sa.sin_port = htons(port);
    if(!dns_cached(hname) || (is_dc && stale)) net_stage = "Finding the server";
    if(net_resolve(hname, &sa.sin_addr, is_dc && stale) < 0) { snprintf(http_err, sizeof http_err, "Could not find %s (DNS). Check the DNS in Network setup.", hname); return NULL; }
    if(is_dc) stale = 0;
    net_stage = "Connecting to dc99.net";
    {   int tries;
        for(tries = 0; ; tries++) {
            s = socket(AF_INET, SOCK_STREAM, 0); if(s < 0) { strcpy(http_err, "No socket."); return NULL; }
            if(connect(s, (struct sockaddr *)&sa, sizeof sa) == 0) break;
            close(s);
            if(tries >= 1) { if(is_dc) stale = 1; snprintf(http_err, sizeof http_err, "Could not reach %s.", hname); return NULL; }
            {   struct in_addr a2; if(net_resolve(hname, &a2, 1) == 0) sa.sin_addr = a2; }   /* one more go, with a fresh lookup */
        }
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    if(port != 80) snprintf(host, sizeof host, "%s:%d", hname, port); else snprintf(host, sizeof host, "%s", hname);
    if(post) hl = snprintf(hdr, sizeof hdr, "POST %s?%s HTTP/1.0\r\nHost: %s\r\nUser-Agent: DC99-App/1.0 (Dreamcast)\r\nAccept: text/plain\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", path, query, host, ctype, plen);
    else hl = snprintf(hdr, sizeof hdr, "GET %s?%s HTTP/1.0\r\nHost: %s\r\nUser-Agent: DC99-App/1.0 (Dreamcast)\r\nAccept: text/plain\r\nConnection: close\r\n\r\n", path, query, host);
    deadline = net_ms() + (plen > 4000 ? 120000 : 20000); net_stage = post ? (plen > 4000 ? "Sending your photo" : "Sending your message") : "Asking the server";
    {   const char *parts[2] = { hdr, post }; int lens[2] = { hl, plen }, k;   /* send header, then the body, all of it */
        for(k = 0; k < 2; k++) { sent = 0; while(sent < lens[k]) { n = send(s, parts[k] + sent, lens[k] - sent, 0);
            if(n > 0) sent += n; else { if(net_ms() > deadline) { close(s); strcpy(http_err, "The server took too long to answer."); return NULL; } thd_sleep(5); } } } }
    net_stage = "Waiting for an answer";
    buf = malloc(cap + 1); if(!buf) { close(s); strcpy(http_err, "Out of memory."); return NULL; }
    for(;;) {
        n = recv(s, buf + tot, cap - tot, 0);
        if(n > 0) { tot += n; if(tot == cap) { char *nb; if(cap >= 262144) break; cap *= 2; nb = realloc(buf, cap + 1); if(!nb) break; buf = nb; } continue; }
        if(n == 0) break;
        if(errno != EAGAIN && errno != EWOULDBLOCK) break;
        if(net_ms() > deadline) { close(s); free(buf); strcpy(http_err, "The server took too long to answer."); return NULL; }
        thd_sleep(5);
    }
    close(s); buf[tot] = 0;
    {   char *body = strstr(buf, "\r\n\r\n"); int code = 0;
        if(!body || sscanf(buf, "HTTP/%*s %d", &code) != 1) { free(buf); strcpy(http_err, "Bad reply from the server."); return NULL; }
        if(code >= 300 && code < 400) { free(buf); strcpy(http_err, "dc99.net sent a redirect (HTTPS?)."); return NULL; }
        if(code != 200) { free(buf); sprintf(http_err, "The server answered %d.", code); return NULL; }
        body += 4; tot -= (int)(body - buf); memmove(buf, body, tot + 1);
        if(strncmp(buf, "DC99\t", 5)) { free(buf); strcpy(http_err, "The DC99 feed is not installed yet."); return NULL; }
    }
    if(outlen) *outlen = tot;
    return buf;
}
static char *http_req2(const char *hname, int port, const char *path, const char *query, const char *post, int plen, const char *ctype, int *outlen) {   /* logs every request for the speed meter */
    uint64_t t = net_ms(); char *r = http_req2_(hname, port, path, query, post, plen, ctype, outlen); char b[64]; const char *q = query; const char *amp = strchr(q, '&');
    snprintf(b, sizeof b, "%.*s %dms %s", (int)(amp ? amp - q : (strlen(q) > 14 ? 14 : strlen(q))), q, (int)(net_ms() - t), r ? (strstr(r, "\nSTAT\t") ? "OK+STAT" : "OK") : http_err);
    netlog_add(b); return r;
}
#ifndef NOW_PATH
#define NOW_PATH "/online/now.php"   /* the Dreamcast Now! feed (a separate file on dc99.net) */
#endif
static char *http_req(const char *query, const char *post, int *outlen) {   /* "N:..." asks the Dreamcast Now! feed instead of the DC99 one */
    if(!strncmp(query, "N:", 2)) return http_req2(DC99_HOST, DC99_PORT, NOW_PATH, query + 2, post, post ? (int)strlen(post) : 0, "application/x-www-form-urlencoded", outlen);
    return http_req2(DC99_HOST, DC99_PORT, DC99_PATH, query, post, post ? (int)strlen(post) : 0, "application/x-www-form-urlencoded", outlen); }
static char *http_get(const char *query, int *outlen) { return http_req(query, NULL, outlen); }
static void urlenc(const char *in, char *out, int cap) {
    static const char hx[] = "0123456789ABCDEF"; int o = 0;
    for(; *in && o < cap - 4; in++) { unsigned char c = (unsigned char)*in;
        if(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = (char)c; else if(c == ' ') out[o++] = '+'; else { out[o++] = '%'; out[o++] = hx[c >> 4]; out[o++] = hx[c & 15]; } }
    out[o] = 0;
}
#endif /* DC99_NET_LINK_ONLY */
