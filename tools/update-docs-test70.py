import sys
from pathlib import Path

repo = Path('/root/xb360-web-src/XB360-WEB-SRC')

# ---------------- AGENTS.md ----------------
p = repo / 'AGENTS.md'
c = p.read_text(encoding='utf-8')

def sub(text, old, new, label='—'):
    n = text.count(old)
    if n != 1:
        print(f'ПРОПУСК [{label}]: найдено {n}')
        return text
    print('ok:', label)
    return text.replace(old, new, 1)

c = sub(c,
"""| **Test69-speed-images** | `markup_prune.c` (−19…−47 % байт, −17…−24 % парса), кэш глифов (скролл ×1,4–2,4), стек навигации 4 МБ, GIF через libnsgif и BMP через libnsbmp | `94033881ec52a2c6…` |""",
"""| Test69-speed-images | `markup_prune.c` (−19…−47 % байт, −17…−24 % парса), кэш глифов (скролл ×1,4–2,4), стек навигации 4 МБ, GIF через libnsgif и BMP через libnsbmp | `94033881ec52a2c6…` |
| **Test70-cancel-fix** | отмена вместо очереди A (+запрет второго потока на тот же `nav`), честный `parse_ms`, `css_deadline` удалён, memguard без потолка 2 МБ | `ae7eee57c6efdc5a…` |""")

c = sub(c,
"""Текущий релиз: `/mnt/d/1/XB360-WEB-RELEASE/latest` → `Test69-speed-images`""",
"""Текущий релиз: `/mnt/d/1/XB360-WEB-RELEASE/latest` → `Test70-cancel-fix`""")

# добавляем раздел про GitHub после заголовка 0
c = sub(c,
"""## 1. Окружение""",
"""## 0b. Публичное зеркало

Репозиторий на GitHub: **https://github.com/PS3Forever12/trickweb360** (ветка `main`,
публичный). Там же `release/Test70-cancel-fix/` с готовым XEX и шрифтами.
Ссылки для нейросетей и способ перезаливки — `docs/ONLINE.md`. В git не входят
`deps/`, `xenon-libs/`, `xsdk-gcc/`, `toolchain-work/`, `build-release/` — они
восстанавливаются скриптами из `scripts/`.

## 1. Окружение""")

c = sub(c,
"""- **Ввод** — `gui-sources/native/console.c`, цикл `while (running)`, обработчик `pressed`:
  `INPUT_GAMEPAD_A/B/X/Y/START/BACK/DPAD_*`, стики. Важно: вся обработка страницы обёрнута в
  `!working` (идёт загрузка/парс), а B стоит ДО этого условия; поэтому во время загрузки
  A недоступна, B доступна (и ставит `nav->cancel`, см. `navigation: cancelled by B`).""",
"""- **Ввод** — `gui-sources/native/console.c`, цикл `while (running)`, обработчик `pressed`:
  `INPUT_GAMEPAD_A/B/X/Y/START/BACK/DPAD_*`, стики. Экраны (home/search/media/site)
  обрабатываются до блока страницы, и A на них не блокируется загрузкой.
- **Одна навигация за раз (Test70)** — `struct navigation.alive` ставит сам поток
  (`navigate()` на входе/выходе). submit-блок: если `alive` — отменить
  (`nav->cancel` + `layout_abort`) и запомнить цель в `pending_url`;
  `APPLY_PENDING_NAVIGATION()` запускает её, как только поток умер. Очереди в
  несколько целей нет, и второй поток на тот же `nav` не создаётся (в Test68 это
  портило `nav->layout`/`nav->image`). Логи: `input: A during load -> cancel, pending url=…`,
  `input: pending navigation starts url=…`, `input: A on page while loading url=…`.
- **Метрики перехода** — `site_pending`/`site_started_ms` ставятся в submit-блоке на старте
  каждой навигации (не в обработчике экрана), поэтому `site: metrics parse_ms=` = реальное
  время этого перехода; рядом логируется `site: navigation started t=… url=…`.""")

c = sub(c,
"""- **Парс/графика** — `layout_litehtml.cpp`: `browser_layout_open_viewport()` (дедлайны:
  `hard_stop` 20 с, `resource_deadline` 8 с, `css_deadline` 5 с + 512 КБ, `page_limit` 2 МБ),""",
"""- **Парс/графика** — `layout_litehtml.cpp`: `browser_layout_open_viewport()` (дедлайны:
  `hard_stop` 20 с, `resource_deadline` 8 с (взводится `arm_deadline()` при первом запросе
  ресурса), лимиты CSS: 6 файлов и 512 КБ — временнóго `css_deadline` больше нет (Test70),
  `page_limit` — см. memguard ниже,""")

c = sub(c,
"""- Потенциал байтового prune почти выбран (habr 46,8 %, MDN 35,6 %, wiki 23,0 % реально
  вырезано). Дальше: prune невидимых веток DOM, кэш разобранных стилей/DOM между
  переходами, отложенная загрузка картинок ниже вьюпорта.""",
"""- Потенциал байтового prune почти выбран (habr 46,8 %, MDN 35,6 %, wiki 23,0 % реально
  вырезано). Дальше: prune невидимых веток DOM, кэш разобранных стилей/DOM между
  переходами, отложенная загрузка картинок ниже вьюпорта.
- **memguard (Test70)**: `layout_allowed_bytes() = (free − 24 МБ) / LAYOUT_DOM_MULTIPLIER`,
  `LAYOUT_DOM_MULTIPLIER = 8`, нижняя граница 1 МБ, **потолка нет**. Важно: сравнивается с
  размером HTML, а не с DOM — при 448 МБ свободно разрешено ~4,6 МБ HTML.
- **Не решено**: парс gumbo (6–13 с) не прерываем — `nav->cancel` проверяется только после
  download, перед layout и после layout; отсюда «отмена по B ощущается с задержкой».""")

c = sub(c,
"""## 7. Открытые задачи (по приоритету)""",
"""## 6b. Что чинилось в Test70 (по логу Test69)

| симптом из лога | причина | что сделано |
|---|---|---|
| `input: A queued while loading (site)` → 30 с ожидания → `input: queued navigation starts` | очередь + **гонка**: `submit` из поиска запускал второй `start_navigation()` на живой `nav`, два потока писали `nav->layout/image/page` | очереди нет; `nav->alive`; при занятом потоке — cancel + `pending_url`, старт строго после завершения потока |
| `site: metrics parse_ms=101778` | `site_started_ms` ставился только в обработчике экрана сайтов и переживал отмену/чужие переходы | тайминги в submit-блоке на старте каждой навигации, `elapsed` только при `site_started_ms != 0` |
| `layout: css budget hit applied=0 bytes=0, rest skipped` (`css=0` на pspx) | `css_deadline = now+5s` в **конструкторе** → истекал до первого `import_css`; плюс `css_skipped` рос и от неудачных загрузок | `css_deadline` удалён; лимиты 6 файлов / 512 КБ; сообщение о бюджете отдельно от `css failed` |
| `allowed=2009536/2097152` при `free=269…448MB` | `min((free−24МБ)/128, 2МБ)` — guard сравнивает HTML, а не DOM, и всегда упирался в потолок | `LAYOUT_DOM_MULTIPLIER 128→8`, потолок убран, нижняя граница 192 КБ→1 МБ |

## 7. Открытые задачи (по приоритету)""")
p.write_text(c, encoding='utf-8')
print('AGENTS.md обновлён')

# ---------------- docs/HANDOFF.md ----------------
p = repo / 'docs/HANDOFF.md'
c = p.read_text(encoding='utf-8')

c = sub(c,
"""- Текущий релиз: `/mnt/d/1/XB360-WEB-RELEASE/latest` → `Test69-speed-images`
  (`default.xex` 11 399 168 байт, sha256 `63eba5c7bdab2e2d8aa75073357cc53f5f653ebafe743adefb79a3e884aaff68`)""",
"""- Текущий релиз: `/mnt/d/1/XB360-WEB-RELEASE/latest` → `Test70-cancel-fix`
  (`default.xex` 11 399 168 байт, sha256 `ae7eee57c6efdc5a374cd08f16740b51141aa82a0ce129aeb4bd06465a74b83d`)
- Публичное зеркало: https://github.com/PS3Forever12/trickweb360 (`main`, включает
  `release/Test70-cancel-fix/`); ссылки для нейросетей — `docs/ONLINE.md`""")

c = sub(c,
"""- Цепочка последних сборок: Test65-links → Test66-visual-libs → Test67-quickjs018 →
  Test68-a-queue → **Test69-speed-images** (все лежат в `/mnt/d/1/XB360-WEB-RELEASE/`, отчёты в `docs/reports/`)""",
"""- Цепочка последних сборок: Test65-links → Test66-visual-libs → Test67-quickjs018 →
  Test68-a-queue → Test69-speed-images → **Test70-cancel-fix** (все лежат в
  `/mnt/d/1/XB360-WEB-RELEASE/`, отчёты в `docs/reports/`)""")

c = sub(c,
"""## Что ждёт ответа пользователя""",
"""## Что починено в Test70 (см. docs/reports/отчёт_Test70-cancel-fix.md)

1. `nav->alive` + `pending_url`: A больше не «становится в очередь», вторая навигация
   не стартует поверх живого потока (устранена гонка, портившая `nav->layout/nav->image`).
2. `site_pending/site_started_ms` ставятся на старте каждой навигации → `parse_ms` честный.
3. `css_deadline` удалён из `layout_litehtml.cpp` (был в конструкторе, съедал бюджет CSS
   до первого `import_css`), остались лимиты 6 файлов / 512 КБ.
4. `LAYOUT_DOM_MULTIPLIER 128 → 8`, потолок 2 МБ убран, нижняя граница 1 МБ.

Бэкапы: `console.c.bak-cancel-122406`, `console.c.bak-parsems-122417`,
`layout_litehtml.cpp.bak-cssbudget-122417`, `console.c.bak-memguard-122417`.

## Что ждёт ответа пользователя""")

c = sub(c,
"""2. Результат теста Test69 на консоли: строки `html: pruned bytes=…`, новые значения
   `layout: parse ms=`, плавность скролла, `input: A queued while loading …` и
   `navigation: cancelled by B …`. Лог: `E:\\XB360-WEB-Test40\\default.log`.""",
"""2. Результат теста Test70 на консоли: `input: A during load -> cancel, pending url=…`,
   `input: pending navigation starts url=…` (и отсутствие строк `A queued`),
   `site: navigation started t=…`, `site: metrics parse_ms=` без чужих 90 секунд,
   `layout: css …` с `applied>0`, `layout: begin … allowed=` в мегабайтах.
   Лог: `E:\\XB360-WEB-Test40\\default.log`.""")

c = sub(c,
"""1. Test70-video — FFmpeg H.264 (см. п.1 выше)""",
"""1. Test71-video — FFmpeg H.264 (см. п.1 выше)""")
c = sub(c,
"""2. Test71-webm — минимальный EBML-демукс + libopus (звук из `.webm`)
3. Test72-bidi — SheenBidi (смешанный RTL/LTR) + ICO через `ico_collection_*` из libnsbmp""",
"""2. Test72-webm — минимальный EBML-демукс + libopus (звук из `.webm`)
3. Test73-bidi — SheenBidi (смешанный RTL/LTR) + ICO через `ico_collection_*` из libnsbmp""")
p.write_text(c, encoding='utf-8')
print('docs/HANDOFF.md обновлён')
