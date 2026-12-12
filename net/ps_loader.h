/* Single-worker asynchronous resource loader. */
#ifndef PS_LOADER_H
#define PS_LOADER_H

#include "ps_url.h"
#include "../core/ps_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Outstanding requests. A page of images can exceed this; the overflow is
 * dropped and those images simply do not appear, which beats unbounded queue
 * growth on hostile input. */
#define PS_LOADER_QUEUE_MAX PS_CFG_LOADER_QUEUE

typedef enum {
    PS_JOB_PAGE = 0,
    PS_JOB_IMAGE,
    PS_JOB_FRAME,
    PS_JOB_AUDIO,
    PS_JOB_BANK,

    /* A .class file for an <applet>. Kilobytes, like an image, and delivered
     * the same way - the applet cache runs it on arrival. */
    PS_JOB_APPLET,

    /* A Flash movie named by an <embed> or <object>. Same size class as an
     * applet and delivered the same way; the shell parses it on arrival. */
    PS_JOB_SWF
} ps_job_kind;

typedef struct {
    ps_job_kind kind;
    char        url[PS_URL_MAX];
    char        final_url[PS_URL_MAX];

    int    ok;         /* non-zero when data is valid */
    int    status;     /* HTTP status, when there was one */
    char   err[64];    /* DC99 Web: why it failed, in words */
    int    https_failed; /* DC99: the console's TLS could not open it */
    int    via_helper;   /* DC99: arrived through the dc99.net https helper */
    char  *data;       /* caller takes ownership and frees */
    size_t len;
} ps_job_result;

typedef struct ps_loader ps_loader;

ps_loader *ps_loader_create(void);
void       ps_loader_destroy(ps_loader *l);

/* Enqueues a fetch. Returns 0 if queued. Never blocks. */
int ps_loader_request(ps_loader *l, ps_job_kind kind, const char *url);

/* Same, but POSTs body as application/x-www-form-urlencoded. The body is
 * copied, so the caller may free it immediately. */
int ps_loader_request_post(ps_loader *l, const char *url, const char *body);

/* Longest form body we will send. A DC-era form that exceeds this is far more
 * likely to be a bug than a real submission. */
#define PS_LOADER_BODY_MAX PS_CFG_MAX_BODY_BYTES

/* Non-blocking. Returns 1 and fills out when a job has finished. */
int ps_loader_poll(ps_loader *l, ps_job_result *out);

/* Requests in flight or waiting, for progress display. */
int ps_loader_pending(ps_loader *l);
void ps_loader_resume(ps_loader *l);
int  ps_loader_busy(ps_loader *l);   /* DC99: the page has taken what was waiting; carry on downloading */
int  ps_loader_in_flight(ps_loader *l);
/* DC99: two questions that ps_loader_pending does not answer once the loader
 * can pause. ps_loader_pending is "is a transfer running right now" (0 while
 * paused, so the page can take and decode what arrived); ps_loader_busy is
 * "is this page still loading" (counts paused work); ps_loader_idle is "is
 * the worker out of ps_http", for code that uses ps_http itself. */
int  ps_loader_idle(ps_loader *l);

/* Abandons queued work, e.g. when navigating away mid-load. Results already
 * completed are discarded too. */
void ps_loader_cancel_all(ps_loader *l);

#ifdef __cplusplus
}
#endif

#endif /* PS_LOADER_H */
