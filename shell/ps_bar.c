#include "ps_bar.h"
#include "ps_theme.h"
#include "ps_skin.h"
#include "ps_http.h"

#include <string.h>
#include <stdio.h>
#include <time.h>

/* --- geometry ----------------------------------------------------------- */

#define BAR_VIEW_W 640
#define BAR_VIEW_H 480

#define BAR_Y  (BAR_VIEW_H - PS_BAR_BAND_H)
#define ROW_H  PS_BAR_ROW_H
#define ROW_Y  (BAR_Y + PS_BAR_RULE + PS_BAR_MARGIN)

/* DC99 edition layout: swirl (menu) | < > | address pill .................. [chip] | clock */
#define BTN_Y  ROW_Y
#define BTN_H  ROW_H
#define BTN_W  30
#define BTN_GAP 2

#define MENU_X  (PS_SAFE_X - 6)
#define MENU_W  34
#define BACK_X  (MENU_X + MENU_W + 8)
#define FWD_X   (BACK_X + BTN_W + BTN_GAP)

#define CLOCK_W 74

#define URL_X (FWD_X + BTN_W + 8)
#define URL_R (BAR_VIEW_W - PS_SAFE_X - CLOCK_W - 6)
#define URL_W (URL_R - URL_X)

#define BAR_FONT PS_FONT_UI

#define ROW_BASELINE (ROW_Y + ROW_H / 2 + 7)

static void widget_rect(ps_bar_widget w, ps_rect *out)
{
    int x = 0, wide = 0;

    switch(w) {
    case PS_BAR_MENU: x = MENU_X; wide = MENU_W; break;
    case PS_BAR_BACK: x = BACK_X; wide = BTN_W; break;
    case PS_BAR_FWD:  x = FWD_X;  wide = BTN_W; break;
    case PS_BAR_URL:  x = URL_X;  wide = URL_W; break;
    default:
        out->x0 = out->y0 = out->x1 = out->y1 = 0;
        return;
    }

    out->x0 = (int16_t)x;
    out->y0 = (int16_t)BTN_Y;
    out->x1 = (int16_t)(x + wide);
    out->y1 = (int16_t)(BTN_Y + BTN_H);
}

static int widget_enabled(const ps_bar *b, ps_bar_widget w)
{
    switch(w) {
    case PS_BAR_BACK: return b->can_back;
    case PS_BAR_FWD:  return b->can_fwd;
    default:          return 1;
    }
}

/* --- state -------------------------------------------------------------- */

/* Re-read cadence for the clock. Under a second, so the displayed minute is
 * never more than that late, and far enough above a frame that the round trip
 * never shows up in the frame time. */
#define CLOCK_POLL_MS 500

static void clock_read(ps_bar *b)
{
    time_t     now = time(NULL);
    struct tm *lt  = localtime(&now);

    if(!lt)
        return;

    b->clock_hh = lt->tm_hour;
    b->clock_mm = lt->tm_min;
}

void ps_bar_init(ps_bar *b)
{
    memset(b, 0, sizeof *b);
    b->visible = 1;
    clock_read(b);
}

int ps_bar_height(const ps_bar *b)
{
    return b->visible ? PS_BAR_BAND_H : 0;
}

void ps_bar_set_visible(ps_bar *b, int on)
{
    b->visible = on ? 1 : 0;
    if(!b->visible) {
        b->hot     = PS_BAR_NONE;
        b->pressed = PS_BAR_NONE;
    }
}

void ps_bar_set_url(ps_bar *b, const char *url)
{
    snprintf(b->url, sizeof b->url, "%s", url ? url : "");
    b->via_helper = 0;   /* until the page arrives and says how */
}

void ps_bar_set_nav(ps_bar *b, int can_back, int can_fwd)
{
    b->can_back = can_back ? 1 : 0;
    b->can_fwd  = can_fwd ? 1 : 0;

    /* A button that just went dead must not stay lit, or the next press
     * activates something that is no longer there. */
    if(b->hot != PS_BAR_NONE && !widget_enabled(b, b->hot))
        b->hot = PS_BAR_NONE;
    if(b->pressed != PS_BAR_NONE && !widget_enabled(b, b->pressed))
        b->pressed = PS_BAR_NONE;
}

void ps_bar_set_loading(ps_bar *b, int loading)
{
    b->loading = loading ? 1 : 0;
}

void ps_bar_tick(ps_bar *b, int dt_ms)
{
    b->anim_ms += (uint32_t)dt_ms;

    b->clock_ms += dt_ms;
    if(b->clock_ms >= CLOCK_POLL_MS) {
        b->clock_ms = 0;
        clock_read(b);
    }
}

ps_bar_widget ps_bar_at(const ps_bar *b, int x, int y)
{
    static const ps_bar_widget order[] = {
        PS_BAR_MENU, PS_BAR_BACK, PS_BAR_FWD, PS_BAR_URL
    };
    int i;

    if(!b->visible || y < BAR_Y)
        return PS_BAR_NONE;

    for(i = 0; i < (int)(sizeof order / sizeof order[0]); i++) {
        ps_rect r;

        if(!widget_enabled(b, order[i]))
            continue;

        widget_rect(order[i], &r);

        /* Horizontal extent only: vertically the whole band counts, not just
         * the control's own height. A cursor on a stick is imprecise and the
         * band holds nothing else, so being a few pixels low should still hit
         * the button rather than land on bare panel. */
        if(x >= r.x0 && x < r.x1)
            return order[i];
    }

    return PS_BAR_NONE;
}

void ps_bar_point(ps_bar *b, int x, int y)
{
    b->hot = ps_bar_at(b, x, y);
}

void ps_bar_press(ps_bar *b)
{
    b->pressed = b->hot;
}

ps_bar_widget ps_bar_release(ps_bar *b)
{
    ps_bar_widget w = b->pressed;

    b->pressed = PS_BAR_NONE;

    if(w == PS_BAR_NONE || w != b->hot)
        return PS_BAR_NONE;
    if(!widget_enabled(b, w))
        return PS_BAR_NONE;

    return w;
}

/* --- drawing ------------------------------------------------------------ */

/* --- DC99 edition drawing ---------------------------------------------- */

static ps_color mixc(ps_color a, ps_color b, int t)   /* t/255 of b over a, per channel (ARGB) */
{
    int k, out = 0;
    for(k = 0; k < 24; k += 8) {
        int ca = (int)((a >> k) & 255), cb = (int)((b >> k) & 255);
        out |= ((ca + (cb - ca) * t / 255) & 255) << k;
    }
    return (ps_color)(out | 0xFF000000u);   /* always opaque: the page must not show through the bar */
}

/* The Dreamcast swirl, drawn: an Archimedean spiral of small squares. It is the menu button. */
static void draw_swirl(ps_paint *p, int cx, int cy, int rmax, ps_color c, float spin)
{
    int i, n = 64;
    for(i = 0; i < n; i++) {
        float t = (float)i / (float)(n - 1);
        float a = -1.2f + t * 12.0f + spin;     /* a bit under two turns; spin turns it while loading */
        float r = 1.5f + t * (float)(rmax - 1.5f);
        int   x = cx + (int)(r * __builtin_cosf(a)), y = cy + (int)(r * __builtin_sinf(a));
        int   s = t < 0.25f ? 2 : 3;
        ps_skin_fill(p, x - s / 2, y - s / 2, s, s, c);
    }
}

static void draw_button(ps_paint *p, const ps_bar *b, ps_bar_widget w)
{
    ps_rect r;
    int     off  = !widget_enabled(b, w);
    int     hot  = (b->hot == w) && !off;
    int     down = (b->pressed == w);
    int     dy   = down ? 1 : 0;

    widget_rect(w, &r);
    if(hot)   /* a soft orange tile behind whatever the pointer is on */
        ps_skin_fill(p, r.x0, r.y0 + dy, r.x1 - r.x0, r.y1 - r.y0, mixc(PS_C_PANEL, PS_C_ACCENT, 60));

    if(w == PS_BAR_MENU) {
        draw_swirl(p, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2 + dy, 12, hot ? PS_C_TEXT : PS_C_ACCENT,
                   b->loading ? (float)(b->anim_ms % 100000u) * 0.009f : 0.0f);
        return;
    }
    {   /* thin chevrons: two stacked triangles, the inner one in the bar colour */
        ps_color ink = off ? PS_C_METAL_INK_OFF : (hot ? PS_C_TEXT : PS_C_TEXT_DIM);
        int gw = 9, gh = 16, x = r.x0 + (BTN_W - gw) / 2, y = r.y0 + (BTN_H - gh) / 2 + dy, d = w == PS_BAR_BACK ? -1 : +1;
        ps_skin_tri(p, x, y, gw, gh, d, ink);
        ps_skin_tri(p, x + (d > 0 ? -3 : 3), y + 3, gw - 1, gh - 6, d, hot ? mixc(PS_C_PANEL, PS_C_ACCENT, 60) : PS_C_PANEL);
    }
}

static const char *display_url(const char *url)
{
    static const char http[] = "http://", https[] = "https://";

    if(!strncmp(url, http, sizeof http - 1))
        return url + sizeof http - 1;
    if(!strncmp(url, https, sizeof https - 1))
        return url + sizeof https - 1;
    if(!strncmp(url, "file://", 7))
        return "Start page";
    return url;
}

static void draw_address(ps_paint *p, const ps_bar *b, ps_text_cache *text)
{
    ps_rect r;
    char    shown[PS_URL_MAX], chip[24];
    int     pad = 10, chip_w = 0, hot = b->hot == PS_BAR_URL;
    ps_color well = hot ? mixc(PS_C_WELL_LO, PS_C_ACCENT, 28) : PS_C_WELL_LO;

    widget_rect(PS_BAR_URL, &r);
    /* a flat pill: dark well, a hairline edge, square-ish corners cut by two dots */
    ps_skin_fill(p, r.x0 + 1, r.y0, r.x1 - r.x0 - 2, r.y1 - r.y0, well);
    ps_skin_fill(p, r.x0, r.y0 + 1, 1, r.y1 - r.y0 - 2, well);
    ps_skin_fill(p, r.x1 - 1, r.y0 + 1, 1, r.y1 - r.y0 - 2, well);
    ps_skin_fill(p, r.x0 + 1, r.y1 - 1, r.x1 - r.x0 - 2, 1, hot ? PS_C_ACCENT : PS_C_PANEL_EDGE);

    /* the chip on the right says what kind of page this is, or how far the load has got */
    chip[0] = 0;
    if(b->loading) {
        size_t got = 0, total = 0; ps_http_progress(&got, &total);
        if(total) snprintf(chip, sizeof chip, "%d%%", (int)((uint64_t)got * 100 / total));
        else if(got) snprintf(chip, sizeof chip, "%uK", (unsigned)(got / 1024));
        else strcpy(chip, "Loading");
    }
    else if(ps_http_proxy_host()[0]) strcpy(chip, "PROTOWEB");
    /* Through the helper the page crossed the network unencrypted: it must
       not wear the HTTPS label. */
    else if(!strncmp(b->url, "https://", 8)) strcpy(chip, b->via_helper ? "VIA DC99" : "HTTPS");
    if(chip[0]) {
        int cw = ps_skin_text_w(text, BAR_FONT, chip) + 12, cx = r.x1 - 4 - cw;
        ps_color cb = b->loading ? mixc(PS_C_WELL_LO, PS_C_ACCENT, 90) : PS_C_PANEL_EDGE;
        ps_skin_fill(p, cx, r.y0 + 5, cw, r.y1 - r.y0 - 10, cb);
        ps_skin_text(p, text, BAR_FONT, cx + 6, ROW_BASELINE - 1, chip, b->loading ? PS_C_TEXT : PS_C_TEXT_DIM);
        chip_w = cw + 6;
    }

    ps_skin_text_elide(text, BAR_FONT, display_url(b->url), URL_W - pad * 2 - chip_w,
                       shown, sizeof shown);
    {
        ps_rect cr = { r.x0, r.y0, (int16_t)(r.x1 - chip_w), r.y1 };
        ps_paint_push_clip(p, &cr);
        ps_skin_text(p, text, BAR_FONT, r.x0 + pad, ROW_BASELINE, shown, hot ? PS_C_TEXT : mixc(PS_C_TEXT_DIM, PS_C_TEXT, 160));
        ps_paint_pop_clip(p);
    }
}

static void draw_clock(ps_paint *p, const ps_bar *b, ps_text_cache *text)
{
    char buf[16];
    int  h12 = b->clock_hh % 12, w;

    if(h12 == 0)
        h12 = 12;
    snprintf(buf, sizeof buf, "%d:%02d", h12, b->clock_mm);
    w = ps_skin_text_w(text, BAR_FONT, buf);
    {
        ps_rect zone = { (int16_t)(URL_R + 6), (int16_t)ROW_Y,
                         (int16_t)(BAR_VIEW_W - PS_SAFE_X + 8),
                         (int16_t)(ROW_Y + ROW_H) };
        ps_paint_push_clip(p, &zone);
        ps_skin_text(p, text, BAR_FONT, BAR_VIEW_W - PS_SAFE_X + 4 - w,
                     ROW_BASELINE, buf, PS_C_TEXT_DIM);
        ps_paint_pop_clip(p);
    }
}

static void draw_rule(ps_paint *p, const ps_bar *b)
{
    size_t got = 0, total = 0;
    int    x0 = 0, x1 = BAR_VIEW_W;

    /* an orange hairline with a faint glow under it; while loading, a bright run shows how far it has got */
    ps_skin_fill(p, 0, BAR_Y, BAR_VIEW_W, PS_BAR_RULE, mixc(PS_C_PANEL, PS_C_ACCENT, 150));
    ps_skin_fill(p, 0, BAR_Y + PS_BAR_RULE, BAR_VIEW_W, 1, mixc(PS_C_PANEL, PS_C_ACCENT, 45));

    if(!b->loading)
        return;

    ps_http_progress(&got, &total);
    if(total) {
        int w = (int)((uint64_t)BAR_VIEW_W * got / total);
        x1 = w < 2 ? 2 : w;
    }
    else {
        int span = BAR_VIEW_W / 4;
        x0 = (int)((b->anim_ms / 3) % (uint32_t)(BAR_VIEW_W + span)) - span;
        x1 = x0 + span;
        if(x0 < 0) x0 = 0;
        if(x1 > BAR_VIEW_W) x1 = BAR_VIEW_W;
    }
    ps_skin_fill(p, x0, BAR_Y, x1 - x0, PS_BAR_RULE, PS_C_ACCENT);
    ps_skin_fill(p, x0, BAR_Y + PS_BAR_RULE, x1 - x0, 2, mixc(PS_C_PANEL, PS_C_ACCENT, 120));
}

void ps_bar_draw(ps_paint *p, const ps_bar *b, ps_text_cache *text)
{
    if(!b->visible)
        return;

    /* the body: a short dark gradient, lighter at the top like a console panel */
    ps_skin_grad(p, 0, BAR_Y + PS_BAR_RULE, BAR_VIEW_W, PS_BAR_BAND_H - PS_BAR_RULE,
                 mixc(PS_C_PANEL, PS_C_TEXT, 10), PS_C_WELL_HI);
    draw_rule(p, b);

    draw_button(p, b, PS_BAR_MENU);
    draw_button(p, b, PS_BAR_BACK);
    draw_button(p, b, PS_BAR_FWD);
    draw_address(p, b, text);
    draw_clock(p, b, text);
}
