import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'markup_prune.c'
bak = pc.with_suffix(pc.suffix + '.bak-prenesting-' + ts)
shutil.copy(pc, bak)
print('backup:', bak.name)
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: найдено {n}')
        for chunk in old.splitlines():
            if chunk and c.count(chunk) != 1:
                print('   якорь не уникален/отсутствует:', chunk[:90])
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

sub('verbatim helper',
    '''static bool verbatim_element(const char *name, size_t length)
{
    /* Пробелы значимы только здесь: в HTML <code>/<kbd>/<samp> whitespace
     * не сохраняют, а <pre>/<textarea> — сохраняют.  <style> — raw text. */
    static const char *const kept[] = {"pre", "textarea", "style"};
    for (size_t i = 0; i < sizeof(kept) / sizeof(*kept); ++i)
        if (token_equals(name, length, kept[i]))
            return true;
    return false;
}''',
    '''static bool verbatim_element(const char *name, size_t length)
{
    /* Пробелы значимы только здесь: в HTML <code>/<kbd>/<samp> whitespace не
     * сохраняют, а <pre>/<textarea> сохраняют, <style> — raw text. */
    static const char *const kept[] = {"pre", "textarea", "style"};
    for (size_t i = 0; i < sizeof(kept) / sizeof(*kept); ++i)
        if (token_equals(name, length, kept[i]))
            return true;
    return false;
}

/* Открывает ли тег зону, где текст нельзя трогать?  Копируем имя, чтобы
 * закрывающий тег сопоставлялся с конкретным открытым. */
static bool verbatim_push(char stack[8][12], int *depth, const char *name, size_t length)
{
    if (!verbatim_element(name, length) || length >= 12 || *depth >= 8)
        return false;
    memcpy(stack[*depth], name, length);
    stack[*depth][length] = 0;
    ++*depth;
    return true;
}

/* </pre> закрывает и незакрытые вложенные <code>/<span> внутри него. */
static void verbatim_pop(char stack[8][12], int *depth, const char *name, size_t length)
{
    if (!*depth)
        return;
    while (*depth > 0 &&
           !token_equals_token(name, length, stack[*depth - 1], strlen(stack[*depth - 1])))
        --*depth;
    if (*depth > 0)
        --*depth;
}''')

sub('state',
    '''    size_t written = 0, at = 0;
    bool verbatim = false;
    while (at < length) {''',
    '''    size_t written = 0, at = 0;
    /* Test71: <pre><code>…</code>…</pre> раньше снимал единственный флаг на
     * </code>, и остаток блока терял переносы строк.  Держим стек открытых
     * verbatim-тегов. */
    char verbatim_stack[8][12];
    int verbatim_depth = 0;
    memset(verbatim_stack, 0, sizeof(verbatim_stack));
    while (at < length) {''')

sub('text branch',
    '''            char c = html[at];
            if (verbatim) {
                out[written++] = c;
                ++at;
                continue;
            }''',
    '''            char c = html[at];
            if (verbatim_depth) {
                out[written++] = c;
                ++at;
                continue;
            }''')

sub('closing branch',
    '''        if (closing) {
            if (verbatim && verbatim_element(html + name_at, name_length))
                verbatim = false;''',
    '''        if (closing) {
            verbatim_pop(verbatim_stack, &verbatim_depth, html + name_at, name_length);''')

sub('skip elements guard',
    '''        if (!verbatim && drop_scripts && invisible_element(html + name_at, name_length)) {''',
    '''        if (!verbatim_depth && drop_scripts && invisible_element(html + name_at, name_length)) {''')

sub('verbatim passthrough',
    '''        if (verbatim) {
            memcpy(out + written, html + at, end);
            written += end;
            at += end;
            continue;
        }''',
    '''        if (verbatim_depth) {
            memcpy(out + written, html + at, end);
            written += end;
            at += end;
            continue;
        }''')

sub('push after tag',
    '''        verbatim = verbatim_element(html + name_at, name_length);
        at += end;
        continue;
    overflow:''',
    '''        verbatim_push(verbatim_stack, &verbatim_depth, html + name_at, name_length);
        at += end;
        continue;
    overflow:''')

pc.write_text(c, encoding='utf-8')
print('DONE')
