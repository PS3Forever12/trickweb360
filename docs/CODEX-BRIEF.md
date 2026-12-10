# CODEX BRIEF — TrickWeb360: качество «стокового» рендера современных сайтов

**Точка отсчёта:** `https://github.com/PS3Forever12/trickweb360`, ветка `main`, коммит `c0bb443`
(релиз **Test78-zoom-displaynone-clickmap**, `default.xex` sha256
`3004b383ad699d12a4c59446b1c485bc0e501cee0d7818b7480e48e8380a5d7d`).

**Задача:** поднять качество рендера на **максимальном числе сайтов**, а не только на тех, где мы
сейчас споткнулись. Критерий — скриншот и тайминги, снятые на хост-стенде (раздел 2), до и после
каждой правки.

---

## 0. Что нужно достать

| что | откуда |
|---|---|
| код браузера | `git clone https://github.com/PS3Forever12/trickweb360` — наш код в `gui-sources/native/` (~11,4 тыс. строк) |
| зависимости | `bash scripts/fetch-deps.sh` (пинует по коммиту из `scripts/deps.tsv`); `deps/` в git **нет** |
| **htmlayout** — каскад CSS и layout | pin `69c24c9d9b1bfb28240f638a041ef727a333b12f`, `github.com/wlejon/htmlayout`, **v0.1.0**, MIT, C++20, внешних зависимостей нет |
| **lexbor** — HTML5-парсер и DOM | pin `e142a9b495064cd718cf442ffe23b51ea089d9d6`, Apache-2.0 |
| кросс-тулчейн Xenon | **не в репозитории**, лежит у пользователя: `xsdk-gcc/` (GCC **15.3.0**, `powerpc-xsdk-elf-g++`, `-mcpu=cell -fno-pic`) и `deps/xsdk` (xsdk-слой: `xsdk_gpu_*`, `xsdk_text_*`, `xsdk_present_*`, MIT). Если его нет — работай в хост-цикле (раздел 2), XEX собирает пользователь |
| логи приставки | файл `default.log` рядом с XEX; формат строк — контракт (раздел 6) |

Железо: bare-metal **PPC32 big-endian**, 3 ядра Xenon (in-order, 1 МиБ L2, **AltiVec/VMX есть,
VSX — нет**), ~450 МиБ кучи, 10 МиБ eDRAM, вывод минимум 1280×720. В собранном XEX **VSX-инструкций
должно быть 0**.

## 1. Архитектура: где что лежит

```
console.c (3274)             UI, ввод, вкладки, навигация, HUD, memguard, показ видео
layout_htmlayout.cpp (1782)  ГЛАВНЫЙ ФАЙЛ: мост lexbor→htmlayout, display list, растер
layout_litehtml.cpp  (1363)  старый путь (litehtml), остался опцией сборки для откатов
transport.c          (1136)  curl: загрузка, HTTP/2, br/gzip, кэш 64 МиБ, prefetch, формы
image_decode.c       (962)   PNG/JPEG/WebP/GIF/BMP/SVG, лимиты, аллокатор
display_mode.c       (170)   опрос разрешения приставки + адаптивные метрики HUD
markup_prune.c       (534)   самописный HTML-прунер + CSS-санитайзер  → см. дефект B
html_preprocess.c    (401)   prepass: пул URL, переписывание srcset/lazy → тоже дефект B
page_script.c        (472)   QuickJS + крошечный DOM-shim (8 функций)
charset.c            (260)   cp1251/koi8-r/latin → UTF-8
renderer_lexbor.c    (721)   НЕ ТРОГАТЬ (текстовый ридер и SERP)
layout_litehtml.h            публичный API layout'а — контракт для console.c
```

Уже готовое и используемое: HTML5/DOM — lexbor; каскад, селекторы, layout (block/inline/**flex**/
**grid**/table/multicol/line-clamp) и hit-testing — htmlayout; шрифты — stb_truetype + HarfBuzz +
woff2; сеть/кодеки — curl, mbedTLS, nghttp2, brotli, zlib-ng, FFmpeg (H.264/AAC), libjpeg-turbo,
libwebp, libnsgif, libnsbmp, PlutoSVG/PlutoVG, SheenBidi (слинкован, не вызывается), Opus
(слинкован, не вызывается).

## 2. Рабочий цикл без приставки — сделай его сам в первую очередь

Беговой цикл = «URL → PNG + тайминги фаз», на том же коде, что собирается в XEX. Собери его так:

```bash
# 1. lexbor (хост)
cmake -S deps/lexbor -B /tmp/lexbor-host -DCMAKE_BUILD_TYPE=Release && cmake --build /tmp/lexbor-host -j
# 2. htmlayout (хост, тот же пин, что в кросс-сборке)
cmake -S deps/htmlayout -B /tmp/hl-host -DCMAKE_BUILD_TYPE=Release -DHTMLAYOUT_BUILD_TESTS=OFF \
      -DCMAKE_CXX_STANDARD=20 && cmake --build /tmp/hl-host -j && cmake --install /tmp/hl-host --prefix /tmp/hl-host/out
# 3. стенд: main, который берёт URL через `curl -sSL --compressed`, кладёт HTML в
#    browser_layout_open_viewport(url-data, ..., width=1280, height=720) с колбэками
#    load_css (тот же curl) и load_image (можно NULL), пишет PNG (stb_image_write),
#    печатает строки лога, затем делает browser_layout_scroll(2400) и второй PNG.
g++ -O2 -std=c++17 -I gui-sources/native -I /tmp/hl-host/out/include -I deps/lexbor/source -I deps/stb \
    стенд.cpp gui-sources/native/layout_htmlayout.cpp \
    /tmp/hl-host/out/lib/libhtmlayout_c.a /tmp/hl-host/out/lib/libhtmlayout_layout.a \
    /tmp/hl-host/out/lib/libhtmlayout_css.a /tmp/lexbor-host/.../liblexbor_static.a -lm -lpthread -o стенд
```

Замечания: `layout_htmlayout.cpp` ждёт снаружи `resolve_page_link(base, href, out, len)` (в
приставке он в `transport.c`) — для стенда реализуй простой (absolute/`//`/`/`/`./`/`../`).
Шрифты ищутся как `game:/reader.ttf` и просто `reader.ttf`, поэтому запускай стенд из
`gui-sources/assets` (или добавь переменную окружения с путём). Декодеры картинок в хост-сборке
можно застабить (`browser_image_decode_page` → `IMAGE_REJECTED`), размеры тогда берутся из
атрибутов `width/height`.

**Базовые замеры, снятые этим циклом (Test78, x86, zoom 150 %):**

| сайт | элементов | `display-none` | `parse ms` | `done ms` |
|---|---|---|---|---|
| example.com | 47 | 1 | 0 | 30 |
| lite.cnn.com | 2563 | 1 | 9 | 21 |
| news.ycombinator.com | 1100 | 1 | 10 | 2157 (DOM с инлайн-стилями) |
| habr.com/ru/articles | 6583 | **157** | 142 | 18184 (53 CSS качались последовательно) |

lite.cnn.com в этом режиме выглядит корректно и читаемо — это эталон «как должно».

## 3. Что уже исправлено в Test78 — не откатывай

1. **`display:none`.** Движок для скрытых узлов возвращает **валидный нулевой бокс**, а не `false`
   (в логе было `nobox=0` при 26 810 элементах → всё скрытое рисовалось). Теперь рез по computed
   `display`, со счётчиком `display-none=`.
2. **Свёрнутые `<details>`** — правило «у закрытого `<details>` показывается только `<summary>`»
   реализовано в обходе DOM (проверка НАЛИЧИЯ атрибута `open`, `open=""` = открыт). До этого MDN
   раздувало документ до 54 000 px скрытым деревом.
3. **Шрифты читаются один раз на процесс** (`ensure_fonts()`): в логе `dom ms≈810` был одинаков для
   страниц 15 КБ и 774 КБ — это повторное чтение 3,1 МБ TTF с USB на каждую страницу.
4. **Page zoom** (по умолчанию 150 %, `game:/zoom.txt`, меню → Page zoom 100/125/150/200/250):
   раскладка считается в CSS-вьюпорте `поверхность / zoom`, display list умножается на zoom,
   глифы растеризуются сразу крупными, SVG — под конечный размер, апскейл растров билинейный.
5. **Координаты клика**: экранные → координаты страницы → движок делит на zoom и добавляет скролл.
   Старая схема через `media_fit(30, 212, 58)` давала `aimed at=278,289` → `click: A missed at 61,123`.
6. **Лимиты:** HTML 8 МиБ, CSS 64 файла / 6 МиБ / 2 МиБ на файл, картинка 4 МиБ, SVG-источник
   512 КиБ, кэш 64 МиБ / 768 слотов, канвас до 1280×1024, скролл 40 000 px, memguard `/3`.
7. Убрана инъекция `* { float: none !important }` для vBulletin/pspx (ломала форумные колонки).
8. Разрешение спрашивается у приставки (`VdQueryVideoMode`, `VdGetCurrentDisplayInformation`),
   метрики HUD пересчитываются; режимы 16:9 / 4:3 / 16:10 / 5:4; страница занимает весь экран.

## 4. Каталог дефектов — что чинить (приоритет сверху вниз)

### A. Движок не синтезирует `::before`/`::after` и маркеры списков

Из документации htmlayout: *«`content:` string literals, CSS counters, and list-style markers are
not synthesized by the engine»*, а сгенерированный контент участвует в раскладке, только если
потребитель вернул узлы через `LayoutNode::pseudoBefore()/pseudoAfter()`. Наш мост работает через
**C API** (`htmlayout/htmlayout_c.h`), где псевдоэлементов нет вовсе.

Следствия почти на любом сайте: нет разделителей хлебных крошек, котировок, иконок из `content:`,
нет буллитов и нумерации `<ul>/<ol>` (у нас вместо них видны одиночные «.»), не работают
`::marker`, `list-style-position`, счётчики.

Работа: перевести мост на **C++ API** (заголовки ставятся в `xenon-libs/htmlayout/include/htmlayout/
{css,layout}/*.h`; GCC 15.3 собирает C++20) и реализовать `ElementRef`/`LayoutNode` поверх
lexbor-DOM, генерацию pseudo-узлов со style из `Cascade`, и маркеры списков (свой display-list
элемент по computed `list-style-type`/`position`, с числом для `<ol>` и учётом `type`/`start`/
вложенности). Побочно уйдёт строковый парсинг computed-значений (`hl_node_get_style` → типизированный
`ComputedStyle`).

### B. Наш HTML-прунер всё ещё в пути и портит вёрстку

`console.c:336` и `console.c:1186` вызывают `html_preprocess()` → `markup_prune()`. В логе:
`html: pruned … attrs=686` (MDN), `attrs=1373` (Wikipedia) — вырезаются `on*`, `aria-*`, почти все
`data-*` и 28 именованных атрибутов, на которых держатся селекторы состояний. Проверенный частный
случай: панель языков MDN получает computed `display=block` вместо `none`, хотя изолированный
пробник доказывает, что правило
`mdn-dropdown:not([loaded],:focus-within) [slot=dropdown]{display:none}` движок применяет верно.

Работа: в пути htmlayout отдавать lexbor **исходный документ** (только перекодировка в UTF-8);
пул URL для prefetch собирать обходом DOM; srcset/lazy решать внутри `load_picture()`; не вырезать
комментарии и `<script>` (парсер их сам игнорирует); убрать `css_url_images()` — `url()` разрешает
движок. Контроль: время `dom ms` не должно вырасти (lexbor: ~14 мс на 200 КБ).

### C. Контейнирующие блоки, слои, `object-fit`

Сейчас CB считается только по `position` предка, порядок отрисовки — три корзины (отрицательный z /
поток / позиционированные). По спецификации CB также создают `transform`, `filter`, `perspective`,
`backdrop-filter`, `will-change`, `contain: paint|layout|strict`, `content-visibility`;
стекинг-контекст — дополнительно `opacity < 1`, `isolation`, `mix-blend-mode`, `position: fixed/
sticky`; порядок — по CSS Appendix E. Плюс `object-fit`/`object-position` для `<img>` (сейчас
картинка растягивается на весь бокс — видно на галереях) и раздельные `overflow-x`/`overflow-y`,
`overflow: clip`, `visibility: collapse`.

Работа: дерево стекинг-контекстов вместо плоской сортировки; полный список CB; корректное
масштабирование изображений с учётом объекта-фильтра; обрезка по clip-box.

### D. Текст: метрики, пробелы, кернинг

На скриншотах слова раздвинуты. `cb_measure` суммирует advance из `stbtt` (без кернинга и лигатур),
`cb_line` возвращает `size * 1.2`. Работа: мерить строку **HarfBuzz'ом** (он уже в сборке, сейчас
включается только под эвристику `complex_text()`), рисовать той же цепочкой, чтобы источник ширины
был один; учесть `letter-spacing`/`word-spacing`; CJK/арабика — квадратики из-за отсутствия глифов:
нужен fallback (Noto-подмножество 2–4 МиБ рядом с XEX) и `unicode-range`.

### E. Веб-шрифты (`@font-face`)

В новом пути `@font-face` не подкачиваются (было в старом TU). Движок парсит их и отдаёт через
`Cascade::fontFaces()` (C++ API). Работа: собрать список, подкачать woff2/ttf через `transport`,
распаковать woff2 (библиотека в сборке), положить в кэш лиц с ключом family/weight/style/
unicode-range и отдать в `TextMetrics`. Проверка: habr (Fira Sans/Inter), MDN (моноширинные блоки
кода) должны стать похожими на оригинал.

### F. Производительность: три ядра простаивают

* `layout: tree ms=11986` на habr при 2411 элементах против `2532` на wiki при 8040. Основная
  догадка — последовательная выборка картинок вне prefetch-кэра (в хост-замере habr: `done ms=18184`
  из-за 53 последовательных CSS-загрузок). Сделай **массовый параллельный prefetch** (curl_multi,
  батч больше 8, пул из DOM) и **декод картинок после раскладки**, чтобы первый кадр появлялся без
  картинок (прогрессивная отрисовка, метрика `drawn=`).
* `loading=lazy` и `content-visibility:auto` — не декодировать и не растить то, что вне вьюпорта.
* Скролл уже не перестраивает layout (инкрементальный relayout 0,2 мс на x86) — проверь, что
  на приставке repaint ≤ ~30 мс; если нет — растер по горизонтальным полосам на рабочих потоках.

### G. Чего не хватает в растере (список «не рисуется вообще»)

`border-radius`, `box-shadow`, `text-shadow`, linear/radial/conic-градиенты, `transform`, `filter`,
`clip-path`, `mask`, `opacity`, `mix-blend-mode`, `background-image` (кроме цвета), `<canvas>`,
рендер форм (checkbox/radio/кнопки пустые), `<select>`-попап, скроллбары и вложенные
`overflow:auto`-контейнеры (их надо скроллить курсором).

### H. GPU display list — главный скачок FPS и качества

Сейчас страница растеризуется CPU, GPU делает один blit (и целиком ре-загружает 3,24 МиБ на кадр
при скролле). Неиспользуемое в `deps/xsdk`: блендинг (`xsdk_gpu_set_blend`), MRT, mipmap-уровни
(всегда 1), индексы/3D-текстуры, scissor, запись/реплей команд, компиляция шейдеров (glslang/xsc в
тулчейне), GPU-текст (`deps/xsdk/src/text.c` — атлас 1024×256 R8 с VMX, используется только для HUD).

План: display list (боkсы и текстовые прогоны у движка уже есть) → атлас глифов + квады; картинки
квадами с линейной фильтрацией и mips; сплошные прямоугольники блендингом; градиенты шейдером;
канвас из 6–8 полос с пересылкой только грязных. Осторожно с eDRAM: 1280×1024 color+depth не влезает
(2048 тайлов 80×16) — при >720p нужен color-only или 16-битный depth; проверенный максимум цели —
1280×1024 (см. комментарии в `deps/xsdk/src/gpu_draw.c`).

### I. Мелочи, которые сильно влияют на «похоже на браузер»

`<meta name=viewport>` (уважать `width=device-width`), `prefers-color-scheme` и `color-scheme`
(движок резолвит `light-dark()` только при заданном `ColorContext::scheme` — у нас не задаётся),
`text-transform`, `vertical-align`, `<hr>`, таблицы с `colspan/rowspan` и `border-collapse`,
`word-break`/`hyphens`, `aspect-ratio`, размеры inline-`<svg>` без `width/height`, `sizes`/`srcset`
с DPR, RTL (SheenBidi слинкован, но не вызывается), favicon и `<title>` в HUD.

## 5. Правила (жёсткие)

* **Не трогать:** `video_mp4.c`, `audio_wav.c`, `video_range.c`, `deps/h264bsd/**`,
  `renderer_lexbor.c`, блок performance-HUD в `console.c`. Если правка упирается — спроси.
* Один логический фикс = один коммит; изменённый файл предварительно копируется в
  `*.bak-<tag>-<timestamp>` (бэкапы в git не попадают).
* **Только AltiVec/VMX, VSX запрещено.** После любой сборки:
  `powerpc-xsdk-elf-objdump -d build-release/TrickWeb360 | grep -cE '\b(lxv|stxv|xxswapd|lxvd2x|xxpermdi) '`
  должно дать 0.
* Новые зависимости — только с совместимой лицензией (наш код CC BY-NC 4.0, зависимости под своими;
  GPL-компоненты не приносить), с файлом `LICENSES/LICENSE.<Name>.<лицензия>.txt`.
* Bare-metal ограничения: нет `std::filesystem`, не опираться на locale/iostream, проверять возвраты
  C API (htmlayout при внутреннем исключении возвращает **NULL**, а не падает), не забывать, что
  `resolve_page_link` возвращает 0 при успехе.
* Строки лога — контракт: сохраняй префиксы `layout: `, `mem: `, `display: `, `click: `, `site: `
  и их поля, новые поля добавляй в конец строки.
* Каждая правка качества — с хост-замером до/после по матрице сайтов и списком, где стало хуже.

## 6. Формат лога, по которому принимается решение

```
display: 1280x720 shown 1:1 to the 1280x720 output
fonts: loaded regular=1 bold=1 … ms=<~800 первый раз, дальше 0>
layout: dom <bytes> ms=…
layout: css fetch=… ms bytes=… total=… link href=…
layout: tree at=… el=… depth=… tag=… pics=…
layout: tree nodes=… elements=… css=…/… images=…/… ms=…
layout: walk text=… attr=… image=… api=… ms, live-картинок=…
layout: list items=… height=… ms=…
layout: text runs=… pushed=… empty=… hidden=… nobox=… display-none=…
layout: parse ms=… / render ms=… / paint ms=… drawn=… culled=…
layout: done ms=… canvas=…x… decoded=… css=…
site: metrics parse_ms=… layout_ms=… dom_nodes=… images=… css_rules=…
```

## 7. Этапы и что именно от тебя нужно

1. **Этап 1 (качество):** A (pseudo-элементы и маркеры через C++ API) + D (HarfBuzz-метрики, один
   источник ширины) + C (полные CB, стекинг-контексты, `object-fit`). Ожидаемо: MDN/wiki/habr/форумы
   перестают «ломанно» выглядеть.
2. **Этап 2 (стоковость):** B (убрать прунер из пути) + E (веб-шрифты) + I (viewport, `color-scheme`,
   RTL) + расширение матрицы сайтов до 25+.
3. **Этап 3 (скорость):** F (параллельный prefetch/декод, прогрессивный первый кадр) и H (GPU
   display list: атлас глифов, квады, блендинг, шейдерные градиенты, грязные полосы).
4. **Постоянно:** блок-лист по готовым данным (домены трекеров), формы POST/multipart, кодовые
   страницы gbk/big5/cp1250 (готовые таблицы), `loading=lazy`.

**Отчёт по этапу:** список файлов, хост-метрики до/после по матрице, PNG как доказательство, сайты
где стало хуже, и — если собирался XEX — `sha256`, счётчики `VMX/VSX`, вывод `verify-xb360.py`
(`python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360`).

## 8. Быстрая навигация: где править

| задача | место |
|---|---|
| координаты, CB, слои, pseudo, маркеры | `layout_htmlayout.cpp`: `collect()`, `resolve_text()`, `push_rect/text/image()` |
| метрики текста и растер глифов | там же: `measure()`, `cb_measure/cb_line/cb_ascent`, `glyph_for()`, `draw_text()` |
| zoom, вьюпорт, клик | там же: `zoom_from_percent()`, `hl_document_layout`, `browser_layout_click_target`; в `console.c` — `page_point_of_pointer()` |
| сеть, prefetch, кэш, лимиты | `transport.c` (`transport_prefetch`, `CACHE_BUDGET`, `MAX_BODY`) |
| прунер/препасс (удалить из пути) | `markup_prune.c`, `html_preprocess.c`, вызовы `console.c:336` и `console.c:1186` |
| лимиты растров и SVG | `image_decode.c` (`IMAGE_SOURCE_*`, `decode_svg`, `g_svg_render_scale`) |
| режимы экрана и метрики HUD | `display_mode.c` + вызовы в `console.c` |
| подключение движка / откат | `gui-sources/native/CMakeLists.txt` (`XB360_LAYOUT_ENGINE`), `scripts/build-htmlayout.sh` |
| сборка XEX и проверка | `scripts/configure-release.sh`, `cmake --build build-release --target TrickWeb360`, `scripts/verify-xb360.py` |
