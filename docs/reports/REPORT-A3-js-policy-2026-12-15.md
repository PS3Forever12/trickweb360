# Отчёт A3 — JS-политика, белый список, watchdog (15.12.2026)

**Цель:** JS работает на обычных страницах без префикса `js:`, по бюджету узлов
и с watchdog. **Итог:** сделано, проверено на консоли (XBDM).

- Сборка: `TrickWeb360-a3.xex`, SHA-256 `c53be8179678b60581eb00b4b33280737784231b488b467bca51b74717bd4618`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 206 страниц, digests match; **VSX=0**, VMX=1745.
- Файлы: `gui-sources/native/console.c`, `page_script.c`, `page_script.h`, `transport.c`.

## Что сделано

### 1. Политика включения JS (`console.c`)

- Константа `JS_BUDGET_NODE_LIMIT = 3000` (enum рядом с `navigate()`).
- После `html_preprocess` (там известен `nav->dom_nodes`):
  - `scripts` (префикс `js:`) → `enabled=1 reason=prefix` — приоритет выше всего;
  - хост в белом списке → `enabled=1 reason=whitelist`;
  - `dom_nodes <= JS_BUDGET_NODE_LIMIT` → `enabled=1 reason=budget`;
  - иначе `enabled=0 reason=budget`.
- Лог: `js: policy nodes=<N> enabled=<0|1> reason=budget|prefix|whitelist`.
- `live_markup_open` вызывается по `page_ok && js_enabled` (раньше — по
  `scripts || site_mode`), т.е. обычные страницы с малым DOM получают live-DOM
  и обработчики форм/кликов без `site:`/`js:`.

### 2. Белый список (`console.c`)

- Файл `hdd:/TrickWeb360/js-whitelist.txt`: по строке — host (`pspx.ru`,
  `habr.com`, `github.com`), `#` — комментарий, пробелы обрезаются.
- Сравнение без учёта регистра; запись `pspx.ru` совпадает и с `www.pspx.ru`
  (суффикс с точкой). Порт и userinfo из URL отбрасываются.

### 3. Watchdog (`page_script.c`, `page_script.h`)

- Константа `WATCHDOG_MS = 500`: перед каждым скриптом страницы
  `deadline = now + 500`, `watchdog_script = i + 1`.
- `JS_SetInterruptHandler` (`interrupt`) прерывает QuickJS по `now >= deadline`
  и ставит `watchdog_fired` только для нумерованных скриптов (события/таймеры
  сохраняют прежний срез 12 мс и watchdog-строку не пишут).
- При срабатывании: `js: watchdog timeout ms=<T> script=<n>`, оставшиеся скрипты
  и `DOMContentLoaded`/очередь job не исполняются.
- В `console.c` до/после `live_markup_open` сравнивается
  `browser_script_watchdogs()`; при срабатывании live-дерево закрывается
  (`live_markup_close`, `nav->live = NULL`), и страница раскладывается заново
  по исходному HTML без JS (`browser_layout_open_viewport`).

### 4. Попутно: `Accept` для страничных запросов (`transport.c`)

pspx.ru отвечал `401 Security Check` на Chrome-UA без заголовка `Accept`
(воспроизведено с ПК: с `Accept: text/html,...` — 200). В `accept_header()`
добавлены `REQUEST_PAGE`/`REQUEST_BROWSER`:
`Accept: text/html,application/xhtml+xml,application/xml;q=0.9,image/avif,image/webp,*/*;q=0.8`.

## Приёмка на консоли

| рейс | URL | nodes | policy | JS / watchdog | layout | exit |
|---|---|---:|---|---|---|---|
| pspx | `https://www.pspx.ru/forum/` | 1615 | `enabled=1 reason=budget` | `js: run live=1 scripts=4 ran=4 mutated=0 ms=75`; watchdog нет | `layout: done ms=2096` | `exit: status 0` |
| habr | `https://habr.com/ru/` | 2454 | `enabled=1 reason=budget` | `js: run live=0 scripts=0 ran=0 mutated=0 ms=0` | `layout: done ms=14933` | `exit: status 0` |
| wiki | `https://en.wikipedia.org/wiki/Xbox_360` | 8366 | `enabled=0 reason=budget` | строки `js: run` нет | `layout: done ms=10947` | `exit: status 0` |
| watchdog | `http://192.168.31.216:8765/loop.html` | 5 | `enabled=1 reason=budget` | `js: watchdog timeout ms=500 script=1`; `js: run live=0 scripts=1 ran=0 mutated=0 ms=599` | повторный layout без JS: `layout: done ms=998` | `exit: status 0` |
| whitelist | `https://en.wikipedia.org/wiki/Xbox_360` + `js-whitelist.txt = en.wikipedia.org` | 8366 | `enabled=1 reason=whitelist` | live-дерево не создано (HTML 778 КБ > лимита 256 КБ в `renderer_lexbor.c`) | `layout: done ms=12348` | `exit: status 0` |

Логи: `E:\TrickWeb360-net-fault-2\A3-pspx.log`, `A3-habr.log`, `A3-wiki2.log`,
`A3-watchdog.log`, `A3-whitelist.log`.

- pspx: `site: downloaded bytes=159449 status=200`; live-DOM активен
  (`js: run live=1 scripts=4`) — обработчики форм/кликов включены, как в P8;
  watchdog на нормальных скриптах не сработал (75 мс на 4 скрипта).
- wiki: первый запуск упал на известном TLS-таймауте приставки
  (`curl 28 phase=tls tls=0`, 8 с), второй прошёл (`status=200`, 1 010 854 Б).
  JS выключен политикой, `js: run` отсутствует, страница отрендерена.
- watchdog: `while(true){}` прерван ровно через 500 мс, скрипт не выполнен
  (`ran=0`), страница разложена повторно без JS (items=3), выход штатный.

### Чек-лист

| пункт | статус |
|---|---|
| pspx.ru/forum открывается, JS включён (nodes < 3000), формы работают | ✅ 1615 узлов, `reason=budget`, `live=1 scripts=4`; живой ввод через XBDM не эмулируется |
| habr.com — JS включён или нет по политике, страница не ломается | ✅ 2454 → `enabled=1 reason=budget`, скриптов к запуску 0, `layout done` |
| en.wikipedia.org (8367 узлов) — JS выключен, страница рендерится | ✅ 8366 → `enabled=0 reason=budget`, `layout done ms=10947` |
| Википедия без JS: `js: run live=0` или отсутствие строки | ✅ строки `js: run` нет |
| `exit: status 0` | ✅ во всех рейсах |
| watchdog не срабатывает на нормальных скриптах | ✅ pspx 75 мс, 0 таймаутов |

## Ограничения

- Live-DOM (и исполнение скриптов) доступно только для HTML < 256 КБ
  (`LIVE_MARKUP_LIMIT` в `renderer_lexbor.c` — файл запрещён к правке). Поэтому
  белый список снимает бюджет узлов, но для крупных страниц (Википедия, 778 КБ)
  live-дерево всё равно не создаётся.
- Порог бюджета — по числу узлов после prepass; страница с >3000 узлов без
  префикса/списка рендерится без JS.
