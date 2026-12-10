import sys
from pathlib import Path

p = Path('/root/xb360-web-src/XB360-WEB-SRC/AGENTS.md')
c = p.read_text(encoding='utf-8')

def rep(old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'ПРОПУСК ({n}): {old[:70]}')
        return
    c = c.replace(old, new, 1)
    print('ok:', old[:60])

rep('## 4. Текущее состояние (Test67-quickjs018 — это `latest`)',
    '## 4. Текущее состояние (Test70-cancel-fix — это `latest`)')
rep('| **Test67-quickjs018** | + QuickJS-NG 0.11.0 → **0.18.0** | `511e0caed0e31c02…` |',
    '| Test67-quickjs018 | + QuickJS-NG 0.11.0 → **0.18.0** | `511e0caed0e31c02…` |')
rep('  2 МБ, стек навигации теперь 4 МБ). Нужен повтор на Test69: строки `layout: begin … free=`',
    '  2 МБ, стек навигации теперь 4 МБ). Нужен повтор на Test70: строки `layout: begin … free=`')
p.write_text(c, encoding='utf-8')
print('готово')
