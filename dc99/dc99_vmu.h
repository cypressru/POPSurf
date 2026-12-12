#ifndef DC99_VMU_H
#define DC99_VMU_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int  dc99_vmu_is_download(const char *url);                                     /* .vmi / .vms / .dci */
int  dc99_vmu_prepare(const char *url, const char *head, char *page, size_t max); /* downloads; page = the "save to which VMU?" page */
int  dc99_vmu_save(int which, const char *head, char *page, size_t max);         /* page = the result */
void dc99_vmu_cancel(void);
#ifdef __cplusplus
}
#endif
#endif
