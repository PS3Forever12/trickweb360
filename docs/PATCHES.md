# Реестр патчей TrickWeb360 v1.0.0

Пины: NetSurf `dccab3d3ac9ab76e3b8c12aec0f9923687401551`, HTMLayout 0.1.0
(пин в `scripts/deps.tsv`). В релизном XEX v1.0.0 слинкован только
**htmlayout**; патчи NetSurf/libcss/PlutoVG относятся к L1-стенду
(`scripts/build-netsurf-core.sh`, `scripts/build-xenon.sh`) и в XEX не входят.

Все правки хранятся патчами в `scripts/patches/`; изменённые файлы вендора
сохраняют лицензию upstream, наши изменения в них — GPL-2.0-only (совместимо
с MIT/BSD-лицензиями соответствующих файлов).

## 1. Действующий движок v1.0.0 — HTMLayout (MIT, © wlejon и участники)

| Файл | Патч | Зачем | Лицензия |
|---|---|---|---|
| `include/htmlayout/htmlayout_c.h` | `htmlayout-viewport-hit-test.patch` + `htmlayout-trickweb360.patch` | C-API: viewport/hit-test; `hl_document_resolve_styles_at()`, `hl_node_style_fast()`, `hl_layout_stats_last()`, `hl_document_style_timing()`, `hl_cascade_timing()`, `hl_cascade_counts()`, поле `length_us` в `hl_layout_stats` | MIT (htmlayout), наши правки GPL-2.0-only |
| `src/c_api/htmlayout_c.cpp` | `htmlayout-viewport-hit-test.patch` + `htmlayout-trickweb360.patch` | реализация C-API, viewport/hit-test; `style_fast` без `try/catch` и custom-свойств; мемоизация `childIndex()/childIndexOfType()/siblingCount*()` среди соседей; счётчики времени/кандидатов | MIT, наши правки GPL-2.0-only |
| `src/css/cascade.cpp` | `htmlayout-trickweb360.patch` | счётчики каскада: время сопоставления правил и сборки `ComputedStyle`, число правил/кандидатов/элементов (E.24/E.25) | MIT, наши правки GPL-2.0-only |
| `src/css/length.cpp` | `htmlayout-trickweb360.patch` | кеш разрешённых длин (16 384 записи: строка + кегль + база) и счётчики `length_calls/hits/us`: 684 519 разборов строк на статью (E.19) | MIT, наши правки GPL-2.0-only |
| `src/css/length.h` | `htmlayout-trickweb360.patch` | API кеша длин (`resetLengthMemo`, статистика) | MIT, наши правки GPL-2.0-only |
| `src/layout/box.cpp` | `htmlayout-trickweb360.patch` | `resetLengthMemo()` в начале каждого `layoutTree()` — кеш длин не течёт между страницами/проходами | MIT, наши правки GPL-2.0-only |
| `src/css/shorthand.cpp` | `htmlayout-grid-template.patch` | разбор сокращённого `grid-template` с разделителем `/` на строки/колонки (иначе Grid-сетки теряли треки) | MIT, наши правки GPL-2.0-only |

Применение: `scripts/build-htmlayout.sh` (и `tools/build-host-render.sh`)
накладывает все три патча идемпотентно; после сборки печатает `VMX/VSX`
(ожидается `VSX=0`). Итог по релизному XEX: `verify-xb360.py` — 211 страниц,
digests match, `VSX=0`, `VMX=1752`.

## 2. NetSurf и L1-стенд (в релизный XEX v1.0.0 не входят)

| Файл | Патч | Зачем | Лицензия |
|---|---|---|---|
| `content/fetch.c`, `content/urldb.c`, `desktop/browser_window.c`, `desktop/gui_factory.c`, `utils/file.c` | `netsurf-p1-memory-only.patch` | минимальная конфигурация L1: кеш/состояние в памяти, без записи на диск | GPL-2.0-only (NetSurf) |
| `content/llcache.c` | `netsurf-p6b-llcache-diagnostics.patch` | статистика резидентных объектов и диагностика lookup | GPL-2.0-only |
| `content/llcache.c` | `netsurf-p6b-query-validators.patch` | ETag/Last-Modified для query-URL без срока свежести | GPL-2.0-only |
| `content/llcache.c` | `netsurf-p6c-http-cache-policy.patch` | запрет повторного использования no-store и доступа query-URL к дисковому кешу | GPL-2.0-only |
| `content/llcache.c` | `netsurf-p6e-llcache-revalidation.patch` | сохранение устаревших тел с валидаторами в пределах лимита кеша | GPL-2.0-only |
| `content/hlcache.c` | `netsurf-p6c-hlcache-diagnostics.patch` | счётчики типов контента и очистка неиспользуемого контента | GPL-2.0-only |
| `content/handlers/html/layout.c` | `netsurf-l2-space-split.patch` | L2-fix: учёт пробела после смещения переноса | GPL-2.0-only |
| `content/handlers/html/box_construct.c` | `netsurf-l2-adjacent-text.patch` | L2-fix: слияние соседних текстовых узлов в один прогон | GPL-2.0-only |
| libcss `src/parse/language.c` | `libcss-p6c-mask-background.patch` | fallback `mask-image: url(...)` в фоновое изображение | MIT (libcss) |
| PlutoVG `source/plutovg-blend.c` | `plutovg-p7-raster-pixels.patch` | счётчик записанных пикселей CPU-растра | MIT (PlutoVG) |

Порядок применения: `scripts/build-netsurf-core.sh` (P1/P6), `scripts/build-xenon.sh`
(L2/libcss), `gui-sources/netsurf-l1/CMakeLists.txt` (PlutoVG).
Проверка L2: `REPORT-L2-split-2026-12-13.md`, `docs/reports/REPORT-L2-signoff-2026-12-15.md`.

## 3. Инструменты и их происхождение

| Инструмент | Происхождение | Лицензия |
|---|---|---|
| `tools/xbdm360.py` | протокол и последовательность команд сверены с [revive360/devkit](https://github.com/revive360/devkit) `src/revive360/xbdm.py`; код свой | MIT (наша часть — GPL-2.0-only) |
| разтайлинг кадра Xenos в `xbdm360.py` | адресная функция из Xenia `texture_address` | BSD-3-Clause |
| `tools/deploy360.ps1` | наш | GPL-2.0-only |
| шейдеры `nis_ps.hlsl`, `easu_ps.hlsl` | свои реализации идеи NVIDIA Image Scaling и AMD FSR1 (не копии) | GPL-2.0-only |
| `tools/build_shaders.py` (xsdk) + glslang + `libxsc` | вендор xsdk | MIT / Apache-2.0 |

Атрибуции для MIT/BSD внесены в `LICENSES/THIRD-PARTY.md` и `NOTICE`.
