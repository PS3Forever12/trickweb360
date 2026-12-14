# Отчёт A2 — типизированный ComputedStyle (14.12.2026)

**Цель:** убрать `map<string,string>` из `ComputedStyle`, заменить на typed-массив.
**Итог:** ШАГ 1 (display) выполнен, гейт не пройден → **откат** по правилу задачи
(«стили не упали на ≥5 %»). Запись в `DEFECTS.md`.

## Что сделано (ШАГ 1, display)

- `deps/htmlayout/src/css/cascade.h`: `enum class Display : uint8_t` +
  `parseDisplayValue(std::string_view)` + поле `Display display = Display::Inline`
  в `ComputedStyle`.
- `deps/htmlayout/src/css/cascade_resolve.cpp`: поле заполняется после
  `blockify()` в `Cascade::resolveMatched()` и `Cascade::resolvePseudo()` из
  computed-строки `"display"`.
- C API (`include/htmlayout/htmlayout_c.h`, `src/c_api/htmlayout_c.cpp`):
  `typedef enum hl_display` + `int hl_node_display(const hl_node*)`.
- `gui-sources/native/layout_htmlayout.cpp`: чтения display заменены на
  `hl_node_display()` (пропуск `display:none` в `collect`, выбор фона `body`,
  debug-блок) — 2 горячих чтения + 1 отладочное.

## Замер на хосте

Фикстура: `en.wikipedia.org/wiki/Xbox_360` (сохранённый HTML 1 010 853 байт,
sha256 `01568b4b…`), base URL `https://en.wikipedia.org/wiki/Xbox_360`,
1280×720, `build-host-render/host-render` (x86_64, тот же код, что в XEX).

| прогон | PNG sha256 | `styles ms` | match | build | `boxes ms` | tree |
|---|---|---:|---:|---:|---:|---:|
| база (до правки) | `7fcfef9b…` | 304 | 199 | 85 | 457 | 435 |
| база (после отката, та же сборка) | `7fcfef9b…` | 318 | 207 | 89 | 469 | 444 |
| **ШАГ 1 (display typed)** | `7fcfef9b…` | **310** | 202 | 87 | 433 | 413 |

- **PNG совпал побайтово** (`7fcfef9b…` = эталон) — геометрия/растр не задеты.
- **styles:** 304–318 мс (два замера базы) → 310 мс. Разница в пределах шума,
  −0…−2,5 %, **< 5 %**. Заметного падения нет.
- boxes: 433 против 457/469 — тоже шум (−5…−8 %), не связано с display
  (внутри движка чтения `Prop::Display` остались через `styleVal`).

## Гейт

| условие | результат |
|---|---|
| PNG совпал с эталоном | ✅ байт-в-байт |
| styles упал ≥ 5 % | ❌ 304–318 → 310 (шум, < 5 %) |

**Решение: откат.** Вендорные файлы возвращены к состоянию до правки
(`git status` в `deps/htmlayout`: `cascade.h` и `cascade_resolve.cpp` чистые,
`hl_node_display` нигде нет), `layout_htmlayout.cpp` — `git checkout` к HEAD.
Хост пересобран из откатанного дерева, снова даёт `7fcfef9b…`.

## Разбор: почему гейт не мог пройти

`layout: styles ms=` на хосте и консоли раскладывается так (числа с консоли —
E.20: `styles ms=2329`, `rebuild=50 resolve=2287`):

| часть | консоль | доля |
|---|---:|---:|
| `match` (сопоставление селекторов: 670 606 кандидатов, 83 на элемент) | 1 649 мс | ~71 % |
| `build` (сборка `ComputedStyle`: применение ~83 деклараций/эл., наследование) | ~530 мс | ~23 % |
| `rebuild` + `text_copy` | 63 мс | ~3 % |

Типизированное поле display меняет только копирование/чтение одного свойства
из ~25–30 в карте — единицы миллисекунд. Оно принципиально не может дать 5 %
от `styles`, потому что 71 % времени — это сопоставление селекторов, к
`ComputedStyle` отношения не имеющее.

Даже полный ШАГ 2 (typed-массив на все 79 свойств) в лучшем случае затронет
`build` (~530 мс на консоли) и `lookups` в `boxes` (287 846 чтений, 26 %
промахов). Оценка выигрыша — **0,3–0,5 с** `styles` и часть `boxes`, но не
2 с: `boxes` 4,1 с на консоли на 90 % состоит из алгоритма раскладки и
шейпинга (кэш длин уже дал 37 мс из 4 100; на хосте `res_us` = 2,6 мс из 433).
Цель «styles+boxes 6,2 → ≤3,5 с» этим путём недостижима; корректнее вернуться
к E.6.2 (известное ограничение с числом) и отдельно смотреть `match`.

## Что осталось в дереве после отката

- `deps/htmlayout/src/c_api/htmlayout_c.cpp` — небольшая правка сборки под
  хост (x86_64): `lengthMemoStats()` принимает `uint64_t*`, а поля
  `hl_layout_stats` — `unsigned long long`; на Xenon это один тип, на x86_64
  разные. Исправлено через локальные `uint64_t`; патч-реестр пересобран
  (`scripts/patches/htmlayout-trickweb360.patch`, 715 строк).
- Артефакты хоста: `/root/hosttest/` — `xbox360.html`, `base2.png`, `base2.log`,
  `step1.png`, `step1.log`.

## Следующий шаг (предложение)

1. Зафиксировать `styles`/`boxes` как известное ограничение (E.6.2) либо
   атаковать `match` (1,65 с на консоли): кэш результатов сопоставления
   (селектор × элемент / индекс по правому ключу), а не `ComputedStyle`.
2. ШАГ 2 (typed-массив) делать только если нужен выигрыш ~0,3–0,5 с на
   консоли и есть готовность к правке сотен мест вызова.
