# TrickWeb360 — браузер для Xbox 360

Текущая сборка: **Test76-fullrender-htmlayout** (`/mnt/d/1/XB360-WEB-RELEASE/latest`).
XEX2, PowerPC Xenon (big-endian), 362 МБ RAM, вывод 1280×720.

## Что это

Нативный браузер оригинального Xbox 360 (RGH/JTAG): реальная сеть, реальный HTML/CSS,
картинки, шрифты сайтов и видео. Без GPU-ускорения — всё растеризуется в память CPU,
поэтому скорость и потребление памяти — главные ограничения, и вся разработка вокруг них.

## Стек

| слой | чем |
|---|---|
| сеть | curl-xenon + mbedTLS + nghttp2 (HTTP/1.1, HTTP/2, TLS 1.2/1.3), gzip через **zlib-ng**, br через Brotli, in-memory кэш и cookies |
| HTML | Lexbor (prepass: чистка и переписывание lazy/srcset) → **litehtml + gumbo** (CSS-каскад, layout, paint) |
| CSS | санитайзер polyfill-конструкций (`@supports`, `@layer`, `--custom properties`) — без него litehtml деградировал на 20× |
| шрифты | stb_truetype + **HarfBuzz** (арабский/иврит/индийские), 5 TTF начертаний + **WOFF2** с сайтов |
| изображения | libjpeg-turbo (**AltiVec SIMD**, scale-on-load), libwebp, **PlutoSVG/PlutoVG**, GIF через **libnsgif**, BMP через **libnsbmp**, PNG через stb |
| gzip | **zlib-ng с AltiVec** (`adler32_vmx`/`slide_hash_vmx`); POWER8/VSX выключены — на Xenon их нет |
| JS | **QuickJS-NG 0.18** с намеренно крошечным DOM-API (`__text/__setText/__hidden/__class/__nodeId`…), антибот-гейт обходится нативно (`gate.c`: PoW sha256) |
| видео | MP4-демукс minimp4 + `video_range.c` (byte ranges), декодер **H.264 через FFmpeg** (`h264_ffmpeg/` — прослойка с API h264bsd: Baseline/Main/High, CABAC, B-кадры), звук AAC через libavcodec; HLS для коротких незашифрованных VOD |

## Как пользоваться

Скопируй в одну папку на USB (FAT32, имя папки ≤ 32 символов): `default.xex`, `reader.ttf`,
`web-bold.ttf`, `web-italic.ttf`, `web-bolditalic.ttf`, `web-mono.ttf`, и запусти через
Aurora/XeXMenu. Без шрифтов XEX работает, но останется одно начертание.

| кнопка | что делает |
|---|---|
| правый стик | курсор (наведение на ссылки) |
| **A** | перейти по ссылке под курсором; в списке ссылок — открыть выбранную; на экране сайтов/поиска — выбрать. Если загрузка ещё идёт — **отменяет её** (второе нажатие запустит новую) |
| **B** | назад; во время загрузки — отменить загрузку |
| **Y** | меню браузера (Address, Back, Forward, Reload, Home, Page links, New tab, Close tab, Zoom, Diagnostics, Search page) |
| **Start** | список ссылок страницы |
| **X** | перезагрузить |
| левый стик / D-pad | прокрутка |
| LB/RB | вкладки |

## Что уже умеет и что нет

Умеет: HTTPS и HTTP/2, gzip/br, HTTP-кэш, вкладки и историю, редиректы, cookies, чужие
кодировки (windows-1251/koi8-r → UTF-8), CSS-слои, float/flex-подобную вёрстку, картинки из
`srcset`/lazy-атрибутов, анимированные GIF, SVG с градиентами, шрифты сайтов, видео MP4
(включая High profile) и стриминг по byte ranges, поиск DuckDuckGo → Bing, обход «включите
JavaScript»-гейтов вроде pspx.

Не умеет: DRM, YouTube/Twitch/Rutube, прокси/VPN, сохранение профиля между сессиями,
полноценный JS (нет `fetch`/`XMLHttpRequest`/`navigator`, поэтому SPA-сайты показывают
заглушку), `position:fixed`, CSS grid, `@media`-адаптив, wide-gamut и HDR.

## Сборка

```bash
cd /root/xb360-web-src/XB360-WEB-SRC
export DEPS=$PWD/deps XSDK_TOOLCHAIN=$PWD/xsdk-gcc XENON_LIBS=$PWD/xenon-libs
bash scripts/fetch-deps.sh            # зависимости по scripts/deps.tsv
bash scripts/build-deps.sh            # zlib, brotli, nghttp2, litehtml, ffmpeg(aac+h264), libjpeg-turbo
bash scripts/build-vendor-libs.sh     # zlib-ng, opus, sheenbidi, harfbuzz, ffmpeg с h264
bash scripts/configure-release.sh     # полный конфигурационный вызов со всеми -D
cmake --build build-release --target TrickWeb360 --parallel 4
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
```

H.264 через FFmpeg включён флагом `-DXB360_H264_FFMPEG=ON` (в `configure-release.sh`);
с `OFF` возвращается h264bsd (Baseline) — `video_mp4.c` не меняется в обоих случаях.

Быстрые проверки без консоли (x86, `tools/`):

```bash
tools/host_count.cpp      # время layout и число обращений к ресурсам
tools/host_scroll.cpp     # перерисовка при скролле (кэш глифов)
tools/host_render.cpp     # PNG страницы для глаз
tools/host_images.c       # GIF/BMP/JPEG/WebP/SVG декодеры
tools/prune_host.c        # эффект markup_prune на реальном HTML
tools/css_check.c         # санитайзер CSS: баланс скобок, @supports, --переменные
```

## Документация проекта

- `LICENSE`, `NOTICE`, `LICENSES/` — лицензии: наш код под CC BY-NC 4.0, каждый
  компонент — под своей (полные тексты в `LICENSES/`, разбор обязательств —
  `LICENSES/THIRD-PARTY.md`).
- `AGENTS.md` — правила работы, структура кода, состояние, очередь задач (читать первым).
- `docs/HANDOFF.md` — что не закончено и что делать в первые 10 минут.
- `docs/ONLINE.md` — публичные ссылки на контекст проекта для любой нейросети.
- `docs/reports/` — отчёты по сборкам Test55…Test71 со sha256 и разбором логов.
- `BUILD.md`, `DEPENDENCIES.md`, `BIG_ENDIAN.md` — сборка, ревизии зависимостей,
  Endianness-чеклист (при расхождении Linux и Xbox первая проверка — трактовка байтов).

## Зеркало

Публичный репозиторий: <https://github.com/PS3Forever12/trickweb360> (ветка `main`,
включая `release/` с последним XEX). Обновление: `export GH_TOKEN=… && bash tools/push-github.sh "TestNN: …"`.
