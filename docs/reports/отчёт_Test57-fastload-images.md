# TrickWeb360 — сборка Test57-fastload-images

Дата: 2026-12-10
Релиз: `D:\1\XB360-WEB-RELEASE\Test57-fastload-images`
`latest` переключён на этот релиз.

```
default.xex          9 093 120 байт
sha256               34c7f53aeef2e59b06d6ccec94a70523399aa2c3ae6c01987cf706f929ac1a7c
reader.ttf           759 720 байт
```

```
XEX2, PowerPC big-endian, Xbox PE, ELF entry 0x82785048, 165 verified image pages
Header, import and image digests match.
```

---

## Что показал твой лог `E:\XB360-WEB-Test40\default.log`

| Строка лога | Вывод |
|---|---|
| `prefetch: urls=9 ... entries=1` (DuckDuckGo) | 8 из 9 картинок prefetch **не смог скачать**, и layout потом запросил их ещё раз |
| `site: metrics parse_ms=24434 layout_ms=20469` (habr) | layout шёл ровно 20 с — это и есть «зависло», упёрлось в дедлайн |
| `site: resources images=11/41 css=6 cache_hits=1 cache_misses=16` | prefetch почти не прогрел кэш: 16 картинок качались синхронно внутри layout |
| `charset: windows-1251 -> utf-8 bytes=158817`, `prepass images=247`, `prefetch urls=61` | для pspx конвертация и prefetch отработали, сеть и MIME в порядке |
| `html: prepass nodes=5174 images=0` (MDN) и дальше ни `Graphics`, ни `metrics` | layout на MDN не завершился — страница встал/крашнулся внутри layout |
| `charset: windows-1251 -> utf-8`, `prepass nodes=119 images=1` (vk) | VK отдал JS-оболочку, реальной ленты в HTML нет |

Сам я дополнительно проверил pspx на host-сборке движка (тот же `layout_litehtml.cpp` + litehtml + stb, 61 картинка скачана с сервера):

```
image 1220x664 decoded=60 css=1
```

Отрендеренная картинка (`/root/pspx-render.png`) показывает шапку с маскотом, логотип Colex, Telegram, иконки PS5/PS4/PS3/Vita и **корректный русский текст**. То есть сам конвейер «charset → prepass → decode → draw» для pspx рабочий: значит на консоли теряются конкретные запросы/бюджет, и раньше это не было видно в логе.

## Что изменено в Test57

### 1. Прогрел кэш и не повторяю мёртвые запросы
`transport.c`

- Введён список заблокированных URL (32 слота, чистится на каждой странице). В него попадают все ресурсы, которые prefetch или layout не смог получить: не 200, бот-проверка, неподдерживаемый формат (AVIF/ICO), битое тело.
- `fetch_resource` перед сетевым запросом проверяет этот список и сразу возвращает NULL. Раньше каждая такая картинка качалась **два раза** — один раз в prefetch, второй раз синхронно внутри layout.
- `prefetch` тоже помечает неудачи и пропускает уже известные плохие URL.
- В логе появилось `blocked=N`.

### 2. Убраны 20-секундные зависания
- Дедлайн синхронных запросов внутри layout: `20 с → 8 с`.
- Дедлайн prefetch: `20 с → 12 с`.
- С учётом blocked-списка типичная страница теперь не может ждать один и тот же отказ повторно.

### 3. Раздельные бюджеты отрисовки
`layout_litehtml.cpp`

- Раньше фоновые картинки (`background`, градиенты, тайлы таблиц) и настоящие `<img>` тратили один `paint_budget = 4 кадра`. На vBulletin с кучей фонов контентные картинки просто не получали бюджет и не рисовались — это твой «картинки только по клику».
- Теперь `<img>` имеют собственный бюджет `16 кадров`, а повторы фонов — старый. Перерасход считается отдельно.

### 4. Клик по картинке больше не открывает саму картинку
- Раньше: если под курсором `<img>`, клик возвращал `src`.
- Теперь: поиск вверх по дереву до `<a href>`; картинка открывается только если она не внутри ссылки.

### 5. Полный набор метрик для любой страницы
Раньше `site: metrics` писался только для режима SITE. Теперь для каждой графической загрузки:

```
layout: begin nodes=1645 prepass_images=247 html_bytes=158949
layout: done ms=1830 canvas=1220x664 decoded=58 css=1
layout: images requested=61 decoded=58 fetch_failed=0 decode_failed=3 deadline=0 budget_skipped=0 drawn=58 draw_skipped=0
layout: cache hits=58 misses=3 entries=62 bytes=274090
```

### 6. Исправлена потенциальная гонка libcurl
- К `CURLSH` (cookie + DNS + соединения) добавлены `CURLSHOPT_LOCKFUNC/UNLOCKFUNC`. Без блокировок общий кэш соединений из двух потоков — это реальный источник зависаний.
- Стек потока навигации увеличен `256 КБ → 512 КБ`.

---

## Как читать новый лог

```
charset: windows-1251 -> utf-8 bytes=158817     ← кодировка распознана и конвертирована
html: prepass nodes=1645 images=247 bytes=...    ← что нашёл препасс
prefetch: urls=61 ... entries=96 blocked=3 bytes=274090
layout: done ms=... decoded=58                   ← сколько реально декодировано
layout: images requested=61 decoded=58 fetch_failed=0 decode_failed=3 deadline=0 budget_skipped=0 drawn=58 draw_skipped=0
```

Правила диагностики:

- `drawn` мал при большом `decoded` → конфликтующая отрисовка (смотри `draw_skipped`).
- `fetch_failed` большой → сеть/бот-защита, смотри `blocked`.
- `decode_failed` большой → формат, который мы не декодируем (AVIF/ICO) или битое тело.
- `deadline > 0` → всё ещё упираемся в 8 с, тогда нужен дисковый кэш.
- `layout: done` вовсе отсутствует → падение/зависание внутри layout (это случай MDN), нужен будет фрагмент HTML.

## Что осталось за рамками

- MDN: layout не завершается. Нужен сам HTML страницы, чтобы воспроизвести на host-сборке.
- VK работает только через JS — в статическом HTML одной картинки нет.
- Дискового HTTP-кэша с `Cache-Control`/`ETag` по-прежнему нет.

## Проверка

1. `default.xex` из `Test57-fastload-images`.
2. Открыть `pspx.ru`, затем любую страницу с картинками.
3. Прислать строки `prefetch:`, `layout: done`, `layout: images`, `layout: cache`.
