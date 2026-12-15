# Отчёт A11 — CSS `var(--x)` и `@media` (15.12.2026)

**Цель:** `var(--name, fallback)` с наследованием от родителя и `@media`
(`min-width`/`max-width`, `orientation`, `prefers-color-scheme`) работают,
чтобы современные сайты не ломались; в логе `layout: vars=<N> media=<M>
applied=<K>`.
**Итог:** сделано, проверено на хосте и консоли.

- Сборка: `TrickWeb360-a11.xex` (11 083 776 Б), SHA-256
  `ef7e3a868f6ea5b5249ceef48f4d06d7f3553665ce179cacbf4f8d84a92f7671`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 211 страниц, digests match;
  **VSX=0**, VMX=1748.
- Хост: `P8 host compat OK`, `A4 DOM HOST OK`, `A8 STORAGE HOST OK`.

## Движок и объём работы

Как и в A9, в этой сборке один CSS-движок — **htmlayout** (libcss остался в
L1-стенке, E.20; `XB360_LAYOUT_ENGINE=htmlayout`). htmlayout уже умеет и
custom properties, и `@media`:

- `src/css/cascade_resolve.cpp` — `--name: value`, подстановка `var(--name)` и
  `var(--name, fallback)`, вложенные `var()` в fallback, наследование
  custom properties от родителя, подстановка в сокращённые свойства;
- `src/css/media_query.cpp` — `@media`: `min-width`/`max-width`,
  `min-height`/`max-height`, `width`/`height`, `orientation`,
  `prefers-color-scheme`, `resolution`/`-webkit-device-pixel-ratio`,
  range-синтаксис, списки через запятую, `and`/`not`, типы `screen`/`print`/
  `all`; контекст — `screen`, `light`, 1.0 dppx, viewport = размер страницы.

Поэтому расширять/форкать парсер (п. 3 промта) не потребовалось: обе
возможности в движке есть. Работа A11 — проверить их на фикстурах (хост и
консоль) и добавить счётчики/строку журнала.

## Что сделано (`gui-sources/native/layout_htmlayout.cpp`)

1. **Сбор `style=""`.** В `build_tree()` значения атрибута `style` (до 1 МиБ)
   дополнительно копятся в `engine::inline_css` — для счётчика.
2. **`scan_css_features()`** обходит авторский CSS документа: `css_texts`
   (`<style>`, внешние `<link rel=stylesheet>`, в т.ч. обёрнутые в `@media`
   из атрибута `media`), затем `inline_css`; комментарии `/* … */`
   пропускаются.
   - `vars` — число вхождений `var(` (ссылок на custom properties);
   - `media` — число блоков `@media`;
   - `applied` — сколько условий `@media` истинны для данного вьюпорта
     (минимальная оценка: `min/max-width`, `min/max-height`, `width/height`,
     `orientation`, `prefers-color-scheme` (в сборке всегда `light`),
     `resolution`, `screen`/`print`/`all`, `and`/`not`/запятые, простая
     range-форма `width >= Npx`).
3. **Лог.** Сразу после `layout: css loaded=…` и до `resolve_styles_at`:
   `layout: vars=<N> media=<M> applied=<K>`.
4. Сама раскладка, `collect` и M4-растр не менялись.

## Хост (`D:\1\a11\`, `host-render`, 1280×720)

### `var()` против эталона (побайтовое совпадение PNG)

`vars.html` — `:root { --c: red; --bg: #eef2ff; --pad: 12px;
--border: 2px solid var(--c); }`, `color: var(--c)`, `padding: var(--pad)`,
`border: var(--border)`, `var(--missing, #0a7a3c)`, наследование
`.inherit-parent { --local: #a85500 }` → `.inherit-child { color:
var(--local) }`.

`ref.html` — тот же HTML и те же правила, но с литеральными значениями
(`red`, `#eef2ff`, `12px`, `2px solid red`, `#0a7a3c`, `#a85500`).

```
== vars 1280x720
layout: css loaded=1 skipped=0 bytes=460
layout: vars=7 media=0 applied=0
render: path=htmlayout reason=default nodes=0
layout: done ms=40 canvas=1280x720 decoded=0 css=1
== ref 1280x720
layout: css loaded=1 skipped=0 bytes=330
layout: vars=0 media=0 applied=0
layout: done ms=36 canvas=1280x720 decoded=0 css=1
6812a5dfd2413872506979982d143dbb0a2c265b53bf2e4ff44dccb0137752b5  vars.png
6812a5dfd2413872506979982d143dbb0a2c265b53bf2e4ff44dccb0137752b5  ref.png
```

PNG совпал байт-в-байт; на кадре `A11-vars-host.png` — красный текст через
`var(--c)`, рамка/отступы из переменных, зелёный fallback, коричневый
наследованный цвет.

### `@media` (`media.html`)

Правила: `@media (min-width: 1000px) { .m { color: #008000 } }`,
`@media (max-width: 500px) { .m { color: #c00000 } }`,
`@media (orientation: landscape) { .o { background: #dbeafe } }`,
`@media (prefers-color-scheme: light) { .l { color: #0040c0 } }`,
`@media (prefers-color-scheme: dark) { .l { color: #fff; background: #000 } }`.

| viewport | лог | `h1.m` | что применилось |
|---|---|---|---|
| 1280×720 | `layout: vars=0 media=5 applied=3` | зелёный (`#008000`) | min-width 1000 ✓, landscape ✓, light ✓; max-width 500 ✗, dark ✗ |
| 800×600 | `layout: vars=0 media=5 applied=2` | чёрный (`#111111`) | landscape ✓, light ✓; min-width 1000 ✗, max-width 500 ✗, dark ✗ |
| 400×300 | `layout: vars=0 media=5 applied=3` | красный (`#c00000`) | max-width 500 ✓, landscape ✓, light ✓; min-width 1000 ✗, dark ✗ |

PNG: `A11-media-1280.png`, `A11-media-800.png`, `A11-media-400.png`.

### Обычные страницы (регрессий нет)

`layout: vars=0 media=0 applied=0`; PNG совпадают с эталоном A9 байт-в-байт:
`m4.html` `81e27d3e…` (`extras rounded=5 gradients=5 shadows=4`),
`pspx-root.html` `a05e25c7…`, `mdn-pruned.html` `f53a6de0…`.

## Консоль

Тестовые страницы отдавались `D:\1\a9\a9_server.py` (8769): `vars11.html`,
`ref11.html`, `media11.html`; `settings.ini` пустой (без прокси),
`TrickWeb360-device.txt` = `root=game:`; кадры сняты самой консолью через
`game:/shot.txt` → `game:/shot.bmp` (1280×720, 2 764 854 Б).

### `vars11.html`

```
site: downloaded t=7731097 bytes=843 status=200
layout: css loaded=1 skipped=0 bytes=460
layout: vars=7 media=0 applied=0
render: path=htmlayout reason=default nodes=0
layout: done ms=1055 canvas=1280x720 decoded=0 css=1
exit: auto timer 14 s elapsed
exit: status 0
```

Кадр `A11-vars-console.png`: красный заголовок и текст, рамка/отступы из
переменных, зелёный fallback, коричневый наследованный цвет.

### `ref11.html` (эталон без `var()`)

```
layout: vars=0 media=0 applied=0
layout: done ms=1055 canvas=1280x720 decoded=0 css=1
exit: status 0
```

BMP-кадры `vars` и `ref` на консоли **идентичны байт-в-байт**:
SHA-256 `15337CFEB0384614115F1833279F9FF2B44B3F81775EB8C901F2C0905459061C`
у обоих.

### `media11.html` (viewer 1280×720)

```
site: downloaded t=501612 bytes=775 status=200
layout: css loaded=1 skipped=0 bytes=539
layout: vars=0 media=5 applied=3
render: path=htmlayout reason=default nodes=0
layout: done ms=999 canvas=1280x720 decoded=0 css=1
exit: auto timer 14 s elapsed
exit: status 0
```

Кадр `A11-media-console.png`: «Media queries» зелёный (`min-width: 1000px`
применён), полоса `orientation: landscape` светло-синяя, текст
`prefers-color-scheme` синий (light; тёмная тема не применена), красного
заголовка от `max-width: 500px` нет.

Логи рейсов: `A11-run-vars.log`, `A11-run-ref.log`, `A11-run-media.log`,
кадры `A11-*-console.png` / `A11-*-host.png` — в
`D:\1\TrickWeb360-net-fault-2\`. После прогонов `url.txt`, `exit.txt`,
`shot.txt`, `TrickWeb360-device.txt` и `shot.bmp` с консоли удалены,
`settings.ini` пуст.

## Чек-лист приёмки

| пункт | статус |
|---|---|
| custom properties: `--name: value`, `var(--name, fallback)`, наследование от родителя | ✅ `vars=7`, кадр: `--c`, `--pad`, `--border` (вложенный `var()`), fallback `#0a7a3c`, `--local` от `.inherit-parent` |
| `:root { --c: red }` → `color: var(--c)` → PNG совпадает с эталоном | ✅ хост: `6812a5df…` = `6812a5df…`; консоль: BMP sha256 `15337CFE…` у vars и ref одинаков |
| `@media (min-width: 1000px)` применяется | ✅ 1280×720: зелёный `#008000`, `applied=3` |
| `@media (max-width: 500px)` не применяется (1280×720) | ✅ красного нет; при 400×300 правило применяется (красный), при 800×600 — нет (чёрный) |
| `orientation`, `prefers-color-scheme` | ✅ landscape ✓/light ✓/dark ✗ (`applied=3` из 5) |
| лог `layout: vars=<N> media=<M> applied=<K>` | ✅ хост и консоль |
| расширение парсера не нужно | ✅ возможности уже в htmlayout; libcss в сборке нет (E.20) |
| `exit: status 0` | ✅ рейсы vars, ref, media |

## Замечания и ограничения

- Первый запуск `vars11.html` на консоли оборвался: лог закончился на
  `js: run live=0 scripts=0`, приставка ушла из сети (известная
  нестабильность; после «выключил/включил» оба повторных рейса `vars11` и
  `ref11`, затем `media11` прошли с `exit: status 0`; воспроизвести обрыв не
  удалось).
- `applied` считается собственной минимальной оценкой условий (перечислены
  выше) для лога; саму раскладку и применение `@media`/`var()` делает
  htmlayout. Экзотические условия (`prefers-reduced-motion`, `hover`,
  `pointer`, вложенные комбинации `not`/`and`) в счётчик могут не попасть
  или считаться неточно — на рендер это не влияет.
- `prefers-color-scheme` в сборке всегда `light` (тёмной темы в браузере
  нет) — `dark`-блоки не применяются, что и видно в `media11.html`.
- В сборке один CSS-движок (lexbor + htmlayout); путь на libcss/NetSurf
  отсутствует (E.20), поэтому «расширять парсер libcss» не требовалось.
