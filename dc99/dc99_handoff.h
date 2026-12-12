#ifndef DC99_HANDOFF_H
#define DC99_HANDOFF_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void        dc99_handoff_init(void);                                   /* first thing in main() */
const char *dc99_handoff_get(const char *key, char *out, size_t max);  /* NULL when the key isn't there */
int         dc99_handoff_start_url(char *out, size_t max);             /* 1 = a first page was handed over (p.* added) */
int         dc99_handoff_has_return(void);
const char *dc99_handoff_return_name(void);
int         dc99_handoff_go_back(void);                                /* starts the program we came from; -1 if none */
#ifdef __cplusplus
}
#endif
#endif
