# TrickWeb360 — Test61-crashguard (разбор фатал-краша)

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test61-crashguard/` (`latest` переключён)

```
default.xex   9 109 504 байт
sha256        39b3365f0b8d15c0d9fd1e9cd3a4e8e51e0e8401716eb7a56d42227142a116d8
reader.ttf    759 720 байт (57f73e11…, как в Test55..60)
XEX2, PowerPC big-endian, ELF entry 0x82788128, 165 verified image pages — digests match
```

---

## 1. Где именно случился краш

Лог оборвался посреди строки — это и есть адрес падения:

```
29: html: prepass nodes=13118 images=57 lazy=0 srcset=49 css_links=1 bytes=1626427 rewritten=1
30: prefetch: urls=57 stored=33 incomplete=4 ... bytes=2066425
31: layout: begin nodes=13118 prepass_images=57 html_bytes=1626427      ← последняя строка
```

`layout: begin` пишется непосредственно перед `browser_layout_open_viewport()`, а
`layout: done` после неё не появился → **падение внутри парсинга/layout litehtml** на
`https://en.wikipedia.org/wiki/AMD` (1,63 МБ HTML, 13 118 узлов).

До этого, в том же сеансе, та же страница Xbox_360 (1,12 МБ) прошла, но уже на пределе:

```
layout: done ms=14429 decoded=42 ; site: metrics parse_ms=22850 layout_ms=14429
```

## 2. Причина: память, а не баг разбора

Прогнал ровно тот же код движка (тот же `layout_litehtml.cpp` + litehtml + gumbo) на x86 и
померил пик резидентной памяти:

| размер HTML | пик RSS | стоимость DOM | множитель |
|---|---|---|---|
| 200 КБ | 44,5 МБ | 32,8 МБ | ×164 |
| 400 КБ | 74,2 МБ | 62,6 МБ | ×156 |
| 700 КБ | 117,4 МБ | 105,8 МБ | ×151 |
| 1,00 МБ | 139,8 МБ | 128,2 МБ | ×128 |
| 1,12 МБ (wiki Xbox_360) | 151,5 МБ | 139,8 МБ | ×128 |
| 1,43 МБ | 178,7 МБ | 167,1 МБ | ×119 |
| **1,63 МБ (wiki AMD)** | **230,4 МБ** | **218,7 МБ** | ×138 |

gumbo+litehtml стоят ≈**×128** от размера HTML. Розничной Xbox 360 под тайтл отдаётся
порядка 192 МБ, из которых уже занято: XEX 9 МБ, canvas 3,2 МБ, декодированные картинки
(до 16 МБ), HTTP-кэш (8 МБ), TLS/курл. То есть 1,63 МБ странице нужно ~219 МБ — **физически
не помещается**: allocation падает внутрь gumbo/litehtml, где нет null-проверок → fatal crash.

На x86 та же страница разобралась за 0,9 с без ошибки, значит это не крах кода разбора, а
именно нехватка памяти на консоли.

**Моя вина в том, что это стало возможным:** в Test58 я поднял `page_limit` с 1 МБ до 2 МБ
(тогда это чинило Wikipedia-1,01 МБ, где препасс молча падал). Без этого лимита страница
отклонялась бы раньше.

## 3. Что сделано в Test61

### 3.1 Ограничитель графического рендера по свободной памяти (`console.c`)

```c
enum { LAYOUT_DOM_MULTIPLIER = 128 };        /* измерено выше */
static size_t layout_free_bytes(unsigned *megabytes);   /* MmQueryStatistics */
static size_t layout_allowed_bytes(size_t free_bytes);  /* минус 24 МБ резерва */
```

Перед open_viewport:

```c
memory_skipped = page.size > layout_allowed;
if (memory_skipped)
    xsdk_log_write("mem: skip graphics free=%uMB html=%zu allowed=%zu url=%s", ...);
```

Если не помещается — графика честно пропускается, показывается текстовый вид и первая
строка sucha:

```
Memory guard: page too large for graphics, text only.
```

Калькуляция (множитель 128, резерв 24 МБ):

| свободно RAM | разрешено HTML |
|---|---|
| 96 МБ | 576 КБ |
| 128 МБ | 832 КБ |
| 160 МБ | 1,09 МБ |
| 192 МБ | 1,31 МБ |
| ≥ 256 МБ | 2 МБ (потолок) |

Резерв 24 МБ = canvas 3,2 + картинки ≤16 + кэш 8 + запас на фрагментацию.

### 3.2 Поэтапный лог внутри layout (`layout_litehtml.cpp` + `layout_litehtml.h`)

Новый хук `browser_layout_set_logger()` (без зависимости от xsdk, чтобы файл собирался и на
x86), вызовы по этапам и по всем отказам:

```
layout: parse ms=824 bytes=1626427
layout: render ms=88
layout: canvas ms=0
layout: paint ms=3
layout: rejected bytes=%zu limit=%d        ← страница больше page_limit
layout: failed parse (no document)         ← gumbo не построил DOM (кончился memory)
layout: failed canvas alloc 1220 x 664     ← не удалось выделить canvas
layout: failed in paint
layout: failed with exception after %u ms
layout: failed font=reader.ttf
```

Проверено на host-сборке (AMD 1,63 МБ и wiki 1,12 МБ): этапы печатаются, путь падении —
всегда виден. `T browser_layout_set_logger` присутствует в ELF; все строки логов нашлись в
собранном бинарнике.

### 3.3 Калибровка в обычном логе

```
layout: begin nodes=13118 prepass_images=57 html_bytes=1626427 free=154MB allowed=1096KB
```

Эти `free=`/`allowed=` — то, чего мне не хватало: по первой же строке подберём множитель
точно под консоль, а не по x86-замерам.

## 4. Риски и что может бесить

- Если свободной памяти окажется меньше ~150 МБ, страницы уровня Wikipedia 1,1 МБ станут
  **текстовыми** (раньше рисовались за 14 с). Это осознанный обмен: текст вместо fatal crash.
  Скажи — ослаблю резерв/множитель, когда пришлёшь строку `layout: begin ... free=`.
- Множитель ×128 получен на x86-сборке litehtml/gumbo; распределитель Xbox может съедать
  больше или меньше. Первый `free=`/`allowed=` из консоли это уточнит.
- Если краш повторяется на странице **меньше** `allowed` — тогда это не память, и новые
  этапные строки укажут точный этап (parse/render/canvas/paint).

## 5. Что проверить

1. `https://en.wikipedia.org/wiki/AMD` — вместо фатала ждём одно из:
   - `mem: skip graphics free=…MB html=1626427 allowed=…` + текстовая страница, или
   - `layout: parse ms=… → render → canvas → paint → layout: done` (если памяти хватает).
2. `https://en.wikipedia.org/wiki/Xbox_360` — должна остаться графикой; пришли строку
   `layout: begin … free=` по обеим страницам.
3. `https://www.pspx.ru/forum/` — картинки и `decoded≈40 drawn≈20` (как в Test60).
4. Media → `av-test.mp4` → `video: dropped=0/240`, `yuv_path=gpu` (эталон не тронут).

## 6. Состав Test61

Всё из Test56–60 сохранено и проверено грепом (charset, url_sanitize, CURLSH locks, blocked,
image_budget, prepass rewritten, prefetch report, CACHE_SLOTS 160, arm_deadline + hard_stop,
prefetch 6000, CSS_PREFETCH_LIMIT 8, DDG retry, `href[0] != '#'`, клик при скрытом курсоре,
`culled=`, gate-обход pspx (`transport_gate_solve`, стадии mem/gate/rate/search)).

## 7. Откат

```
layout_litehtml.h.bak-crashlog-023356
layout_litehtml.cpp.bak-crashlog-023356
console.c.bak-memguard-023356
```

возврат: скопировать три файла поверх текущих и пересобрать (памятный лимит исчезнет,
краш вернётся).
