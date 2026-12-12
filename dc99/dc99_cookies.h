#ifndef DC99_COOKIES_H
#define DC99_COOKIES_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void dc99_cookies_set(const char *host, const char *path, int secure_origin, const char *set_cookie_value);
int  dc99_cookies_header(const char *host, const char *path, int secure, char *out, size_t max);  /* "Cookie: ...\r\n" or "" */
void dc99_cookies_server_date(const char *http_date);
void dc99_cookies_load(void);
int  dc99_cookies_pump(int busy);   /* main thread, every frame: saves to the VMU a few seconds after a change */
void dc99_cookies_clear(void);
int  dc99_cookies_count(void);
#ifdef __cplusplus
}
#endif
#endif
