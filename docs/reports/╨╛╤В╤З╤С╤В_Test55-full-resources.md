# TrickWeb360 — сборка Test55-full-resources

Дата: 2026-12-09
Релиз: `D:\1\XB360-WEB-RELEASE\Test55-full-resources`
`latest` переключён на этот релиз.

```
default.xex          9 080 832 байт
sha256               dd2e68de317b41b68e11f6dc3b6b24abbc42ce1bf79a7388762449e60a0bdee8
reader.ttf           759 720 байт
```

Проверка структуры XEX:

```
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
XEX2, PowerPC big-endian, Xbox PE, ELF entry 0x82783000, 165 verified image pages
Header, import and image digests match.
```

---

## Что вошло в сборку (все 8 пунктов)

### 1. Заголовки запросов и cookie
`gui-sources/native/transport.c`
- `Accept` под тип ресурса: отдельно для CSS, картинок, скриптов.
- `Referer` = адрес документа (многие CDN без него не отдают картинки).
- Client Hints для ресурсов: `DPR: 1`, `Viewport-Width: 1280`, `Save-Data: on`.
- Общий cookie-jar и DNS-кэш через `CURLSH` (`CURL_LOCK_DATA_COOKIE`, `CURL_LOCK_DATA_DNS`).
- В `scripts/configure-release.sh` включены cookie: `CURL_DISABLE_COOKIES=OFF`.

### 2. Fallback по Content-Type / сигнатуре
`transport.c`, функция `resource_supported()`.
- Картинка принимается, даже если сервер отдал `application/octet-stream` или пустой тип: формат определяется по сигнатуре (`sniff_image`).
- CSS/JS принимаются при generic MIME, если URL оканчивается на `.css`/`.js` и тело похоже на CSS/JS.
- `image/avif`, `image/x-icon`, `image/vnd.microsoft.icon` больше не считаются поддерживаемыми: декодера для них нет, лишний трафик не качается.

### 3. srcset / picture → src (выбор 1x)
Новый файл `gui-sources/native/html_preprocess.c`.
- Разбирает HTML через lexbor до layout.
- Для `srcset`/`data-srcset` выбирает кандидата для DPR=1 (1x или минимальный `w`).
- Для `<picture>` берёт первый `<source>` с поддерживаемым `type` и переносит URL в `<img src>`.
- `srcset` удаляется, чтобы litehtml не видел незнакомый атрибут.

### 4. Lazy-load атрибуты
`html_preprocess.c`.
- `data-src`, `data-original`, `data-lazy-src`, `data-lazy` → `src`.
- Заглушки (1×1 GIF/PNG data-URI, `blank.gif`, `spacer.gif`, `pixel.gif`, `placeholder`, `lazy.gif`) распознаются и заменяются реальным URL.

### 5. Кэш ресурсов
`transport.c`.
- LRU-кэш в RAM на 8 МБ, 96 слотов.
- Ключ — абсолютный URL, хранит CSS/JS/картинки.
- Prefetch-проход и последующий `load_image()` из litehtml используют один и тот же кэш, поэтому повторных запросов нет.
- Счётчики `cache_hits` / `cache_misses` выводятся в лог.

### 6. Анимированный WebP
- В `CMakeLists.txt` подключён `webpdemux`.
- `image_decode.c`: `decode_animated_webp()` через `WebPAnimDecoder`, кадры + задержки + `duration_ms`.
- Ограничения: canvas ≤ 4096, ≤ 2M пикселей, суммарно ≤ 4 МБ декодированных кадров, ≤ 48 кадров.

### 7. libjpeg-turbo со scaled decode
- Собран под PowerPC: `deps/libjpeg-turbo`, `xenon-libs/work/libjpeg-turbo/libjpeg.a`.
- Подключён в `CMakeLists.txt`, флаг `XB360_JPEG_TURBO=1`.
- `image_decode.c`: `decode_jpeg()` — JPEG и progressive JPEG, уменьшение 1/2, 1/4, 1/8 ещё до выделения полного RGB-буфера.

### 8. Бюджеты и параллельный prefetch
- `transport_prefetch()` — до 8 картинок параллельно через `curl_multi`, результат складывается в RAM-кэш.
- Бюджеты layout: 48 картинок, 8 МБ исходных байт, 4M декодированных пикселей, дедлайн 12 с.
- Бюджеты транспорта: CSS 256 КБ, картинка 1 МБ, страница 2 МБ.

---

## Исправления, без которых сборка не проходила

- `layout_litehtml.cpp`: `browser_layout_decoded_images()` и `browser_layout_stylesheets()` вынесены из тела `browser_layout_open_viewport()`.
- `layout_litehtml.h`: добавлены объявления этих функций.
- `console.c`: убраны локальные `extern ... (const void *)` — теперь используется корректный тип из заголовка.
- CSS-лимит выровнен: транспорт 256 КБ и `import_css` 256 КБ.
- `css_rules` теперь считает только реально применённые таблицы (инкремент после успешной загрузки).
- Метрика `layout_ms` теперь измеряет именно `browser_layout_open_viewport()`, а не общее время страницы.
- `dom_nodes` теперь реальное число элементов из lexbor-препроцессинга.

---

## От каких строк лога отталкиваться

При открытии сайта в `TrickWeb360.log` теперь есть цепочка:

```
page: media_type_is_html=1 viewport=...
HTTP/2 200
html: prepass nodes=812 images=24 lazy=11 srcset=7 bytes=183420
prefetch: urls=12 cache_hits=0 misses=0 entries=12 bytes=986112
site: metrics parse_ms=4210 layout_ms=860 dom_nodes=812 images=6 css_rules=3 ...
site: resources images=6/24 css=3 cache_hits=9 cache_misses=3 cache_entries=12 cache_bytes=986112
```

Как читать:

1. `html: prepass images=24` — сколько картинок нашлось в HTML после переписывания lazy/srcset.
2. `prefetch: cache_hits` — сколько из них уже было в кэше до layout.
3. `site: metrics images=6` — сколько реально декодировано и нарисовано.
4. `site: resources images=6/24` — доля загруженных от найденных.
5. `site: images=0 hint=check-mime-lazy-srcset-cache url=...` — если ноль, смотреть MIME, редиректы и остаток бюджета.

Если `prepass images` большой, а `images` ноль:
- проверить `prefetch: misses` и `cache_entries`;
- проверить, что сервер не отдаёт AVIF/ICO;
- проверить `bytes` в бюджете и дедлайн 12 с.

---

## Что пока не сделано

- Нет дискового HTTP-кэша с `Cache-Control`/`ETag`; кэш только RAM-LRU в пределах процесса.
- Нет декодера AVIF/ICO.
- Шрифты: по-прежнему один `reader.ttf`, без `@font-face`, WOFF2, FreeType и fallback-набора. Это следующий отдельный этап.
- SVG по-прежнему через nanosvg: без текста, градиентов и фильтров.
- Полноценный curl multi для самого layout не сделан: layout синхронный, параллельность только на prefetch-проходе.

---

## Проверка на консоли

1. Запустить `default.xex` из `Test55-full-resources`.
2. Открыть сайт с картинками (например, страницу с JPEG/PNG/WebP).
3. В логе искать `html: prepass`, `prefetch:`, `site: resources`.
4. Если картинок нет — прислать строки `site: metrics`, `site: resources` и `page: media_type_is_html`.
