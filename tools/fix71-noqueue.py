import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')

def load(name, tag):
    pc = NATIVE / name
    bak = pc.with_suffix(pc.suffix + '.bak-' + tag + '-' + ts)
    shutil.copy(pc, bak)
    print('backup:', bak.name)
    return pc, pc.read_text(encoding='utf-8')

def sub(label, old, new, count=1):
    global c
    n = c.count(old)
    if n != count:
        print(f'FAIL [{label}]: найдено {n}, ожидалось {count}')
        sys.exit(1)
    c = c.replace(old, new, count)
    print('ok:', label)

# ══════════════════════════════════════════════════════════════════ console.c
pc, c = load('console.c', 'noqueue')

sub('no queue at all',
    '''    /* Test70: вместо очереди — отмена текущей навигации и один «pending»
     * адрес: как только поток освободится, по нему сразу стартует навигация. */
    char pending_url[BROWSER_URL_BYTES] = {0};''',
    '''    /* Test71: никакой «загрузки вне страницы».  Пока поток навигации жив,
     * новая страница не стартует и ничего не запоминается: A/B только отменяют
     * текущую загрузку, а следующий заход — исключительно по воле пользователя. */''')

sub('drop pending macro',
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
    } while (0)

''', '''''')

sub('drop pending apply in cancel branch',
    '''                xsdk_log_write("navigation: cancelled by B, results discarded");
                APPLY_PENDING_NAVIGATION();
                continue;''',
    '''                xsdk_log_write("navigation: cancelled by B, results discarded");
                continue;''')

sub('drop pending apply in loop',
    '''        }
        APPLY_PENDING_NAVIGATION();

        INPUT_STATE input = {0};''',
    '''        }

        INPUT_STATE input = {0};''')

sub('submit guard: cancel only',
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
            nav->edit = edit;''',
    '''        if (submit && atomic_load(&nav->alive)) {
            /* Test71: второй поток на тот же nav портит память, а «pending»
             * превращался в загрузку, которую нельзя ни отменить, ни увидеть.
             * Поэтому: только отмена.  Пользователь нажмёт A ещё раз, когда
             * поток освободится (обычно это секунда-две). */
            atomic_store(&nav->cancel, true);
            atomic_store(&layout_abort, true);
            submit = false;
            screen_submit = false;
            snprintf(page_hint, sizeof(page_hint), "Stopping the current load...  press A again");
            page_hint_until = monotonic_ms() + 2500;
            xsdk_log_write("input: navigation refused, worker still busy url=%s", nav->url);
        }
        if (submit) {
            nav->edit = edit;''')

sub('browsing cancel gets feedback too',
    '''                if (working) {
                    atomic_store(&nav->cancel, true);
                    atomic_store(&layout_abort, true);
                    xsdk_log_write("input: B cancels the running navigation");
                }''',
    '''                if (working) {
                    atomic_store(&nav->cancel, true);
                    atomic_store(&layout_abort, true);
                    snprintf(page_hint, sizeof(page_hint), "Cancelling...  the page stays until it stops");
                    page_hint_until = monotonic_ms() + 2500;
                    xsdk_log_write("input: B cancels the running navigation");
                }''')

sub('status line without pending',
    '''            if (working || pending_url[0]) {
                char status[BROWSER_URL_BYTES + 64];
                if (pending_url[0])
                    snprintf(status, sizeof(status), "Opening next: %s", pending_url);
                else
                    snprintf(status, sizeof(status), "Loading: %s  (B cancels, A opens another)", nav->url);''',
    '''            if (working) {
                char status[BROWSER_URL_BYTES + 64];
                snprintf(status, sizeof(status), "Loading: %s  (B cancels)", nav->url);''')

pc.write_text(c, encoding='utf-8')

# ══════════════════════════════════════════════════════════════════ layout_litehtml.cpp
pc = NATIVE / 'layout_litehtml.cpp'
shutil.copy(pc, pc.with_suffix(pc.suffix + '.bak-csslimits-' + ts))
c = pc.read_text(encoding='utf-8')

sub('css limits',
    '''        if (!load)
            return;
        /* Границы CSS: 6 файлов и 512 КБ суммарно.''',
    '''        if (!load)
            return;
        /* Границы CSS: 12 файлов и 1 МБ суммарно.''')

sub('css budget values',
    '''        if (stylesheet_count >= 6 || css_bytes >= 512 * 1024) {''',
    '''        if (stylesheet_count >= CSS_FILE_LIMIT || css_bytes >= CSS_BYTE_LIMIT) {''')

sub('css budget constants',
    '''    size_t css_bytes = 0;
    unsigned css_skipped = 0;
    unsigned css_budget_logged = 0;''',
    '''    size_t css_bytes = 0;
    unsigned css_skipped = 0;
    unsigned css_budget_logged = 0;
    /* Test71: MDN подключает 17 маленьких файлов (478…25163 байт).  Предел 6
     * обрезал страницу-layout и sidebar, поэтому вёрстка разваливалась. */
    enum { CSS_FILE_LIMIT = 12, CSS_BYTE_LIMIT = 1024 * 1024 };''')

pc.write_text(c, encoding='utf-8')
print('DONE')
