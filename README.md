# TrickWeb360 — браузер для Xbox 360

Текущая сборка: **Test78-zoom-displaynone-clickmap** (`/mnt/d/1/XB360-WEB-RELEASE/latest`),
`default.xex` sha256 `3004b383ad699d12a4c59446b1c485bc0e501cee0d7818b7480e48e8380a5d7d`, 9 588 736 байт.
XEX2, PowerPC Xenon (big-endian), ~450 МБ кучи тайтла. Вывод — то разрешение, которое сообщает
сама приставка (браузер его опрашивает и подстраивается).

## Движок рендера: версии компонентов

С Test76 разбором HTML, каскадом CSS и раскладкой занимается **не самописный слой**, а готовые
библиотеки; наш код — мост, загрузка ресурсов и растер.

| компонент | версия / пиновка | что делает | лицензия |
|---|---|---|---|
| **htmlayout** | **0.1.0**, коммит `69c24c9d9b1b…` (2026-12-09) | CSS Syntax L3, Selectors 4 (`:has()`, `:is()`, `:where()`), Cascade L5, `@layer` / `@container` / `@supports` / `@import` / вложенность, `var()`, CSS Color 4 (oklch, `color-mix()`, `light-dark()`), 2D/3D transforms; раскладка: block, inline, **flexbox**, **grid**, tables, multi-column, line-clamp, sticky; hit-testing по z-order/overflow/`pointer-events`; инкрементальный relayout | MIT |
| **lexbor** | коммит `e142a9b49506…` | спека-парсер HTML5 и DOM (он же — DOM для JS-слоя) | Apache-2.0 |
| **QuickJS-NG** | коммит `6ec23107805f…` | интерпретатор JS (без JIT) | MIT |
| **libjpeg-turbo** | AltiVec-SIMD, `WITH_JPEG8=ON` (`JPEG_LIB_VERSION 80`) | JPEG, scale-on-load 1/2/4/8 | IJG + BSD-3 |
| **HarfBuzz** | 10.2.0 | шейпинг (арабский/иврит/индийские) | Old-MIT |
| stb_truetype, woff2, libwebp, libnsgif, libnsbmp, PlutoSVG/PlutoVG, SheenBidi | пиновки в `scripts/deps.tsv` | глифы, WOFF2, WebP/GIF/BMP/SVG, RTL | MIT/BSD-3 |
| **litehtml + gumbo** (запасной путь) | litehtml `6efc9c9af579…` | прежний движок; возвращается `-DXB360_LAYOUT_ENGINE=litehtml` | BSD-3 / Apache-2.0 |

Наш код: `gui-sources/native/layout_htmlayout.cpp` (мост lexbor→htmlayout, список отрисовки, растер),
`display_mode.c` (опрос вывода и адаптивная геометрия интерфейса).

## Стек

| слой | чем |
|---|---|
| сеть | curl-xenon + mbedTLS + nghttp2 (HTTP/1.1, HTTP/2, TLS 1.2/1.3), gzip через **zlib-ng**, br через Brotli, in-memory кэш 64 МиБ и cookies |
| HTML | **Lexbor** — парсер и DOM; дальше DOM зеркалится в узлы движка раскладки |
| CSS | **htmlayout** — каскад и layout как их написал автор страницы. Самописный санитайзер CSS из пути рендера **убран** (он остаётся только для пути litehtml) |
| раскладка | **htmlayout**: block/inline/flex/grid/table/multicol, hit-test, инкрементальный relayout |
| шрифты | stb_truetype (kegel = em-бокс) + **HarfBuzz**, 5 TTF начертаний + **WOFF2** с сайтов, кэш глифов 12 МиБ с LRU |
| изображения | libjpeg-turbo (**AltiVec SIMD**, scale-on-load), libwebp, **PlutoSVG/PlutoVG**, GIF через **libnsgif**, BMP через **libnsbmp**, PNG через stb |
| JS | **QuickJS-NG** с маленьким DOM-API и антибот-гейтом нативно (`gate.c`: PoW sha256) |
| видео | minimp4 + `video_range.c` (byte ranges), **H.264 через FFmpeg** (`h264_ffmpeg/` — прослойка с API h264bsd: Baseline/Main/High), AAC через libavcodec, HLS для коротких VOD |
| вывод | `display_mode.c`: `VdQueryVideoMode()` + `VdGetCurrentDisplayInformation()`, все метрики HUD от реальной поверхности |

## Разрешение экрана

Приставка спрашивается на старте; режим вывода = **аспект**, дальше масштабит скалер Xenos:

| аспект | поверхность | примечание |
|---|---|---|
| 16:9 | 1280×720 | 480p/720p/1080i/1080p — один и тот же буфер, доводит скалер |
| 4:3 | 1280×960 | letterbox-путь xsdk (`xsdk_display_force_letterbox`) |
| 16:10 | 1280×800 в буфере 960 | 80 px чёрных полей сверху и снизу (только если поверхность ≥960) |
| 5:4 | 1280×1024 | максимум, проверенный на eDRAM (2048 тайлов 80×16) |

Страница занимает **весь** экран: CSS-вьюпорт = вся поверхность, без 30 px полей и 56 строк шапки
(как было раньше: 1220×664 внутри 1280×720). Интерфейс накладывается поверх страницы, поэтому
под каждую строку HUD рисуется контрастное гало. Выбор — меню → **Screen mode**
(auto → 16:9 → 4:3 → 16:10 → 5:4), сохраняется в `game:/display.txt`; смена фронт-буфера требует
перезапуска. В справке первые 9 секунд показывается, что ответила приставка и под что подстроились.

### Масштаб страницы (page zoom)

Один CSS-пиксель на пиксель поверхности — на телевизоре нечитаемо (16 px ≈ 2 мм знака).
Test78 ввёл настоящий масштаб: движок считает раскладку в CSS-вьюпорте `поверхность / zoom`,
а список отрисовки умножается на `zoom` — **глифы растеризуются сразу крупными**, а не
растянутым битмапом; SVG растеризуются под конечный размер; увеличение растровых картинок
идёт билинейно.

* по умолчанию **150 %** (при 720p это CSS-вьюпорт 853×480);
* перебор в меню → **Page zoom**: 100 → 125 → 150 → 200 → 250;
* значение в `game:/zoom.txt`, применяется с следующей загрузки (X);
* в логе: `layout: zoom percent=…`.

## Как пользоваться

Скопируй в одну папку на USB (FAT32, имя папки ≤ 32 символов): `default.xex`, **`cacert.pem`**,
`reader.ttf`, `web-bold.ttf`, `web-italic.ttf`, `web-bolditalic.ttf`, `web-mono.ttf`, и запусти
через Aurora/XeXMenu. Без шрифтов XEX работает, но останется одно начертание.

**`cacert.pem` обязателен для HTTPS.** Без него любой сайт даёт
`curl 77: mbedTLS: error reading CA cert file game:/cacert.pem` → `HTTP 0` → «render failed»
(в `release/<версия>/cacert.pem` лежит актуальный бандл curl.se, ~185 КБ, 113 корней).
При работающей сети браузер сам докачивает свежий в `game:/cacert-updated.pem` и дальше
использует его; старый `cacert.pem` при этом всё равно должен лежать рядом как загрузочный.

| кнопка | что делает |
|---|---|
| правый стик | курсор (наведение на ссылки) |
| **A** | перейти по ссылке под курсором; в списке ссылок — открыть выбранную; во время загрузки — **отменить** |
| **B** | назад; во время загрузки — отменить загрузку |
| **Y** | меню браузера (Address, Back, Forward, Reload, Home, Page links, New tab, Close tab, Text zoom, Diagnostics, Search page, **Screen mode**, **Images: on/off**, **Page zoom**) |
| **Start** | список ссылок страницы |
| **X** | перезагрузить |
| левый стик / D-pad | прокрутка |
| LB/RB | вкладки |

## Сделано (Test76)

- **Стоковый рендер вместо самописного.** litehtml и все стрипы CSS убраны из пути: страницу получает
  htmlayout целиком — с `var()`, `@supports`, `@layer`, вложенностью, grid и flex. Удалены из пути
  рендера: `markup_css_sanitize` (`@supports`/`@layer`/`--переменные`/`@media print`), инъекционный
  `* {float:none!important}` для форумных skins, сетка клик-проб ±6/±12/±20 px, эвристики имён
  шрифтов и приблизительный `pt_to_px`.
- **Полный экран + опрос разрешения** (см. таблицу выше) и адаптивные метрики HUD во всех режимах.
- **Лимиты «страница целиком»:** HTML 2→8 МиБ, один CSS 256 КиБ→2 МиБ, всего CSS 1→6 МиБ (32 файла),
  картинка 1→4 МиБ, HTTP-кэш 8→64 МиБ (768 слотов), кэш глифов 3→12 МиБ с LRU вместо полного сброса,
  guard памяти `/8`→`/3`, canvas до 1280×1024, диапазон скролла до 40 000 px.
- **Метрики движка** (тот же код, что в XEX, прогон на хосте, реальные страницы): MDN — парс
  296→**48 мс**, высота документа 63 001→**13 801 px**; Wikipedia с полными 231 929 байт CSS —
  2168→**715 мс**; повторный relayout при скролле — **0,2 мс**; hit-test — ~17 мкс на точку.
- Сохранён откат: `-DXB360_LAYOUT_ENGINE=litehtml` возвращает прежний путь без правок кода.

## Предстоит (по порядку полезности)

1. **GPU display list** — сейчас страницу растеризует CPU (текст, заливки, картинки, градиенты),
   GPU лишь поднимает кадр текстурой. План: атлас глифов + квады (готовый путь уже есть в
   `deps/xsdk/src/text.c`), картинки с GPU-фильтрацией и mipmap вместо CPU nearest, сплошные
   прямоугольники блендингом, градиенты шейдером (glslang/xsc в тулчейне есть), ре-загрузка только
   грязных полос вместо 3,2 МиБ на каждый кадр. Это главный источник FPS.
2. **Паралилельность:** три ядра Xenon сейчас почти простаивают (2 потока при загрузке, layout и
   paint строго однопоточны, FFmpeg искусственно в 1 поток). Разложить prefetch/декод картинок и
   растер по полосам.
3. **JS-слой:** `setTimeout`/`requestAnimationFrame`/`XMLHttpRequest`/`fetch`/`EventTarget` поверх
   lexbor DOM — без них страницы, зависящие от скриптов, остаются заглушками.
4. **Шрифты:** Noto-подмножество для CJK/арабики, кернинг и лигатуры латиницы через HarfBuzz
   (сейчас шейпинг включается только для «сложных» письменностей), SheenBidi для RTL уже слинкован,
   но не вызывается.
5. **Блокировка трекеров списком** (данные, не код) — минус 30–60 % запросов на тяжёлых страницах.
6. Формы: POST/multipart, `select`, `textarea` (сейчас GET и одно поле).
7. Бонусом в плане: zstd в curl, персистентный HTTP-кэш на HDD/USB, Opus/WebM (lib уже слинкован).

## Известные проблемы и как их решать

| симптом | причина | решение |
|---|---|---|
| панели MDN (переключатель языка, дерево навигации) наезжают на текст | сайт прячет их JS-классами, которых без JS нет | уважать `[hidden]`/`aria-expanded` и не показывать панели без явного признака открытости; после появления JS-слоя (п. 3) закроется само |
| CJK, арабика, иврит — квадратики | в `reader.ttf` нет глифов, web-шрифты качаются выборочно | Noto-подмножество рядом с XEX + докачка unicode-range из `@font-face` |
| межсловные пробелы чуть шире нормы | метрика пробела берётся из hmtx базового шрифта, кернинга нет | HarfBuzz для латиницы/кириллицы (п. 4) |
| скругления, `border-radius`, градиенты, `transform`, `filter` не видны | растер умеет только прямоугольники и текст | GPU display list (п. 1); там же radius (скошенные спаны) и шейдерные градиенты |
| диапазон скролла на очень длинных статьях выглядит завышенным | резерв места под картинки/таблицы по атрибутам `width/height` | сверить с реальной выдачей на консоли, при необходимости ограничивать height:auto-изображения |
| тяжёлые сайты всё ещё считаются секундами | in-order PPC, 1 МиБ L2 на 3 ядра, 1280×720 канвас в CPU-памяти | п. 1 и 2; плюс поднятые лимиты уже убрали «огрызки» страниц |
| смена режима вывода применится только после перезапуска | размер фронт-буфера фиксируется при открытии дисплея | при смене Screen mode предлагать перезагрузку тайтла (или закрыть/открыть present) |

## Сборка

```bash
cd /root/xb360-web-src/XB360-WEB-SRC
export DEPS=$PWD/deps XSDK_TOOLCHAIN=$PWD/xsdk-gcc XENON_LIBS=$PWD/xenon-libs
bash scripts/fetch-deps.sh            # зависимости по scripts/deps.tsv (включая htmlayout)
bash scripts/build-deps.sh            # zlib, brotli, nghttp2, litehtml, ffmpeg(aac+h264), libjpeg-turbo
bash scripts/build-vendor-libs.sh     # zlib-ng, opus, sheenbidi, harfbuzz, ffmpeg с h264
bash scripts/build-htmlayout.sh       # htmlayout → xenon-libs/htmlayout (C API + C++ заголовки)
bash scripts/configure-release.sh     # полный конфигурационный вызов со всеми -D
cmake -S gui-sources/native -B build-release \
      -DXB360_LAYOUT_ENGINE=htmlayout -DHTMLAYOUT_BUILD_DIR=$PWD/xenon-libs/htmlayout
cmake --build build-release --target TrickWeb360 --parallel 4
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
```

H.264 через FFmpeg включён флагом `-DXB360_H264_FFMPEG=ON` (в `configure-release.sh`);
с `OFF` возвращается h264bsd (Baseline) — `video_mp4.c` не меняется в обоих случаях.

Быстрые проверки без консоли (x86, `tools/`):

```bash
tools/host_hl.cpp         # lexbor+htmlayout: время parse/layout, высота, число боксов и прогонов
tools/host_css.cpp        # прежний путь (litehtml) для сравнения
tools/host_count.cpp      # время layout и число обращений к ресурсам
tools/host_scroll.cpp     # перерисовка при скролле (кэш глифов)
tools/host_render.cpp     # PNG страницы для глаз
tools/host_images.c       # GIF/BMP/JPEG/WebP/SVG декодеры
tools/prune_host.c        # эффект markup_prune на реальном HTML
tools/css_check.c         # санитайзер CSS (нужен только пути litehtml)
```

## Документация проекта

- `LICENSE`, `NOTICE`, `LICENSES/` — лицензии: наш код под CC BY-NC 4.0, каждый
  компонент — под своей (полные тексты в `LICENSES/`, разбор обязательств —
  `LICENSES/THIRD-PARTY.md`).
- `AGENTS.md` — правила работы, структура кода, состояние, очередь задач (читать первым).
- `docs/ROADMAP-stock-web.md` — план «стокового» рендера по этапам A–G с `файл:строка`.
- `docs/HANDOFF.md` — что не закончено и что делать в первые 10 минут.
- `docs/ONLINE.md` — публичные ссылки на контекст проекта для любой нейросети.
- `docs/reports/` — отчёты по сборкам Test55…Test76 со sha256 и разбором логов.
- `BUILD.md`, `DEPENDENCIES.md`, `BIG_ENDIAN.md` — сборка, ревизии зависимостей,
  Endianness-чеклист (при расхождении Linux и Xbox первая проверка — трактовка байтов).

## Зеркало

Публичный репозиторий: <https://github.com/PS3Forever12/trickweb360> (ветка `main`,
включая `release/` с последним XEX). Обновление: `export GH_TOKEN=… && bash tools/push-github.sh "TestNN: …"`.
