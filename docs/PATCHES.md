# Реестр патчей TrickWeb360

NetSurf закреплён на `dccab3d3ac9ab76e3b8c12aec0f9923687401551`, HTMLayout — на версии
из `deps.tsv`. При сборке правятся копии файлов; закреплённые деревья остаются исходным
материалом, а все правки хранятся патчами в `scripts/patches/`, чтобы дерево собиралось
воспроизводимо с чистого архива.

## 1. NetSurf и библиотеки (GPL-2.0-only путь)

| Патч в `scripts/patches/` | Файлы upstream | Назначение |
|---|---|---|
| `netsurf-p1-memory-only.patch` | `content/fetch.c`, `content/urldb.c`, `desktop/browser_window.c`, `desktop/gui_factory.c`, `utils/file.c` | Минимальная конфигурация L1, кеш в памяти |
| `netsurf-p6b-llcache-diagnostics.patch` | `content/llcache.c` | Статистика резидентных объектов и диагностика lookup |
| `netsurf-p6b-query-validators.patch` | `content/llcache.c` | ETag и Last-Modified для query URL без срока свежести |
| `netsurf-p6c-http-cache-policy.patch` | `content/llcache.c` | Запрет повторного использования no-store и доступа query URL к дисковому кешу |
| `netsurf-p6c-hlcache-diagnostics.patch` | `content/hlcache.c` | Счётчики типов контента и очистка неиспользуемого контента |
| `netsurf-p6e-llcache-revalidation.patch` | `content/llcache.c` | Сохранение устаревших тел с валидаторами в пределах лимита кеша |
| `netsurf-l2-space-split.patch` | `content/handlers/html/layout.c` | Учёт пробела после смещения переноса |
| `netsurf-l2-adjacent-text.patch` | `content/handlers/html/box_construct.c` | Слияние соседних текстовых узлов в один прогон на стадии box tree |
| `libcss-p6c-mask-background.patch` | libcss `src/parse/language.c` | Fallback `mask-image: url(...)` в фоновое изображение |
| `plutovg-p7-raster-pixels.patch` | PlutoVG `source/plutovg-blend.c` | Счётчик записанных пикселей CPU-растра |

Порядок применения: `scripts/build-netsurf-core.sh` (P1 и P6), `scripts/build-xenon.sh`
(L2 и libcss), `gui-sources/netsurf-l1/CMakeLists.txt` (PlutoVG).

## 2. Наши правки HTMLayout (MIT) — патч `htmlayout-trickweb360.patch`

Порядок важен: сначала два патча вендора, потом наш.

1. `htmlayout-viewport-hit-test.patch` — совместимость расчёта viewport и попадания по координатам.
2. `htmlayout-grid-template.patch` — разбор сокращённого `grid-template` с разделителем `/`.
3. **`htmlayout-trickweb360.patch`** (наш, 6 файлов) — перечислено ниже.

| Что | Файлы | Зачем |
|---|---|---|
| `hl_document_resolve_styles_at()` | `htmlayout_c.h`, `htmlayout_c.cpp` | Разрешить стили под вьюпорт отдельно от раскладки — чтобы мерить каскад, не меняя поведение |
| `hl_node_style_fast()` | там же | Чтение computed style без `try/catch` и без проверки custom-свойств: в горячем пути (162 тыс. вызовов на статью) обработчик исключений стоил дороже самого поиска |
| `hl_layout_stats_last()` | там же | Статистика прохода раскладки: посещения, повторное использование, чтения стиля, шейпинги, разборы длин |
| `hl_document_style_timing()`, `hl_cascade_timing()`, `hl_cascade_counts()` | там же | Разложение каскада: пересборка листов / обход узлов / копирование стиля; сопоставление правил против сборки `ComputedStyle`; число кандидатов на элемент |
| кеш разрешённых длин + счётчики `length_calls/hits/us` | `src/css/length.cpp`, `length.h` | 684 519 разборов строк в длину на статью; кеш по (строка, кегль, база) на проход |
| мемоизация индексов среди соседей | `src/c_api/htmlayout_c.cpp` | `childIndex()`, `childIndexOfType()`, `siblingCount*()` вызываются селекторами на каждом кандидате и раньше каждый раз перебирали соседей |
| счётчики каскада | `src/css/cascade.cpp` | Время сопоставления и сборки стиля (см. E.24/E.25 брифа) |
| сброс кешей в начале прохода | `src/layout/box.cpp` | `resetLengthMemo()` из `layoutTree()` |

Применение: `scripts/build-htmlayout.sh` накладывает все три патча идемпотентно — если
контекст не сходится (файл уже правился нашими C-API вставками), печатает строку и идёт
дальше. То же в `tools/build-host-render.sh`.

Проверка после наложения: `bash scripts/build-htmlayout.sh` печатает `VMX/VSX` по
библиотекам (ожидается `VSX=0`), затем `scripts/verify-xb360.py` на собранном XEX.

## 3. Инструменты и их происхождение

| Инструмент | Происхождение | Лицензия |
|---|---|---|
| `tools/xbdm360.py` | протокол и последовательность команд сверены с [revive360/devkit](https://github.com/revive360/devkit) `src/revive360/xbdm.py`; код свой | MIT (наша часть — GPL-2.0-only) |
| разтайлинг кадра Xenos в `xbdm360.py` | адресная функция из Xenia `texture_address` | BSD-3-Clause |
| `tools/deploy360.ps1` | наш | GPL-2.0-only |
| шейдеры `nis_ps.hlsl`, `easu_ps.hlsl` | свои реализации идеи NVIDIA Image Scaling и AMD FSR1 (не копии) | GPL-2.0-only |
| `tools/build_shaders.py` (xsdk) + glslang + `libxsc` | вендор xsdk | MIT / Apache-2.0 |

Атрибуции для MIT/BSD внесены в `gui-sources/THIRD-PARTY-NOTICES.txt`.
