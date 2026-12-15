# REPORT-STATE — TrickWeb360 v1.0.0 (2026-12-31)

## Релиз

- Версия: **v1.0.0** (сборка `TrickWeb360-a13`, 15.12.2026).
- XEX: `default.xex` (из `TrickWeb360-a13.xex`), 11 096 064 Б,
  SHA-256 `02fd5260b1b579bdba8d6cbe123bdf35683e35e4a22eff6ce636ac35ac4b11ea`.
- `verify-xb360.py`: XEX2, PowerPC big-endian, 211 страниц, дайджесты
  совпадают; `VSX=0`, `VMX=1752`.
- Релизный комплект: `release/v1.0.0/` — `default.xex`,
  `default.xex.sha256`, `cacert.pem`, `reader.ttf`, `web-bold.ttf`,
  `web-italic.ttf`, `web-bolditalic.ttf`, `web-mono.ttf`, `settings.ini`
  (шаблон), `README.txt`, `LICENSE`, `NOTICE`. Отладочных `url.txt`,
  `upscale.txt`, `images.txt` в комплекте нет.
- Исходники: `trickweb360-src-20261231.tar.gz` (GPL-2.0 §3) + репозиторий
  `https://github.com/PS3Forever12/trickweb360`.

## Что закрыто к v1.0.0

- P0–P8: сборка, NetSurf L1-стенд, gfx360 (M0.5–M3), QuickJS/DOM-шим,
  M4 (радиусы/градиенты/тени), M5 (bilinear/CAS/NIS/EASU), H.264/FFmpeg,
  HLS, дисплей-режимы, масштаб страницы.
- A1 cookies на диске; A2 typed-style — откат (гейт не пройден, `DEFECTS.md`);
  A3 JS-политика (whitelist/бюджет/watchdog); A4 DOM API и формы;
  A5 JS-формы (GET/POST, preventDefault); A6 FormData/multipart;
  A7 fetch/XHR; A8 localStorage/sessionStorage + выбор накопителя;
  A9 display:grid (детект, `reason=grid`, block-fallback);
  A10 прокси socks5h/socks5/http (curl пересобран с `CURL_DISABLE_PROXY=OFF`);
  A11 `var()`/`@media` + лог `layout: vars= media= applied=`;
  A12 `<iframe>` как вложенный документ (рендер с scissor, свой JS-контекст,
  лог `iframe: src= rect= status=`);
  A13 формальности релиза: реестр патчей, L2 signoff (клик A на pspx),
  комплект, README, архив исходников, черновик поста, release notes.

## Проверки

- Хост: `P8 host compat OK`, `A4 DOM HOST OK`, `A8 STORAGE HOST OK`;
  `host-render` фикстуры A9/A11/A12 — PNG совпадают/рендерятся.
- Консоль (XBDM): A10 прокси (pspx.ru 24 339 Б, httpbin IP через прокси
  `104.28.225.188` против `37.113.164.195`), A11 (`vars=7`, `media=5
  applied=3`), A12 (`iframe: src=… status=200`, iframe JS PASS
  `parent_leak=false`), L2 signoff (`click: A href=… target=…` на pspx.ru),
  везде `exit: status 0`.
- Релизный комплект: `release/v1.0.0/` распакован на чистую папку, XEX
  запущен на консоли по XBDM из папки с этим комплектом (без url.txt и
  прочих отладочных файлов) — стартует, `exit: status 0` (см.
  `REPORT-A13-release-2026-12-15.md`).

## Известные ограничения и долги (v1.0.0)

- YouTube/VK/DRM/тяжёлые SPA не работают (нет MSE/EME/полного Web API).
- Скорость открытия тяжёлых страниц ~10–12 с (Wikipedia layout 9–18 с),
  CPU-растёр однопоточный.
- JS-шим неполный, live-DOM HTML < 256 КБ; iframe JS только при загрузке,
  глубина ≤ 2.
- CSS Grid/htmlayout частичен (`minmax(min(...))` в auto-fill и т.п.);
  при нулевом grid — block-fallback.
- Прокси не покрывает `video_range.c`; тёмной темы нет (всегда light).
- Лицензионные отклонения Apache-2.0 в GPL-сборке — `LICENSES/THIRD-PARTY.md`.
- GitHub Release v1.0.0 опубликован:
  <https://github.com/PS3Forever12/trickweb360/releases/tag/v1.0.0> — ассеты
  `default.xex`, `default.xex.sha256`, `trickweb360-src-20261231.tar.gz`,
  `trickweb360-src-20261231.tar.gz.sha256`; ветка `release/v1.0.0`, тег
  `v1.0.0` (коммит `bd912176…`); ветка `main` не перезаписывалась.
