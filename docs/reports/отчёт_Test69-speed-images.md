# TrickWeb360 — Test69-speed-images: скорость + GIF/BMP из NetSurf

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test69-speed-images/` (`latest` переключён)

```
default.xex   11 399 168 байт
sha256        63eba5c7bdab2e2d8aa75073357cc53f5f653ebafe743adefb79a3e884aaff68
XEX2, PowerPC big-endian, 212 проверенных страниц образа — digests match
```

Здесь объединено то, что планировалось как Test70 (изображения) и Test71 (скорость),
плюс фиксы кнопки A из Test68.

## 1. Ускорение парсера: вырезание мусора из разметки

Новый модуль `gui-sources/native/markup_prune.c` + `.h`. Вызывается из
`html_preprocess()` до парсинга, поэтому чистый HTML получают и lexbor (prepass),
и litehtml (`layout: parse`):

- выкидывает целиком `<script>`, `<noscript>`, `<template>`;
- убирает HTML-комментарии;
- убирает атрибуты `on*`, `aria-*`, лишние `data-*` (нужные prepass'у `data-src`,
  `data-srcset`, `data-original`, `data-lazy-src`, `data-lazy`, `data-xbw-node`,
  `data-id`, `data-hid` остаются), а также `loading`, `decoding`, `fetchpriority`,
  `integrity`, `crossorigin`, `referrerpolicy`, `tabindex`, `role`, `slot`, `part`,
  `popover`, `inert`, `nonce`, `ping`, `itemscope/itemtype/itemprop`,
  `contenteditable`, `spellcheck` и подобные;
- схлопывает последовательности пробелов между тегами;
- внутри `pre/textarea/style` текст не трогает (в HTML `<code>`/`<kbd>` пробелы не
  значимы, поэтому они в список не входят).

Пороги: чистка только ≥ 64 КБ, вырезание скриптов только ≥ 256 КБ.

### Замер на x86 (`tools/prune_host.c`, `tools/host_count.cpp`, `tools/host_render.cpp`)

| страница | байт | layout, мс | PNG до/после |
|---|---|---|---|
| MDN flexbox | 329 376 → 212 125 (−35,6 %) | 220 → **168** (−24 %) | идентичны |
| habr | 332 666 → 176 910 (−46,8 %) | 88 → **71** (−19 %) | идентичны |
| Wikipedia Xbox_360 | 1 010 908 → 778 842 (−23,0 %) | 495 → **412** (−17 %) | идентичны |
| AMD (1,48 МБ) | 1 483 602 → 1 196 405 (−19,4 %) | — | — |

В логе появится строка `html: pruned bytes=… scripts=… comments=… attrs=…`.

## 2. Кэш глифов (скролл)

`layout_litehtml.cpp`: `struct glyph_cache` — 8192 слота открытой адресации + арена
3 МБ, ключ (гарнитура, размер в px, кодовая точка). `draw_text()` сначала ищет
готовую маску, растеризует stb только при промахе. В `struct font` добавлено поле `size`.

Замер скролла на x86 (30 шагов по 220 px туда-обратно, `tools/host_scroll.cpp`):

| страница | без кэша | с кэшем |
|---|---|---|
| MDN | 45 мс | **19 мс** (×2,4) |
| habr | 72 мс | **44 мс** (×1,6) |
| Wikipedia | 43 мс | **31 мс** (×1,4) |

## 3. Стек потока навигации: 512 КБ → 4 МБ

`console.c`, `start_navigation()`. Свободной памяти на консоли 337–450 МБ.

## 4. GIF и BMP из NetSurf

- **GIF** — `libnsgif` (`deps/libnsgif`): собирает кадры сам, с disposal method
  (restore-to-background / restore-to-previous), прозрачностью и задержками.
  Прежний stb-путь требовал точного совпадения числа кадров с ручным подсчётом и
  молча отваливался на первом кадре — на форумах анимации обрывались. Если libnsgif
  файл не разбирает, старый путь остаётся запасным.
- **BMP** — `libnsbmp` (`deps/libnsbmp`): раньше BMP вообще не открывались —
  `decode_image` пропускал только png/jpeg/gif. Теперь 1/4/8/16/24/32 bpp, RLE8/RLE4,
  bitfields.
- Обе библиотеки отдают `uint32`-пиксели (на big-endian = наш `0xAARRGGBB`), поэтому
  добавлен `resample_argb32()`: старый `resample_argb()` читает байты RGBA.
- Сборка: `-DXB360_NETSURF_IMAGES=1`, статическая библиотека `xb360_netsurf_images`.

Хост-проверка (`tools/host_images.c`): `motion.gif` → 4 кадра, 640 мс, картинка
совпадает; тестовый 16x16 BMP декодируется; JPEG/WebP/SVG не сломались.

## 5. Кнопка A (наследие Test68)

- A во время загрузки не молчит: выбор становится в очередь
  (`input: A queued while loading (site) url=…`), открытие происходит само при
  освобождении потока (`input: queued navigation starts url=…`).
- A на home и в поиске не блокируется загрузкой; A на странице во время загрузки
  даёт подсказку `Loading… B cancels`.
- B во время загрузки обрывает и сетевые запросы layout (`layout_abort`) — поток
  освобождается примерно за секунду вместо «досчитать 8 CSS и сотни картинок».

## 6. Что проверить на консоли

1. MDN/habr/Wikipedia: строка `html: pruned bytes=…`, и `layout: parse ms=` должен
   упасть на 17–29 % против Test67/68 на той же странице.
2. Скролл текстовых страниц — ход ровнее (кэш глифов).
3. Анимированный GIF (pspx, `about:gif`) — прокручивается до конца, не слипается.
4. BMP: открыть любую `.bmp` — раньше была плашка `Image preview unavailable`.
5. Очередь A: открыть MDN, дождаться `layout: begin`, нажать B (выход на экран
   сайтов), затем A на любом сайте → `input: A queued while loading (site) …`,
   затем `input: queued navigation starts …`.

## 7. Что осталось

- **FFmpeg H.264** (High profile) — библиотека пересобрана с декодером, но подключение
  требует правки `video_mp4.c` (список «не трогать»). Жду решения.
- **WebM + libopus** — `xenon-libs/opus/lib/libopus.a` готов, нужен EBML-демукс.
- **SheenBidi** — собрана, смешанный RTL/LTR не подключён. **ICO** — libnsbmp умеет,
  у нас ещё не wiring.
- Следующий уровень скорости: prune невидимых веток DOM и кэш разобранных стилей/DOM
  (байтовый prune почти выбран — на вики остаётся 3–5 %).

## 8. Откат (по одному файлу)

```
markup_prune.c/.h + html_preprocess.c.bak-speed-111641  → отключает prune
layout_litehtml.cpp.bak-glyphcache-112824               → отключает кэш глифов
console.c.bak-speed-111641                              → отключает лог pruned и стек 4 МБ
image_decode.c.bak-netsurf-*, image_decode.c.bak-bmp-*  → отключает GIF/BMP NetSurf
CMakeLists.txt.bak-vendor-104524                        → отключает внешние библиотеки
console.c.bak-queued-a-111641                           → откат очередей A
```
