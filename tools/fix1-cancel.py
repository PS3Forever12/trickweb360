import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'console.c'
bak = pc.with_suffix(pc.suffix + '.bak-cancel-' + ts)
shutil.copy(pc, bak)
print('backup:', bak.name)
c = pc.read_text(encoding='utf-8')

def sub(label, old, new, count=1):
    global c
    n = c.count(old)
    if n != count:
        print(f'FAIL [{label}]: найдено {n}, ожидалось {count}')
        sys.exit(1)
    c = c.replace(old, new, count)
    print('ok:', label)

# 1.1 флаг «поток навигации жив» в struct navigation
sub('struct navigation.alive',
    '''    atomic_bool done;
    atomic_bool cancel;''',
    '''    atomic_bool done;
    atomic_bool alive;      /* Test70: поток навигации жив (запрет второго потока) */
    atomic_bool cancel;''')

# 1.2 navigate(): помечаем жизнь потока
sub('navigate alive entry',
    '''    struct page page;
    char error[256];
    if (!strncmp(address, "https://", 8))
        refresh_browser_ca();''',
    '''    struct page page;
    char error[256];
    atomic_store(&nav->alive, true);
    if (!strncmp(address, "https://", 8))
        refresh_browser_ca();''')

sub('navigate alive exit',
    '''done:
    atomic_store(&nav->done, true);
    return NULL;''',
    '''done:
    atomic_store(&nav->done, true);
    atomic_store(&nav->alive, false);
    return NULL;''')

# 1.3 очередь -> pending
sub('pending declaration',
    '''    /* Test68: A больше не «мёртвая» во время загрузки.  Пока воркер копает
     * страницу (layout прервать нельзя — 12-22 с в gumbo), выбор пользователя
     * ставится в очередь и запускается сам, как только воркер освободится. */
    char queued_url[BROWSER_URL_BYTES] = {0};''',
    '''    /* Test70: вместо очереди — отмена текущей навигации и один «pending»
     * адрес: как только поток освободится, по нему сразу стартует навигация. */
    char pending_url[BROWSER_URL_BYTES] = {0};''')

sub('pending macro',
    '''#define APPLY_QUEUED_NAVIGATION()                                                     \\
    do {                                                                              \\
        if (!working && queued_url[0]) {                                              \\
            snprintf(screen_url, sizeof(screen_url), "%s", queued_url);               \\
            queued_url[0] = 0;                                                        \\
            media_image_pending = false;                                              \\
            screen = SCREEN_BROWSER;                                                  \\
            screen_submit = true;                                                     \\
            xsdk_log_write("input: queued navigation starts url=%s", screen_url);     \\
        }                                                                             \\
    } while (0)''',
    '''#define APPLY_PENDING_NAVIGATION()                                                    \\
    do {                                                                              \\
        if (!working && !atomic_load(&nav->alive) && pending_url[0]) {                \\
            snprintf(screen_url, sizeof(screen_url), "%s", pending_url);              \\
            pending_url[0] = 0;                                                       \\
            media_image_pending = false;                                              \\
            screen = SCREEN_BROWSER;                                                  \\
            screen_submit = true;                                                     \\
            xsdk_log_write("input: pending navigation starts url=%s", screen_url);    \\
        }                                                                             \\
    } while (0)''')

sub('cancel branch applies pending',
    '''                working = false;
                xsdk_log_write("navigation: cancelled by B, results discarded");
                APPLY_QUEUED_NAVIGATION();''',
    '''                working = false;
                xsdk_log_write("navigation: cancelled by B, results discarded");
                APPLY_PENDING_NAVIGATION();''')

sub('normal path applies pending',
    '''        }
        APPLY_QUEUED_NAVIGATION();

        INPUT_STATE input = {0};''',
    '''        }
        APPLY_PENDING_NAVIGATION();

        INPUT_STATE input = {0};''')

# 1.4 submit-блок: второй поток в тот же nav не запускаем
sub('submit guard',
    '''        if (submit) {
            nav->edit = edit;''',
    '''        if (submit && atomic_load(&nav->alive)) {
            /* Test70: навигация уже выполняется в своём потоке.  Запуск второго
             * потока на тот же nav портил память (два автора у nav->layout,
             * nav->image, page).  Поэтому: отменить текущую, запомнить цель и
             * стартовать сразу, как только поток освободится. */
            snprintf(pending_url, sizeof(pending_url), "%s", nav->url);
            atomic_store(&nav->cancel, true);
            atomic_store(&layout_abort, true);
            working = true;
            submit = false;
            screen_submit = false;
            xsdk_log_write("input: A during load -> cancel, pending url=%s", pending_url);
        }
        if (submit) {
            pending_url[0] = 0;
            nav->edit = edit;''')

# 1.5 экраны site/media больше не «ставят в очередь» — они просто отдают адрес
sub('media A without queue',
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
            }''',
    '''            if (pressed & INPUT_GAMEPAD_A) {
                int item = media_screen_select();
                if (media_screen_url(item, screen_url, sizeof(screen_url))) {
                    /* Test70: A работает всегда; если поток занят — submit-блок
                     * сам отменит текущую навигацию и поставит адрес в pending. */
                    media_screen_log(item);
                    media_image_pending = media_screen_is_image(item);
                    last_browser_origin = SCREEN_MEDIA_BROWSER;
                    screen = SCREEN_BROWSER;
                    screen_submit = true;
                }
            }''')

sub('site A without queue',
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
            }''',
    '''            if (pressed & INPUT_GAMEPAD_A) {
                int item = site_screen_select();
                if (site_screen_url(item, screen_url, sizeof(screen_url))) {
                    /* Test70: A работает всегда.  Тайминги навигации ставит
                     * submit-блок (Test70 #2), а не этот обработчик. */
                    xsdk_log_write("site: open %s", screen_url);
                    media_image_pending = false;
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
            }''')

# 1.6 статусная строка
sub('status line',
    '''            if (working || queued_url[0]) {
                char status[BROWSER_URL_BYTES + 64];
                if (queued_url[0])
                    snprintf(status, sizeof(status), "Queued: %s  (opens when the current load stops)",
                             queued_url);
                else
                    snprintf(status, sizeof(status), "Loading: %s  (B cancels, A queues)", nav->url);''',
    '''            if (working || pending_url[0]) {
                char status[BROWSER_URL_BYTES + 64];
                if (pending_url[0])
                    snprintf(status, sizeof(status), "Opening next: %s", pending_url);
                else
                    snprintf(status, sizeof(status), "Loading: %s  (B cancels, A opens another)", nav->url);''')

# 1.7 подсказка на странице
sub('page hint text',
    '''            snprintf(page_hint, sizeof(page_hint), "Loading...  B cancels");
            page_hint_until = monotonic_ms() + 2000;
            xsdk_log_write("input: A ignored while loading url=%s", nav->url);''',
    '''            snprintf(page_hint, sizeof(page_hint), "Loading...  B cancels");
            page_hint_until = monotonic_ms() + 2000;
            xsdk_log_write("input: A on page while loading url=%s", nav->url);''')

pc.write_text(c, encoding='utf-8')
print('DONE: фикс #1 (cancel + pending, второй поток запрещён)')
