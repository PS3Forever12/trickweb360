# TrickWeb360 v1.0.0 — релизные заметки (15.12.2026)

Веб-браузер для Xbox 360 (RGH/JTAG): lexbor + htmlayout, QuickJS-NG, curl +
mbedTLS + nghttp2. Лицензия — GPL-2.0-only.

## Артефакты релиза

| файл | что это | SHA-256 |
|---|---|---|
| `default.xex` | XEX v1.0.0 (11 096 064 Б; `TrickWeb360-a13`) | `02fd5260b1b579bdba8d6cbe123bdf35683e35e4a22eff6ce636ac35ac4b11ea` |
| `default.xex.sha256` | контрольная сумма XEX | — |
| `trickweb360-src-20261231.tar.gz` | исходники v1.0.0 (GPL-2.0 §3) | см. `trickweb360-src-20261231.tar.gz.sha256` |
| `release/v1.0.0/` | комплект для флешки: XEX, `cacert.pem`, шрифты, `settings.ini`, `README.txt`, `LICENSE`, `NOTICE` | — |

`verify-xb360.py`: XEX2, PowerPC big-endian, 211 страниц, дайджесты совпадают;
`VSX=0`, `VMX=1752`. `default.xex` в комплекте побайтово равен релизному XEX.

## Установка

1. Скопировать `release/v1.0.0/` в папку на USB (FAT32, имя ≤ 32 символов)
   или HDD; запустить `default.xex` через Aurora/XeXMenu/FSD.
2. Первый запуск: выбрать накопитель данных (Game folder по умолчанию, HDD,
   USB, MU). D-pad/стик — выбор, A — применить, B — по умолчанию.
3. `cacert.pem` обязателен для HTTPS. Прокси — в `settings.ini`
   (`# proxy = socks5h://host:port`, `socks5://`, `http://`).

## Что нового относительно прошлого публичного релиза

- Стоковый рендер: lexbor + htmlayout вместо самописного CSS-слоя; в пути
  рендера нет CSS-стрипов и инъекций `!important`.
- Дисплей: опрос приставки, 16:9/4:3/16:10/5:4, полный экран, zoom 100–250 %.
- JS: QuickJS-NG поверх lexbor DOM; политика (белый список/бюджет 3000
  узлов/watchdog 500 мс); DOM API форм, `getBoundingClientRect`.
- Формы A5/A6: submit/requestSubmit, preventDefault, GET/POST, FormData,
  multipart/text-plain/urlencoded, редиректы, cookies.
- A7: `fetch`/`XMLHttpRequest` (пул 4, лимит 4 МБ, таймаут 30 с,
  `AbortController`, `Response.statusText`, `console.log` → `js: console`).
- A8: `localStorage` (JSON на origin, 2 МБ, LRU) и `sessionStorage`;
  выбор накопителя данных при первом запуске.
- A9: `display:grid` — computed-стиль детект, `render: path=htmlayout
  reason=grid`, block-fallback при пустом результате.
- A10: прокси `socks5h://`, `socks5://`, `http://` из `settings.ini` для
  страниц, fetch, CSS и картинок (curl пересобран с `CURL_DISABLE_PROXY=OFF`).
- A11: `var(--x, fallback)` и `@media` (лог `layout: vars= media= applied=`).
- A12: `<iframe>` как вложенный документ (scissor, свой JS-контекст, лог
  `iframe: src= rect= status=`).
- M4 (радиусы, градиенты, тени), M5 (bilinear/CAS/NIS/EASU), MP4/H.264/AAC,
  HLS коротких VOD, кэш 64 МиБ, WOFF2, HarfBuzz, JPEG AltiVec.

## Честный список ограничений v1.0.0

1. YouTube, VK Видео, DRM (Widevine/PlayReady), тяжёлые SPA (React/Vue) — нет
   MSE/EME и полного Web API.
2. Тяжёлые страницы открываются ~10–12 с (Wikipedia layout 9–18 с).
3. JS-шим неполный; live-DOM HTML < 256 КБ; iframe JS только при загрузке,
   глубина ≤ 2.
4. CSS Grid частичен (`minmax(min(100%,240px),1fr)` в auto-fill → одна
   колонка); block-fallback при пустом grid.
5. Прокси не покрывает `video_range.c`; тёмной темы нет (`prefers-color-scheme`
   всегда `light`).
6. Нет скачивания файлов, печати/PDF, расширений, звука в JS.
7. Apache-2.0 компоненты (lexbor, h264bsd, SheenBidi) в GPL-2.0-only сборке —
   см. `LICENSES/THIRD-PARTY.md`; патенты H.264/AAC не предоставляются.
   На тестовой приставке после 1–3 запусков титула иногда пропадает сеть.

## Исходники и лицензия

`trickweb360-src-20261231.tar.gz` (GPL-2.0 §3) + репозиторий
<https://github.com/PS3Forever12/trickweb360>. Сборка — `BUILD.md`, патчи —
`docs/PATCHES.md`, состояние — `docs/reports/REPORT-STATE-2026-12-31.md`.
