# Отчёт Test75-wiki-crash-fix — найден и исправлен фатал-краш Wikipedia

**Дата:** 10.12.2026
**Релиз:** `/mnt/d/1/XB360-WEB-RELEASE/latest` → `Test75-wiki-crash-fix`
**default.xex:** sha256 `47a4187084bd57c16f8052398f88b47ad5192a195eed78f4abc4d734b1f098d9`, 211 страниц
**verify-xb360.py:** XEX2, PowerPC big-endian, «Header, import and image digests match»
**Инструкции:** VMX **4288** (AltiVec-JPEG на месте), VSX **0**

---

## 1. Корень: выход за границу кучи в `markup_css_sanitize`

### Как вели себя логи

Лог Test73 (`E:\XB360-WEB-Test40\default.log`) обрывался так:

```
layout: begin nodes=8367 html_bytes=774858 free=397MB allowed=48929792
layout: css fetch=218 ms bytes=207916 total=207916 href=…ext.visualEdit…   ← строка обрезана парсером лога
layout: css fetch=0 ms bytes=6782 total=214698 href=…modules=site.styles…  ← ПОСЛЕДНЯЯ СТРОКА
```

Ключевое: для wiki **нет ни одной** строки `layout: images requested=…` и нет `layout: parse ms=`.
Все декоды картинок происходят уже внутри `litehtml::document::createFromString`, значит до них дело
не дошло. **AltiVec-JPEG был невиновен с самого начала** — в момент падения не было декодировано ни
одного JPEG. Падение — между последней строкой `css fetch` и `parse ms`, то есть в фазе разбора CSS/HTML.

### Что нашёл ASan

Хост-стенд `/root/host_css.cpp` прогнал реальную страницу wiki (778 842 байт прунed-HTML) с **настоящим
wiki-CSS из лога** (207 916 байт, скачан по точному `load.php`-URL):

```
ERROR: AddressSanitizer: heap-buffer-overflow on address … READ of size 1
    #0 markup_css_sanitize  gui-sources/native/markup_prune.c:150
    #1 browser_layout::import_css  layout_litehtml.cpp:1021
    #2 litehtml::el_link::parse_attributes()
… is located 0 bytes after 207916-byte region [allocated by serve_css → malloc(size)]
```

### Механика бага

`markup_css_sanitize(css, length, …)` получал буфер **ровно `size` байт без завершающего нуля**
(загрузчик CSS отдаёт `malloc(size)` + `fread`, терминатора нет ни в хосте, ни в консоли) и вызывал
для поиска маркеров `strstr(css, …)`, который сканирует память **до NUL**, а не до `length`.

В Test71 было три таких скана (`@supports`, `@layer`, `--`). В Test73 добавился четвёртый:

```c
const char *marker4 = strstr(css, "@media print");
```

`"@media print"` в wiki-CSS встречается редко и ближе к концу файла, поэтому именно этот скан доходил
до конца блока и читал за его пределами. На x86 это выглядело безобидно (попадали в соседний кучный
блок), на Xenon — попадание в невыделенную область → **EXCEPTION/fatal**. Отсюда и «в 71 wiki открывалась,
в 73 — фатал при открытии», при том что в 71 был тот же риск в виде фоновой порчи памяти.

### Фикс

`gui-sources/native/markup_prune.c` (бэкап: `markup_prune.c.bak-cssnul-160800`):

```c
    const char *scan = css;
    char *terminated = NULL;
    if (!memchr(css, 0, length)) {      /* терминатор внутри length? memchr не выходит за границы */
        terminated = malloc(length + 1);
        if (!terminated) return NULL;
        memcpy(terminated, css, length);
        terminated[length] = 0;
        scan = terminated;
    }
    const char *marker  = strstr(scan, "@supports");
    const char *marker2 = strstr(scan, "@layer");
    const char *marker3 = strstr(scan, "--");
    const char *marker4 = strstr(scan, "@media print");
```

Важная деталь: проверка вида `if (css[length] != 0)` — это **ровно тот же выход за границу**; первый
вариант фикса именно на этом и попался. Использован `memchr(css, 0, length)`, который гарантированно
останавливается на `length`.

Решение сделано внутри санитайзера, а не «починили загрузчик», потому что так закрываются все вызовы
сразу и не зависит от того, кто и с каким буфером придёт в следующий раз.

## 2. Что ещё вошло в сборку

| # | Изменение | Статус |
|---|---|---|
| 1 | **Фикс NUL/strstr в `markup_css_sanitize`** | корневой фикс |
| 2 | Возврат **AltiVec libjpeg** (`WITH_SIMD=1`, `WITH_JPEG8=ON`, `JPEG_LIB_VERSION 80`) — после того как лог исключил его из подозреваемых | VMX в XEX снова 4288 (было 1486 в диагностике) |
| 3 | Трассы фаз: `layout: css sanitize begin`, `layout: parse begin stylesheets=… css_bytes=…`, `layout: image decode begin bytes=… url=…` | остаются и в следующих билдах |
| 4 | Стрип `@media print` в CSS-полифиллах | оставлен (он был лишь триггером, сам код корректен) |
| 5 | zlib-ng — по-прежнему generic | его VMX недостижим на bare-metal (runtime-детект через Linux `getauxval`) |

## 3. Диагностический Test74 (уже не нужен)

Промежуточная сборка `Test74-jpeg-generic-trace` (`8624392c3b1b…`, generic libjpeg + трассы)
остаётся в `D:\1\XB360-WEB-RELEASE\Test74-jpeg-generic-trace`. Она доказала, что краш не в SIMD,
но фикс содержит только Test75. Тестировать нужно **Test75**.

## 4. Проверки, сделанные до сборки

- **ASan/UBSan, отдельные CSS без терминатора** (`/root/css_unt`, буфер `malloc(size)` без `+1`):
  `wiki-site.css 6782 unchanged`, `wiki-exact.css 207916 → 157757`, `wiki.css 128315 → 121629`,
  `styles-global 25163 → 7940` — **ни одного репорта**, результаты совпадают с дофиксовыми.
- **ASan/UBSan, полный репро wiki** (HTML + реальный CSS через `import_css`):
  `parse ms=2168`, `render ms=251`, `stylesheets=2`, `result=OK`, чисто.
- **Структурная валидность вывода санитайзера**: `{}` 952/952, `()` 1582/1582, кавычки парные.
- **ABI libjpeg**: diff `jconfig.h` SIMD-vs-generic — только `WITH_SIMD`; `JPEG_LIB_VERSION` 80 с обеих сторон.
- `verify-xb360.py`: заголовки/импорт/образы совпадают, 211 страниц.

## 5. Что просим проверить на консоли

1. **Wikipedia** — `en.wikipedia.org/wiki/Xbox_360` (та же страница, что падала). Должна открыться.
2. **MDN** — осталась ли скорость (`layout: parse ms=` ~5–6 c).
3. Любая страница с JPEG-галереей (проверка AltiVec-JPEG на реальном железе): если обрыв лога будет на
   строке `layout: image decode begin url=….jpg` — это уже отдельная, SIMD-история, и трасса назовёт файл.
4. Приложить `default.log` целиком.

## 6. Откат

```bash
cd /root/xb360-web-src/XB360-WEB-SRC/gui-sources/native
cp -f markup_prune.c.bak-cssnul-160800 markup_prune.c
# generic-JPEG архив сохранён: xenon-libs/work/libjpeg-turbo/libjpeg.a.generic-74
# SIMD-архив:                        xenon-libs/work/libjpeg-turbo/libjpeg.a.bak-simd-74
```
