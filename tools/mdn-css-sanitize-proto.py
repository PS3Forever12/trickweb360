import re, subprocess, pathlib

CSS = pathlib.Path('/root/mdn-css/styles-global.545b9476ebe03110.css')
ORIG = CSS.read_text(encoding='utf-8', errors='replace')
HTML = '/root/mdn-pruned.html'

def measure(text, label):
    CSS.write_text(text, encoding='utf-8')
    r = subprocess.run(['/root/host_css', HTML, '/tmp/bisect.png', 'styles-global'],
                       capture_output=True, text=True)
    out = r.stdout + r.stderr
    m = re.search(r'layout: parse ms=(\d+)', out)
    p = re.search(r'layout: paint ms=(\d+)', out)
    ms = int(m.group(1)) if m else -1
    print(f'{label:44} parse={ms:5} paint={p.group(1) if p else "?":>4} bytes={len(text):7}')
    return ms

def blocks_of(src, marker):
    res, i = [], 0
    while True:
        j = src.find(marker, i)
        if j < 0:
            return res
        b = src.find('{', j)
        depth, k = 1, b + 1
        while k < len(src) and depth:
            if src[k] == '{': depth += 1
            elif src[k] == '}': depth -= 1
            k += 1
        res.append((j, b, k))
        i = k

def drop_at(src, names):
    """Полностью убрать at-правила (вместе с блоком)."""
    for n in names:
        cut = True
        while cut:
            cut = False
            blocks = blocks_of(src, n)
            if blocks:
                out, i = [], 0
                for j, b, k in blocks:
                    out.append(src[i:j]); i = k
                out.append(src[i:])
                src = ''.join(out); cut = True
    return src

def unwrap_at(src, names):
    """Развернуть at-правило: содержимое оставить на верхнем уровне."""
    for n in names:
        while True:
            blocks = blocks_of(src, n)
            if not blocks:
                break
            out, i = [], 0
            for j, b, k in blocks:
                out.append(src[i:j]); out.append(src[b + 1:k - 1]); i = k
            out.append(src[i:])
            src = ''.join(out)
    return src

def drop_decls(src, predicate):
    """Убрать объявления (свойство: значение;) удовлетворяющие predicate."""
    def repl(m):
        body = m.group(2)
        kept = []
        for decl in body.split(';'):
            if not decl.strip():
                continue
            name = decl.split(':')[0].strip()
            if predicate(name, decl):
                continue
            kept.append(decl)
        return m.group(1) + '{' + ';'.join(kept) + '}'
    return re.sub(r'([^{}]+)\{([^{}]*)\}', repl, src)

def drop_rules(src, predicate):
    out, i = [], 0
    while True:
        brace = src.find('{', i)
        if brace < 0:
            out.append(src[i:]); break
        depth, k = 1, brace + 1
        while k < len(src) and depth:
            if src[k] == '{': depth += 1
            elif src[k] == '}': depth -= 1
            k += 1
        sel, body = src[i:brace], src[brace:k]
        if not predicate(sel, body):
            out.append(sel); out.append(body)
        i = k
    return ''.join(out)

measure(ORIG, 'исходник')
measure('', 'пустой (нижняя граница)')
print()
measure(drop_at(ORIG, ['@supports']), 'выбросить @supports')
measure(unwrap_at(ORIG, ['@supports']), 'развернуть @supports')
print()
custom = lambda name, decl: name.startswith('--')
measure(drop_decls(ORIG, custom), 'убрать --переменные')
measure(drop_at(unwrap_at(ORIG, ['@supports']), []), 'развернуть @supports + …')
nostar = lambda s, b: '*' in s
measure(drop_rules(ORIG, nostar), 'убрать правила с * в селекторе')
varto = lambda name, decl: 'var(' in decl or 'light-dark(' in decl
measure(drop_decls(ORIG, varto), 'убрать объявления с var()/light-dark()')
print()
step = drop_at(ORIG, ['@supports'])
step = drop_decls(step, lambda name, decl: name.startswith('--'))
measure(step, '@supports + --переменные')
step2 = drop_rules(step, lambda s, b: '*' in s or ':has(' in s)
measure(step2, '… + правила с :has/*')
CSS.write_text(ORIG, encoding='utf-8')
print('\nфайл восстановлен')
