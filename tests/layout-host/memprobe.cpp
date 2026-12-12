/* Where a page's memory goes, by stage and by kind of object.
 *
 * On the console a page's document costs 60-80 bytes of heap per byte of
 * HTML, and that ratio decides how much of a big page can be shown. This
 * counts every allocation (malloc is wrapped at link time and operator new
 * routed through it) and reports:
 *
 *   - gumbo alone: the parse tree litehtml builds its elements from
 *   - createFromString: peak while building, and what stays afterwards
 *   - render: what layout adds
 *   - elements by type, with sizeof, so per-object costs show up directly
 *
 * Build it 32-bit (make memprobe) so pointers and std::string are the size
 * they are on the SH4. The numbers are then close to the console's, not
 * equal: newlib's malloc rounds differently from glibc's.
 *
 *   ./memprobe page.html [viewport_width]
 */
/* A measuring tool, not shipped code: it reads members litehtml keeps to itself. */
#define private public
#define protected public
#include <litehtml.h>
#include <litehtml/el_text.h>
#include <litehtml/html_tag.h>
#include <litehtml/render_item.h>
#undef private
#undef protected
#include <gumbo.h>

#include "probe_container.h"

#include <malloc.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <new>
#include <sstream>
#include <string>
#include <typeinfo>

/* --- counting allocator ------------------------------------------------- */

static size_t g_cur, g_peak, g_count, g_live;
/* live blocks by usable size, for the histogram (sizes say which type) */
static long g_hist[4096];
static inline void hist(size_t n, long d) { g_hist[n < 4095 ? n : 4095] += d; }

extern "C" {
void *__real_malloc(size_t);
void  __real_free(void *);
void *__real_realloc(void *, size_t);
void *__real_calloc(size_t, size_t);

void *__wrap_malloc(size_t n)
{
    void *p = __real_malloc(n);
    if(p) {
        g_cur += malloc_usable_size(p);
        hist(malloc_usable_size(p), 1);
        g_count++;
        g_live++;
        if(g_cur > g_peak) g_peak = g_cur;
    }
    return p;
}
void __wrap_free(void *p)
{
    if(!p) return;
    g_cur -= malloc_usable_size(p);
    hist(malloc_usable_size(p), -1);
    g_live--;
    __real_free(p);
}
void *__wrap_realloc(void *p, size_t n)
{
    size_t old = p ? malloc_usable_size(p) : 0;
    void  *q   = __real_realloc(p, n);
    if(q) {
        if(p) hist(old, -1);
        hist(malloc_usable_size(q), 1);
        g_cur += malloc_usable_size(q) - old;
        if(!p) { g_count++; g_live++; }
        if(g_cur > g_peak) g_peak = g_cur;
    }
    return q;
}
void *__wrap_calloc(size_t a, size_t b)
{
    void *p = __wrap_malloc(a * b);
    if(p) memset(p, 0, a * b);
    return p;
}
}

void *operator new(size_t n) { void *p = __wrap_malloc(n ? n : 1); if(!p) throw std::bad_alloc(); return p; }
void *operator new[](size_t n) { return operator new(n); }
void  operator delete(void *p) noexcept { __wrap_free(p); }
void  operator delete[](void *p) noexcept { __wrap_free(p); }
void  operator delete(void *p, size_t) noexcept { __wrap_free(p); }
void  operator delete[](void *p, size_t) noexcept { __wrap_free(p); }

/* --- element census ----------------------------------------------------- */

struct census {
    std::map<std::string, size_t> by_type;
    size_t elements = 0, text_bytes = 0, space_only = 0, attrs = 0, renders = 0;
    size_t tags = 0, used_sel = 0, used_sel_used = 0, style_props = 0, classes = 0, counters = 0;
};

static size_t g_hidden, g_longfont, g_texts_same_parent;
static void walk_hidden(const litehtml::element::ptr &el, bool hidden)
{
    hidden = hidden || el->css().get_display() == litehtml::display_none;
    if(hidden) g_hidden++;
    if(!el->is_text() && el->css().m_font_family.size() > 15) g_longfont++;
    for(const auto &ch : el->children()) walk_hidden(ch, hidden);
}
static void walk(const litehtml::element::ptr &el, census &c)
{
    c.elements++;
    c.by_type[typeid(*el).name()]++;
    if(auto t = std::dynamic_pointer_cast<litehtml::el_text>(el)) {
        std::string s;
        t->get_text(s);
        c.text_bytes += s.size();
        if(s.find_first_not_of(" \t\r\n") == std::string::npos)
            c.space_only++;
    }
    if(auto t = std::dynamic_pointer_cast<litehtml::html_tag>(el)) {
        c.tags++;
        c.used_sel += t->m_used_styles.size();
        for(auto &u : t->m_used_styles) c.used_sel_used += u->m_used ? 1 : 0;
        c.style_props += t->m_style.m_properties.size();
        c.attrs += t->m_attrs.size();
        c.classes += t->m_str_classes.size();
    }
    c.counters += el->m_counter_values.size();
    for(const auto &ch : el->children())
        walk(ch, c);
}

static void walk_render(const std::shared_ptr<litehtml::render_item> &ri, size_t &n)
{
    if(!ri) return;
    n++;
    for(const auto &ch : ri->children())
        walk_render(ch, n);
}

static std::string demangle_short(const std::string &m)
{
    /* typeid names look like N8litehtml7el_textE; keep the last identifier */
    std::string out;
    size_t i = 0;
    while(i < m.size()) {
        if(isdigit((unsigned char)m[i])) {
            size_t n = 0;
            while(i < m.size() && isdigit((unsigned char)m[i])) n = n * 10 + (m[i++] - '0');
            out = m.substr(i, n);
            i += n;
        }
        else i++;
    }
    return out.empty() ? m : out;
}

int main(int argc, char **argv)
{
    if(argc < 2) {
        fprintf(stderr, "usage: %s page.html [viewport_width]\n", argv[0]);
        return 2;
    }
    int width = argc > 2 ? atoi(argv[2]) : 640;

    std::string html;
    {
        std::ifstream f(argv[1], std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        html = ss.str();
    }

    printf("page            %8zu bytes of HTML\n", html.size());
    printf("sizeof          element %zu, html_tag %zu, el_text %zu, css_properties %zu, std::string %zu\n",
           sizeof(litehtml::element), sizeof(litehtml::html_tag), sizeof(litehtml::el_text),
           sizeof(litehtml::css_properties), sizeof(std::string));

    /* gumbo on its own */
    {
        size_t base = g_cur;
        g_peak = g_cur;
        GumboOutput *out = gumbo_parse_with_options(&kGumboDefaultOptions, html.data(), html.size());
        printf("gumbo tree      %8zu bytes (%.1fx)\n", g_cur - base, (double)(g_cur - base) / html.size());
        gumbo_destroy_output(&kGumboDefaultOptions, out);
    }

    probe_container cont(width, 480);
    size_t base = g_cur, count0 = g_count;
    g_peak = g_cur;
    auto doc = litehtml::document::createFromString(html.c_str(), &cont);
    size_t built = g_cur - base, build_peak = g_peak - base;
    printf("build peak      %8zu bytes (%.1fx)\n", build_peak, (double)build_peak / html.size());
    printf("built, kept     %8zu bytes (%.1fx), %zu allocations made\n", built,
           (double)built / html.size(), g_count - count0);

    size_t before_render = g_cur;
    g_peak = g_cur;
    doc->render((litehtml::pixel_t)width);
    printf("render adds     %8zu bytes (peak %zu)\n", g_cur - before_render, g_peak - before_render);
    printf("total kept      %8zu bytes (%.1fx), %zu live blocks\n", g_cur - base,
           (double)(g_cur - base) / html.size(), g_live);

    census c;
    walk(doc->root(), c);
    size_t renders = 0;
    walk_render(doc->root_render(), renders);
    printf("elements        %8zu (%zu text bytes; %zu whitespace-only text nodes), %zu render items\n",
           c.elements, c.text_bytes, c.space_only, renders);
    printf("per element     %8zu bytes kept\n", c.elements ? (g_cur - base) / c.elements : 0);
    printf("tags            %8zu: %zu used_selectors (%zu matched, sizeof %zu), %zu inline-style props, %zu attrs, %zu classes\n",
           c.tags, c.used_sel, c.used_sel_used, sizeof(litehtml::used_selector), c.style_props, c.attrs, c.classes);
    walk_hidden(doc->root(), false);
    printf("hidden          %8zu elements inside display:none; %zu tags with a heap font-family string\n", g_hidden, g_longfont);
    printf("sizeof          background %zu, web_color %zu, css_length %zu\n", sizeof(litehtml::background), sizeof(litehtml::web_color), sizeof(litehtml::css_length));
    printf("sizeof          render_item %zu, style %zu\n", sizeof(litehtml::render_item), sizeof(litehtml::style));

    {
        std::multimap<long, int> top;
        for(int i = 0; i < 4096; i++) if(g_hist[i] > 0) top.insert({g_hist[i] * i, i});
        printf("live blocks by size (top 12 by bytes):\n");
        int k = 0;
        for(auto it = top.rbegin(); it != top.rend() && k < 12; ++it, ++k)
            printf("  %5d bytes x %7ld = %9ld\n", it->second, g_hist[it->second], it->first);
    }
    std::multimap<size_t, std::string> sorted;
    for(auto &kv : c.by_type) sorted.insert({kv.second, demangle_short(kv.first)});
    printf("by type:\n");
    for(auto it = sorted.rbegin(); it != sorted.rend(); ++it)
        printf("  %-22s %8zu\n", it->second.c_str(), it->first);
    return 0;
}
