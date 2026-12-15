# Черновик поста для Habr / Reddit / GBAtemp — TrickWeb360 v1.0.0

## Habr (заголовок: «Слесарь КИПиА сделал браузер для Xbox 360»)

**Слесарь КИПиА сделал браузер для Xbox 360**

Привет, Хабр. Я не программист, а слесарь КИПиА — по образованию и профессии.
Но пару лет назад захотелось посмотреть современный интернет с Xbox 360, а
браузера, который бы это умел, не оказалось. Так появился TrickWeb360 —
браузер для RGH/JTAG-приставок. Сегодня выложил версию 1.0.0.

**Что умеет.** Это не обёртка над старым движком: HTML5-парсер и DOM — Lexbor,
каскад и раскладка — htmlayout (block/inline, flex, grid, таблицы, `var()`,
`@media`, `@supports`, `@layer`), JS — QuickJS-NG поверх DOM. Сеть — curl +
mbedTLS + nghttp2 (HTTP/2, TLS 1.2/1.3, gzip/brotli). Картинки: JPEG
(libjpeg-turbo с AltiVec), WebP, PNG, GIF, BMP, SVG. Шрифты: TTF и WOFF2,
HarfBuzz, 5 начертаний. Плюс то, что обычно ломает «самодельные» браузеры:
постоянные cookies, формы GET/POST/multipart, `fetch`/XHR, `localStorage` и
`sessionStorage` (до 2 МБ на origin, LRU), прокси `socks5h://`/`http://` из
`settings.ini`, `var()` и `@media`, `iframe` с отдельным JS-контекстом.
Есть видео MP4/H.264/AAC, HLS коротких VOD, радиусы/градиенты/тени,
апскейл кадра (bilinear/CAS/NIS/EASU) и масштаб страницы 100–250 %.

**Чего нет (честно).**
1. YouTube, VK Видео, DRM-сервисы (Widevine/PlayReady) и тяжёлые SPA
   (React/Vue) не работают — нет MSE/EME и полного браузерного API.
2. Тяжёлые страницы открываются ~10–12 секунд (Wikipedia: раскладка 9–18 с),
   растр на CPU и однопоточный.
3. JS-слой неполный: DOM-шим, live-DOM только для HTML < 256 КБ; в iframe
   скрипты выполняются только при загрузке (глубина ≤ 2), без кликов/скролла
   внутри iframe.
4. CSS Grid частичен: `minmax(min(100%,240px),1fr)` в `repeat(auto-fill)`
   даёт одну колонку; если grid-страница не даёт элементов отрисовки —
   включается block-fallback.
5. Прокси не покрывает потоковое видео (`video_range.c`), тёмной темы нет —
   `prefers-color-scheme` всегда `light`.
6. Нет скачивания файлов, печати/PDF, расширений, звука в JS.
7. В сборке есть Apache-2.0 компоненты (lexbor, h264bsd, SheenBidi) рядом с
   GPL-2.0-only — подробности в `LICENSES/THIRD-PARTY.md`; патенты H.264/AAC
   не предоставляются.

**Как запустить.** Скопировать `release/v1.0.0/` (`default.xex`, `cacert.pem`,
шрифты, `settings.ini`, `README.txt`) в папку на флешке (FAT32, имя ≤ 32
символов) и запустить через Aurora/XeXMenu. При первом старте браузер
спросит, куда сохранять данные (по умолчанию — папка XEX). `cacert.pem`
обязателен для HTTPS.

**Лицензия и ссылки.** Код — GPL-2.0-only. Ссылки:
GitHub — https://github.com/PS3Forever12/trickweb360, релиз v1.0.0
(там же `default.xex`, SHA-256 и архив исходников
`trickweb360-src-20261231.tar.gz`). Сборка — в `BUILD.md`, реестр патчей —
`docs/PATCHES.md`, честный список ограничений — в `README.md`.
Буду рад тестам на разных ревизиях консоли и сайтах; если что-то падает —
присылайте `TrickWeb360.log` и модель приставки.

---

## Reddit (r/xbox360, r/homebrew) — English

**Title: I'm an industrial electrician by trade, and I built a web browser for
the Xbox 360 — TrickWeb360 v1.0.0**

Hi! Not a professional programmer — I work as an instrumentation/automation
technician (КИПиА). Wanted to browse modern websites from an Xbox 360, so I
made TrickWeb360 for RGH/JTAG consoles. v1.0.0 is out.

**What it does:** Lexbor HTML5 parser/DOM + htmlayout CSS/layout engine (block,
inline, flex, grid, tables, `var()`, `@media`, `@supports`, `@layer`),
QuickJS-NG with a DOM shim (`querySelector`, `innerHTML`, forms, `fetch`/XHR,
`localStorage`/`sessionStorage`, iframes with their own JS context, `socks5h`/
`http` proxy via `settings.ini`). curl + mbedTLS + nghttp2 (HTTP/2, TLS 1.2/1.3,
gzip/brotli), JPEG/WebP/PNG/GIF/BMP/SVG, TTF/WOFF2 fonts with HarfBuzz, MP4
H.264/AAC + short HLS, rounded corners/gradients/shadows, frame upscaling
(bilinear/CAS/NIS/EASU), page zoom 100–250 %, display modes 16:9/4:3/16:10/5:4.

**What does NOT work (honest list):**
1. YouTube, VK Video, DRM services (Widevine/PlayReady) and heavy SPAs
   (React/Vue) — no MSE/EME/full Web APIs.
2. Heavy pages take ~10–12 s to open (Wikipedia layout 9–18 s); CPU raster,
   single-threaded.
3. JS is a shim, not a full browser: live DOM only for HTML < 256 KB; iframe JS
   runs at load only (depth ≤ 2), no interaction inside iframes.
4. CSS Grid support is partial (`minmax(min(100%,240px),1fr)` in auto-fill
   collapses to one column); zero-item grid pages fall back to block layout.
5. Proxy does not cover video streaming (`video_range.c`); no dark theme
   (`prefers-color-scheme` is always light); no downloads/print/PDF/extensions.
6. Apache-2.0 components (lexbor, h264bsd, SheenBidi) in a GPL-2.0-only build —
   see `LICENSES/THIRD-PARTY.md`; H.264/AAC patents not granted.

**Install:** copy `release/v1.0.0/` (`default.xex`, `cacert.pem`, fonts,
`settings.ini`, `README.txt`) to a FAT32 USB folder (name ≤ 32 chars), launch
via Aurora/XeXMenu/FSD. First launch asks where to store data (default: game
folder). `cacert.pem` is required for HTTPS.

**Links:** GitHub https://github.com/PS3Forever12/trickweb360 (release v1.0.0:
`default.xex`, SHA-256, `trickweb360-src-20261231.tar.gz`). Source is
GPL-2.0-only; build instructions in `BUILD.md`. Feedback and `TrickWeb360.log`
reports welcome.

---

## GBAtemp — short post

**TrickWeb360 v1.0.0 — a web browser for Xbox 360 (RGH/JTAG)**

Released v1.0.0 of TrickWeb360: Lexbor + htmlayout rendering (flex/grid/tables,
CSS vars and `@media`), QuickJS-NG DOM shim (forms, fetch/XHR,
localStorage/sessionStorage, iframes), HTTP/2/TLS, persistent cookies,
`socks5h`/`http` proxy from `settings.ini`, MP4/H.264/AAC video, SDF
radii/gradients/shadows, display modes and page zoom.

Known limits: no YouTube/VK/DRM/heavy SPAs; ~10–12 s on heavy pages; partial
Grid; iframe JS load-time only; no video proxy; no dark theme. GPL-2.0-only.

Download `release/v1.0.0/` (`default.xex`, `cacert.pem`, fonts, `settings.ini`,
`README.txt`), copy to a FAT32 USB folder (≤ 32 chars), run via Aurora/XeXMenu.
`cacert.pem` is required for HTTPS. Source and release:
https://github.com/PS3Forever12/trickweb360
