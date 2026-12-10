# ROADMAP: «стоковый» рендер современного веба в одном XEX

Цель пользователя (поставлена 10.12.2026): **максимально починить браузер, используя готовые
движки вместо самописных обвязок, выжать GPU/CPU/RAM, чтобы современный интернет рендерился
настоящим своим видом — не урезанным reader-режимом.** Всё — в одном релизе.

## Принципы, которые меняем

1. **Никакого калечного CSS.** Самописные стрипы (`@supports`, `@layer`, `--переменные`,
   `@media print`) и инъекционный `* {float:none!important}` удаляются, а не обкатываются:
   страницу отдаём движку так, как её написал автор.
2. **Новая логика — только готовая библиотека + тонкий wrapper.** Если фичу можно взять
   (layout, cascade, hit-testing, shaping, bidi, декодеры) — берём, а не пишем.
3. **GPU делает пиксели, CPU — разобрать и разложить.** Сейчас наоборот.
4. Каждый этап — отдельный коммит с прогоном на хост-стенде; промежуточные XEX-ы только как
   контрольные точки, релизный артефакт один.

## Этапы

### A. RAM и лимиты (без риска)

| Файл:строка | Было | Стало | Зачем |
|---|---|---|---|
| `console.c:621 LAYOUT_DOM_MULTIPLIER` | 8 | 3 | делитель бюджета `(free−24MiB)/8` не давал грузить тяжёлые страницы при `free=397MB` |
| `layout_litehtml.cpp:62 page_limit` | 2 MiB | 8 MiB | страницы >2 MiB сейчас молча получают graphics-отказ |
| `transport.c:63 MAX_BODY` | 2 MiB | 8 MiB | то же на сети |
| `transport.c:470` (CSS на файл) | 256 KiB | 2 MiB | бандлы wiki/MDN grown beyond |
| `layout_litehtml.cpp:436 CSS_BYTE_LIMIT` | 1 MiB | 6 MiB | 18 файлов реальных сайтов не влезают |
| `transport.c:79` HTTP-кэш | 8 MiB / 160 | 64 MiB / 1024 | повторные визиты |
| `layout_litehtml.cpp:229–317` глиф-кэш | 3 MiB, сброс всего | 16 MiB, вытеснение | при переполнении сейчас теряется весь кэш → скачок времени |
| картинки: ответ | 1 MiB | 4 MiB | фото-галереи |
| персистентный кэш на HDD/USB | — | есть | переживает перезапуск |

### B. Блокировка по готовым спискам (данные, не код)

Сейчас blocklist — 32 URL на страницу (`transport.c:94`). Заменяется компилируемым списком
доменов-трекеров (Peter Lowe / Steven Black, MIT/CC0) в файле `assets/blocklist.txt` + хеш-таблица
в памяти. Цель: 468 запросов картинок на wiki → единицы, и это же режет основную долю байтов.

### C. Готовые либы, которые уже слинкованы, но молчат

- **SheenBidi** — в линке, 0 вызовов → RTL/UAX#9 для текста страницы.
- **HarfBuzz** — только под `complex_text()` эвристикой → кернинг/лигатуры для латиницы и кириллицы.
- **Opus** — в линке, 0 вызовов → WebM/OGG аудио.
- **mipmap-уровни и блендинг xsdk** — не вызываются нигде.
- **zstd** в curl как content-encoding.

### D. GPU display list (главный скачок по скорости)

Сегодня paint = CPU-циклы по канвасу (`layout_litehtml.cpp:485–902`), а при скролле заново
растеризуется весь канвас и целиком ре-загружается текстура 3,24 МБ (~194 МБ/с memcpy на 60 Гц).

- текст → атлас глифов + текстурированные квады (готовый путь уже есть: `deps/xsdk/src/text.c`,
  VMX, 1024×256 R8 — используется только для интерфейса);
- картинки → квад с GPU-билинейным фильтром и mips вместо CPU nearest-сэмплинга (`:781`);
- сплошные прямоугольники/бордеры → блендинг;
- linear/radial/conic градиенты → пиксельный шейдер (radial/conic сейчас no-op `:891–894`);
- канвас → 6–8 горизонтальных полос, ре-загружаем только грязные (scissor/viewport);
- порядок отрисовки — display list, а не immediate raster.

### E. Замена разбора/каскада/лайаута на готовые: lexbor + htmlayout

- **DOM и HTML5-парсер** — lexbor (Apache-2.0), уже в сборке (154 объекта) и уже является DOM для JS.
- **CSS cascade + layout** — `htmlayout` (MIT, C++20, 27 994 строк, внешних зависимостей нет,
  коммит от 09.12.2026): W3C Syntax L3, Selectors 4 (`:has()`), Cascade L5, `@layer`/`@container`/
  `@supports`/nesting, `var()`, CSS Color 4 (oklch/`color-mix`/`light-dark`), transforms 2D/3D,
  layout: block/inline/**flex**/**grid**/table/multicol/line-clamp, sticky, intrinsic sizing,
  **hit-testing с z-order и pointer-events**, инкрементальный relayout по dirty-флагам, C11 API.
- нашей обвязки нужно: `ElementRef`/`LayoutNode` поверх lexbor DOM, `TextMetrics` поверх HarfBuzz +
  FreeType-растра, и вызов `layoutTree()`/`hitTest()`.
- **удаляет**: `markup_css_sanitize` (`markup_prune.c:152–215`), `css_drop_media_print`
  (`:103–143`), инъекционный vBulletin-CSS (`console.c:1156–1172`), сетку клик-проб ±6/±12/±20
  (`layout_litehtml.cpp:1223–1343`), мини-парсер `@font-face` и эвристику имён шрифтов (`:513–553`,
  `:919–995`), `pt_to_px`-догадки (`:704–706`).
- гейт: если кросс-сборка под Xenon или скорость на хосте не устроят — откат на litehtml под
  флагом сборки (как сделано с FFmpeg-H.264), и тогда только пункты A–D.

### F. Настоящий (насколько возможно) JavaScript вместо shim

Сейчас: 8 C-функций, 48 KiB DOM, 16 скриптов, 250 мс (`page_script.c:17–20`) — то есть страницы с
JS не живут. Без самописного DOM это означает: привязать QuickJS к **lexbor DOM** (у lexbor есть
слой `lexbor/dom` + `select`), добавить `setTimeout`/`requestAnimationFrame`, `XMLHttpRequest`/`fetch`
поверх `transport.c`, `EventTarget`/`addEventListener` на элементы, `classList`/`dataset`, `localStorage`.
Лимиты поднять вслед за A. Ограничение честно: этого хватает дляenhancement-скриптов и части SPA,
не хватает для React-приложений полного цикла.

### G. Стоковый запрос к сайту (вместо reader-прокси)

- десктопный UA + полные `Accept`/`Accept-Language`/client hints, чтобы сайт отдавал свою обычную
  выдачу, а не урезанную;
- уважать `<noscript>` и server-rendered-контент, не выбрасывать `data-src`-картинки;
- не подменять страницы сторонними ридерами — это прямо запрещено постановкой;
- forms: POST и multipart (по спецификации HTML forms), не только GET с одним input'ом
  (`transport.c:1083–1120`).

## Порядок работ и приёмка

Каждый этап измеряем до/после на хост-стенде (`tools/host_css.cpp`, `/root/mdn-pruned.html`,
`/root/wiki-pruned.html` + реальные CSS) и на консоли по лог-метрикам
`layout: parse/render/paint ms`, `layout: images requested/decoded/drawn`, `mem:`, `fps_scroll`.

Приёмка релиза:
1. MDN, Wikipedia, форум на vBulletin, новостной сайт с галереей — открываются, вёрстка не разрушена,
   скролл ≥20 fps;
2. нигде не применяется стрип CSS (санитайзер удалён) — проверяем по `layout: css sanitize` в логе;
3. 0 VSX-инструкций, VMX только из разрешённых libjpeg/xsdk;
4. `verify-xb360.py` чист, sha256 в релизе и в `AGENTS.md` совпадают.
