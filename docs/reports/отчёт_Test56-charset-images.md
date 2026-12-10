# TrickWeb360 — сборка Test56-charset-images

Дата: 2026-12-09
Релиз: `D:\1\XB360-WEB-RELEASE\Test56-charset-images`
`latest` переключён на этот релиз.

```
default.xex          9 084 928 байт
sha256               1c690a47de4c9e962cd406c16d356fb8e6342b9bc0d29dc8c22a1294c7e385fd
reader.ttf           759 720 байт
```

Проверка структуры XEX:

```
XEX2, PowerPC big-endian, Xbox PE, ELF entry 0x82783e30, 165 verified image pages
Header, import and image digests match.
```

---

## Что сделано под pspx.ru и другие старые сайты

### 1. Конвертация windows-1251 / koi8-r / windows-1252 → UTF-8
Новые файлы `gui-sources/native/charset.c` и `charset.h`.

- Кодировка берётся из заголовка `Content-Type: ... charset=...`; если там нет — из `<meta charset>` / `<meta http-equiv="Content-Type">` в первых 4 КБ.
- Поддержаны `windows-1251`, `cp1251`, `koi8-r`, `iso-8859-1`, `windows-1252`, `utf-8`/`us-ascii` (последние не перекодируются).
- Таблицы вкомпилированы: iconv на Xbox не нужен.
- После перекодировки `<meta charset>` переписывается на `utf-8` (значение дополняется пробелами, длина файла и все смещения сохраняются), чтобы lexbor не декодировал UTF-8 повторно как 1251.
- Конвертация вызывается:
  - в `console.c` для HTML-документа до `html_preprocess` и layout;
  - в `transport.c` для внешних CSS и JS.

Проверено на реальной странице `https://www.pspx.ru/forum/`:

```
input:  156 710 байт, windows-1251
detected=windows-1251
output: 164 370 байт UTF-8
<meta ... charset=utf-8       " />   (кавычка и разметка целы)
кириллица читается: «Сообщения», «Форум»
```

После lexbor-препасса кириллица сохраняется — двойного декодирования нет.

### 2. Лимиты под табличные форумы
- `layout_litehtml.cpp`: картинок в layout стало `96` вместо `48`.
- Дедлайн загрузки ресурсов layout: `20 с` вместо `12 с`.
- `html_preprocess.h`: список URL для prefetch вырос с `12` до `64` (pspx отдаёт 61 уникальную картинку).
- Бюджеты байт/пикселей не менялись: 8 МБ и 4M пикселей — для pspx хватает с запасом.

### 3. Prefetch всех уникальных картинок пачками
`transport.c`, `transport_prefetch()`:

- больше не обрезает список до 8 URL;
- идёт пачками по 8 через `curl_multi`, пока не кончатся URL или не истечёт общий дедлайн 20 с;
- каждая пачка складывает ответы в тот же RAM-LRU кэш, откуда их потом берёт `load_image()`.

### 4. Пробелы и не-ASCII в ссылках
`transport.c`, новый `url_sanitize()`:

- `PlayStation 5.png` и подобные ссылки теперь превращаются в `PlayStation%205.png` до передачи в `curl_url_set`;
- кодируются пробелы, управляющие байты и байты ≥ 0x7F;
- существующие `%XX` не портятся.

Без этого 8 картинок pspx с пробелами в имени просто не запрашивались.

### 5. Переиспользование соединений
В общий `CURLSH` добавлен `CURL_LOCK_DATA_CONNECT`, поэтому последовательные запросы CSS/картинок переиспользуют уже открытые TCP/TLS-соединения.

---

## Факты по pspx.ru, снятые до сборки

```
HTTP/2 200, nginx, TLS 1.3, сертификат Let's Encrypt проверяется
content-type: text/html; charset=windows-1251
HTML: 150 959 байт
CSS: 1 внешний (1.7 КБ) + 4 inline <style>
картинок: 247 тегов, 61 уникальный URL (203 gif, 44 png)
srcset / data-src / lazy: нет
скриптов: 6 локальных + 2 с ajax.googleapis.com
```

Прогон препасса на сконвертированной странице:

```
nodes=1565 images=247 lazy=0 srcset=0 prefetch=61 bytes=160511
```

То есть все 61 уникальный URL попадают в prefetch, включая `cleardoc/misc/PlayStation 5.png`.

---

## От каких строк лога отталкиваться

При открытии сайта:

```
charset: windows-1251 -> utf-8 bytes=164370
html: prepass nodes=1565 images=247 lazy=0 srcset=0 bytes=160511
prefetch: urls=61 cache_hits=0 misses=0 entries=61 bytes=...
site: metrics parse_ms=... layout_ms=... dom_nodes=1565 images=...
site: resources images=N/247 css=1 cache_hits=... cache_misses=... cache_entries=61 cache_bytes=...
```

Как читать:

1. `charset: windows-1251 -> utf-8` — конвертация сработала. Если строки нет, значит страница уже UTF-8 или кодировка не распознана.
2. `prefetch: urls=61` — все уникальные картинки поставлены в очередь (было 12).
3. `site: resources images=N/247` — сколько декодировано от общего числа тегов `img` (247 — это теги, уникальных 61).
4. `cache_hits` при layout показывают, сколько картинок пришло из prefetch-кэша без повторного запроса.

Если кириллица всё ещё «кракозябрами»:

- проверить строку `charset:` — если её нет, сервер не отдал charset и в HTML нет `<meta charset>`;
- прислать первые 2 КБ HTML.

Если картинок мало:

- проверить `prefetch: urls` и `cache_entries`;
- прислать `site: resources` и список URL из `prefetch`.

---

## Ограничения этой сборки

- Скрипты по-прежнему грузятся только с того же origin, поэтому два файла с `ajax.googleapis.com` не загрузятся. Для серверного vBulletin это не критично — лента форума рисуется без них.
- Вёрстка vBulletin линеаризуется вставкой `* { float:none !important; max-width:100% !important; }`; это читаемо, но не пиксель-в-пиксель.
- Нет дискового HTTP-кэша (`Cache-Control`/`ETag`): кэш только RAM-LRU в пределах процесса.
- Нет AVIF/ICO и `@font-face`/WOFF2 — это отдельные этапы.

---

## Проверка на консоли

1. Запустить `default.xex` из `Test56-charset-images`.
2. Открыть `https://www.pspx.ru/forum/`.
3. Убедиться, что русский текст читается, а картинки (иконки разделов, смайлы) видны.
4. В `TrickWeb360.log` проверить строки `charset:`, `html: prepass`, `prefetch:`, `site: resources`.
