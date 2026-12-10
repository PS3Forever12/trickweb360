import sys, re, shutil, datetime
from pathlib import Path

PC = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native/console.c')
ts = datetime.datetime.now().strftime('%H%M%S')
bak = PC.with_suffix(PC.suffix + '.bak-abutton-' + ts)
shutil.copy(PC, bak)
print('backup:', bak.name)

c = PC.read_text(encoding='utf-8')
changes = 0

def sub(old, new, label):
    global c, changes
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: найдено {n} вхождений')
        sys.exit(1)
    c = c.replace(old, new, 1)
    changes += 1
    print('ok:', label)

# ---------- 1. поле cancel в navigation ----------
sub("""    atomic_bool done;
    atomic_size_t downloaded;""",
    """    atomic_bool done;
    atomic_bool cancel;
    atomic_size_t downloaded;""",
    'navigation.cancel')

# ---------- 2. подсказка на странице ----------
sub("""    uint64_t image_hint_until = 0;""",
    """    uint64_t image_hint_until = 0;
    char page_hint[96] = {0};
    uint64_t page_hint_until = 0;""",
    'page_hint поля')

# ---------- 3. B отменяет загрузку ----------
sub("""            if (pressed & (INPUT_GAMEPAD_BACK | INPUT_GAMEPAD_B)) {
                bool was_image_viewer = panel == IMAGE_FULL;""",
    """            if (pressed & (INPUT_GAMEPAD_BACK | INPUT_GAMEPAD_B)) {
                if (working) {
                    atomic_store(&nav->cancel, true);
                    xsdk_log_write("input: B cancels the running navigation");
                }
                bool was_image_viewer = panel == IMAGE_FULL;""",
    'B cancel')

# ---------- 4. верхний блок: выбрасываем результаты отменённой загрузки ----------
sub("""        if (working && atomic_load(&nav->done)) {
            pthread_join(worker, NULL);
            if (nav->requested && pending != PREVIOUS && pending != FORWARD)""",
    """        if (working && atomic_load(&nav->done)) {
            pthread_join(worker, NULL);
            if (atomic_load(&nav->cancel)) {
                atomic_store(&nav->cancel, false);
                nav->requested = false;
#ifdef XB360_LAYOUT
                nav->live_event[0] = 0;
#endif
                site_pending = false;
                working = false;
                xsdk_log_write("navigation: cancelled by B, results discarded");
                continue;
            }
            toolbar = ADDRESS;
            if (nav->requested && pending != PREVIOUS && pending != FORWARD)""",
    'discard cancelled results + toolbar reset')

# ---------- 5. сброс cancel при старте загрузки ----------
sub("""            atomic_store_explicit(&nav->downloaded, 0, memory_order_relaxed);
            atomic_store(&nav->done, false);
            working = start_navigation(&worker, nav);""",
    """            atomic_store_explicit(&nav->downloaded, 0, memory_order_relaxed);
            atomic_store(&nav->cancel, false);
            atomic_store(&nav->done, false);
            working = start_navigation(&worker, nav);""",
    'reset cancel on start')

# ---------- 6. A: всегда что-то делает ----------
sub("""            if (pressed & INPUT_GAMEPAD_A) {
                if (!pointer.visible) {
                    if (!pointer_aimed ||
                        !page_click_at_last_pointer(nav, &pointer, width, height,
                                                    media_aspect, &submit))
                        action = toolbar;
                } else if (ui.address_visible && pointer.x >= PAGE_MARGIN && pointer.y >= 110 && pointer.y < 146) {""",
    """            if (pressed & INPUT_GAMEPAD_A) {
                xsdk_log_write("input: A page pointer=%d aimed=%d at=%d,%d panel=%d",
                               pointer.visible ? 1 : 0, pointer_aimed ? 1 : 0,
                               pointer.x, pointer.y, (int)panel);
                if (!pointer.visible) {
                    /* Test63: скрытый курсор больше не открывает адресную строку
                     * через клавиатуру.  A либо идёт по ссылке в последней точке,
                     * либо открывает список ссылок, либо показывает подсказку. */
                    if (pointer_aimed &&
                        page_click_at_last_pointer(nav, &pointer, width, height,
                                                   media_aspect, &submit)) {
                        xsdk_log_write("click: A followed the link under the last cursor");
                    } else if (nav->links.count) {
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
                    }
                } else if (ui.address_visible && pointer.x >= PAGE_MARGIN && pointer.y >= 110 && pointer.y < 146) {""",
    'A with hidden pointer -> links')

# ---------- 7. A по картинке: промах -> список ссылок ----------
sub("""                            } else if (nav->live && id[0]) {
                                strcpy(nav->live_event, id);
                                submit = true;
                            }
                        } else""",
    """                            } else if (nav->live && id[0]) {
                                strcpy(nav->live_event, id);
                                submit = true;
                            } else if (nav->links.count) {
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
                            }
                        } else""",
    'A miss on graphics -> links')

# ---------- 8. A по текстовой странице: промах -> подсказка ----------
sub("""                    if (link < nav->links.count) {
                        link_error = !open_page_link(nav, link);
                        submit = !link_error;
                        if (link_error)
                            action = OPEN_LINKS;
                    }
                }""",
    """                    if (link < nav->links.count) {
                        link_error = !open_page_link(nav, link);
                        submit = !link_error;
                        if (link_error)
                            action = OPEN_LINKS;
                    } else {
                        snprintf(page_hint, sizeof(page_hint),
                                 "No link at the cursor. Start opens the link list.");
                        page_hint_until = monotonic_ms() + 2500;
                    }
                }""",
    'A miss on text -> hint')

# ---------- 9. Y = меню (как обещает подсказка внизу) ----------
sub("""            } else if (pressed & INPUT_GAMEPAD_B)
                action = PREVIOUS;
            else if (pressed & INPUT_GAMEPAD_X)
                action = RELOAD;""",
    """            } else if (pressed & INPUT_GAMEPAD_Y) {
                /* Test63: Y действительно открывает меню, как написано внизу
                 * экрана ("Y Menu"); раньше кнопка молчала. */
                panel = MENU;
                selection = 0;
                scroll.direction = 0;
                link_error = false;
                xsdk_log_write("input: Y opens the browser menu");
            } else if (pressed & INPUT_GAMEPAD_B)
                action = PREVIOUS;
            else if (pressed & INPUT_GAMEPAD_X)
                action = RELOAD;""",
    'Y opens menu')

# ---------- 10. D-pad не переключает тулбар, когда адресная строка скрыта ----------
sub("""            else if ((pressed & INPUT_GAMEPAD_DPAD_LEFT) && toolbar != PREVIOUS)""",
    """            else if (ui.address_visible && (pressed & INPUT_GAMEPAD_DPAD_LEFT) && toolbar != PREVIOUS)""",
    'dpad left gated')
sub("""            else if ((pressed & INPUT_GAMEPAD_DPAD_RIGHT) && toolbar != ADDRESS)""",
    """            else if (ui.address_visible && (pressed & INPUT_GAMEPAD_DPAD_RIGHT) && toolbar != ADDRESS)""",
    'dpad right gated')

# ---------- 11. подсказка на экране ----------
sub("""        draw_pointer(&pointer, width, height);
        xsdk_gpu_resolve(address, width, height, 0xFF101722);""",
    """        draw_pointer(&pointer, width, height);
        if (monotonic_ms() < page_hint_until)
            xsdk_text_draw(PAGE_MARGIN, (int32_t)height - PAGE_FOOTER - 18, 1, 0xFFFFDE77, page_hint);
        xsdk_gpu_resolve(address, width, height, 0xFF101722);""",
    'draw page hint')

# ---------- 12. текст загрузки: B отменяет ----------
sub("""            if (bytes >= 1024)
                snprintf(loading, sizeof(loading), "Loading... %lu KiB", (unsigned long)(bytes / 1024));
            else
                snprintf(loading, sizeof(loading), "%s", edit ? "Waiting for keyboard..." : "Loading page...");""",
    """            if (bytes >= 1024)
                snprintf(loading, sizeof(loading), "Loading... %lu KiB  (B cancels)",
                         (unsigned long)(bytes / 1024));
            else
                snprintf(loading, sizeof(loading), "%s", edit ? "Waiting for keyboard..." :
                         "Loading page...  (B cancels)");""",
    'loading text')

# ---------- 13. проверки отмены в navigate() ----------
sub("""    } else {
        DbgPrint("TrickWeb360 response: HTTP %ld, body %lu bytes, type %s\\n",
                 page.status, (unsigned long)page.size, page.media_type);""",
    """    } else {
        if (atomic_load(&nav->cancel)) {
            free_page(&page);
            goto done;
        }
        DbgPrint("TrickWeb360 response: HTTP %ld, body %lu bytes, type %s\\n",
                 page.status, (unsigned long)page.size, page.media_type);""",
    'cancel after download')

sub("""    xsdk_log_write("layout: begin nodes=%u prepass_images=%u html_bytes=%zu free=%uMB allowed=%zu",
                   nav->dom_nodes, nav->prepass_images, page.size, free_mb, layout_allowed);""",
    """    if (atomic_load(&nav->cancel)) {
        free_page(&page);
        goto done;
    }
    xsdk_log_write("layout: begin nodes=%u prepass_images=%u html_bytes=%zu free=%uMB allowed=%zu",
                   nav->dom_nodes, nav->prepass_images, page.size, free_mb, layout_allowed);""",
    'cancel before layout')

sub("""    nav->layout_ms = (unsigned)(monotonic_ms() - layout_started);""",
    """    nav->layout_ms = (unsigned)(monotonic_ms() - layout_started);
    if (atomic_load(&nav->cancel)) {
        free_page(&page);
        goto done;
    }""",
    'cancel after layout')

PC.write_text(c, encoding='utf-8')
print(f'DONE: {changes} правок')
