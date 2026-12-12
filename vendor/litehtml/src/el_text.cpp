#include "html.h"
#include "el_text.h"
#include "render_item.h"
#include "document_container.h"

/* POPSurf: the style every text node has until its styles are computed. One
 * object for all of them, never written once built: a text node only gets a
 * writable style of its own (shared with its siblings) in compute_styles. */
static const std::shared_ptr<litehtml::css_properties>& text_initial_css()
{
    static std::shared_ptr<litehtml::css_properties> c = [] {
        auto p = std::make_shared<litehtml::css_properties>();
        p->set_display(litehtml::display_inline_text);
        return p;
    }();
    return c;
}

litehtml::el_text::el_text(const char* text, const document::ptr& doc) :
    element(doc, text_initial_css())
{
    if(text)
    {
        m_text = text;
    }
    m_use_transformed = false;
    m_draw_spaces     = true;
}

void litehtml::el_text::get_content_size(size& sz, pixel_t /*max_width*/)
{
    sz = m_size;
}

void litehtml::el_text::get_text(std::string& text) const
{
    text += m_text;
}

/* POPSurf: true when two text styles built by compute_styles below are the
 * same. Only these fields are ever set on one; the rest come unchanged from
 * text_initial_css(). */
static bool same_text_css(const litehtml::css_properties& a, const litehtml::css_properties& b)
{
    const auto& la = a.line_height();
    const auto& lb = b.line_height();
    const auto& fa = a.get_font_metrics();
    const auto& fb = b.get_font_metrics();

    if(a.get_font() != b.get_font() || a.get_white_space() != b.get_white_space() ||
       a.get_text_transform() != b.get_text_transform() || a.get_position() != b.get_position())
        return false;
    if(la.computed_value != lb.computed_value || la.css_value.units() != lb.css_value.units() ||
       la.css_value.is_predefined() != lb.css_value.is_predefined())
        return false;
    if(la.css_value.is_predefined() ? la.css_value.predef() != lb.css_value.predef()
                                    : la.css_value.val() != lb.css_value.val())
        return false;
    return fa.font_size == fb.font_size && fa.height == fb.height && fa.ascent == fb.ascent &&
           fa.descent == fb.descent && fa.x_height == fb.x_height && fa.ch_width == fb.ch_width &&
           fa.draw_spaces == fb.draw_spaces && fa.sub_shift == fb.sub_shift && fa.super_shift == fb.super_shift;
}

void litehtml::el_text::compute_styles(bool /*recursive*/)
{
    element::ptr el_parent = parent();

    /* POPSurf: everything below depends only on the parent and its inline
     * ancestors, so all text children of one parent get the same style. The
     * first builds it and leaves it in the parent's cache; the rest share it.
     * html_tag::compute_styles empties the cache when the parent's own style
     * is computed again. */
    if(el_parent && el_parent->text_css_cache())
    {
        m_css = el_parent->text_css_cache();
    } else
    {
        auto c = std::make_shared<css_properties>(*text_initial_css());
        if(el_parent)
        {
            c->line_height_w() = el_parent->css().line_height();
            c->set_font(el_parent->css().get_font());
            c->set_font_metrics(el_parent->css().get_font_metrics());
            c->set_white_space(el_parent->css().get_white_space());
            c->set_text_transform(el_parent->css().get_text_transform());
        }
        c->set_display(display_inline_text);
        c->set_float(float_none);

        element::ptr p = parent();
        while(p && p->css().get_display() == display_inline)
        {
            if(p->css().get_position() == element_position_relative)
            {
                c->set_offsets(p->css().get_offsets());
                c->set_position(element_position_relative);
                break;
            }
            p = p->parent();
        }
        if(p)
        {
            c->set_position(element_position_static);
        }

        /* Most text on a page is in a handful of fonts, so the same style turns
         * up under thousands of parents: keep one of each per document. Only
         * statically positioned text; relative offsets stay per parent. */
        if(c->get_position() == element_position_static)
        {
            if(auto doc = get_document())
            {
                auto& same_font = doc->text_css_pool()[c->get_font()];
                bool  found     = false;
                for(const auto& pooled : same_font)
                {
                    if(same_text_css(*pooled, *c))
                    {
                        c     = pooled;
                        found = true;
                        break;
                    }
                }
                if(!found)
                    same_font.push_back(c);
            }
        }

        m_css = c;
        if(el_parent)
            el_parent->text_css_cache() = c;
    }

    if(m_css->get_text_transform() != text_transform_none)
    {
        m_transformed_text = m_text;
        m_use_transformed  = true;
        get_document()->container()->transform_text(m_transformed_text, m_css->get_text_transform());
    } else
    {
        m_use_transformed = false;
    }

    if(is_white_space())
    {
        m_transformed_text = " ";
        m_use_transformed  = true;
    } else
    {
        if(m_text == "\t")
        {
            m_transformed_text = "    ";
            m_use_transformed  = true;
        }
        if(m_text == "\n" || m_text == "\r")
        {
            m_transformed_text = "";
            m_use_transformed  = true;
        }
    }

    font_metrics fm;
    uint_ptr     font = 0;
    if(el_parent)
    {
        font = el_parent->css().get_font();
        fm   = el_parent->css().get_font_metrics();
    }
    if(is_break() || !font)
    {
        m_size.height = 0;
        m_size.width  = 0;
    } else
    {
        m_size.height = fm.height;
        m_size.width  = get_document()->container()->text_width(
            m_use_transformed ? m_transformed_text.c_str() : m_text.c_str(), font);
    }
    m_draw_spaces = fm.draw_spaces;
}

void litehtml::el_text::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                             const std::shared_ptr<render_item>& ri)
{
    if(is_white_space() && !m_draw_spaces)
    {
        return;
    }

    position pos  = ri->pos();
    pos.x        += x;
    pos.y        += y;
    pos.round();

    if(pos.does_intersect(clip))
    {
        element::ptr el_parent = parent();
        if(el_parent)
        {
            document::ptr doc = get_document();

            uint_ptr font = el_parent->css().get_font();
            if(font)
            {
                web_color color = el_parent->css().get_color();
                doc->container()->draw_text(hdc, m_use_transformed ? m_transformed_text.c_str() : m_text.c_str(), font,
                                            color, pos);
            }
        }
    }
}

std::string litehtml::el_text::dump_get_name()
{
    return "text: \"" + get_escaped_string(m_text) + "\"";
}

std::vector<std::tuple<std::string, std::string>> litehtml::el_text::dump_get_attrs()
{
    return {};
}
