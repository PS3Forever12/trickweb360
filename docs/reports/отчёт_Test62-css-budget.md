# TrickWeb360 — Test62-css-budget

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test62-css-budget/` (`latest` переключён)

```
default.xex   9 109 504 байт
sha256        a442c913e33c1fde30a0df14ed33991106f558313ddeaf888810d9ad9340e6db
reader.ttf    759 720 байт (57f73e11…, как в Test55..61)
XEX2, PowerPC big-endian, ELF entry 0x82788258, 165 verified image pages — digests match
```

## 1. Что показал лог Test61

| страница | HTML | узлов | parse ms | prefetch urls/stored | cache hits/misses | decoded | drawn | deadline | layout ms |
|---|---|---|---|---|---|---|---|---|---|
| wiki Xbox_360 | 1 116 991 | 8 374 | **11 642** | 31/25 | 26/21 | 42 | 7 | 0 | 13 169 |
| wiki E3 | 637 163 | 4 292 | **6 242** | 26/11 | 36/4 | 34 | 5 | 0 | 7 365 |
| habr articles | 332 278 | 2 445 | **9 942** | 71/14 | 20/20 | 23 | 0 | 10 | 10 086 |
| MDN flexbox | 311 409 | 5 174 | *не дошёл* | 30/17, blocked 13 | — | — | — | — | — |

Выводы:

1. **Время сидит в парсе, не в сети.** `render`+`canvas`+`paint` на всех страницах 1,5 с
   суммарно, а `parse` 6–12 с. Сетевых miss'ов всего 4–21 на страницу.
2. **Размер HTML не предсказывает время**: 332 КБ habr парсятся 9,9 с, а 637 КБ E3 — 6,2 с.
   Причина — CSS-цепочки. Замер тем же кодом на x86:
   ```
   habr: import_css calls=53 unique=48 ; load_image calls=37
   MDN : import_css calls=17 unique=17 ; load_image calls=0
   wiki: import_css calls=2  unique=2  ; load_image calls=26
   ```
   То есть litehtml на habr доходит до 53 вызовов `import_css` (цепочки `@import`), и до
   48 уникальных таблиц стилей. Мы применяем 6 — но и они дорогие.
3. **Гард по памяти из Test61 оказался неработающим**: консоль показывает `free=450MB`,
   поэтому `allowed` всегда упирается в потолок 2 МБ. Значит краш AMD (1,63 МБ) памятью не
   объясняется — моя гипотеза в Test61 не подтвердилась, честное признание. Нужен повтор
   именно этой страницы: теперь этапные логи покажут, на чём она падает.
4. **MDN не «висит»** — лог просто оборвался на `layout: begin` (пользователь нажал B и
   ушёл, `exit:` нет). Повторить с Test62.

## 2. Что добавлено в Test62

`layout_litehtml.cpp` — отдельный бюджет на CSS + пофайловый лог:

```cpp
const clock::time_point css_deadline = clock::now() + std::chrono::seconds(5);
size_t css_bytes = 0;
unsigned css_skipped = 0;
```

в `import_css()`:

- границы: **5 с суммарно** и **512 КБ суммарно** на все таблицы стилей (было только
  «не больше 6 файлов»);
- на каждый применённый CSS: `layout: css fetch=%u ms bytes=%zu total=%zu href=%s`;
- на неудачу: `layout: css failed fetch=%u ms bytes=%zu href=%s`;
- на границе бюджета: `layout: css budget hit applied=%u bytes=%zu, rest skipped` —
  ровно одна строка (иначе habr дал бы 47 повторов).

Что это даёт практически: MDN/habr больше не могут тянуть стили дольше 5 с, а в логе видно
сколько именно стоил каждый CSS и где упираемся в бюджет.

## 3. Что прислать после теста

Открой по порядку и пришли полный лог — важны новые строки:

```
layout: begin ... free=450MB allowed=2097152
layout: css fetch=... ms bytes=... total=... href=...
layout: css budget hit ...
layout: parse ms=...
layout: render ms=... canvas ms=... paint ms=...
layout: done ms=...
```

Отдельно повтори `https://en.wikipedia.org/wiki/AMD` — страница из краша. Теперь либо
увидим `layout: parse ms=…` (значит живая и медленная), либо лог оборвётся на конкретном
этапе (значим `parse`/`render`/`paint` — это уже другой диагноз).

## 4. Куда двигаться дальше (нужен твой выбор)

`parse` — это gumbo+litehtml на Xenon, его нельзя «оптимизировать» одним флагом. Реальные
ручки:

- **A. Жёстче по CSS:** применять 3 таблицы вместо 6 и 256 КБ вместо 512 КБ → habr/MDN
  станут быстрее примерно вдвое, но вёрстка будет проще (это две константы в
  `import_css`, меняется за минуту).
- **B. Приоритет CSS по размеру страницы:** на >300 КБ страницах брать только первые 2 CSS,
  на маленьких — все 6 (компромисс по качеству).
- **C. Оставить как есть** и принять 10–12 с на Wikipedia/habr, зато полная вёрстка.
- **D. Отдельная задача:** перемерить лимит памяти с реальными `free=` цифрами — потолок 2 МБ
  сейчас ничего не ограничивает, гард надо пересчитать (или убрать, раз память есть).

## 5. Состав и откат

В Test62 сохранено всё из Test56–61 (charset, url_sanitize, blocked-список, отдельные
бюджеты отрисовки, метрики картинок и `culled`, prefetch с батчами и прогретым CSS,
arm_deadline/hard_stop, DDG retry + цепочка провайдеров, клики при скрытом курсоре,
`href[0] != '#'`, gate-обход pspx, логовый гард по памяти).

Бэкапы:

```
layout_litehtml.cpp.bak-cssbudget-025252   (Test62)
layout_litehtml.cpp.bak-crashlog-023356    (Test61)
layout_litehtml.h.bak-crashlog-023356      (Test61)
console.c.bak-memguard-023356              (Test61)
transport.c.bak-gate-020529, console.c.bak-gate-stages-020629, gate.c/h  (Test60)
```
