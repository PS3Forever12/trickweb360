import sys
from pathlib import Path

doc = Path('/mnt/c/Users/PS3Forever/Documents/Проект по умолчанию')
SRC = Path('/root/xb360-web-src/XB360-WEB-SRC')
sha = '455c46a1b3a6982bed8572bc6caa5420c0a859a15d11d312c6e35c77ca0fe095'
OLD = 'ae7eee57c6efdc5a374cd08f16740b51141aa82a0ce129aeb4bd06465a74b83d'

def rep(text, old, new, label):
    n = text.count(old)
    if n == 0:
        print(f'ПРОПУСК [{label}]')
        return text
    print(f'ok [{label}] x{n}')
    return text.replace(old, new)

# 1. отчёт
for f in [doc / 'отчёт_Test70-cancel-fix.md', SRC / 'docs/reports/отчёт_Test70-cancel-fix.md']:
    t = rep(f.read_text(encoding='utf-8'), OLD, sha, 'sha в отчёте')
    t = rep(t, """Бэкапы: `console.c.bak-cancel-122406`, `console.c.bak-parsems-122417`,""",
            """Дополнение (пятая правка): `start_navigation()` теперь ставит `nav->alive = true`
**до** `pthread_create()` и снимает его, если поток не создался — иначе UI успевал
увидеть `alive == false` в окно между созданием потока и началом его тела и запускал
второй поток на тот же `nav`. Бэкап: `console.c.bak-alive-race-131921`.

Бэкапы: `console.c.bak-cancel-122406`, `console.c.bak-parsems-122417`,""", 'дополнение #5')
    t = rep(t, """```
console.c.bak-cancel-122406                → фикс #1""",
            """```
console.c.bak-cancel-122406                → фикс #1""", 'якорь отката')
    t = t.replace("""layout_litehtml.cpp.bak-cssbudget-122417   → фикс #3""",
                  """layout_litehtml.cpp.bak-cssbudget-122417   → фикс #3
console.c.bak-alive-race-131921             → фикс #5 (alive до pthread_create)""")
    f.write_text(t, encoding='utf-8')

# 2. AGENTS.md: строка релиза + sha
p = SRC / 'AGENTS.md'
t = rep(p.read_text(encoding='utf-8'), '`ae7eee57c6efdc5a…`', '`455c46a1b3a6982b…`', 'sha в AGENTS')
t = rep(t, """| **Test70-cancel-fix** | отмена вместо очереди A (+ запрет второго потока на тот же `nav`), честный `parse_ms`, `css_deadline` удалён, memguard без потолка 2 МБ |""",
        """| **Test70-cancel-fix** | отмена вместо очереди A (+ запрет второго потока на тот же `nav`, флаг ставится до `pthread_create`), честный `parse_ms`, `css_deadline` удалён, memguard без потолка 2 МБ |""", 'описание Test70')
p.write_text(t, encoding='utf-8')

# 3. HANDOFF
p = SRC / 'docs/HANDOFF.md'
t = rep(p.read_text(encoding='utf-8'),
        '(`default.xex` 11 399 168 байт, sha256 `ae7eee57c6efdc5a374cd08f16740b51141aa82a0ce129aeb4bd06465a74b83d`)',
        f'(`default.xex` 11 399 168 байт, sha256 `{sha}`)', 'sha в HANDOFF')
t = rep(t, """Бэкапы: `console.c.bak-cancel-122406`, `console.c.bak-parsems-122417`,
`layout_litehtml.cpp.bak-cssbudget-122417`, `console.c.bak-memguard-122417`.""",
        """Плюс пятая правка: `nav->alive = true` ставится до `pthread_create()` (и снимается при
неудачном создании) — иначе UI попадал в окно «поток ещё не начался» и запускал второй
поток на тот же `nav`.

Бэкапы: `console.c.bak-cancel-122406`, `console.c.bak-parsems-122417`,
`layout_litehtml.cpp.bak-cssbudget-122417`, `console.c.bak-memguard-122417`,
`console.c.bak-alive-race-131921`.""", 'HANDOFF #5')
p.write_text(t, encoding='utf-8')
print('готово')
