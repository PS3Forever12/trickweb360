# Отчёт A4 — DOM API для сайтов и форм (15.12.2026)

**Цель:** DOM API покрывает то, что реально используют сайты (pspx, habr, формы);
новые строки `js: dom call=<name> count=<N>`.
**Итог:** сделано, проверено на хосте и консоли.

- Сборка: `TrickWeb360-a4.xex`, SHA-256 `18a67f27db972cccecc036d8e715b7818db726dd5b5808db758c4cd2816f1fe4`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 209 страниц, digests match; **VSX=0**, VMX=1745.
- Коммиты: `288c904` (document.forms), `4f7378a` (getBoundingClientRect, innerHTML без
  `data-xbw-node`, счётчики), `a577fe2` (фикстура `a4-dom.html`, `tools/host_a4_dom.c`),
  плюс этот отчёт.

## Что уже было в P8-шиме и проверено заново

Пункты 1–7, 10 (кроме добавленного ниже) и `document.body/head/title/documentElement`
уже были реализованы в P8 (`page_dom_bootstrap.h`, `page_dom.inc`, setup строки
`page_script.c`): `innerHTML` get/set через libhubbub-фрагменты, `querySelector(All)`
на элементе, `classList`, `dataset`, `get/set/removeAttribute`, `createElement/TextNode`,
`appendChild/removeChild/insertBefore/replaceChild`, `style.color/setProperty/getPropertyValue`,
`closest/matches`. Семантика не переписывалась — только дополнения.

## Что добавлено

### п.1 `innerHTML` get — без служебных атрибутов

Сериализация поддерева включала наш внутренний `data-xbw-node` у дочерних узлов
(из-за этого `el.innerHTML === '<b>hi</b>'` не выполнялось). Теперь `dom_inner_html`
на время сериализации снимает `data-xbw-node` с поддерева и возвращает обратно
(`dom_strip_serials`/`dom_restore_serials`, `page_dom.inc`).

### п.8 `element.getBoundingClientRect()`

- `layout_htmlayout.cpp`: `browser_layout_export_rects()` обходит дерево раскладки
  и для элементов с `data-xbw-node` отдаёт border-box (content + padding + border)
  в CSS-пикселях документа.
- `page_script.c/h`: таблица `serial → x,y,w,h` (до 8192) + scroll последнего layout;
  `browser_script_rects_begin/add`.
- `console.c`: `snapshot_layout()` после каждого layout заполняет таблицу
  (`layout_rect_emit`).
- `page_dom.inc`: операция `TREE_RECT` (22) по `data-xbw-node` отдаёт `[x, y-scroll, w, h]`.
- JS: `getBoundingClientRect()` возвращает объект `{x,y,width,height,top,left,right,bottom,toJSON}`.
  До первого layout (во время начальных скриптов) и для отсоединённых узлов — нули.

### п.9 `document.forms`

`document.forms`: снимок всех `<form>` (item/namedItem, доступ по `forms[name]`
через Proxy — как у `form.elements`).

### Счётчики DOM API и лог

JS-шим считает вызовы публичных API (`countObject`: document/element методы и
геттеры, `classList`, `style`, атрибуты; `dataset` — в трапах Proxy;
`innerHTML` — в геттере/сеттере). Считаются внешние вызовы (вложенные внутренние
вызовы шима не задваивают счётчик). При закрытии live-страницы или конце
не-live контекста печатаются строки:

```
js: dom call=<name> count=<N>
```

## Хост

Стенд `host_p8_compat` + новый `tools/host_a4_dom.c` (live_markup + тики таймеров,
фикстура `tools/fixtures/p8/a4-dom.html`):

- `host_p8_compat`: `PASS 16/16`, `P8 host compat OK` (регрессия P8 цела).
- `host_a4_dom`: `PASS 20/20`, `A4 DOM HOST OK` — innerHTML get/set, classList
  add/toggle/remove/contains, dataset get/set/delete, querySelector(All) на элементе,
  createElement/createTextNode/appendChild/insertBefore/replaceChild/removeChild,
  style.color/setProperty/getPropertyValue, атрибуты, closest/matches,
  document.forms/body/head/title, getBoundingClientRect.
- В логе хоста — строки `js: dom call=innerHTML count=3`, `getElementById`, `classList.add`,
  `dataset.set`, `querySelectorAll`, `forms`, `getBoundingClientRect` и т.д.
  (`RECT 0x0` на хосте ожидаемо: в host-стенде нет layout-прохода).

## Консоль (XBDM, сборка `18a67f27…`)

### Тестовая страница `a4-dom.html`

- `js: policy nodes=14 enabled=1 reason=budget`
- `js: run live=1 scripts=1 ran=1 mutated=1 ms=99`
- кадр (`E:\TrickWeb360-net-fault-2\A4-test-shot.png`): сверху
  **`RECT 1264x19 at 8,24 20/20`** — getBoundingClientRect после layout даёт
  реальную геометрию блока; все 20 проверок PASS.
- В конце лога: `js: dom call=getElementById count=8`, `innerHTML count=3`,
  `classList.add count=1`, `classList.toggle count=1`, `classList.remove count=1`,
  `classList.contains count=3`, `dataset.set count=2`, `dataset.get count=3`,
  `dataset.delete count=1`, `getAttribute count=14`, `setAttribute count=3`,
  `removeAttribute count=2`, `hasAttribute count=2`, `querySelectorAll count=4`,
  `querySelector count=1`, `createElement count=2`, `createTextNode count=1`,
  `appendChild/insertBefore/replaceChild/removeChild count=1`,
  `style.setProperty count=2`, `style.getPropertyValue count=2`, `closest count=1`,
  `matches count=2`, `forms count=5`, `body/head/title count=2/1/1`,
  `getBoundingClientRect count=2`, `exit: status 0`.

### pspx.ru/forum

```
site: downloaded bytes=148989 status=200
js: policy nodes=1621 enabled=1 reason=budget
js: run live=1 scripts=4 ran=4 mutated=0 ms=79
layout: done ms=2209 canvas=1280x720
exit: status 0
```

Страница открылась с живым DOM; 4 инлайновых скрипта выполнились без ошибок
(объявления переменных/функций `mouseover/mousemove`, `vBulletin_init`).
Строк `js: dom call` нет — при загрузке эти скрипты DOM-API не вызывают;
обработчики (`onmouseover`, `onclick`) срабатывают по событиям live-DOM
(механизм click/валидация форм проверен в P8/L2 и хост-тестах).

### habr.com/ru

```
site: downloaded bytes=335327 status=200
js: policy nodes=2510 enabled=1 reason=budget
js: run live=0 scripts=0 ran=0 mutated=0 ms=0
layout: done ms=17344 canvas=1280x720
exit: status 0
```

Страница не падает (`exit: status 0`), политика включила JS по бюджету узлов;
скриптов, подлежащих запуску (без `integrity`/в лимитах), на странице 0 —
`live=0`. `classList` подтверждён на хосте и тестовой странице на консоли.

### Чек-лист приёмки

| пункт | статус |
|---|---|
| тест-страница: innerHTML, classList.add, dataset.foo='1', querySelectorAll('.item').length | ✅ хост PASS 20/20 + консоль 20/20 (кадр) |
| pspx.ru: JS по политике A3, страница открывается, JS live=1 scripts=4 ran=4 | ✅ (клики по кнопкам XBDM не эмулирует — проверен live-механизм событий) |
| habr.com: не падает, exit status 0 | ✅ |
| `exit: status 0`, новые строки `js: dom call=<name> count=<N>` в конце | ✅ |
| VSX=0, verify-xb360 зелёный, запретные файлы не тронуты | ✅ (`renderer_lexbor.c`, `video_*`, `audio_*`, `deps/h264bsd` не менялись) |

## Ограничения

- `getBoundingClientRect` использует геометрию последнего завершённого layout
  (обновляется в `snapshot_layout` после каждого тика/события); во время самых
  первых скриптов до layout — нули. Текст-узлы и отсоединённые узлы — нули.
- Геометрия одна на активную live-страницу (переключение вкладок её обновит при
  следующем layout вкладки).
- Белый список/политика A3 и watchdog не менялись.
