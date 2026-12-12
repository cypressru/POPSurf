#ifndef DC99_UPLOAD_H
#define DC99_UPLOAD_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* A POST body standing in for a binary upload: the real body (multipart, with VMU data in it) waits in dc99_upload */
#define DC99_UPLOAD_BODY "\x01" "DC99UPLOAD"
void dc99_upload_set(const char *data, size_t len, const char *content_type);
int  dc99_upload_take(char **data, size_t *len, char *ctype, size_t ctmax);   /* 1 = got one (caller frees data) */

/* The VMU saves a file box can send */
int         dc99_vmu_list(void);                         /* scans every VMU, returns how many saves */
const char *const *dc99_vmu_labels(void);                /* "A1  REZ_SAVE  (12 blocks)" ... */
int         dc99_vmu_read(int i, char *name, size_t nmax, char **data, size_t *len);   /* 0 = ok (caller frees data) */
void        dc99_vmu_dpheader(int i, char *out, size_t max);   /* Dream Passport's "filename=..&fs=..&tm=.." line for that save */
#ifdef __cplusplus
}
#endif
#endif
