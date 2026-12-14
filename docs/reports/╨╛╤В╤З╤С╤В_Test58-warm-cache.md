# TrickWeb360 — сборка Test58-warm-cache

Дата: 2026-12-10
Релиз: `D:\1\XB360-WEB-RELEASE\Test58-warm-cache`
`latest` → `Test58-warm-cache`

```
default.xex          9 093 120 байт
sha256               6d1a6374dc9de0d1d5ca3a612e400877bc7516c3bd342a753f58bdc63ed60111
reader.ttf           759 720 байт
```

```
XEX2, PowerPC big-endian, Xbox PE, ELF entry 0x82785f68, 165 verified image pages
Header, import and image digests match.
```

Правки курсора из дерева исходников (картирование указателя в координаты канваса с округлением
и защитами, обход предков при клике: `<a href>` вместо `<img>`, пропуск form-control,
null-safe `node`) — в сборку входят, они в `console.c` и `layout_litehtml.cpp`.

---

## Что следует из лога Test57

Хорошие новости:

```
pspx.ru:  prefetch urls=32 stored→entries=41  layout ms=1015 decoded=44 drawn=23  cache hits=32 misses=13
```

pspx грузится за 1 с, декодируется 44 картинки, 23 из них в видимой области
(`drawn` считает только то, что попало в вьюпорт — это нормально).

Проблемы:

1. **DuckDuckGo:** `prefetch: urls=9 ... entries=0 bytes=0`, а layout потом сам достал 10 картинок за 3.4 с.
   Причина: `transport_prefetch` ждал пачку фиксированно `15 × 200 мс = 3 с`, тогда как
   `CURLOPT_TIMEOUT` на ресурс — 6 с. Медленные пачки просто бросались недокачанными, кэш
   оставался пустым, и layout перекладывал всю работу на себя.
2. **Wikipedia — вот настоящее зависание:**
   ```
   charset: utf-8
   layout: begin nodes=184 prepass_images=1 html_bytes=1010908
   layout: done ms=12430 decoded=0
   layout: images requested=474 decoded=0 deadline=474
   ```
   Строки `html: prepass` нет: препасс молча провалился, потому что HTML 1 010 908 байт
   влезал в лимит 1 МБ, а его сериализация после lexbor — уже нет (1 116 991 байт).
   Следствия: `nodes`/`prepass_images` остались от предыдущей страницы (184/1 вместо 8374/26),
   prefetch не запустился вообще, и 474 картинки layout запрашивал синхронно до дедлайна.
3. **habr:** `requested=40 decoded=9 deadline=30` — prefetch не прогрел то, что реально просит layout.
4. `Network error: curl 28` (Connection timeout 5000 ms / Operation timed out 30000 ms) — сеть, не браузер.

Проверка на host-сборке движка (тот же код, x86):

```
wiki: nodes=8374 images=26 prefetch=29 rewritten=1 bytes=1116991   (лимит был 1 МБ → провал)
pspx: nodes=1565 images=247 prefetch=61..64 rewritten=1
layout wiki 0.706 s, layout MDN 0.305 s
```

То есть ни парсер, ни layout не падают и не висят — виноваты лимит препасса и брошенный prefetch.
MDN в старом логе тоже не «упал»: просто у страницы нет `<img>` (картинки — inline SVG и CSS).

---

## Что изменено в Test58

### 1. Prefetch дожидается пачек
`transport.c`

- Фиксированные 15 poll заменены на цикл «пока `running != 0` или не истёк общий дедлайн страницы».
- Общий дедлайн prefetch: `9 с` (в Test57 правкой из дерева стало 6.5 с, но тогда он обрезал
  незавершённые передачи; теперь это реальная граница ожидания).
- Прерванная/таймаутная загрузка больше **не** попадает в blocked-список: блокируются только
  достоверные отказы — HTTP ≠ 200 или тело, которое не является поддерживаемой картинкой.

### 2. Препасс больше не проваливается молча
`html_preprocess.c`, `html_preprocess.h`, `console.c`

- Появился флаг `rewritten`: если пересериализованный документ не влез в бюджет, счётчики
  (`nodes`, `images`, `lazy`, `srcset`) и список prefetch всё равно возвращаются, а вызывающий
  код оставляет исходный HTML.
- Бюджет вывода: `1.5 × вход + 64 КБ`, но не более 6 МБ.
- Лимит входного HTML: `1 МБ → 2 МБ` (и в препассе, и `page_limit` в `layout_litehtml.cpp`).
- В логе видно `rewritten=0/1` и отдельную строку `html: prepass failed`, если не удалось даже разобрать.

### 3. Счётчики больше не «протухают»
- `nav->dom_nodes` и `nav->prepass_images` обнуляются в начале навигации, поэтому `layout: begin`
  не показывает значения с предыдущей страницы.

### 4. Прогрев картинок из CSS
- Препасс собирает `<link rel=stylesheet>` (до 8) и `url(...)` из inline `<style>` (до 32) в список prefetch.
- Перед layout `console.c` скачивает каждый внешний stylesheet (он кладётся в тот же RAM-кэш и
  достанется litehtml бесплатно) и добавляет в prefetch все `url(...)` из него, разрешая их
  относительно адреса самой CSS.
- Так закрывается случай habr/wiki: layout просил картинки, которых не было в `<img>`.

### 5. Подняты лимиты
- `HTML_PREPASS_PREFETCH`: `64 → 96` URL.
- `CACHE_SLOTS`: `96 → 160`.
- `pictures[]` в layout: `96 → 128`.

### 6. Новые поля диагностики
```
html: prepass nodes=8374 images=26 lazy=0 srcset=18 css_links=3 bytes=1116991 rewritten=1
prefetch: urls=58 stored=41 incomplete=3 http_bad=14 body_bad=0 css_links=3 entries=120 blocked=14 bytes=...
layout: begin nodes=8374 prepass_images=26 html_bytes=1116991
layout: done ms=... decoded=... css=...
layout: images requested=... decoded=... fetch_failed=... decode_failed=... deadline=... budget_skipped=... drawn=... draw_skipped=...
layout: cache hits=... misses=... entries=... bytes=...
```

Как читать:

- `incomplete` большой, `stored` маленький → сеть не успевает в 9 с (увеличивать дедлайн/уменьшать картинки).
- `http_bad`/`body_bad` → бот-защита или неподдерживаемый формат; эти URL больше не запрашиваются.
- `deadline` большой → всё ещё ждём сеть внутри layout.
- `drawn` мал при `decoded` → просто вне вьюпорта, это не ошибка.

---

## Что не менялось

- `CURLOPT_TIMEOUT` на ресурс (6 с) и `CONNECTTIMEOUT` (5 с) — как в правке из дерева.
- Витрины `video_mp4.c`, `audio_wav.c`, `video_range.c`, `h264bsd`, performance HUD, `renderer_lexbor.c` не тронуты.

## Проверка на консоли

1. `default.xex` из `Test58-warm-cache`.
2. Открыть `https://en.wikipedia.org/wiki/Xbox_360` (главный тест: должна появиться строка
   `html: prepass ... rewritten=1`, `prefetch: urls=... stored=...`, и `layout: done` с `decoded > 0`).
3. Затем `pspx.ru`, `habr.com/ru/articles/`, `old.reddit.com/r/xbox360/`.
4. Прислать строки `html: prepass`, `prefetch:`, `layout: done`, `layout: images`, `layout: cache`.
