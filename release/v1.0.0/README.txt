TrickWeb360 v1.0.0 — браузер для Xbox 360 (RGH/JTAG)
====================================================

Состав комплекта
----------------
  default.xex            браузер (XEX2, PowerPC/Xenon, 11 096 064 байт)
  default.xex.sha256     SHA-256: 02fd5260b1b579bdba8d6cbe123bdf35683e35e4a22eff6ce636ac35ac4b11ea
  cacert.pem             корни HTTPS (обязателен для https://)
  reader.ttf             основной шрифт (DejaVu Sans)
  web-bold.ttf           жирный шрифт страниц
  web-italic.ttf         курсив
  web-bolditalic.ttf     жирный курсив
  web-mono.ttf           моноширинный (код, <pre>)
  settings.ini           шаблон настроек (прокси; по умолчанию выключен)
  README.txt             этот файл
  LICENSE, NOTICE        GPL-2.0-only и уведомления

Установка
---------
1. Скопируйте ВСЕ файлы комплекта в одну папку на USB-флешке (FAT32) или
   на HDD. Имя папки — не длиннее 32 символов (ограничение FATX).
2. Запустите default.xex через Aurora / XeXMenu / FSD.
3. При первом запуске браузер покажет экран выбора накопителя для данных
   (cookies, localStorage, settings.ini):
     Game folder (папка XEX) — по умолчанию,
     Hard disk, USB drive, Memory unit — если подключены.
   D-pad / левый стик — выбор, A — применить, B — по умолчанию (Game folder).
   Выбор запоминается в TrickWeb360-device.txt.
4. Без cacert.pem не работает HTTPS (curl вернёт ошибку 77).

Управление
----------
  правый стик                 курсор (наведение на ссылки)
  A                           перейти по ссылке / нажать кнопку / открыть поле
  B                           назад; во время загрузки — отменить
  Y                           меню (адрес, назад/вперёд, обновить, домой,
                              ссылки, вкладки, масштаб, экран, картинки)
  Start                       список ссылок страницы
  X                           перезагрузить
  левый стик / D-pad          прокрутка
  LB / RB                     переключение вкладок

Прокси
------
В settings.ini (рядом с XEX или на выбранном накопителе) раскомментируйте:
  proxy = socks5h://host:port
или
  proxy = http://host:port
(socks5h — имя хоста разрешает прокси, socks5 — консоль, http — HTTP-прокси).
Прокси применяется к страницам, fetch/XHR, CSS и картинкам.

Что работает
------------
- Рендер: lexbor (HTML5/DOM) + htmlayout (CSS: flex, grid, table, multicol,
  var(), @media, @supports, @layer, transforms), SVG/WebP/GIF/BMP/PNG/JPEG,
  WOFF2, HarfBuzz; M4-эффекты (радиусы, градиенты, тени), апскейл M5.
- JS (QuickJS-NG): DOM API (querySelector, innerHTML, classList, dataset,
  getBoundingClientRect, формы), fetch/XHR/AbortController, FormData,
  localStorage/sessionStorage, политика JS (белый список/бюджет 3000 узлов,
  watchdog 500 мс).
- Формы: GET/POST, multipart, text/plain, urlencoded, редиректы, cookies.
- Cookies: постоянный jar на выбранном накопителе (game:/cookies.txt и т.п.).
- localStorage: до 2 МБ на origin, LRU-вытеснение; sessionStorage в памяти.
- Прокси: socks5h://, socks5://, http:// (settings.ini).
- iframe: вложенный документ в прямоугольнике, свой JS-контекст (до 2 уровней).
- Видео: MP4/H.264/AAC (FFmpeg-прослойка), HLS для коротких VOD.
- Разрешение: 720p/1080i/1080p (16:9), 4:3, 16:10, 5:4; масштаб 100–250 %.

Честный список ограничений (v1.0.0)
-----------------------------------
1. YouTube, VK Видео, DRM-сервисы (Widevine/PlayReady) и тяжёлые SPA
   (React/Vue) не работают: нет MSE/DRM/полного браузерного API.
2. Скорость открытия тяжёлых страниц ~10–12 с (Wikipedia: layout 9–18 с);
   растёр CPU-шный, однопоточный, GPU только выводит кадр.
3. JS неполный: DOM-шим, нет полного EventTarget/Web API; live-DOM только
   для HTML < 256 КБ; iframe JS выполняется только при загрузке (глубина ≤ 2),
   без интерактива/скролла внутри iframe.
4. CSS Grid/htmlayout частичен: например, minmax(min(100%,240px),1fr) в
   repeat(auto-fill) даёт одну колонку; при нулевом результате grid-страницы
   включается block-fallback (содержимое видно, но вёрстка упрощается).
5. Прокси не покрывает потоковое видео (video_range.c) — только страницы,
   fetch, CSS и картинки.
6. Нет скачивания файлов, печати/PDF, расширений, звука в JS; тёмной темы
   prefers-color-scheme нет (всегда light).
7. Известные отклонения лицензий: в сборке есть Apache-2.0 компоненты
   (lexbor, h264bsd, SheenBidi и др.) рядом с GPL-2.0-only — подробности в
   LICENSES/THIRD-PARTY.md; патенты H.264/AAC не предоставляются.
   На тестовой приставке после 1–3 запусков титула иногда пропадает сеть —
   помогает перезагрузка консоли.

Лицензия и исходники
--------------------
Собственный код — GPL-2.0-only (LICENSE, NOTICE). Исходники v1.0.0:
архив trickweb360-src-20261231.tar.gz в релизе и репозиторий
https://github.com/PS3Forever12/trickweb360 (коммит v1.0.0).
Сторонние компоненты и их лицензии: LICENSES/THIRD-PARTY.md.
Сборка из исходников: BUILD.md (WSL2/Ubuntu, кросс-GCC xsdk).
