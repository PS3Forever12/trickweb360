import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'console.c'
bak = pc.with_suffix(pc.suffix + '.bak-queued-a-' + ts)
shutil.copy(pc, bak)
print('backup:', bak.name)
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

# 1. declarations
sub('declarations',
    '''    char page_hint[96] = {0};
    uint64_t page_hint_until = 0;''',
    '''    char page_hint[96] = {0};
    uint64_t page_hint_until = 0;
    /* Test68: A больше не «мёртвая» во время загрузки.  Пока воркер копает
     * страницу (layout прервать нельзя — 12-22 с в gumbo), выбор пользователя
     * ставится в очередь и запускается сам, как только воркер освободится. */
    char queued_url[BROWSER_URL_BYTES] = {0};''')

# 2. macro before the main loop
sub('queued macro',
    '''    /* Test50: no page loads until the user picks a home item. */

    for (;;) {''',
    '''    /* Test50: no page loads until the user picks a home item. */

#define APPLY_QUEUED_NAVIGATION()                                                     \\
    do {                                                                              \\
        if (!working && queued_url[0]) {                                              \\
            snprintf(screen_url, sizeof(screen_url), "%s", queued_url);               \\
            queued_url[0] = 0;                                                        \\
            media_image_pending = false;                                              \\
            screen = SCREEN_BROWSER;                                                  \\
            screen_submit = true;                                                     \\
            xsdk_log_write("input: queued navigation starts url=%s", screen_url);     \\
        }                                                                             \\
    } while (0)

    for (;;) {''')

# 3. cancel branch applies the queue
sub('cancel branch',
    '''                working = false;
                xsdk_log_write("navigation: cancelled by B, results discarded");
                continue;''',
    '''                working = false;
                xsdk_log_write("navigation: cancelled by B, results discarded");
                APPLY_QUEUED_NAVIGATION();
                continue;''')

# 4. normal completion applies the queue
sub('after done block',
    '''                site_pending = false;
            }
        }

        INPUT_STATE input = {0};''',
    '''                site_pending = false;
            }
        }
        APPLY_QUEUED_NAVIGATION();

        INPUT_STATE input = {0};''')

# 5. home A: screen switching is safe while loading
sub('home A',
    '''            if ((pressed & INPUT_GAMEPAD_A) && !working) {
                home_item_t selected = home_select();''',
    '''            if (pressed & INPUT_GAMEPAD_A) {
                home_item_t selected = home_select();''')

# 6. media A queues while loading
sub('media A',
    '''            if ((pressed & INPUT_GAMEPAD_A) && !working) {
                int item = media_screen_select();
                if (media_screen_url(item, screen_url, sizeof(screen_url))) {
                    media_screen_log(item);
                    media_image_pending = media_screen_is_image(item);
                    last_browser_origin = SCREEN_MEDIA_BROWSER;
                    screen = SCREEN_BROWSER;
                    screen_submit = true;
                }
            }''',
    '''            if (pressed & INPUT_GAMEPAD_A) {
                int item = media_screen_select();
                if (media_screen_url(item, screen_url, sizeof(screen_url))) {
                    if (working) {
                        snprintf(queued_url, sizeof(queued_url), "%s", screen_url);
                        xsdk_log_write("input: A queued while loading (media) url=%s", screen_url);
                    } else {
                        media_screen_log(item);
                        media_image_pending = media_screen_is_image(item);
                        last_browser_origin = SCREEN_MEDIA_BROWSER;
                        screen = SCREEN_BROWSER;
                        screen_submit = true;
                    }
                }
            }''')

# 7. search A opens the keyboard even while loading
sub('search A',
    '''                if ((pressed & INPUT_GAMEPAD_A) && !working) {
                    bool search = search_screen_cursor() == 1;''',
    '''                if (pressed & INPUT_GAMEPAD_A) {
                    bool search = search_screen_cursor() == 1;''')

# 8. site A queues while loading
sub('site A',
    '''            if ((pressed & INPUT_GAMEPAD_A) && !working) {
                int item = site_screen_select();
                if (site_screen_url(item, screen_url, sizeof(screen_url))) {
                    xsdk_log_write("site: open %s", screen_url);
                    media_image_pending = false;
                    site_pending = true;
                    site_started_ms = monotonic_ms();
                    /* WIP3 graphical SITE handoff. */
                    const char *site_url = screen_url;
                    if (!strncmp(site_url, "site:", 5) || !strncmp(site_url, "text:", 5))
                        site_url += 5;
                    const size_t site_length = strlen(site_url);
                    if (site_length + sizeof("site:") <= sizeof(screen_url)) {
                        memmove(screen_url + 5, site_url, site_length + 1);
                        memcpy(screen_url, "site:", 5);
                    }
                    last_browser_origin = SCREEN_SITE;
                    screen = SCREEN_BROWSER;
                    screen_submit = true;
                }
            }''',
    '''            if (pressed & INPUT_GAMEPAD_A) {
                int item = site_screen_select();
                if (site_screen_url(item, screen_url, sizeof(screen_url))) {
                    if (working) {
                        /* Test68: вместо молчания — очередь + лог. */
                        const char *site_url = screen_url;
                        if (!strncmp(site_url, "site:", 5) || !strncmp(site_url, "text:", 5))
                            site_url += 5;
                        char target[BROWSER_URL_BYTES];
                        snprintf(target, sizeof(target), "site:%s", site_url);
                        snprintf(queued_url, sizeof(queued_url), "%s", target);
                        xsdk_log_write("input: A queued while loading (site) url=%s", target);
                    } else {
                        xsdk_log_write("site: open %s", screen_url);
                        media_image_pending = false;
                        site_pending = true;
                        site_started_ms = monotonic_ms();
                        /* WIP3 graphical SITE handoff. */
                        const char *picked = screen_url;
                        if (!strncmp(picked, "site:", 5) || !strncmp(picked, "text:", 5))
                            picked += 5;
                        const size_t site_length = strlen(picked);
                        if (site_length + sizeof("site:") <= sizeof(screen_url)) {
                            memmove(screen_url + 5, picked, site_length + 1);
                            memcpy(screen_url, "site:", 5);
                        }
                        last_browser_origin = SCREEN_SITE;
                        screen = SCREEN_BROWSER;
                        screen_submit = true;
                    }
                }
            }''')

# 9. status line on the non-browser screens
sub('status line',
    '''            else if (screen == SCREEN_SITE)
                site_screen_draw(width, height);
            xsdk_gpu_resolve(address, width, height, 0xFF101722);''',
    '''            else if (screen == SCREEN_SITE)
                site_screen_draw(width, height);
            /* Test68: видно, почему страница ещё не открылась. */
            if (working || queued_url[0]) {
                char status[BROWSER_URL_BYTES + 64];
                if (queued_url[0])
                    snprintf(status, sizeof(status), "Queued: %s  (opens when the current load stops)",
                             queued_url);
                else
                    snprintf(status, sizeof(status), "Loading: %s  (B cancels, A queues)", nav->url);
                xsdk_text_draw(PAGE_MARGIN, (int32_t)height - PAGE_FOOTER - 6, 1, 0xFFFFDE77, status);
            }
            xsdk_gpu_resolve(address, width, height, 0xFF101722);''')

# 10. A pressed on the browser page while loading -> log + hint (было молчание)
sub('A while working on page',
    '''        } else if (!working) {
            if (pressed & INPUT_GAMEPAD_A) {
                xsdk_log_write("input: A page pointer=%d aimed=%d at=%d,%d panel=%d",''',
    '''        } else if (working && (pressed & INPUT_GAMEPAD_A)) {
            /* Test68: A во время загрузки страницы не молчит — говорим, что происходит. */
            snprintf(page_hint, sizeof(page_hint), "Loading...  B cancels");
            page_hint_until = monotonic_ms() + 2000;
            xsdk_log_write("input: A ignored while loading url=%s", nav->url);
        } else if (!working) {
            if (pressed & INPUT_GAMEPAD_A) {
                xsdk_log_write("input: A page pointer=%d aimed=%d at=%d,%d panel=%d",''')

# 11. отмена должна обрывать и сетевые запросы внутри layout (gumbo не прервать,
#     а вот 8 CSS и сотни картинок — можно)
sub('layout_abort flag',
    '''#ifdef XB360_LAYOUT
static char *load_layout_style(const char *document, const char *href, size_t *size)
{
    return fetch_stylesheet(document, href, browser_ca_file(), size);
}
static char *load_layout_image(const char *document, const char *href, size_t *size)
{
    return fetch_layout_image(document, href, browser_ca_file(), size);
}''',
    '''/* Test68: парс gumbo прервать нельзя, но все сетевые запросы layout'а можно —
 * тогда отмена по B освобождает поток за секунду, а не за 12-22 с. */
static atomic_bool layout_abort;

#ifdef XB360_LAYOUT
static char *load_layout_style(const char *document, const char *href, size_t *size)
{
    if (atomic_load(&layout_abort))
        return NULL;
    return fetch_stylesheet(document, href, browser_ca_file(), size);
}
static char *load_layout_image(const char *document, const char *href, size_t *size)
{
    if (atomic_load(&layout_abort))
        return NULL;
    return fetch_layout_image(document, href, browser_ca_file(), size);
}''')

sub('layout_abort on cancel',
    '''                if (working) {
                    atomic_store(&nav->cancel, true);
                    xsdk_log_write("input: B cancels the running navigation");
                }''',
    '''                if (working) {
                    atomic_store(&nav->cancel, true);
                    atomic_store(&layout_abort, true);
                    xsdk_log_write("input: B cancels the running navigation");
                }''')

sub('layout_abort reset on start',
    '''            atomic_store(&nav->cancel, false);
            atomic_store(&nav->done, false);''',
    '''            atomic_store(&nav->cancel, false);
            atomic_store(&layout_abort, false);
            atomic_store(&nav->done, false);''')

pc.write_text(c, encoding='utf-8')
print('DONE')
