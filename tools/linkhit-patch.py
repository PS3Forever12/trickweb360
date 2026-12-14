import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')

def patch(name, edits):
    pc = NATIVE / name
    bak = pc.with_suffix(pc.suffix + '.bak-linkhit-' + ts)
    shutil.copy(pc, bak)
    print('backup:', bak.name)
    c = pc.read_text(encoding='utf-8')
    for label, old, new in edits:
        n = c.count(old)
        if n != 1:
            print(f'FAIL [{name}/{label}]: {n} вхождений')
            sys.exit(1)
        c = c.replace(old, new, 1)
        print('ok:', label)
    pc.write_text(c, encoding='utf-8')

# ---------- layout_litehtml.cpp: терпимый к промахам клик ----------
old_fn = '''extern "C" bool browser_layout_click_target(browser_layout *layout, unsigned x, unsigned y,
                                            char *out, size_t capacity, char *node, size_t node_capacity)
{
    if (!layout || !layout->document || !out || !capacity)
        return false;
    if (x >= static_cast<unsigned>(layout->canvas_width) || y >= static_cast<unsigned>(layout->canvas_height))
        return false;
    try {
        using litehtml::pixel_t;
        int clamped_x = std::clamp(static_cast<int>(x), 0, std::max(0, layout->canvas_width - 1));
        int clamped_y = std::clamp(static_cast<int>(y), 0, std::max(0, layout->canvas_height - 1));
        int doc_y_val = std::max(0, clamped_y + layout->scroll);
        pixel_t px(clamped_x), py(clamped_y), document_y(doc_y_val);
        auto ignore = [](const litehtml::position&) {};
        layout->clicked.clear();
        if (node && node_capacity)
            node[0] = '\\0';
        layout->document->on_mouse_over(px, document_y, px, py, ignore);
        if (node && node_capacity) {
            for (auto el = layout->document->get_over_element(); el; el = el->parent()) {
                const char *id = el->get_attr("data-xbw-node", "");
                size_t length = id ? std::strlen(id) : 0;
                if (length && length < node_capacity) {
                    std::memcpy(node, id, length + 1);
                    break;
                }
            }
        }
        layout->document->on_lbutton_down(px, document_y, px, py, ignore);
        layout->document->on_lbutton_up(px, document_y, px, py, ignore);
        if (layout->clicked.empty() && (!node_capacity || !node || !node[0])) {
            auto el = layout->document->get_over_element();
            std::string image_src;
            bool inside_form_control = false;
            for (auto current = el; current; current = current->parent()) {
                const char *tag = current->get_tagName();
                if (!tag)
                    continue;
                if (!std::strcmp(tag, "button") || !std::strcmp(tag, "form") || !std::strcmp(tag, "label")) {
                    inside_form_control = true;
                } else if (!std::strcmp(tag, "input")) {
                    const char *itype = current->get_attr("type", "");
                    if (!std::strcmp(itype, "submit") || !std::strcmp(itype, "image") ||
                        !std::strcmp(itype, "checkbox") || !std::strcmp(itype, "radio")) {
                        inside_form_control = true;
                    }
                } else if (!std::strcmp(tag, "a")) {
                    const char *href = current->get_attr("href", "");
                    if (href && *href && href[0] != '#') {
                        layout->clicked = href;
                        break;
                    }
                } else if (!std::strcmp(tag, "img") && image_src.empty()) {
                    const char *src = current->get_attr("src", "");
                    if (src && *src)
                        image_src = src;
                }
            }
            if (layout->clicked.empty() && !inside_form_control && !image_src.empty() &&
                (layout->base.compare(0, 8, "https://") == 0 || layout->base.compare(0, 7, "http://") == 0)) {
                layout->clicked = image_src;
            }
        }
        char absolute[512];
        if (!layout->clicked.empty() &&
            !resolve_page_link(layout->base.c_str(), layout->clicked.c_str(), absolute, sizeof(absolute)))
            layout->clicked = absolute;
        if (layout->clicked.empty() || layout->clicked.size() >= capacity)
            return false;
        std::memcpy(out, layout->clicked.c_str(), layout->clicked.size() + 1);
        return true;
    } catch (...) {
        return false;
    }
}'''

new_fn = '''/* Test65: палец/курсор на Xbox попадает в ссылку не пиксель-в-пиксель.
 * Поэтому клик сначала пробуется точно, а затем по сетке +-6/+12 px:
 * так мелкие текстовые ссылки перестают "промахиваться". */
extern "C" bool browser_layout_click_target(browser_layout *layout, unsigned x, unsigned y,
                                            char *out, size_t capacity, char *node, size_t node_capacity)
{
    if (!layout || !layout->document || !out || !capacity)
        return false;
    if (x >= static_cast<unsigned>(layout->canvas_width) || y >= static_cast<unsigned>(layout->canvas_height))
        return false;
    try {
        using litehtml::pixel_t;
        const int origin_x = std::clamp(static_cast<int>(x), 0, std::max(0, layout->canvas_width - 1));
        const int origin_y = std::clamp(static_cast<int>(y), 0, std::max(0, layout->canvas_height - 1));
        auto ignore = [](const litehtml::position&) {};
        std::string found_href, found_node, found_image;

        auto probe = [&](int cx, int cy, bool exact) -> bool {
            cx = std::clamp(cx, 0, std::max(0, layout->canvas_width - 1));
            cy = std::clamp(cy, 0, std::max(0, layout->canvas_height - 1));
            const int doc_y_val = std::max(0, cy + layout->scroll);
            const pixel_t px(cx), py(cy), document_y(doc_y_val);
            layout->clicked.clear();
            layout->document->on_mouse_over(px, document_y, px, py, ignore);
            std::string node_id;
            for (auto el = layout->document->get_over_element(); el; el = el->parent()) {
                const char *id = el->get_attr("data-xbw-node", "");
                size_t length = id ? std::strlen(id) : 0;
                if (length && length < node_capacity) {
                    node_id.assign(id, length);
                    break;
                }
            }
            layout->document->on_lbutton_down(px, document_y, px, py, ignore);
            layout->document->on_lbutton_up(px, document_y, px, py, ignore);
            if (layout->clicked.empty() && exact) {
                auto el = layout->document->get_over_element();
                std::string image_src;
                bool inside_form_control = false;
                for (auto current = el; current; current = current->parent()) {
                    const char *tag = current->get_tagName();
                    if (!tag)
                        continue;
                    if (!std::strcmp(tag, "button") || !std::strcmp(tag, "form") || !std::strcmp(tag, "label")) {
                        inside_form_control = true;
                    } else if (!std::strcmp(tag, "input")) {
                        const char *itype = current->get_attr("type", "");
                        if (!std::strcmp(itype, "submit") || !std::strcmp(itype, "image") ||
                            !std::strcmp(itype, "checkbox") || !std::strcmp(itype, "radio")) {
                            inside_form_control = true;
                        }
                    } else if (!std::strcmp(tag, "a")) {
                        const char *href = current->get_attr("href", "");
                        if (href && *href && href[0] != '#') {
                            layout->clicked = href;
                            break;
                        }
                    } else if (!std::strcmp(tag, "img") && image_src.empty()) {
                        const char *src = current->get_attr("src", "");
                        if (src && *src)
                            image_src = src;
                    }
                }
                if (layout->clicked.empty() && !inside_form_control && !image_src.empty() &&
                    (layout->base.compare(0, 8, "https://") == 0 || layout->base.compare(0, 7, "http://") == 0)) {
                    found_image = image_src;
                }
            }
            if (!layout->clicked.empty()) {
                char absolute[512];
                std::string target = layout->clicked;
                if (!resolve_page_link(layout->base.c_str(), layout->clicked.c_str(), absolute, sizeof(absolute)))
                    target = absolute;
                if (target.size() < capacity) {
                    found_href = target;
                    found_node = node_id;
                    return true;
                }
            }
            if (exact && !node_id.empty() && node_capacity) {
                found_node = node_id;
                return true;
            }
            return false;
        };

        bool hit = probe(origin_x, origin_y, true);
        if (!hit && found_image.empty()) {
            static const int offsets[][2] = {
                {0, -6}, {0, 6}, {-6, 0}, {6, 0},
                {-6, -6}, {6, -6}, {-6, 6}, {6, 6},
                {0, -12}, {0, 12}, {-12, 0}, {12, 0},
                {-12, -12}, {12, -12}, {-12, 12}, {12, 12},
                {0, -20}, {0, 20}, {-20, 0}, {20, 0}
            };
            for (const auto& offset : offsets) {
                if (probe(origin_x + offset[0], origin_y + offset[1], false)) {
                    hit = true;
                    break;
                }
            }
        }

        if (node && node_capacity)
            snprintf(node, node_capacity, "%s", found_node.c_str());
        if (hit && !found_href.empty()) {
            std::memcpy(out, found_href.c_str(), found_href.size() + 1);
            return true;
        }
        if (!found_image.empty() && found_image.size() < capacity) {
            std::memcpy(out, found_image.c_str(), found_image.size() + 1);
            return true;
        }
        return false;
    } catch (...) {
        return false;
    }
}'''

patch('layout_litehtml.cpp', [('click_target near', old_fn, new_fn)])

# ---------- console.c: промах A больше не открывает PAGE LINKS ----------
patch('console.c', [
    ('A hidden miss -> hint, not links',
     '''                    } else if (nav->links.count) {
                        panel = LINKS;
                        selection = 0;
                        scroll.direction = 0;
                        link_error = false;
                        xsdk_log_write("click: A has no target (aimed=%d) -> links count=%u",
                                       pointer_aimed ? 1 : 0, nav->links.count);
                    } else {
                        snprintf(page_hint, sizeof(page_hint),
                                 "No link here. Right stick aims, Start opens links.");
                        page_hint_until = monotonic_ms() + 2500;
                        xsdk_log_write("click: A has no target and the page has no links");
                    }''',
     '''                    } else {
                        /* Test65: A больше не проваливается в PAGE LINKS.
                         * Список ссылок — на Start (и в меню Y). */
                        snprintf(page_hint, sizeof(page_hint),
                                 "No link here. Right stick aims, Start opens links.");
                        page_hint_until = monotonic_ms() + 2500;
                        xsdk_log_write("click: A has no target (aimed=%d) links=%u",
                                       pointer_aimed ? 1 : 0, nav->links.count);
                    }'''),
    ('A graphics miss -> hint, not links',
     '''                            } else if (nav->links.count) {
                                panel = LINKS;
                                selection = 0;
                                scroll.direction = 0;
                                link_error = false;
                                xsdk_log_write("click: A missed at %u,%u -> links count=%u",
                                               x, y, nav->links.count);
                            } else {
                                snprintf(page_hint, sizeof(page_hint),
                                         "No link here. Start opens the link list.");
                                page_hint_until = monotonic_ms() + 2500;
                            }''',
     '''                            } else {
                                snprintf(page_hint, sizeof(page_hint),
                                         "No link here. Start opens the link list.");
                                page_hint_until = monotonic_ms() + 2500;
                                xsdk_log_write("click: A missed at %u,%u links=%u",
                                               x, y, nav->links.count);
                            }'''),
])
print('DONE')
