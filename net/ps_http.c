#include "ps_http.h"
#include "../dc99/dc99_net.h"
#include "../dc99/dc99_cookies.h"

/* DC99 edition: the https helper (dc99/online-web.php). The Dreamcast talks to
 * it in plain HTTP and it fetches the https page, so the page, its cookies and
 * anything typed into its forms cross the network unencrypted and pass through
 * that server. It is therefore off unless the user turns it on, and even then
 * only used when the console's own TLS cannot open the site (TLS 1.3-only
 * servers, certificate chains BearSSL cannot follow). */
#ifndef DC99_TUNNEL_HOST
#define DC99_TUNNEL_HOST "dc99.net"
#endif
#define DC99_TUNNEL_PATH "/online/web.php?u="
#ifndef DC99_TUNNEL_PORT
#define DC99_TUNNEL_PORT 80
#endif
static int g_https_helper;

/* The page a request is really for, so its cookies are the ones sent and kept.
 * Through the helper the socket goes to dc99.net, but the cookies, redirects
 * and address stay the https site's own. */
static const ps_url *g_origin;
static int           g_origin_secure;

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <bearssl.h>

static const unsigned char TA0_DN[] = {
	0x30, 0x4F, 0x31, 0x0B, 0x30, 0x09, 0x06, 0x03, 0x55, 0x04, 0x06, 0x13,
	0x02, 0x55, 0x53, 0x31, 0x29, 0x30, 0x27, 0x06, 0x03, 0x55, 0x04, 0x0A,
	0x13, 0x20, 0x49, 0x6E, 0x74, 0x65, 0x72, 0x6E, 0x65, 0x74, 0x20, 0x53,
	0x65, 0x63, 0x75, 0x72, 0x69, 0x74, 0x79, 0x20, 0x52, 0x65, 0x73, 0x65,
	0x61, 0x72, 0x63, 0x68, 0x20, 0x47, 0x72, 0x6F, 0x75, 0x70, 0x31, 0x15,
	0x30, 0x13, 0x06, 0x03, 0x55, 0x04, 0x03, 0x13, 0x0C, 0x49, 0x53, 0x52,
	0x47, 0x20, 0x52, 0x6F, 0x6F, 0x74, 0x20, 0x58, 0x31
};

static const unsigned char TA0_RSA_N[] = {
	0xAD, 0xE8, 0x24, 0x73, 0xF4, 0x14, 0x37, 0xF3, 0x9B, 0x9E, 0x2B, 0x57,
	0x28, 0x1C, 0x87, 0xBE, 0xDC, 0xB7, 0xDF, 0x38, 0x90, 0x8C, 0x6E, 0x3C,
	0xE6, 0x57, 0xA0, 0x78, 0xF7, 0x75, 0xC2, 0xA2, 0xFE, 0xF5, 0x6A, 0x6E,
	0xF6, 0x00, 0x4F, 0x28, 0xDB, 0xDE, 0x68, 0x86, 0x6C, 0x44, 0x93, 0xB6,
	0xB1, 0x63, 0xFD, 0x14, 0x12, 0x6B, 0xBF, 0x1F, 0xD2, 0xEA, 0x31, 0x9B,
	0x21, 0x7E, 0xD1, 0x33, 0x3C, 0xBA, 0x48, 0xF5, 0xDD, 0x79, 0xDF, 0xB3,
	0xB8, 0xFF, 0x12, 0xF1, 0x21, 0x9A, 0x4B, 0xC1, 0x8A, 0x86, 0x71, 0x69,
	0x4A, 0x66, 0x66, 0x6C, 0x8F, 0x7E, 0x3C, 0x70, 0xBF, 0xAD, 0x29, 0x22,
	0x06, 0xF3, 0xE4, 0xC0, 0xE6, 0x80, 0xAE, 0xE2, 0x4B, 0x8F, 0xB7, 0x99,
	0x7E, 0x94, 0x03, 0x9F, 0xD3, 0x47, 0x97, 0x7C, 0x99, 0x48, 0x23, 0x53,
	0xE8, 0x38, 0xAE, 0x4F, 0x0A, 0x6F, 0x83, 0x2E, 0xD1, 0x49, 0x57, 0x8C,
	0x80, 0x74, 0xB6, 0xDA, 0x2F, 0xD0, 0x38, 0x8D, 0x7B, 0x03, 0x70, 0x21,
	0x1B, 0x75, 0xF2, 0x30, 0x3C, 0xFA, 0x8F, 0xAE, 0xDD, 0xDA, 0x63, 0xAB,
	0xEB, 0x16, 0x4F, 0xC2, 0x8E, 0x11, 0x4B, 0x7E, 0xCF, 0x0B, 0xE8, 0xFF,
	0xB5, 0x77, 0x2E, 0xF4, 0xB2, 0x7B, 0x4A, 0xE0, 0x4C, 0x12, 0x25, 0x0C,
	0x70, 0x8D, 0x03, 0x29, 0xA0, 0xE1, 0x53, 0x24, 0xEC, 0x13, 0xD9, 0xEE,
	0x19, 0xBF, 0x10, 0xB3, 0x4A, 0x8C, 0x3F, 0x89, 0xA3, 0x61, 0x51, 0xDE,
	0xAC, 0x87, 0x07, 0x94, 0xF4, 0x63, 0x71, 0xEC, 0x2E, 0xE2, 0x6F, 0x5B,
	0x98, 0x81, 0xE1, 0x89, 0x5C, 0x34, 0x79, 0x6C, 0x76, 0xEF, 0x3B, 0x90,
	0x62, 0x79, 0xE6, 0xDB, 0xA4, 0x9A, 0x2F, 0x26, 0xC5, 0xD0, 0x10, 0xE1,
	0x0E, 0xDE, 0xD9, 0x10, 0x8E, 0x16, 0xFB, 0xB7, 0xF7, 0xA8, 0xF7, 0xC7,
	0xE5, 0x02, 0x07, 0x98, 0x8F, 0x36, 0x08, 0x95, 0xE7, 0xE2, 0x37, 0x96,
	0x0D, 0x36, 0x75, 0x9E, 0xFB, 0x0E, 0x72, 0xB1, 0x1D, 0x9B, 0xBC, 0x03,
	0xF9, 0x49, 0x05, 0xD8, 0x81, 0xDD, 0x05, 0xB4, 0x2A, 0xD6, 0x41, 0xE9,
	0xAC, 0x01, 0x76, 0x95, 0x0A, 0x0F, 0xD8, 0xDF, 0xD5, 0xBD, 0x12, 0x1F,
	0x35, 0x2F, 0x28, 0x17, 0x6C, 0xD2, 0x98, 0xC1, 0xA8, 0x09, 0x64, 0x77,
	0x6E, 0x47, 0x37, 0xBA, 0xCE, 0xAC, 0x59, 0x5E, 0x68, 0x9D, 0x7F, 0x72,
	0xD6, 0x89, 0xC5, 0x06, 0x41, 0x29, 0x3E, 0x59, 0x3E, 0xDD, 0x26, 0xF5,
	0x24, 0xC9, 0x11, 0xA7, 0x5A, 0xA3, 0x4C, 0x40, 0x1F, 0x46, 0xA1, 0x99,
	0xB5, 0xA7, 0x3A, 0x51, 0x6E, 0x86, 0x3B, 0x9E, 0x7D, 0x72, 0xA7, 0x12,
	0x05, 0x78, 0x59, 0xED, 0x3E, 0x51, 0x78, 0x15, 0x0B, 0x03, 0x8F, 0x8D,
	0xD0, 0x2F, 0x05, 0xB2, 0x3E, 0x7B, 0x4A, 0x1C, 0x4B, 0x73, 0x05, 0x12,
	0xFC, 0xC6, 0xEA, 0xE0, 0x50, 0x13, 0x7C, 0x43, 0x93, 0x74, 0xB3, 0xCA,
	0x74, 0xE7, 0x8E, 0x1F, 0x01, 0x08, 0xD0, 0x30, 0xD4, 0x5B, 0x71, 0x36,
	0xB4, 0x07, 0xBA, 0xC1, 0x30, 0x30, 0x5C, 0x48, 0xB7, 0x82, 0x3B, 0x98,
	0xA6, 0x7D, 0x60, 0x8A, 0xA2, 0xA3, 0x29, 0x82, 0xCC, 0xBA, 0xBD, 0x83,
	0x04, 0x1B, 0xA2, 0x83, 0x03, 0x41, 0xA1, 0xD6, 0x05, 0xF1, 0x1B, 0xC2,
	0xB6, 0xF0, 0xA8, 0x7C, 0x86, 0x3B, 0x46, 0xA8, 0x48, 0x2A, 0x88, 0xDC,
	0x76, 0x9A, 0x76, 0xBF, 0x1F, 0x6A, 0xA5, 0x3D, 0x19, 0x8F, 0xEB, 0x38,
	0xF3, 0x64, 0xDE, 0xC8, 0x2B, 0x0D, 0x0A, 0x28, 0xFF, 0xF7, 0xDB, 0xE2,
	0x15, 0x42, 0xD4, 0x22, 0xD0, 0x27, 0x5D, 0xE1, 0x79, 0xFE, 0x18, 0xE7,
	0x70, 0x88, 0xAD, 0x4E, 0xE6, 0xD9, 0x8B, 0x3A, 0xC6, 0xDD, 0x27, 0x51,
	0x6E, 0xFF, 0xBC, 0x64, 0xF5, 0x33, 0x43, 0x4F
};

static const unsigned char TA0_RSA_E[] = {
	0x01, 0x00, 0x01
};

static const br_x509_trust_anchor TAs[1] = {
	{
		{ (unsigned char *)TA0_DN, sizeof TA0_DN },
		BR_X509_TA_CA,
		{
			BR_KEYTYPE_RSA,
			{ .rsa = {
				(unsigned char *)TA0_RSA_N, sizeof TA0_RSA_N,
				(unsigned char *)TA0_RSA_E, sizeof TA0_RSA_E,
			} }
		}
	}
};

#define TAs_NUM   1

typedef struct { unsigned char *data; size_t len, cap; int failed; } ps_ca_blob;
typedef struct {
    br_x509_trust_anchor *anchors;
    size_t count, cap;
} ps_ca_store;

static ps_ca_store g_runtime_ca;
static const br_x509_trust_anchor *g_trust_anchors = TAs;
static size_t g_trust_anchor_count = TAs_NUM;

static void ca_blob_append(void *ctx, const void *src, size_t len)
{
    ps_ca_blob *b = (ps_ca_blob *)ctx;
    unsigned char *p;
    size_t cap;

    if(b->failed || !len) return;
    if(b->len + len < b->len) { b->failed = 1; return; }
    if(b->len + len > b->cap) {
        cap = b->cap ? b->cap * 2 : 128;
        while(cap < b->len + len) cap *= 2;
        p = (unsigned char *)realloc(b->data, cap);
        if(!p) { b->failed = 1; return; }
        b->data = p; b->cap = cap;
    }
    memcpy(b->data + b->len, src, len);
    b->len += len;
}

static void ca_cert_push(void *ctx, const void *src, size_t len)
{
    br_x509_decoder_push((br_x509_decoder_context *)ctx, src, len);
}

static unsigned char *ca_copy(const unsigned char *src, size_t len)
{
    unsigned char *p = (unsigned char *)malloc(len ? len : 1);
    if(p && len) memcpy(p, src, len);
    return p;
}

static void ca_store_free(ps_ca_store *s)
{
    size_t i;
    for(i = 0; i < s->count; i++) {
        br_x509_trust_anchor *ta = &s->anchors[i];
        free(ta->dn.data);
        if(ta->pkey.key_type == BR_KEYTYPE_RSA) {
            free(ta->pkey.key.rsa.n); free(ta->pkey.key.rsa.e);
        } else if(ta->pkey.key_type == BR_KEYTYPE_EC) {
            free(ta->pkey.key.ec.q);
        }
    }
    free(s->anchors);
    memset(s, 0, sizeof *s);
}

static int ca_store_add(ps_ca_store *s, br_x509_decoder_context *dc,
                        ps_ca_blob *dn)
{
    br_x509_pkey *pk = br_x509_decoder_get_pkey(dc);
    br_x509_trust_anchor *ta;

    if(!pk || dn->failed || !dn->len || !br_x509_decoder_isCA(dc)) return -1;
    if(s->count == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 32;
        void *p = realloc(s->anchors, cap * sizeof *s->anchors);
        if(!p) return -1;
        s->anchors = (br_x509_trust_anchor *)p; s->cap = cap;
    }
    ta = &s->anchors[s->count];
    memset(ta, 0, sizeof *ta);
    ta->dn.data = dn->data; ta->dn.len = dn->len;
    ta->flags = BR_X509_TA_CA; ta->pkey.key_type = pk->key_type;
    if(pk->key_type == BR_KEYTYPE_RSA) {
        ta->pkey.key.rsa.n = ca_copy(pk->key.rsa.n, pk->key.rsa.nlen);
        ta->pkey.key.rsa.nlen = pk->key.rsa.nlen;
        ta->pkey.key.rsa.e = ca_copy(pk->key.rsa.e, pk->key.rsa.elen);
        ta->pkey.key.rsa.elen = pk->key.rsa.elen;
        if(!ta->pkey.key.rsa.n || !ta->pkey.key.rsa.e) goto fail;
    } else if(pk->key_type == BR_KEYTYPE_EC) {
        ta->pkey.key.ec.curve = pk->key.ec.curve;
        ta->pkey.key.ec.q = ca_copy(pk->key.ec.q, pk->key.ec.qlen);
        ta->pkey.key.ec.qlen = pk->key.ec.qlen;
        if(!ta->pkey.key.ec.q) goto fail;
    } else goto fail;
    dn->data = NULL; dn->len = dn->cap = 0;
    s->count++;
    return 0;
fail:
    if(pk->key_type == BR_KEYTYPE_RSA) {
        free(ta->pkey.key.rsa.n); free(ta->pkey.key.rsa.e);
    } else if(pk->key_type == BR_KEYTYPE_EC) free(ta->pkey.key.ec.q);
    memset(ta, 0, sizeof *ta);
    return -1;
}

static int ca_store_parse_pem(ps_ca_store *out, const void *data, size_t len)
{
    br_pem_decoder_context pc;
    br_x509_decoder_context dc;
    ps_ca_blob dn = { NULL, 0, 0, 0 };
    const unsigned char *buf = (const unsigned char *)data;
    size_t off = 0;
    int in_cert = 0;

    memset(out, 0, sizeof *out);
    br_pem_decoder_init(&pc);
    while(off < len) {
        size_t used = br_pem_decoder_push(&pc, buf + off, len - off);
        int event;
        off += used;
        event = br_pem_decoder_event(&pc);
        if(event == BR_PEM_BEGIN_OBJ) {
            in_cert = !strcmp(br_pem_decoder_name(&pc), "CERTIFICATE");
            if(in_cert) {
                free(dn.data); memset(&dn, 0, sizeof dn);
                br_x509_decoder_init(&dc, ca_blob_append, &dn);
                br_pem_decoder_setdest(&pc, ca_cert_push, &dc);
            } else br_pem_decoder_setdest(&pc, NULL, NULL);
        } else if(event == BR_PEM_END_OBJ) {
            if(in_cert && ca_store_add(out, &dc, &dn) != 0) goto fail;
            in_cert = 0; br_pem_decoder_setdest(&pc, NULL, NULL);
        } else if(event == BR_PEM_ERROR || !used) goto fail;
    }
    free(dn.data);
    if(in_cert || out->count < 16) goto fail_store;
    return 0;
fail:
    free(dn.data);
fail_store:
    ca_store_free(out);
    return -1;
}

/* ISRG Root X1 is only the bootstrap for fetching curl's current Mozilla CA
 * extract. Normal browsing switches to that runtime trust store before the
 * first page is opened. */

/* One persistent connection to the current origin. */

typedef struct {
    int  fd;
    char host[PS_URL_HOST_MAX];
    int  port;
    int  tls;
    br_ssl_client_context  ssl;
    br_x509_minimal_context x509;
    br_sslio_context       io;
    unsigned char          tls_buf[BR_SSL_BUFSIZE_MONO];
} ps_conn;

static ps_conn g_conn = { .fd = -1 };
static int g_last_tls_error;
/* Server time minus console time, learned from the authenticated Date of the
 * CA download. Many Dreamcasts have a flat clock battery; an offset rather than
 * a fixed time keeps certificate dates right for the whole session. */
static time_t g_net_time_off;
static int    g_net_time_ok;
static int g_bootstrap_time_bypass;
/* The runtime trust store is fetched the first time an https page is opened,
 * not at boot: over a 33.6k modem the bundle costs about a minute. */
static int g_trust_state;   /* 0 not tried, 1 loaded, -1 failed this attempt */
static int g_trust_loading;
/* Set by fetch_wire: the last request failed before any of it reached the
 * site (connect, TLS handshake or certificate). Only then is it safe to send
 * a POST again by another route. */
static int g_failed_before_send;
static int g_conn_reused;

/* Optional HTTP proxy. Empty host means direct access. */
static struct {
    char host[PS_URL_HOST_MAX];
    int  port;
} g_proxy;

static void conn_close(void)
{
    if(g_conn.fd >= 0)
        close(g_conn.fd);
    g_conn.fd      = -1;
    g_conn.host[0] = '\0';
    g_conn.port    = 0;
    g_conn.tls     = 0;
}

static int sock_read(void *ctx, unsigned char *buf, size_t len)
{
    ps_conn *c = (ps_conn *)ctx;
    ssize_t  n = recv(c->fd, buf, len, 0);

    return n > 0 ? (int)n : -1;
}

static int sock_write(void *ctx, const unsigned char *buf, size_t len)
{
    ps_conn *c = (ps_conn *)ctx;
    ssize_t  n = send(c->fd, buf, len, 0);

    return n > 0 ? (int)n : -1;
}

static int conn_read(ps_conn *c, void *buf, size_t len)
{
    if(c->tls)
        return br_sslio_read(&c->io, buf, len);
    return (int)recv(c->fd, buf, len, 0);
}

static int conn_write(ps_conn *c, const void *buf, size_t len)
{
    if(c->tls)
        return br_sslio_write(&c->io, buf, len);
    return (int)send(c->fd, buf, len, 0);
}

static int conn_tls_error(const ps_conn *c)
{
    return c->tls &&
           br_ssl_engine_current_state(&c->ssl.eng) == BR_SSL_CLOSED &&
           br_ssl_engine_last_error(&c->ssl.eng) != BR_ERR_OK;
}

static void remember_tls_error(const ps_conn *c)
{
    if(c->tls)
        g_last_tls_error = br_ssl_engine_last_error(&c->ssl.eng);
}

/* ---------------------------------------------------------------------------
 * Buffered socket reader.
 *
 * Keep-alive means the response must be framed exactly: read one byte too many
 * and it belongs to the next response. So everything is read through this,
 * which never consumes past what it is asked for.
 */

typedef struct {
    ps_conn *conn;
    char   buf[2048];
    size_t pos, len;
    size_t line_len;
    int    eof;
} ps_reader;

static void rd_init(ps_reader *r, ps_conn *conn)
{
    r->conn = conn;
    r->pos = r->len = 0;
    r->line_len = 0;
    r->eof = 0;
}

static int rd_fill(ps_reader *r)
{
    ssize_t n;

    if(r->pos < r->len)
        return 1;
    if(r->eof)
        return 0;

    n = conn_read(r->conn, r->buf, sizeof r->buf);
    if(n <= 0) {
        r->eof = 1;
        return 0;
    }

    r->pos = 0;
    r->len = (size_t)n;
    return 1;
}

/* Reads a CRLF- or LF-terminated line, stripping the terminator. Returns
 * length, or -1 on EOF or overflow. */
static int rd_line(ps_reader *r, char *out, size_t max)
{
    size_t n = 0;

    r->line_len = 0;

    for(;;) {
        int c;

        if(!rd_fill(r))
            return n ? (int)n : -1;

        c = (unsigned char)r->buf[r->pos++];

        if(c == '\n') {
            if(n && out[n - 1] == '\r')
                n--;
            out[n] = '\0';
            return (int)n;
        }

        r->line_len++;
        /* Keep consuming an oversized header so the next call starts on the
         * next header. Its prefix remains available for matching, while the
         * full byte count still contributes to the aggregate header cap. */
        if(n + 1 < max)
            out[n++] = (char)c;
    }
}

/* Reads exactly n bytes. Returns 0 on success. */
/* Bytes of the current body received so far, and how many are expected.
 * Written only by the loader's single worker and read by the render thread
 * for the progress bar, where a torn read costs at worst one stale frame of a
 * number that is already changing. That is much cheaper than a lock on the
 * receive path. */
static volatile size_t g_body_got, g_body_total;

void ps_http_progress(size_t *got, size_t *total)
{
    if(got)   *got   = g_body_got;
    if(total) *total = g_body_total;
}

static int rd_exact(ps_reader *r, char *out, size_t n)
{
    while(n) {
        size_t avail;

        if(!rd_fill(r))
            return -1;

        avail = r->len - r->pos;
        if(avail > n)
            avail = n;

        memcpy(out, r->buf + r->pos, avail);
        r->pos += avail;
        out    += avail;
        n      -= avail;
        g_body_got += avail;
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * Growable byte buffer with a hard ceiling.
 */

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} ps_buf;

static void buf_free(ps_buf *b)
{
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

static int buf_reserve(ps_buf *b, size_t need, size_t max)
{
    size_t want;
    char  *p;

    if(need + 1 <= b->cap)
        return 0;
    if(need > max)
        return -1;

    /* Doubling is right while streaming a chunked body of unknown length, but
     * when the size is already known - Content-Length, which is how a
     * soundbank arrives - it overshoots badly. A 2.1MB bank would round up to
     * 4MB and, because realloc has to hold both copies while it moves, peak
     * at over 6MB on a machine with 16MB total. Ask for what was asked for. */
    want = b->cap ? b->cap : need + 1;
    while(want < need + 1)
        want *= 2;
    if(want > max + 1)
        want = max + 1;

    p = (char *)realloc(b->data, want);
    if(!p)
        return -1;

    b->data = p;
    b->cap  = want;
    return 0;
}

/* ---------------------------------------------------------------------------
 * DNS cache.
 *
 * getaddrinfo per subresource is a needless round trip on a machine where a
 * round trip can be half a second.
 */

#define PS_DNS_CACHE_MAX 8

typedef struct {
    char               host[PS_URL_HOST_MAX];
    struct sockaddr_in addr;
    int                used;
} ps_dns_entry;

static ps_dns_entry g_dns[PS_DNS_CACHE_MAX];
static int          g_dns_next;

static int resolve_host(const char *host, int port, struct sockaddr_in *out)
{
    struct addrinfo  hints, *ai = NULL;
    char             portstr[8];
    int              i;

    for(i = 0; i < PS_DNS_CACHE_MAX; i++) {
        if(g_dns[i].used && !strcmp(g_dns[i].host, host)) {
            *out = g_dns[i].addr;
            out->sin_port = htons((uint16_t)port);
            return 0;
        }
    }

    /* DC99 edition: DC99's resolver waits for the router's ARP answer,
     * retries a slow modem DNS, then falls back to public DNS servers (see
     * dc99/README.md) and remembers what worked. */
    {
        struct in_addr ia;

        (void)hints; (void)ai; (void)portstr;
        if(dc99_net_resolve(host, &ia) != 0)
            return -1;
        memset(out, 0, sizeof *out);
        out->sin_family = AF_INET;
        out->sin_port   = htons((uint16_t)port);
        out->sin_addr   = ia;
    }

    if(strlen(host) < sizeof g_dns[0].host) {
        /* Round-robin eviction. There is no TTL handling: a browser session on
         * this hardware is short, and a stale entry costs one failed load. */
        ps_dns_entry *e = &g_dns[g_dns_next];

        g_dns_next = (g_dns_next + 1) % PS_DNS_CACHE_MAX;
        strcpy(e->host, host);
        e->addr = *out;
        e->used = 1;
    }

    return 0;
}

/* ---------------------------------------------------------------------------
 * Connection management.
 */

static int proxy_tunnel(int fd, const ps_url *url)
{
    char req[PS_URL_HOST_MAX + 128];
    char head[512];
    size_t used = 0;
    int n;
    int complete = 0;

    n = snprintf(req, sizeof req,
                 "CONNECT %s:%d HTTP/1.1\r\nHost: %s:%d\r\n"
                 "User-Agent: " PS_HTTP_USER_AGENT "\r\n\r\n",
                 url->host, url->port, url->host, url->port);
    if(n < 0 || (size_t)n >= sizeof req)
        return -1;
    {
        size_t off = 0;
        while(off < (size_t)n) {
            ssize_t sent = send(fd, req + off, (size_t)n - off, 0);
            if(sent <= 0)
                return -1;
            off += (size_t)sent;
        }
    }

    /* Do not read beyond the CONNECT header: the next byte belongs to TLS. */
    while(used + 1 < sizeof head) {
        ssize_t got = recv(fd, head + used, 1, 0);

        if(got != 1)
            return -1;
        used++;
        head[used] = '\0';
        if((used >= 4 && !memcmp(head + used - 4, "\r\n\r\n", 4)) ||
           (used >= 2 && !memcmp(head + used - 2, "\n\n", 2))) {
            complete = 1;
            break;
        }
    }
    return (complete && !strncmp(head, "HTTP/1.", 7) && used >= 12 &&
            head[9] == '2' && head[10] == '0' && head[11] == '0') ? 0 : -1;
}

static int accept_certificate_dates(void *ctx, uint32_t nbd, uint32_t nbs,
                                    uint32_t nad, uint32_t nas)
{
    (void)ctx; (void)nbd; (void)nbs; (void)nad; (void)nas;
    return 0;
}

static int tls_start(ps_conn *c, const char *host)
{
    unsigned char entropy[32];
    time_t now;
    int rnd, got = 0;

    br_ssl_client_init_full(&c->ssl, &c->x509, g_trust_anchors,
                            g_trust_anchor_count);
    br_ssl_engine_set_buffer(&c->ssl.eng, c->tls_buf,
                             sizeof c->tls_buf, 0);

    now = time(NULL) + (g_net_time_ok ? g_net_time_off : 0);
    if(now < (time_t)1577836800) {
        if(!g_bootstrap_time_bypass)
            return -1;
        /* Only the pinned-root CA bootstrap may establish authenticated
         * network time when the console RTC is unset. Hostname and chain
         * verification remain active. */
        br_x509_minimal_set_time_callback(&c->x509, NULL,
                                          accept_certificate_dates);
    } else {
        br_x509_minimal_set_time(&c->x509,
            (uint32_t)((uint64_t)now / 86400u) + 719528u,
            (uint32_t)((uint64_t)now % 86400u));
    }

    rnd = open("/dev/urandom", O_RDONLY);
    if(rnd >= 0) {
        while(got < (int)sizeof entropy) {
            int n = (int)read(rnd, entropy + got, sizeof entropy - (size_t)got);
            if(n <= 0)
                break;
            got += n;
        }
        close(rnd);
    }
    if(got != (int)sizeof entropy)
        return -1;
    br_ssl_engine_inject_entropy(&c->ssl.eng, entropy, sizeof entropy);
    memset(entropy, 0, sizeof entropy);

    if(!br_ssl_client_reset(&c->ssl, host, 0))
        return -1;
    br_sslio_init(&c->io, &c->ssl.eng, sock_read, c, sock_write, c);
    c->tls = 1;
    return 0;
}

static int open_socket(const char *host, int port, ps_http_result *err)
{
    struct sockaddr_in addr;
    int                fd;

    if(resolve_host(host, port, &addr) != 0) {
        *err = PS_HTTP_ERR_DNS;
        return -1;
    }

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if(fd < 0) {
        *err = PS_HTTP_ERR_CONNECT;
        return -1;
    }

    if(connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(fd);
        *err = PS_HTTP_ERR_CONNECT;
        return -1;
    }

    /* A stalled origin must not hang the browser forever. Not every KOS build
     * honours these, so failure is not fatal; the byte caps are the backstop. */
    {
        struct timeval tv;
        tv.tv_sec  = PS_HTTP_TIMEOUT_SEC;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }

    /* KOS gives every TCP socket a 64 KB send buffer, held until the socket is
     * deleted (30 s after a close we start, unless KOS carries the TIME-WAIT
     * patch in dc99/kos-patches). A browser sends a request line and the odd
     * form, so 16 KB is plenty: a whole TLS record still fits, and it is still
     * several round trips of upload on the BBA. Set after connect, because KOS
     * allocates the buffers in connect(). */
    {
        uint32_t sndbuf = 16 * 1024;
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof sndbuf);
    }
    return fd;
}

static ps_conn *get_connection(const ps_url *url, ps_http_result *err)
{
    int fd;

    /* Plain HTTP proxy connections can be reused across sites. An HTTPS
     * CONNECT tunnel belongs to one origin, so its pool key remains the
     * target host and port. */
    const int   want_tls = !strcmp(url->scheme, "https");
    const char *chost = g_proxy.host[0] ? g_proxy.host : url->host;
    int         cport = g_proxy.host[0] ? g_proxy.port : url->port;
    const char *keyhost = want_tls ? url->host : chost;
    int         keyport = want_tls ? url->port : cport;

    if(g_conn.fd >= 0 && g_conn.port == keyport && g_conn.tls == want_tls &&
       !strcmp(g_conn.host, keyhost)) {
        g_conn_reused = 1;
        return &g_conn;
    }
    g_conn_reused = 0;

    conn_close();

    fd = open_socket(chost, cport, err);
    if(fd < 0)
        return NULL;

    /* An HTTP-only proxy (Protoweb is one) refuses CONNECT. The https site is
     * then reached directly, which is what that mode did before TLS. */
    if(want_tls && g_proxy.host[0] && proxy_tunnel(fd, url) != 0) {
        close(fd);
        fd = open_socket(url->host, url->port, err);
        if(fd < 0)
            return NULL;
    }

    g_conn.fd   = fd;
    g_conn.port = keyport;
    g_conn.tls  = 0;
    strcpy(g_conn.host, keyhost);

    if(want_tls && tls_start(&g_conn, url->host) != 0) {
        conn_close();
        *err = PS_HTTP_ERR_TLS;
        return NULL;
    }
    return &g_conn;
}

static int send_all(ps_conn *conn, const char *buf, size_t len)
{
    size_t off = 0;

    while(off < len) {
        int n = conn_write(conn, buf + off, len - off);

        if(n <= 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

/* Range for the next request only, then cleared. The loader runs one worker
 * thread and issues one request at a time, so this needs no locking; it is
 * kept out of the signature because every redirect and retry path would
 * otherwise have to thread it through untouched. */
static char g_range[64];

/* ":8080" when the port is not the scheme's own; HTTP/1.1 wants it in Host. */
static const char *hostport(const ps_url *u)
{
    static char b[12];
    int def = !strcmp(u->scheme, "https") ? 443 : 80;

    if(u->port == def || u->port <= 0)
        return "";
    snprintf(b, sizeof b, ":%d", u->port);
    return b;
}

static int send_request(ps_conn *conn, const ps_url *url, const char *method,
                        const char *content_type, const void *body,
                        size_t body_len)
{
    char req[PS_URL_PATH_MAX + PS_URL_HOST_MAX + 384];
    int  n;

    /* No Accept-Encoding: without it servers send identity, which saves
     * shipping an inflate path before it is needed.
     *
     * The UA deliberately does not impersonate a desktop browser: origins that
     * serve a simple tree should keep doing so. */
    /* Through a proxy the request line carries the whole URL rather than just
     * the path - that absolute form is how the proxy learns which origin it is
     * being asked to fetch from, since it is not the origin itself. Host: is
     * sent either way: HTTP/1.1 requires it, and a proxy passes it along. */
    if(g_proxy.host[0] && !conn->tls) {
        char port[8];

        /* Only a non-default port belongs in the absolute URL; writing :80
         * would work but changes the origin's idea of its own address, which
         * some servers reflect back into redirects. */
        port[0] = '\0';
        if(url->port != 80)
            snprintf(port, sizeof port, ":%d", url->port);

        n = snprintf(req, sizeof req,
                     "%s http://%s%s%s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "User-Agent: " PS_HTTP_USER_AGENT "\r\n"
                     "Accept: text/html,text/plain,image/gif,image/png,image/jpeg,*/*\r\n"
                     "Accept-Charset: utf-8, iso-8859-1\r\n"
                     "Connection: keep-alive\r\n",
                     method, url->host, port, url->path, url->host);
    } else
        n = snprintf(req, sizeof req,
                     "%s %s HTTP/1.1\r\n"
                     "Host: %s%s\r\n"
                     "User-Agent: " PS_HTTP_USER_AGENT "\r\n"
                     "Accept: text/html,text/plain,image/gif,image/png,image/jpeg,*/*\r\n"
                     "Accept-Charset: utf-8, iso-8859-1\r\n"
                     "Connection: keep-alive\r\n",
                     method, url->path, url->host, hostport(url));

    if(n < 0 || (size_t)n >= sizeof req)
        return -1;

    if(g_range[0]) {
        int m = snprintf(req + n, sizeof req - (size_t)n, "%s", g_range);

        if(m < 0 || (size_t)(n + m) >= sizeof req)
            return -1;
        n += m;
    }

    if(g_origin) {   /* DC99 edition: cookies for the page's own site */
        char ck[2048];

        if(dc99_cookies_header(g_origin->host, g_origin->path, g_origin_secure,
                               ck, sizeof ck) &&
           (size_t)n + strlen(ck) < sizeof req) {
            memcpy(req + n, ck, strlen(ck) + 1);
            n += (int)strlen(ck);
        }
    }

    if(body) {
        int m = snprintf(req + n, sizeof req - (size_t)n,
                         "Content-Type: %s\r\n"
                         "Content-Length: %u\r\n",
                         content_type ? content_type
                                      : "application/x-www-form-urlencoded",
                         (unsigned)body_len);

        if(m < 0 || (size_t)(n + m) >= sizeof req)
            return -1;
        n += m;
    }

    if((size_t)n + 2 >= sizeof req)
        return -1;
    req[n++] = '\r';
    req[n++] = '\n';

    if(send_all(conn, req, (size_t)n) != 0)
        return -1;

    if(body && body_len && send_all(conn, (const char *)body, body_len) != 0)
        return -1;
    if(conn->tls && br_sslio_flush(&conn->io) != 0)
        return -1;

    return 0;
}

/* ---------------------------------------------------------------------------
 * Response parsing.
 */

typedef struct {
    int    status;
    long   content_length;   /* -1 when absent */
    long   range_total;      /* from Content-Range; -1 when absent */
    int    chunked;
    int    close_after;
    char   location[PS_URL_MAX];
    char   content_type[128];
    time_t server_time;
} ps_resp_head;

static time_t parse_http_date(const char *s)
{
    static const char *months[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    struct tm tm;
    char mon[4], zone[4];
    int day, year, hour, min, sec, i;

    if(sscanf(s, "%*3s, %d %3s %d %d:%d:%d %3s",
              &day, mon, &year, &hour, &min, &sec, zone) != 7 ||
       strcmp(zone, "GMT"))
        return 0;
    for(i = 0; i < 12 && strcmp(mon, months[i]); i++) {}
    if(i == 12 || year < 2020 || day < 1 || day > 31 ||
       hour < 0 || hour > 23 || min < 0 || min > 59 ||
       sec < 0 || sec > 60)
        return 0;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = year - 1900;
    tm.tm_mon  = i;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min  = min;
    tm.tm_sec  = sec;
    return timegm(&tm);
}

static void header_value(const char *line, const char *name,
                         char *out, size_t max)
{
    size_t nl = strlen(name);
    const char *v;

    if(strncasecmp(line, name, nl) || line[nl] != ':')
        return;

    v = line + nl + 1;
    while(*v == ' ' || *v == '\t')
        v++;

    if(strlen(v) < max)
        strcpy(out, v);
}

static ps_http_result read_head(ps_reader *r, ps_resp_head *h)
{
    char   line[1024];
    size_t total = 0;
    int    n;

    memset(h, 0, sizeof *h);
    h->content_length = -1;
    h->range_total    = -1;

    n = rd_line(r, line, sizeof line);
    if(n < 0)
        return PS_HTTP_ERR_PROTOCOL;
    if(strncmp(line, "HTTP/1.", 7))
        return PS_HTTP_ERR_PROTOCOL;

    /* HTTP/1.0 is close-by-default unless it opts in. */
    if(line[7] == '0')
        h->close_after = 1;

    h->status = atoi(line + 9);
    if(h->status < 100 || h->status > 599)
        return PS_HTTP_ERR_PROTOCOL;

    for(;;) {
        char buf[512];

        n = rd_line(r, line, sizeof line);
        if(n < 0)
            return PS_HTTP_ERR_PROTOCOL;
        if(n == 0)
            break;

        total += r->line_len;
        if(total > PS_HTTP_MAX_HEADERS)
            return PS_HTTP_ERR_TOO_LARGE;

        buf[0] = '\0';
        header_value(line, "Date", buf, sizeof buf);
        if(buf[0]) {
            h->server_time = parse_http_date(buf);
            dc99_cookies_server_date(buf);   /* the cookie jar's clock too */
            continue;
        }

        buf[0] = '\0';
        header_value(line, "Content-Length", buf, sizeof buf);
        if(buf[0]) {
            h->content_length = atol(buf);
            if(h->content_length < 0)
                return PS_HTTP_ERR_PROTOCOL;
            continue;
        }

        buf[0] = '\0';
        header_value(line, "Content-Range", buf, sizeof buf);
        if(buf[0]) {
            /* "bytes <start>-<end>/<total>"; only the total is wanted. */
            const char *slash = strrchr(buf, '/');

            if(slash && slash[1] && slash[1] != '*')
                h->range_total = atol(slash + 1);
            continue;
        }

        buf[0] = '\0';
        header_value(line, "Transfer-Encoding", buf, sizeof buf);
        if(buf[0]) {
            if(!strncasecmp(buf, "chunked", 7))
                h->chunked = 1;
            continue;
        }

        buf[0] = '\0';
        header_value(line, "Connection", buf, sizeof buf);
        if(buf[0]) {
            if(!strncasecmp(buf, "close", 5))
                h->close_after = 1;
            else if(!strncasecmp(buf, "keep-alive", 10))
                h->close_after = 0;
            continue;
        }

        /* DC99 edition: keep the site's cookies. A line longer than the
         * buffer arrives truncated; a cut-off cookie would be a wrong one,
         * so it is dropped instead. */
        if(g_origin && !strncasecmp(line, "Set-Cookie:", 11)) {
            const char *v = line + 11;

            if(r->line_len < sizeof line - 1) {
                while(*v == ' ' || *v == '\t')
                    v++;
                dc99_cookies_set(g_origin->host, g_origin->path,
                                 g_origin_secure, v);
            }
            continue;
        }

        header_value(line, "Location", h->location, sizeof h->location);
        header_value(line, "Content-Type", h->content_type,
                     sizeof h->content_type);
    }

    return PS_HTTP_OK;
}

/* DC99 edition: the caller can set a smaller ceiling for the next requests
 * (0 = the usual one). Pictures get a much smaller one than pages, so one
 * oversized photo cannot take the memory a page needs. */
static size_t g_body_limit;
void ps_http_set_body_limit(size_t max) { g_body_limit = max; }
#define BODY_MAX (g_body_limit ? g_body_limit : (size_t)PS_HTTP_MAX_BODY)

static ps_http_result read_body_length(ps_reader *r, ps_buf *b, size_t len)
{
    g_body_got   = 0;
    g_body_total = len;

    if(len > BODY_MAX)
        return PS_HTTP_ERR_TOO_LARGE;
    if(buf_reserve(b, len, PS_HTTP_MAX_BODY) != 0)
        return PS_HTTP_ERR_MEMORY;

    if(len && rd_exact(r, b->data, len) != 0)
        return PS_HTTP_ERR_PROTOCOL;

    b->len = len;
    b->data[len] = '\0';
    return PS_HTTP_OK;
}

static ps_http_result read_body_chunked(ps_reader *r, ps_buf *b)
{
    char line[128];

    b->len = 0;

    for(;;) {
        unsigned long chunk;
        char         *end;

        if(rd_line(r, line, sizeof line) < 0)
            return PS_HTTP_ERR_PROTOCOL;

        chunk = strtoul(line, &end, 16);
        if(end == line)
            return PS_HTTP_ERR_PROTOCOL;

        if(chunk == 0)
            break;

        if(b->len + chunk > BODY_MAX)
            return PS_HTTP_ERR_TOO_LARGE;
        if(buf_reserve(b, b->len + chunk, PS_HTTP_MAX_BODY) != 0)
            return PS_HTTP_ERR_MEMORY;

        if(rd_exact(r, b->data + b->len, chunk) != 0)
            return PS_HTTP_ERR_PROTOCOL;
        b->len += chunk;

        /* CRLF after the chunk data. */
        if(rd_line(r, line, sizeof line) < 0)
            return PS_HTTP_ERR_PROTOCOL;
    }

    /* Trailers, then the closing blank line. */
    for(;;) {
        int n = rd_line(r, line, sizeof line);

        if(n <= 0)
            break;
    }

    if(buf_reserve(b, b->len, PS_HTTP_MAX_BODY) != 0)
        return PS_HTTP_ERR_MEMORY;
    b->data[b->len] = '\0';
    return PS_HTTP_OK;
}

/* No framing headers at all: the body runs to EOF, which also means the
 * connection cannot be reused. */
static ps_http_result read_body_to_eof(ps_reader *r, ps_buf *b)
{
    b->len = 0;

    for(;;) {
        size_t avail;

        if(!rd_fill(r))
            break;

        avail = r->len - r->pos;
        if(b->len + avail > BODY_MAX)
            return PS_HTTP_ERR_TOO_LARGE;
        if(buf_reserve(b, b->len + avail, PS_HTTP_MAX_BODY) != 0)
            return PS_HTTP_ERR_MEMORY;

        memcpy(b->data + b->len, r->buf + r->pos, avail);
        b->len += avail;
        r->pos += avail;
    }

    if(buf_reserve(b, b->len, PS_HTTP_MAX_BODY) != 0)
        return PS_HTTP_ERR_MEMORY;
    b->data[b->len] = '\0';
    return PS_HTTP_OK;
}

/* One request on the shared connection, no redirect handling. */
static ps_http_result fetch_wire(const ps_url *url, const char *method,
                                 const char *content_type, const void *body,
                                 size_t body_len, ps_http_response *out,
                                 char *location, size_t location_max,
                                 int allow_retry)
{
    ps_conn       *conn;
    ps_reader      r;
    ps_resp_head   h;
    ps_buf         resp_body = { NULL, 0, 0 };
    ps_http_result rc   = PS_HTTP_ERR_PROTOCOL;

    if(strcmp(url->scheme, "http") && strcmp(url->scheme, "https"))
        return PS_HTTP_ERR_URL;

    g_failed_before_send = 1;
    conn = get_connection(url, &rc);
    if(!conn)
        return rc;

    if(send_request(conn, url, method, content_type, body, body_len) < 0) {
        /* A pooled socket the origin closed while idle fails on write. That is
         * expected, not an error: drop it and try once on a fresh one. */
        /* (A fresh TLS connection that fails here failed its handshake: the
         * BearSSL handshake runs on the first write. Nothing was sent, and
         * trying again would only repeat a slow RSA exchange.) */
        int reused = g_conn_reused;

        remember_tls_error(conn);
        conn_close();
        if(allow_retry && reused)
            return fetch_wire(url, method, content_type, body, body_len, out,
                              location, location_max, 0);
        return !strcmp(url->scheme, "https") ? PS_HTTP_ERR_TLS
                                             : PS_HTTP_ERR_CONNECT;
    }

    g_failed_before_send = 0;
    rd_init(&r, conn);

    rc = read_head(&r, &h);
    if(rc != PS_HTTP_OK) {
        if(conn_tls_error(conn)) {
            remember_tls_error(conn);
            rc = PS_HTTP_ERR_TLS;
        }
        conn_close();
        if(allow_retry && r.eof && r.len == 0)
            return fetch_wire(url, method, content_type, body, body_len, out,
                              location, location_max, 0);
        return rc;
    }

    /* 204 and 304 carry no body regardless of what the headers claim. */
    if(h.status == 204 || h.status == 304)
        rc = read_body_length(&r, &resp_body, 0);
    else if(h.chunked)
        rc = read_body_chunked(&r, &resp_body);
    else if(h.content_length >= 0)
        rc = read_body_length(&r, &resp_body, (size_t)h.content_length);
    else {
        rc = read_body_to_eof(&r, &resp_body);
        h.close_after = 1;
    }

    if(rc != PS_HTTP_OK) {
        if(conn_tls_error(conn)) {
            remember_tls_error(conn);
            rc = PS_HTTP_ERR_TLS;
        }
        buf_free(&resp_body);
        conn_close();
        return rc;
    }

    if(h.close_after || r.eof)
        conn_close();

    if(location_max) {
        location[0] = '\0';
        if(h.location[0] && strlen(h.location) < location_max)
            strcpy(location, h.location);
    }

    out->status    = h.status;
    out->body      = resp_body.data;
    out->body_len  = resp_body.len;
    out->total_len = h.range_total > 0 ? (size_t)h.range_total : 0;
    out->server_time = h.server_time;
    out->final_url = *url;
    strcpy(out->content_type, h.content_type);
    return PS_HTTP_OK;
}

static void ensure_trust(void);

/* Builds the helper's address for an https page: http://dc99.net/online/web.php?u=<url-encoded page>. */
static int helper_url(const ps_url *url, ps_url *tun)
{
    static const char hexd[] = "0123456789ABCDEF";
    char        full[PS_URL_MAX];
    size_t      o;
    const char *s;

    memset(tun, 0, sizeof *tun);
    strcpy(tun->scheme, "http");
    strcpy(tun->host, DC99_TUNNEL_HOST);
    tun->port = DC99_TUNNEL_PORT;
    if(url->port != 443)
        snprintf(full, sizeof full, "https://%s:%d%s", url->host, url->port, url->path);
    else
        snprintf(full, sizeof full, "https://%s%s", url->host, url->path);
    o = (size_t)snprintf(tun->path, sizeof tun->path, "%s", DC99_TUNNEL_PATH);
    for(s = full; *s && o + 4 < sizeof tun->path; s++) {
        unsigned char c = (unsigned char)*s;

        if(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            tun->path[o++] = (char)c;
        else {
            tun->path[o++] = '%';
            tun->path[o++] = hexd[c >> 4];
            tun->path[o++] = hexd[c & 15];
        }
    }
    if(*s)
        return -1;   /* an address too long to pass along */
    tun->path[o] = '\0';
    return 0;
}

/* One request for url. https goes over the console's own TLS; only if that
 * fails and the user has turned the helper on is it retried through
 * dc99.net. Cookies, redirects and final_url always belong to url. */
static ps_http_result fetch_once(const ps_url *url, const char *method,
                                 const char *content_type, const void *body,
                                 size_t body_len, ps_http_response *out,
                                 char *location, size_t location_max)
{
    ps_http_result rc;
    ps_url         tun;
    char           keep_proxy[sizeof g_proxy.host];
    int            keep_port;
    int            https = !strcmp(url->scheme, "https");

    if(https)
        ensure_trust();   /* before g_origin is set: it makes its own request */

    g_origin        = url;
    g_origin_secure = https;
    out->via_helper = 0;
    rc = fetch_wire(url, method, content_type, body, body_len, out,
                    location, location_max, 1);

    if(rc == PS_HTTP_ERR_TLS && https && g_https_helper && !g_trust_loading &&
       (g_failed_before_send || !body) && helper_url(url, &tun) == 0) {
        printf("popsurf: TLS failed (BearSSL %d), retrying through %s\n",
               g_last_tls_error, DC99_TUNNEL_HOST);
        /* The helper is plain HTTP and takes the request itself, so an HTTP
         * proxy (Protoweb mode) is bypassed for it. */
        keep_port = g_proxy.port;
        strcpy(keep_proxy, g_proxy.host);
        g_proxy.host[0] = '\0';
        rc = fetch_wire(&tun, method, content_type, body, body_len, out,
                        location, location_max, 1);
        strcpy(g_proxy.host, keep_proxy);
        g_proxy.port = keep_port;
        if(rc == PS_HTTP_OK) {
            out->via_helper = 1;
            out->final_url  = *url;
        }
    }

    g_origin = NULL;
    return rc;
}

static ps_http_result http_run(const ps_url *url, const char *method,
                               const char *content_type, const void *body,
                               size_t body_len, ps_http_response *out)
{
    ps_url cur;
    int    hop;

    if(!url || !out)
        return PS_HTTP_ERR_URL;

    memset(out, 0, sizeof *out);
    cur = *url;

    for(hop = 0; hop <= PS_HTTP_MAX_REDIRECT; hop++) {
        char           location[PS_URL_MAX];
        ps_http_result r = fetch_once(&cur, method, content_type, body,
                                      body_len, out, location,
                                      sizeof location);

        if(r != PS_HTTP_OK)
            return r;

        if(out->status >= 300 && out->status < 400 && location[0]) {
            ps_url next;

            ps_http_response_free(out);

            if(ps_url_resolve(&next, &cur, location) != 0)
                return PS_HTTP_ERR_REDIRECT;

            /* A redirect to where we already are is a loop, not progress. */
            if(!strcmp(next.host, cur.host) && !strcmp(next.path, cur.path) &&
               next.port == cur.port)
                return PS_HTTP_ERR_REDIRECT;

            /* 301, 302 and 303 turn a POST into a GET and drop the body.
             * That is what browsers do, and the post-then-redirect pattern
             * every form on the retro web uses depends on it. 307 and 308
             * keep the method. */
            if(body && out->status != 307 && out->status != 308) {
                method       = "GET";
                body         = NULL;
                body_len     = 0;
                content_type = NULL;
            }

            cur = next;
            continue;
        }

        return PS_HTTP_OK;
    }

    ps_http_response_free(out);
    return PS_HTTP_ERR_REDIRECT;
}

ps_http_result ps_http_get(const ps_url *url, ps_http_response *out)
{
    g_range[0] = '\0';
    return http_run(url, "GET", NULL, NULL, 0, out);
}

ps_http_result ps_http_get_range(const ps_url *url, size_t off, size_t len,
                                 ps_http_response *out)
{
    ps_http_result rc;

    snprintf(g_range, sizeof g_range, "Range: bytes=%lu-%lu\r\n",
             (unsigned long)off, (unsigned long)(off + len - 1));

    rc = http_run(url, "GET", NULL, NULL, 0, out);
    g_range[0] = '\0';
    return rc;
}

ps_http_result ps_http_post(const ps_url *url, const char *content_type,
                            const void *body, size_t body_len,
                            ps_http_response *out)
{
    return http_run(url, "POST", content_type, body ? body : "", body_len,
                    out);
}

size_t ps_http_update_trust(const char *url)
{
    ps_url           u;
    ps_http_response r;
    ps_ca_store      next;
    size_t           count = 0;
    ps_http_result   rc;
    char             keep_range[sizeof g_range];
    size_t           keep_limit = g_body_limit;

    if(!url || ps_url_parse(&u, url) != 0 || strcmp(u.scheme, "https"))
        return 0;

    /* This runs in the middle of another request: leave its Range and body
     * ceiling as they were. */
    strcpy(keep_range, g_range);
    g_range[0]       = '\0';
    g_body_limit     = 0;
    g_trust_loading  = 1;
    g_bootstrap_time_bypass = 1;
    rc = http_run(&u, "GET", NULL, NULL, 0, &r);
    g_bootstrap_time_bypass = 0;
    g_trust_loading  = 0;
    g_body_limit     = keep_limit;
    strcpy(g_range, keep_range);

    if(rc != PS_HTTP_OK) {
        printf("popsurf: CA download: %s (BearSSL %d, time %ld)\n",
               ps_http_strerror(rc), g_last_tls_error, (long)time(NULL));
        return 0;
    }
    if(r.status == 200 && r.body_len &&
       r.server_time >= (time_t)1577836800 &&
       ca_store_parse_pem(&next, r.body, r.body_len) == 0) {
        /* The live TLS context may still point at the old anchors. */
        conn_close();
        ca_store_free(&g_runtime_ca);
        g_runtime_ca         = next;
        g_trust_anchors      = g_runtime_ca.anchors;
        g_trust_anchor_count = g_runtime_ca.count;
        g_net_time_off       = r.server_time - time(NULL);
        g_net_time_ok        = 1;
        count = g_runtime_ca.count;
    }
    else {
        printf("popsurf: CA bundle refused (HTTP %d, %lu bytes)\n",
               r.status, (unsigned long)r.body_len);
    }
    ps_http_response_free(&r);
    return count;
}

/* Until the bundle is in, only the built-in root (ISRG Root X1, which signs
 * Let's Encrypt) is trusted, so those sites still open if the download fails.
 * A failed download is tried again a minute later, not on every request. */
static void ensure_trust(void)
{
    static time_t retry_at;
    size_t        n;

    if(g_trust_state > 0 || g_trust_loading)
        return;
    if(g_trust_state < 0 && time(NULL) < retry_at)
        return;
    n = ps_http_update_trust(PS_HTTP_CA_BUNDLE_URL);
    if(n) {
        printf("popsurf: TLS trust store, %u roots in RAM\n", (unsigned)n);
        g_trust_state = 1;
    }
    else {
        printf("popsurf: TLS trust update failed, using the built-in root\n");
        g_trust_state = -1;
        retry_at = time(NULL) + 60;
    }
}

void ps_http_set_https_helper(int on)
{
    g_https_helper = on != 0;
}

int ps_http_https_helper(void)
{
    return g_https_helper;
}

void ps_http_response_free(ps_http_response *r)
{
    if(!r)
        return;
    free(r->body);
    r->body     = NULL;
    r->body_len = 0;
}

void ps_http_disconnect(void)
{
    conn_close();
}

const char *ps_http_strerror(ps_http_result r)
{
    switch(r) {
    case PS_HTTP_OK:            return "ok";
    case PS_HTTP_ERR_URL:       return "bad or unsupported URL";
    case PS_HTTP_ERR_DNS:       return "host not found";
    case PS_HTTP_ERR_CONNECT:   return "connection failed";
    case PS_HTTP_ERR_TIMEOUT:   return "timed out";
    case PS_HTTP_ERR_PROTOCOL:  return "bad HTTP response";
    case PS_HTTP_ERR_TOO_LARGE: return "response too large";
    case PS_HTTP_ERR_MEMORY:    return "out of memory";
    case PS_HTTP_ERR_REDIRECT:  return "too many redirects";
    case PS_HTTP_ERR_TLS:       return "secure connection failed (TLS)";
    }
    return "unknown error";
}

/* --------------------------------------------------------------------------
 * Proxy configuration.
 */

void ps_http_set_proxy(const char *host, int port)
{
    /* Changing where requests go invalidates a kept-alive socket to the old
     * destination, so drop it rather than send the next request somewhere it
     * was not meant for. */
    conn_close();

    if(!host || !*host) {
        g_proxy.host[0] = '\0';
        g_proxy.port    = 0;
        return;
    }

    snprintf(g_proxy.host, sizeof g_proxy.host, "%s", host);
    g_proxy.port = (port > 0) ? port : 80;
}

const char *ps_http_proxy_host(void)
{
    return g_proxy.host;
}

int ps_http_proxy_port(void)
{
    return g_proxy.port;
}
