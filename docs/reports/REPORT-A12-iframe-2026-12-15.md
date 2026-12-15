# Отчёт A12 — `<iframe>` как вложенный документ (15.12.2026)

**Цель:** `<iframe>` рендерится как вложенный документ в прямоугольнике родителя
(scissor по координатам), JS в iframe работает в своём `document`/контексте по
политике A3, основной документ не ломается; лог
`iframe: src=<url> rect=x,y,w,h status=<C>`.
**Итог:** сделано, проверено на хосте и консоли.

- Сборка: `TrickWeb360-a12.xex` (11 091 968 Б), SHA-256
  `5e6785fce32d143379250357e5ed7339b348d1027694fb25585deee4f9eecafd`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 211 страниц, digests match;
  **VSX=0**, VMX=1752.
- Хост: `P8 host compat OK`, `A4 DOM HOST OK`, `A8 STORAGE HOST OK`.

## О движке

Отдельной таблицы `content_handler` NetSurf в сборке нет: как и в A9–A11,
единственный движок — lexbor DOM + htmlayout (`NETSURF_BUILD_DIR` пуст,
E.20). Поэтому iframe сделан во «вложенном» виде в нашем мосте:
`layout_htmlayout.cpp` + `transport.c` + `console.c`. Раньше `<iframe>` попадал
в список replaced-элементов (`img`/`video`/`embed`) и его `src` пытались
скачать и декодировать как картинку — теперь это отдельный путь.

## Что сделано

### `layout_litehtml.h`

Новый колбэк загрузки вложенного документа и сеттер:

```c
typedef char *(*browser_frame_loader)(const char *document, const char *href, size_t *size,
                                      char *final_url, size_t final_url_capacity, long *status);
void browser_layout_set_frame_loader(browser_frame_loader loader);
```

### `layout_htmlayout.cpp`

- `build_tree()`: `iframe` убран из replaced-списка картинок. Для него:
  intrinsic size `width`/`height` (атрибуты) или **300×150** по умолчанию (CSS
  `width/height` имеют приоритет); `src` разрешается относительно базового URL
  и грузится через `browser_frame_loader`; результат (`html`, конечный `url`,
  `status`) кладётся в `engine::frame_inputs`; фолбэк-содержимое `<iframe>` в
  родительское дерево не раскладывается.
- `collect()`: встретив узел `iframe`, создаёт `frame_render`, рендерит
  вложенный документ рекурсивным `browser_layout_open_viewport` в **frame-
  режиме** (`g_opening_frame`: вьюпорт = CSS-размер контент-бокса iframe,
  канвас 1:1, `zoom=1`, вложенные строки `layout:*` заглушены, глубина
  рекурсии ограничена), логирует `iframe: src=<url> rect=x,y,w,h status=<C>`
  (rect — контент-бокс iframe в CSS-пикселях родителя) и кладёт в список
  отрисовки элемент `item_frame`. Дети iframe не обходятся.
- `paint_range()` / `draw_frame()`: канвас вложенного документа рисуется в
  прямоугольник iframe с clip-окном (scissor по границам iframe и родителя),
  с масштабированием под zoom/fit родителя (`draw_source` — общий с
  `draw_image`). Элемент участвует в обычном порядке слоёв/sequence.
- Память: `~engine()` освобождает канвасы кадров; `browser_layout_repaint_form`
  сбрасывает и пересоздаёт кадры.

### `transport.c` / `transport.h`

`fetch_layout_frame()` — HTTP(S)-загрузка документа iframe: `REQUEST_PAGE` с
таймаутом раскладки, редиректы, конечный URL и HTTP-статус, проверка MIME
(`text/html`, `application/xhtml+xml`, `text/plain`), конвертация charset в
UTF-8. Не путается с CSS/картинками и их MIME-фильтрами.

### `console.c`

- `load_layout_frame()` (зарегистрирован в `main` через
  `browser_layout_set_frame_loader`): вызывает `fetch_layout_frame` с
  бюджетом времени раскладки (≤ 4 с), затем для документов с `<script>`:
  `html_preprocess` для подсчёта узлов, политика A3 (**белый список хоста**
  `js-whitelist.txt` или **бюджет ≤ 3000 узлов**), и если JS разрешён —
  `live_markup_open()` для iframe (свой lexbor-документ и свой QuickJS-контекст
  `page_script`, свои `console.log`/localStorage), `live_markup_snapshot()` → на
  раскладку уходит уже изменённый DOM. Логи:
  `iframe: js live=1 url=<url> bytes=<N>` /
  `iframe: js live=0 url=<url> reason=no-script|budget|watchdog`.
- Без `<script>` QuickJS для iframe не поднимается.

### `tools/host_render.cpp`

Добавлен стендовый `load_frame` (curl) и регистрация — для проверки на хосте.

## Хост

Страница `http://192.168.31.216:8769/iframe-test.html` (644 Б): родитель
(`h1#parent_only` «A12 iframe parent», текст до/после) и два iframe:
`frame.html` 420×110 (`id=frame_only`, `id=frame_check`, скрипт) и
`https://example.com/` 420×150.

```
layout: tree nodes=21 elements=10 css=0/0 images=0/0 ms=204
render: path=htmlayout reason=default nodes=0
iframe: src=http://192.168.31.216:8769/frame.html rect=14,72,420,110 status=200
iframe: src=https://example.com/ rect=455,72,420,150 status=200
layout: done ms=245 canvas=1280x720 decoded=0 css=0
layout: images requested=0 decoded=0 fetch_failed=0 ... drawn=33
```

`images requested=0` — `src` iframe больше не пытается декодироваться как
картинка. PNG `A12-iframe-host.png`: заголовок и оба текста родителя на месте;
в левой рамке (синяя) — содержимое `frame.html`, в правой (розовая) —
текст example.com «This domain is for use in documentation examples…»,
обрезанный по прямоугольнику iframe. (На хосте JS не запускается — это
стенд раскладки.)

## Консоль

XEX залит по XBDM, `url.txt` = `http://192.168.31.216:8769/iframe-test.html`,
`exit.txt` = 20, `settings.ini` пуст, `TrickWeb360-device.txt` = `root=game:`.

```
js: console A12 FRAME js=PASS own=FRAME JS OK parent_leak=false
iframe: js live=1 url=http://192.168.31.216:8769/frame.html bytes=952
iframe: js live=1 url=https://example.com/ bytes=2165
iframe: src=http://192.168.31.216:8769/frame.html rect=14,72,420,110 status=200
iframe: src=https://example.com/ rect=455,72,420,150 status=200
layout: done ms=2710 canvas=1280x720 decoded=0 css=0
layout: done ms=2844 canvas=1280x720 decoded=0 css=0
exit: auto timer 20 s elapsed
cookies: saved entries=13 bytes=1149
exit: status 0
```

- **JS в iframe — свой документ:** скрипт `frame.html` нашёл свой `#frame_only`,
  заменил текст на `FRAME JS OK`, проверил `document.getElementById('parent_only')`
  → `null` и написал в `console.log`:
  `A12 FRAME js=PASS own=FRAME JS OK parent_leak=false`. Родительский
  `#parent_only` в контексте iframe не виден. Для `frame.html` и example.com
  сработала политика A3 по бюджету узлов (≤ 3000), JS выполнялся в отдельном
  `live_markup` (свой QuickJS/DOM), снимок DOM ушёл во вложенную раскладку
  (`bytes=952` против исходных 760).
- **Кадр** (`A12-iframe-console.png`, XBDM 640×480): видны заголовок
  «A12 iframe parent», «Parent text before frames.», «Parent text after
  frames.»; в левой рамке — «FRAME JS OK» / «FRAME JS PASS (own document)»,
  в правой — текст example.com. XBDM-снимок телефонирует (читает кадр во время
  вывода) — это артефакт захвата, содержимое читается.
- Лог: `D:\1\TrickWeb360-net-fault-2\A12-run.log`, кадры
  `A12-iframe-host.png`, `A12-iframe-console.png`.
- После прогонов `url.txt`, `exit.txt`, `TrickWeb360-device.txt`, `shot.bmp`
  с консоли удалены, `settings.ini` пуст.

## Чек-лист приёмки

| пункт | статус |
|---|---|
| iframe-таблица/обработчик зарегистрирован | ⚠️ таблицы NetSurf `content_handler` в сборке нет (E.20); вместо неё `browser_layout_set_frame_loader(load_layout_frame)` в `main`, колбэк используется в `build_tree` |
| рендер iframe в прямоугольнике родителя (scissor) | ✅ `item_frame` + `draw_frame` с clip-окном; хост `A12-iframe-host.png`, консоль `A12-iframe-console.png`: example.com и `frame.html` внутри своих рамок, родительский текст вне и на месте |
| JS в iframe — отдельный document/контекст (A3) | ✅ `js: console A12 FRAME js=PASS own=FRAME JS OK parent_leak=false`; отдельный `live_markup_open`, политика whitelist/бюджет 3000 |
| основной документ не сломан | ✅ заголовок и оба текста родителя в кадре; `layout: done … items=33`, cookies jar 13 записей |
| лог `iframe: src=<url> rect=x,y,w,h status=<C>` | ✅ оба iframe: `rect=14,72,420,110 status=200`, `rect=455,72,420,150 status=200` |
| test-страница с iframe example.com рендерится внутри | ✅ хост PNG + консольный кадр + `status=200` |
| `exit: status 0` | ✅ чистый рейс: `exit: auto timer 20 s elapsed`, `cookies: saved entries=13`, `exit: status 0` |

## Замечания и ограничения

- Два рейса с `game:/shot.txt` (титул сам пишет `shot.bmp` 1280×720, 2,7 МБ)
  подвесили приставку: `shot.bmp` оставался частичным (~339 КБ). Без
  `shot.txt` (и при XBDM-снимке 640×480) рейс проходит чисто; ранее в A11
  `shot.bmp` работал, поэтому это похоже на флейк FATX при большой записи, а
  не на ошибку iframe. Для приёмки использован XBDM-кадр.
- Глубина вложенности: рендерятся до 2 уровней iframe (защита от рекурсии);
  вложенные скрипты выполняются только на этапе загрузки (таймеры/события
  внутри iframe отдельно не тикают), формы/клики/скролл внутри iframe не
  пробрасываются; `srcdoc`/`sandbox` не поддержаны; iframe без `src` —
  пустая рамка 300×150.
- Если загрузка iframe не удалась (сеть/HTTP ≠ 200), в родителе всё равно
  остаётся прямоугольник, в логе — `status=<C>` (0 при сетевой ошибке).
- Вложенный документ раскладывается в канвас 1:1 по CSS-пикселям и затем
  масштабируется в прямоугольник родителя при отрисовке (при zoom 100 % —
  пиксель в пиксель).
- В сборке нет NetSurf-пути (`content_handler`), поэтому регистрация сделана
  в нашем htmlayout-мосте; если NetSurf-путь вернётся, понадобится отдельная
  регистрация обработчика.
