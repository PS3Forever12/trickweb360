# TrickWeb360 — Test65-links: клик по ссылке снова открывает сайт

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test65-links/` (`latest` переключён)

```
default.xex   9 113 600 байт
sha256        37b937ed02bf3b87226f648a6eb28ee9b16c7602e0d9afb8ce55b680908143b2
reader.ttf    + web-bold / web-italic / web-bolditalic / web-mono
XEX2, PowerPC big-endian, 165 verified image pages — digests match
```

## Что случилось после Test63

В Test63 нажатие A при промахе по ссылке открывало панель **PAGE LINKS**. На Xbox курсор
попадает в мелкую текстовую ссылку не пиксель-в-пиксель, поэтому промах срабатывал почти
каждый раз: жмёшь на сайт — вылезает список ссылок вместо перехода. Это видно в логе:

```
input: A page pointer=1 aimed=1 at=717,401 panel=0
click: A missed at 724,279 -> links count=11
```

## Что изменено

Бэкапы: `console.c.bak-linkhit-103822`, `layout_litehtml.cpp.bak-linkhit-103822`.

1. **Клик стал «терпимым»** (`browser_layout_click_target`): сначала проверяется точная точка,
   затем сетка смещений ±6, ±12, ±20 px. Переход срабатывает, если рядом есть `<a href>`.
   Это чинит именно мелкие текстовые ссылки и картинки-ссылки.
2. **A больше не открывает PAGE LINKS при промахе.** Вместо панели — подсказка внизу на 2,5 с:
   `No link here. Right stick aims, Start opens links.`
3. **Список ссылок остался на Start** (и в меню Y → Page links) — как обещает строка внизу.
4. В логе остались строки для диагностики:
   `click: A missed at x,y links=N`, `click: A has no target (aimed=…) links=N`,
   `click: A followed the link under the last cursor`.

## Как пользоваться

| действие | результат |
|---|---|
| A на ссылке (даже с промахом до ~20 px) | переход на сайт |
| A в пустом месте | подсказка, панель не открывается |
| **Start** | PAGE LINKS |
| **Y** | меню браузера |
| B | назад |

## Откат

```
console.c.bak-linkhit-103822           → console.c
layout_litehtml.cpp.bak-linkhit-103822 → layout_litehtml.cpp
```
