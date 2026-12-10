#!/usr/bin/env python3
"""Бисекция styles-global.css: какой конструкции стоит ×7 к времени парса."""
import re, subprocess, shutil, pathlib, sys

CSS = pathlib.Path('/root/mdn-css/styles-global.545b9476ebe03110.css')
ORIG = CSS.read_text(encoding='utf-8', errors='replace')
HTML = '/root/mdn-pruned.html'

def measure(text, label):
    CSS.write_text(text, encoding='utf-8')
    out = subprocess.run(['/root/host_css', HTML, '/tmp/bisect.png', 'styles-global'],
                         capture_output=True, text=True).stdout
    m = re.search(r'layout: parse ms=(\d+)', out)
    ms = int(m.group(1)) if m else -1
    print(f'{label:44} ms={ms:5}  bytes={len(text):7}')
    return ms

def strip_blocks(text, at_rule):
    """Убрать @at_rule { ... } вместе с содержимым (с учётом вложенных скобок)."""
    out, i = [], 0
    pat = '@' + at_rule
    while True:
        j = text.find(pat, i)
        if j < 0:
            out.append(text[i:]); break
        brace = text.find('{', j)
        if brace < 0:
            out.append(text[i:]); break
        depth, k = 1, brace + 1
        while k < len(text) and depth:
            if text[k] == '{': depth += 1
            elif text[k] == '}': depth -= 1
            k += 1
        out.append(text[i:j]); i = k
    return ''.join(out)

def drop_rules_matching(text, predicate):
    """Удалить правила (селектор{объявления}), чей селектор/тело проходит predicate."""
    parts, i, n = [], 0, len(text)
    while i < n:
        brace = text.find('{', i)
        if brace < 0:
            parts.append(text[i:]); break
        depth, k = 1, brace + 1
        while k < n and depth:
            if text[k] == '{': depth += 1
            elif text[k] == '}': depth -= 1
            k += 1
        sel = text[i:brace]
        body = text[brace:k]
        keep = not predicate(sel, body)
        if keep:
            parts.append(sel); parts.append(body)
        i = k
    return ''.join(parts)

print('исходный файл:')
base = measure(ORIG, 'целиком')
zero = measure('', 'пустой файл')

print('\n--- гипотезы: удаление конструкций ---')
measure(strip_blocks(ORIG, 'media'), 'без @media')
measure(strip_blocks(ORIG, 'supports'), 'без @supports')
measure(strip_blocks(ORIG, 'keyframes'), 'без @keyframes')

def has_custom(body):
    return '--' in body or 'var(' in body
measure(drop_rules_matching(ORIG, lambda s, b: has_custom(b)), 'без var()/custom properties')
measure(drop_rules_matching(ORIG, lambda s, b: ':is(' in s or ':where(' in s or ':has(' in s),
      'без :is/:where/:has в селекторе')
measure(drop_rules_matching(ORIG, lambda s, b: s.strip().startswith('*') or '*' in s),
      'без селекторов со *')
measure(drop_rules_matching(ORIG, lambda s, b: 'svg' in s.lower()), 'без svg-селекторов')
measure(drop_rules_matching(ORIG, lambda s, b: s.count(' ') >= 4), 'без глубоких цепочек (4+ уровня)')

print('\n--- бисекция по половине файла ---')
def bisect(text, depth=0, prefix=''):
    if depth > 6 or len(text) < 400:
        return
    mid = len(text) // 2
    # режем по границе правила, чтобы не ломать синтаксис
    cut = text.find('}', mid)
    if cut < 0:
        return
    left, right = text[:cut + 1], text[cut + 1:]
    lm = measure(left, f'{prefix}левая половина ({len(left)} б)')
    rm = measure(right, f'{prefix}правая половина ({len(right)} б)')
    worse, half = (left, 'L') if lm >= rm else (right, 'R')
    if len(worse) > 400 and max(lm, rm) > zero + 60:
        bisect(worse, depth + 1, prefix + half)

bisect(ORIG)
CSS.write_text(ORIG, encoding='utf-8')
print('\nфайл восстановлен')
