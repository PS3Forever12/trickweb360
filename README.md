# TrickWeb360 v1.0.0 — веб-браузер для Xbox 360

Версия: **v1.0.0** (15.12.2026), сборка `TrickWeb360-a13` / `default.xex`
(11 096 064 байт), SHA-256
`02fd5260b1b579bdba8d6cbe123bdf35683e35e4a22eff6ce636ac35ac4b11ea`.
XEX2, PowerPC Xenon (big-endian), `verify-xb360.py`: 211 страниц, дайджесты
совпадают, **VSX=0**, VMX=1752. Лицензия — **GPL-2.0-only**.

TrickWeb360 — браузер для Xbox 360 (RGH/JTAG) с «стоковым» рендером
современного веба: HTML5-парсер и DOM **Lexbor**, каскад и раскладка
**htmlayout** (block, inline, flex, **grid**, table, multicol, `var()`,
`@media`, `@supports`, `@layer`, transforms), JS **QuickJS-NG** поверх lexbor
DOM, сеть на curl-xenon + mbedTLS + nghttp2. Наш код — мост DOM→движок,
загрузка ресурсов, растер, ввод, HUD и вся интеграция.

## Что в релизе

- `release/v1.0.0/` — готовый комплект для флешки:
  `default.xex`, `default.xex.sha256`, `cacert.pem`, `reader.ttf`,
  `web-bold.ttf`, `web-italic.ttf`, `web-bolditalic.ttf`, `web-mono.ttf`,
  `settings.ini` (шаблон), `README.txt`, `LICENSE`, `NOTICE`.
  В комплекте **нет** `url.txt`, `upscale.txt`, `images.txt` — это
  отладочные/тестовые файлы (автозапуск и флаги), в релизе они не нужны.
- `trickweb360-src-20261231.tar.gz` — исходники v1.0.0 (GPL-2.0 §3).
- `docs/reports/REPORT-STATE-2026-12-31.md` — состояние на релиз.
- GitHub Release v1.0.0: <https://github.com/PS3Forever12/trickweb360/releases/tag/v1.0.0>
  (XEX, SHA-256, архив исходников; ветка `release/v1.0.0`).

## Запуск

1. Скопируй файлы из `release/v1.0.0/` в одну папку на USB (FAT32, имя
   папки ≤ 32 символов) или на HDD и запусти `default.xex` через Aurora,
   XeXMenu или FSD.
2. При первом запуске выбери накопитель для данных браузера (Game folder —
   по умолчанию, Hard disk, USB drive, Memory unit — если подключены):
   D-pad/левый стик — выбор, **A** — применить, **B** — по умолчанию
   (папка XEX). Выбор запоминается в `TrickWeb360-device.txt`.
3. **`cacert.pem` обязателен для HTTPS.** Без него сайты дают
   `curl 77: mbedTLS: error reading CA cert file` → `HTTP 0`.

### Управление

| кнопка | действие |
|---|---|
| правый стик | курсор (наведение на ссылки) |
| **A** | перейти по ссылке / нажать / открыть поле |
| **B** | назад; во время загрузки — отмена |
| **Y** | меню (Address, Back/Forward, Reload, Home, Links, вкладки, масштаб, Screen mode, Images on/off, Page zoom) |
| **Start** | список ссылок страницы |
| **X** | перезагрузить |
| левый стик / D-pad | прокрутка |
| LB / RB | вкладки |

### `settings.ini` (прокси)

```
# proxy = socks5h://host:port   # DNS разрешает прокси (без утечки)
# proxy = socks5://host:port    # DNS разрешает консоль
# proxy = http://host:port      # HTTP-прокси (CONNECT для HTTPS)
```

Файл читается рядом с XEX (`game:/settings.ini`), с выбранного накопителя
или из `hdd:/TrickWeb360/settings.ini`. При старте в логе:
`proxy: mode=socks5h host=… status=connected` или `proxy: disabled`.
Прокси применяется к страницам, `fetch`/XHR, CSS и картинкам.

## Что работает в v1.0.0

- **Рендер:** lexbor + htmlayout: block/inline/flex/grid/table/multicol,
  intrinsic sizing, CSS Color 4, `var()`, `@media` (`min/max-width`,
  `orientation`, `prefers-color-scheme`), `@supports`, `@layer`, nesting,
  transforms; font-family/размеры, WOFF2, HarfBuzz; SVG (PlutoSVG/PlutoVG),
  WebP, GIF, BMP, JPEG (libjpeg-turbo AltiVec), PNG (stb).
- **M4/M5:** радиусы, градиенты, тени (SDF-растёр); апскейл кадра
  bilinear / CAS / NIS / EASU (`game:/upscale.txt` — отладочный флаг).
- **Дисплей:** опрос `VdQueryVideoMode`; 16:9 (1280×720), 4:3, 16:10, 5:4;
  страница на весь экран; масштаб 100–250 % (`game:/zoom.txt`).
- **Сеть:** curl-xenon + mbedTLS + nghttp2, HTTP/1.1 и HTTP/2, TLS 1.2/1.3,
  gzip (zlib-ng) и br (Brotli), in-memory кэш, повторы с бэкоффом, cookies.
- **A1 — cookies:** постоянный cookie-jar Netscape на выбранном накопителе
  (`cookies.txt`), загрузка/сохранение при старте/выходе, лог `cookies:`.
- **A3 — JS-политика:** белый список хостов (`js-whitelist.txt`), бюджет
  3000 узлов, watchdog 500 мс; префикс `js:` в адресе.
- **A4 — DOM API:** `querySelector(All)`, `innerHTML` (чтение/запись),
  `classList`, `dataset`, атрибуты, create/append/remove, `closest/matches`,
  `document.forms`, `getBoundingClientRect`, `body/head/title`.
- **A5/A6 — формы:** submit/requestSubmit, preventDefault, GET/POST,
  редиректы, `FormData`, multipart/text-plain/urlencoded.
- **A7 — fetch/XHR:** пул 4 воркеров, лимит 4 МБ, таймаут 30 с,
  `AbortController`, `Response.statusText`, `console.log` → `js: console`.
- **A8 — хранилища:** `localStorage` (JSON на origin, до 2 МБ, LRU) и
  `sessionStorage` (в памяти на документ); выбор накопителя при первом запуске.
- **A9 — Grid:** детект `display:grid` по computed style перед раскладкой,
  лог `render: path=htmlayout reason=grid`, страховка от пустого экрана.
- **A10 — прокси:** `socks5h://`, `socks5://`, `http://` из `settings.ini`
  для всех запросов; DNS для `socks5h` — на стороне прокси.
- **A11 — CSS:** `var(--x, fallback)` с наследованием, `@media`; лог
  `layout: vars=<N> media=<M> applied=<K>`.
- **A12 — iframe:** вложенный документ в прямоугольнике родителя (scissor),
  свой DOM/JS-контекст по политике A3, лог `iframe: src=… rect=… status=…`.
- **Видео:** MP4/H.264 (High через FFmpeg-прослойку), AAC, HLS коротких VOD.

## Чего нет (честный список ограничений)

1. **YouTube, VK Видео, DRM-сервисы** (Widevine/PlayReady), тяжёлые SPA
   (React/Vue/Google Docs): нет MSE/EME и полного браузерного Web API.
2. **Скорость открытия ~10–12 с** на тяжёлых страницах (Wikipedia:
   `layout_ms` 9–18 с); растёр CPU-шный и однопоточный, GPU только выводит
   готовый кадр.
3. **JS неполный:** DOM-шим, нет полного EventTarget/богатого Web API;
   live-DOM только для HTML < 256 КБ; в iframe JS выполняется только при
   загрузке (глубина ≤ 2), без кликов/скролла внутри iframe.
4. **CSS Grid частичен:** `minmax(min(100%,240px),1fr)` в
   `repeat(auto-fill)` даёт одну колонку и т.п.; если grid-страница не даёт
   ни одного элемента отрисовки, включается block-fallback (контент виден,
   но вёрстка упрощается); `subgrid`/`masonry` нет.
5. **Прокси не покрывает потоковое видео:** `video_range.c` использует свой
   curl-хэндл без `CURLOPT_PROXY`; через прокси идут страницы, `fetch`, CSS,
   картинки.
6. **Нет скачивания файлов, печати/PDF, расширений, звука в JS**, нет
   тёмной темы (`prefers-color-scheme` всегда `light`).
7. **Лицензионные отклонения:** в сборке рядом с GPL-2.0-only есть
   Apache-2.0 компоненты (lexbor, h264bsd, SheenBidi и др.) — см.
   `LICENSES/THIRD-PARTY.md`; патенты H.264/AAC не предоставляются.
   На тестовой приставке после 1–3 запусков титула иногда пропадает сеть —
   помогает перезагрузка консоли.
8. **NetSurf-путь** (libcss/libnetsurf-layout) в сборке не слинкован и
   остаётся в L1-стенке; единственный движок — lexbor + htmlayout.
   litehtml — сборочный fallback (`-DXB360_LAYOUT_ENGINE=litehtml`), в
   релизном XEX не используется.

## Сборка

С нуля — в `BUILD.md` (WSL2/Ubuntu, кросс-тулчейн xsdk). Коротко:

```bash
export DEPS=$PWD/deps XSDK_TOOLCHAIN=$PWD/xsdk-gcc XENON_LIBS=$PWD/xenon-libs
bash scripts/fetch-deps.sh
( cd "$DEPS/xsdk" && PREFIX="$XSDK_TOOLCHAIN" WORK="$PWD/toolchain-work" JOBS="$(nproc)" tools/toolchain/build.sh )
make -C "$DEPS/xsdk" -j"$(nproc)" TOOLCHAIN="$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-"
bash scripts/build-deps.sh
bash scripts/build-vendor-libs.sh
bash scripts/build-htmlayout.sh
bash scripts/configure-release.sh
cmake --build build-release --target TrickWeb360 --parallel
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
```

`scripts/configure-release.sh` поднимает `CURL_DISABLE_PROXY=OFF` (прокси
A10), `XB360_LAYOUT_ENGINE=htmlayout`, `XB360_H264_FFMPEG` и остальные
зависимости. Патчи вендора — в `docs/PATCHES.md`.

## Документация

- `BUILD.md` — сборка с нуля; `DEPENDENCIES.md`, `BIG_ENDIAN.md`.
- `docs/PATCHES.md` — реестр патчей вендора (файл → патч → зачем → лицензия).
- `docs/reports/` — отчёты по этапам (A1–A13, P0–P8), `DEFECTS.md`,
  `REPORT-STATE-2026-12-31.md`.
- `docs/HANDOFF.md`, `docs/PROJECT-STATUS.md` — что делать дальше.
- `LICENSE`, `NOTICE`, `LICENSES/THIRD-PARTY.md` — лицензии и обязательства.

## Лицензия

Собственный код — **GPL-2.0-only** (`LICENSE`, `NOTICE`). Сторонние
компоненты сохраняют свои лицензии (`LICENSES/`). Исходники релиза:
`trickweb360-src-20261231.tar.gz` и репозиторий
<https://github.com/PS3Forever12/trickweb360>. Гарантий нет; H.264/AAC могут
требовать отдельных патентных лицензий для коммерческого использования.
