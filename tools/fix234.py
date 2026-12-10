import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')

# ══════════════════════ Фикс #2: parse_ms = реальное время навигации ══════════════════════
pc = NATIVE / 'console.c'
bak = pc.with_suffix(pc.suffix + '.bak-parsems-' + ts)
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

sub('timing at start',
    '''            atomic_store(&nav->done, false);
            working = start_navigation(&worker, nav);''',
    '''            atomic_store(&nav->done, false);
            /* Test70 #2: отсчёт метрики ставится на СТАРТЕ каждой навигации, а не
             * в обработчике экрана: раньше site_started_ms переживал отмену и
             * следующие переходы, и metrics давал parse_ms=101778. */
            site_pending = false;
            site_started_ms = 0;
            working = start_navigation(&worker, nav);
            if (working && !strncmp(nav->url, "site:", 5)) {
                site_pending = true;
                site_started_ms = monotonic_ms();
                xsdk_log_write("site: navigation started t=%llu url=%s",
                               (unsigned long long)site_started_ms, nav->url + 5);
            }''')

sub('elapsed guard',
    '''                unsigned long long elapsed =
                    (unsigned long long)(monotonic_ms() - site_started_ms);''',
    '''                unsigned long long elapsed = site_started_ms ?
                    (unsigned long long)(monotonic_ms() - site_started_ms) : 0;''')

pc.write_text(c, encoding='utf-8')

# ══════════════════════ Фикс #3: css_deadline убрать ══════════════════════
pc = NATIVE / 'layout_litehtml.cpp'
bak = pc.with_suffix(pc.suffix + '.bak-cssbudget-' + ts)
shutil.copy(pc, bak)
print('backup:', bak.name)
c = pc.read_text(encoding='utf-8')

def sub2(label, old, new, count=1):
    global c
    n = c.count(old)
    if n != count:
        print(f'FAIL [{label}]: найдено {n}, ожидалось {count}')
        sys.exit(1)
    c = c.replace(old, new, count)
    print('ok:', label)

sub2('css_deadline removed',
    '''    const clock::time_point css_deadline = clock::now() + std::chrono::seconds(5);
    size_t css_bytes = 0;
    unsigned css_skipped = 0;''',
    '''    /* Test70 #3: css_deadline в конструкторе убран — он взводился до парса и
     * истекал к первому import_css (applied=0, rest skipped).  Тот же класс бага,
     * что был у resource_deadline до Test59.  Остались только реальные лимиты:
     * 6 файлов и 512 КБ. */
    size_t css_bytes = 0;
    unsigned css_skipped = 0;
    unsigned css_budget_logged = 0;''')

sub2('import_css limits only',
    '''        if (!load || stylesheet_count >= 6)
            return;
        /* Границы CSS: 5 с и 512 КБ суммарно.  Без них страница уровня MDN с 17
         * ссылками на стили не заканчивает парс: на x86 её разбор занимает
         * 170 мс, а на Xenon это ×22, то есть десятки секунд. */
        if (clock::now() >= css_deadline || css_bytes >= 512 * 1024) {
            /* litehtml зовёт import_css для каждого @import: habr даёт 53 вызова,
             * поэтому сообщение о границе бюджета пишем один раз. */
            if (++css_skipped == 1)
                layout_log("layout: css budget hit applied=%u bytes=%zu, rest skipped",
                           stylesheet_count, css_bytes);
            return;
        }''',
    '''        if (!load)
            return;
        /* Границы CSS: 6 файлов и 512 КБ суммарно.  Без них страница уровня MDN
         * с 17 ссылками на стили не заканчивает парс: на x86 её разбор занимает
         * 170 мс, а на Xenon это ×22.  Временного лимита больше нет: нормальная
         * страница выбирает стили за сотню миллисекунд, а 5 секунд отсчёта от
         * конструктора съедали весь бюджет до первой загрузки (Test69: applied=0). */
        if (stylesheet_count >= 6 || css_bytes >= 512 * 1024) {
            /* litehtml зовёт import_css для каждого @import: habr даёт 53 вызова,
             * поэтому сообщение о границе бюджета пишем один раз. */
            ++css_skipped;
            if (css_budget_logged++ == 0)
                layout_log("layout: css budget hit applied=%u bytes=%zu, rest skipped",
                           stylesheet_count, css_bytes);
            return;
        }''')

pc.write_text(c, encoding='utf-8')

# ══════════════════════ Фикс #4: memguard без потолка 2 МБ ══════════════════════
pc = NATIVE / 'console.c'
bak2 = pc.with_suffix(pc.suffix + '.bak-memguard-' + ts)
shutil.copy(pc, bak2)
print('backup:', bak2.name)
c = pc.read_text(encoding='utf-8')

def sub3(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

sub3('multiplier',
    '''enum { LAYOUT_DOM_MULTIPLIER = 128 };''',
    '''/* Test70 #4: 128 превращал ограничение в «2 МБ HTML всегда» (свободно 448 МБ →
 * 3,4 МБ, плюс потолок 2 МБ).  Guard сравнивает с размером HTML, а не DOM: по
 * хост-замерам 1,12 МБ HTML = 8374 узла и несколько МБ DOM, то есть 128 занижает
 * разрешение в ~16 раз.  Восьмикратный запас от свободной памяти честнее:
 * 448 МБ свободно → 4,6 МБ HTML, 269 МБ → 3,0 МБ, и никакого искусственного
 * потолка. */
enum { LAYOUT_DOM_MULTIPLIER = 8 };''')

sub3('no ceiling',
    '''    size_t allowed = (free_bytes - LAYOUT_RESERVE) / LAYOUT_DOM_MULTIPLIER;
    if (allowed > 2 * 1024 * 1024)
        allowed = 2 * 1024 * 1024;
    if (allowed < 192 * 1024)
        allowed = 192 * 1024;
    return allowed;''',
    '''    size_t allowed = (free_bytes - LAYOUT_RESERVE) / LAYOUT_DOM_MULTIPLIER;
    /* Test70 #4: потолка 2 МБ больше нет — он делал guard бессмысленным
     * (allowed=2097152 при free=448MB).  Нижняя граница 1 МБ, чтобы маленький
     * title-heap не отрезал обычные страницы целиком. */
    if (allowed < 1024 * 1024)
        allowed = 1024 * 1024;
    return allowed;''')

sub3('low free floor',
    '''    if (free_bytes <= LAYOUT_RESERVE)
        return 192 * 1024;''',
    '''    if (free_bytes <= LAYOUT_RESERVE)
        return 1024 * 1024;   /* Test70 #4: было 192 КБ */''')

pc.write_text(c, encoding='utf-8')
print('DONE: фиксы #2, #3, #4')
