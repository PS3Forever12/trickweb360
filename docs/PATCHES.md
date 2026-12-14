# Реестр патчей TrickWeb360

NetSurf закреплён на `dccab3d3ac9ab76e3b8c12aec0f9923687401551`. При сборке правятся копии файлов. Закреплённое дерево служит исходным материалом для воспроизводимого применения патчей.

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
| `htmlayout-viewport-hit-test.patch` | HTMLayout | Совместимость расчёта viewport и попадания по координатам |
| `htmlayout-grid-template.patch` | HTMLayout | Разбор сокращённого grid-template с разделителем / |
| `plutovg-p7-raster-pixels.patch` | PlutoVG `source/plutovg-blend.c` | Счётчик записанных пикселей CPU-растра |

`scripts/build-netsurf-core.sh` применяет P1 и P6 в порядке, записанном в скрипте. `scripts/build-xenon.sh` применяет патчи L2 и libcss. `scripts/build-htmlayout.sh` применяет патчи отдельного HTMLayout-пути. `gui-sources/netsurf-l1/CMakeLists.txt` применяет патч PlutoVG к копии в каталоге сборки.
