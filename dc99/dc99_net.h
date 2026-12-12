#ifndef DC99_NET_H
#define DC99_NET_H
#ifdef __cplusplus
extern "C" {
#endif
int dc99_net_connect(void);        /* DC99's "Auto" connect with the player's saved DC99 / flash settings: 0 = online */
int dc99_net_up(void);
/* 1 while the connection is usable. Notices a dropped modem line (and then
 * returns 0 until dc99_net_connect dials again). */
int dc99_net_link_ok(void);
const char *dc99_net_stage(void);  /* what it is doing right now, for the connect screen */
const char *dc99_net_error(void);
const char *dc99_net_how(void);    /* e.g. "Broadband Adapter, DHCP" */
struct in_addr;
int dc99_net_resolve(const char *host, struct in_addr *out);   /* DC99's resolver: 0 = found */
#ifdef __cplusplus
}
#endif
#endif
