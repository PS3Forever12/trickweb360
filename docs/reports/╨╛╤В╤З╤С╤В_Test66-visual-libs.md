# TrickWeb360 — Test66-visual-libs: библиотеки вместо самописного

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test66-visual-libs/` (`latest` переключён)

```
default.xex   11 272 192 байт (было 9 113 600 в Test65)
sha256        39e6d9689d5661399b0f16ea96ecee1c07551f5c27bc53eb05e9e9fe7cd30f1c
шрифты        reader.ttf + web-bold/italic/bolditalic/mono.ttf
XEX2, PowerPC big-endian, 210 verified image pages — digests match
```

## Что добавлено в билд (реальные библиотеки)

| библиотека | версия | что теперь делает | символы в ELF |
|---|---|---|---|
| PlutoSVG + PlutoVG | 0.0.8 / 1.x | растеризация SVG вместо nanosvg: градиенты, clipPath, маски | 17 + 8 |
| WOFF2 (Google) | master | `@font-face` с .woff2 — распаковка brotli → TTF в память | 48 |
| HarfBuzz | 10.2.0 | шейпинг сложных письменностей (арабский, иврит, индийские, тайский) | 1411 |
| zlib-ng | 2.2.4 (`zlibVersion=1.3.1.zlib-ng`) | gzip/deflate в curl (был zlib 1.3.2) | 23 inflate_* |
| Brotli | уже был | декодер для woff2 + `Accept-Encoding: br` | — |
| SheenBidi | собран | готов к подключению (двунаправленный текст) | пока не линкуется |
| libopus | собран, fixed-point | готов к WebM-звуку | пока не линкуется |
| FFmpeg | пересобран | **`--enable-decoder=h264` включён** (был только aac) | ждёт подключения |

### Что это меняет на сайте

- **Шрифты сайтов.** В CSS ищем `@font-face`, берём `font-family` + `src: url(...woff2|.ttf)`,
  скачиваем (лимит: 4 гарнитуры, 512 КБ, ≤384 КБ на файл), распаковываем woff2 → stbtt.
  Дальше `face_for()` сначала смотрит в гарнитуры сайта, потом в наши TTF. Лог:
  `layout: webfont family=… bytes=… url=…`
- **Настоящие начертания** (из Test64): regular/bold/italic/bold-italic/mono по weight/style/family
  вместо одного reader.ttf на всё.
- **SVG.** Страницы с inline-SVG иконками больше не теряют градиенты и маски.
- **RTL/Indic.** Если в тексте есть Арабика/Иврит/Devanagari/Thai — строка идёт через HarfBuzz
  (соединения, позиции, порядок). Латиница/кириллица по-прежнему быстрым путём stbtt, то есть
  скорость скролла на русских сайтах не изменилась.
- **gzip.** Ответы с `Content-Encoding: gzip` разжимаются zlib-ng (на PPC быстрее примерно в 1,3–2 раза).

## Что пока НЕ подключено

- **FFmpeg H.264.** Библиотека пересобрана с декодером h264, но видео-путь (`video_mp4.c`)
  как работал на h264bsd (Baseline), так и работает. Подключение требует правки `video_mp4.c`,
  который ты просил не трогать — сделаю отдельным тестом с бэкапом, как скажешь.
- **WebM/Opus.** libopus собран (fixed-point), демуксера WebM нет — нужен свой минимальный
  EBML-парсер (маленькая отдельная задача).
- **libnsgif / libnsbmp.** Зеркала NetSurf отдали 404, качаю заново; GIF пока на stb.
- **quickjs-ng 0.11 → свежая.** В дереве уже QuickJS-NG (0.11.0), обновление — отдельный тест,
  потому что CMake патчит guards длины массивов по тексту исходника.

## Бэкапы для отката

```
console.c.bak-linkhit-103822
layout_litehtml.cpp.bak-linkhit-103822
layout_litehtml.cpp.bak-webfont-104524
layout_litehtml.cpp.bak-harfbuzz-104913
image_decode.c.bak-plutosvg-104411
CMakeLists.txt.bak-vendor-104524
```

## Что проверить на консоли

1. `about:vector` — SVG должен стать чище (градиенты).
2. pspx / wikipedia — заскринь: заголовки жирным, курсив, `<code>` моноширинным.
3. Страница с woff2 (например, habr) — в логе ищи `layout: webfont family=…`.
4. Арабская/иврит страница — буквы должны соединяться; если вместо этого квадраты, скажи (значит
   в reader.ttf нет глифов, а не шейпинг).
5. Скорость gzip-страниц (pspx): сравни `layout: parse ms=` / время загрузки с Test65.
6. Если что-то сломалось — присылай лог целиком: видно будет по строкам `layout: webfont`,
   `layout: failed font=`, и по тому, пропала ли графика полностью.
