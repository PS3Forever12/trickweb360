# Отчёт A9 — display:grid без пустого экрана (15.12.2026)

**Цель:** страницы с `display:grid` не ломаются; выбрать вариант из §D.1 и
обосновать; обычные страницы и M4-эффекты не затронуты.
**Итог:** выбран вариант **A**, сделано и проверено на хосте и консоли.

- Сборка: `TrickWeb360-a9.xex` (10 993 664 Б), SHA-256
  `06659a8e2f23d91c40780096a18ff65bccfa158b0848b8ea81f4cbda8c545190`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 209 страниц, digests match;
  **VSX=0**, VMX=1747.
- Хост: `P8 host compat OK`, `A4 DOM HOST OK`, `A8 STORAGE HOST OK` (регрессий нет).

## Решение: вариант A — htmlayout для grid

Главное уточнение по фактическому дереву: **в этой сборке отдельного
NetSurf-пути раскладки нет**. `XB360_LAYOUT_ENGINE=htmlayout`,
`NETSURF_BUILD_DIR` пуст, в `build.ninja` один `layout_htmlayout.cpp`
(lexbor DOM + htmlayout), библиотеки libcss / netsurf-layout не слинкованы
(это же зафиксировано в E.20: «libcss остался в L1-стенке»). Поэтому:

- «htmlayout-путь» — это и есть текущий рабочий путь (lexbor + htmlayout,
  в нём же M4: радиусы, градиенты, тени);
- «NetSurf-путь, как сейчас» для обычных страниц — это тот же текущий путь,
  он оставлен без изменений;
- вариант B (дописать Grid в NetSurf Layout) в этом дереве неприменим: нет
  самого NetSurf Layout в сборке; 2 500 строк C и второй движок не нужны;
- вариант A не добавляет второй движок в XEX (размер `a9` = `a8`: 10 993 664 Б)
  и даёт гарантию «без пустого экрана» без правки вендора.

### Что сделано (`gui-sources/native/layout_htmlayout.cpp`)

1. **Определение grid по вычисленному стилю до раскладки.**
   `count_grid_nodes()` вызывается сразу после `hl_document_resolve_styles_at`
   и до `hl_document_layout`: обходит дерево, для элементов читает
   `hl_node_style_fast(node, "display")`, считает `grid` и `inline-grid`;
   поддеревья `display:none` пропускает. Это именно computed style, поэтому
   учитываются `<style>`, `style=""`, внешние листы, `@media`, `var()` и
   shorthand — и не считаются grid-правила для скрытых узлов и печати.
2. **Лог пути.** `render: path=htmlayout reason=grid nodes=<N>` при N>0,
   `render: path=htmlayout reason=default nodes=0` для обычных страниц.
3. **Страховка от пустого экрана.** Если grid-страница после `collect` не дала
   ни одного элемента отрисовки (`items.empty()`), раскладка повторяется с
   block-fallback: добавляется `* { display: block !important; }`, заново
   разрешаются стили и раскладка, `collect` повторяется. Лог:
   `render: path=htmlayout reason=grid-fallback nodes=<N>` и
   `render: path=htmlayout reason=grid-fallback items=<M>`. Только если и после
   этого элементов нет — прежний путь «no paintable content».
4. M4-растр и сбор списка отрисовки не менялись.

## Хост

### Grid-страницы (16 фикстур, `D:\1\a9\` и `cases2\`, 1280×720)

`grid`, `area` (grid-template-areas), `autofit` (repeat(auto-fit,minmax)),
`template` (shorthand `grid-template:`), `nest` (вложенный grid), `center`
(place-items), `span` (grid-column/row span), `vars` (var()), `bootstrap`
(12 колонок, span 4/6/12), `minfunc`, `inctx` (absolute в grid), `flowcol`
(grid-auto-flow:column), `autofill`, `contents`, `inlinegrid`, `tablegrid` —
все рендерятся, лог `render: path=htmlayout reason=grid nodes=1` (у `nest`
`nodes=2`), `layout: done`, у всех `drawn>0`, PNG не пустые.

```
== grid
render: path=htmlayout reason=grid nodes=1
layout: extras rounded=6 gradients=0 shadows=0
layout: done ms=38 canvas=1280x720 decoded=0 css=1
== area
render: path=htmlayout reason=grid nodes=1
== autofit
render: path=htmlayout reason=grid nodes=1
```

### Обычные страницы: путь не изменился (PNG до/после совпадает)

| фикстура | лог | PNG sha256 до = после |
|---|---|---|
| `/root/m4.html` (M4) | `render: path=htmlayout reason=default nodes=0`, `extras rounded=5 gradients=5 shadows=4` | `81e27d3e8fc934504e6e77ef00b8f19f5dd0280ec559ef8cbaeb114290aee596` |
| `/root/pspx-root.html` | `reason=default` | `a05e25c7b47b8005a433f2d46b67ff599a3073adfd23641808d98938f56bd527` |
| `/root/mdn-pruned.html` | `reason=default` | `f53a6de0913f98f63e9a554eb87c30b990af8820dd48fe804ab730a85d3f9e48` |
| `plain.html` | `reason=default nodes=0` | — |

`hidden_grid.html` (grid только внутри `display:none` и в `@media print`) →
`render: path=htmlayout reason=default nodes=0` — скрытый grid не считается.

### Проверка страховки (rescue)

`rescue.html` (`<html style="display:grid">`, `<body style="display:none">`):

```
render: path=htmlayout reason=grid nodes=1
render: path=htmlayout reason=grid-fallback nodes=1
render: path=htmlayout reason=grid-fallback items=23
layout: done ms=38 canvas=1280x720 decoded=0 css=0
```

PNG `rescue.png` (sha256 `1c7ca6d4…`): «RESCUED CONTENT» и текст видны,
пустого экрана нет.

## Консоль

Тестовый стенд: `D:\1\a9\a9_server.py` на 8769, страницы `/a9-grid`,
`/a9-plain`, `/a9-area` и `rescue.html`; `url.txt` + `exit.txt=14`, конфиг
`TrickWeb360-device.txt` = `root=game:` (после прогонов файлы с консоли
удалены, первый запуск снова покажет выбор накопителя).

### Рейс 1 — простой grid (`/a9-grid`, 591 Б)

```
device: root=game: dir=game:/
site: downloaded t=2846363 bytes=591 status=200
js: policy nodes=14 enabled=1 reason=budget
render: path=htmlayout reason=grid nodes=1
layout: styles ms=5 boxes ms=2
layout: list items=42 height=238 ms=33 collect=0 fit=32 sort=0 ...
layout: extras rounded=6 gradients=0 shadows=0
layout: done ms=977 canvas=1280x720 decoded=0 css=1
layout: images requested=0 decoded=0 ... drawn=42 culled=0 bg=0
exit: auto timer 14 s elapsed
exit: status 0
```

Кадр XBDM `shot-grid2.png` (640×480) показывает «CSS Grid test» и карточки
One…Six в три колонки (XBDM-снимок телефонирует через кадр — артефакт захвата,
не страницы).

### Рейс 2 — обычная страница (`/a9-plain`, 268 Б)

```
render: path=htmlayout reason=default nodes=0
layout: extras rounded=0 gradients=0 shadows=0
layout: done ms=999 canvas=1280x720 decoded=0 css=1
exit: auto timer 14 s elapsed
exit: status 0
```

### Рейс 3 — grid с областями (`/a9-area`, 683 Б, `grid-template-areas`)

```
render: path=htmlayout reason=grid nodes=1
layout: extras rounded=0 gradients=0 shadows=0
layout: done ms=1044 canvas=1280x720 decoded=0 css=1
exit: auto timer 14 s elapsed
exit: status 0
```

Чистый кадр 1280×720 снят самой консолью (`game:/shot.txt` → `game:/shot.bmp`,
забран по XBDM): `D:\1\TrickWeb360-net-fault-2\A9-grid-console.png` — видны
HEADER, NAV, «Main content» и FOOTER по областям grid.

### Рейс 4 — страховка (`rescue.html`, 238 Б)

```
render: path=htmlayout reason=grid nodes=1
render: path=htmlayout reason=grid-fallback nodes=1
render: path=htmlayout reason=grid-fallback items=23
layout: done ms=1044 canvas=1280x720 decoded=0 css=0
exit: auto timer 14 s elapsed
exit: status 0
```

Логи рейсов: `A9-run-grid.log`, `A9-run-plain.log`, `A9-run-area.log`,
`A9-run-rescue.log` в `D:\1\TrickWeb360-net-fault-2\`.

## Чек-лист приёмки

| пункт | статус |
|---|---|
| css-grid-страница рендерится без пустого экрана | ✅ консоль: `/a9-grid` — `reason=grid nodes=1`, `drawn=42`, 3 колонки; `/a9-area` — кадр 1280×720 `A9-grid-console.png`; хост: 16 фикстур |
| обычная страница — путь как сейчас | ✅ `render: path=htmlayout reason=default nodes=0`; PNG m4/pspx/mdn до и после совпадают байт-в-байт |
| лог `render: path=htmlayout reason=grid` | ✅ во всех grid-рейсах (хост и консоль) |
| M4-эффекты не сломаны | ✅ `layout: extras rounded=5 gradients=5 shadows=4`, PNG m4 sha256 не изменился |
| `exit: status 0` | ✅ все 4 рейса |
| страховка от пустого экрана grid | ✅ `rescue.html`: `reason=grid-fallback items=23`, содержимое видно (хост и консоль) |

## Ограничения

- В сборке один движок раскладки (lexbor + htmlayout); «NetSurf-путь» из
  описания этапа в этом дереве отсутствует (E.20). Если он появится позже,
  точка ветвления уже есть: `count_grid_nodes()` → `reason=grid`.
- Grid в htmlayout частично: например, `minmax(min(100%,240px),1fr)` в
  `repeat(auto-fill, …)` разложен в одну колонку (несколько колонок не
  считаются) — контент виден, но это не полная поддержка вложенных функций.
  Это не пустой экран и не правится в рамках A9.
- Block-fallback (`* { display: block !important; }`) — аварийный, включается
  только при нуле элементов отрисовки у grid-страницы; семантика автора в
  этом случае приносится в жертву видимости содержимого.
- XBDM-скриншот 640×480 телефонирует при быстрой смене кадров; для чистых
  кадров используется `game:/shot.txt` → `game:/shot.bmp` (как в рейсе 3).
