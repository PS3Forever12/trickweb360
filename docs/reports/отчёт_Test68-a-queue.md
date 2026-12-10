# TrickWeb360 — Test68-a-queue: A «умирала» после выхода с тяжёлого сайта

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test68-a-queue/` (`latest` переключён)

```
default.xex   11 354 112 байт
sha256        b200179dfdd73116b3818d395a44cfe73f365ecaae2f8d59fb6bf78f042492f3
XEX2, PowerPC big-endian, 211 проверенных страниц — digests match
включает всё из Test65/66/67 (терпимый клик, PlutoSVG, WOFF2, HarfBuzz, zlib-ng, QuickJS-NG 0.18)
```

## 1. Что видно в твоём логе (90 строк)

```
site: open https://developer.mozilla.org/…/CSS_Flexible_Box_Layout
html: prepass nodes=5182 … bytes=311915
layout: begin … free=357MB allowed=2097152
layout: css fetch=516 ms … (ещё 5 строк css fetch)
input: B cancels the running navigation      ← ты нажал B
site: mode=native
input: B in browser -> site                  ← вышел на экран сайтов
… и дальше тишина
```

Тишина — это и есть баг. Разбор по коду:

1. Рабочий поток в этот момент был **внутри parse'а** (`layout: parse ms=` для MDN = 12,5 с,
   для Wikipedia Dolby_Digital = 6,9 с). `createFromString()` у litehtml/gumbo прервать нельзя —
   флаг `nav->cancel` проверяется только после download / до layout / после layout.
2. Значит `working` оставался `true` ещё ~10 с после нажатия B.
3. A на экране сайтов (и на home/media/search) была написана как
   `if ((pressed & INPUT_GAMEPAD_A) && !working)` — без `else`. То есть при `working == true`
   нажатие **не обрабатывалось вообще и ничего не писало в лог**. Внешне — «кнопка A перестала
   работать», при этом B и D-pad продолжали работать.

Проверено по всем строкам лога: после `input: B in browser -> site` нет ни одной строки
`site: open …` — то есть A нажималась, но в обработчик не попадала.

## 2. Что сделано в Test68

Бэкап: `console.c.bak-queued-a-111641`.

| # | изменение | что это даёт на консоли |
|---|---|---|
| 1 | A на экране сайтов/медии во время загрузки **ставит выбор в очередь** | `input: A queued while loading (site) url=…`; как только поток освобождается — `input: queued navigation starts url=…` и страница открывается сама |
| 2 | A на home и в поиске больше не блокируется загрузкой | экраны и клавиатура открываются мгновенно (навигацию по экранам загрузка не трогает) |
| 3 | A на самой странице во время загрузки даёт подсказку | `input: A ignored while loading url=…` + строка `Loading…  B cancels` внизу |
| 4 | Статус-строка на non-browser экранах | `Loading: <url>  (B cancels, A queues)` / `Queued: <url>  (opens when the current load stops)` — теперь видно, что кнопка жива, а поток занят |
| 5 | Отмена по B теперь обрывает и **сетевые запросы layout'а** (новый флаг `layout_abort` в `load_layout_style`/`load_layout_image`) | после B поток выходит за ~1 с вместо 8 CSS + десятков картинок, то есть A возвращается почти сразу |

## 3. Что осталось честной границей

- `parse` gumbo (6–13 с на MDN/Wikipedia) прервать нельзя без изменения litehtml — это
  12-секундное окно остаётся, но теперь оно **видимо** (статус-строка) и A не молчит: выбор
  встаёт в очередь.
- Реальное лечение этого окна — скорость парса (кэш глифов, prune DOM, limits) — это Test71
  из `стратегия_развития_браузера.md`.

## 4. Как проверить

1. Открой MDN (`CSS_Flexible_Box_Layout`), дождись `layout: begin`, нажми **B** → выйдешь на
   экран сайтов, внизу будет `Loading: … (B cancels, A queues)`.
2. Через секунду нажми **A** на любом сайте → в логе `input: A queued while loading (site) url=…`,
   внизу `Queued: …`; как только старый парс дойдёт до конца — `input: queued navigation starts`
   и страница откроется без повторного нажатия.
3. Повтори то же на **home** — A должна переключить экран сразу.

## 5. Откат

```
console.c.bak-queued-a-111641   → console.c  (и пересобрать)
```
