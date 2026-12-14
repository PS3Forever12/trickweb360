# P7 — закрытие шага 0 и диагностика 0.5, 2026-12-13

## A. Страховка

Первый архив создан до изменений, рабочие файлы не удалялись. Полная строка SHA-256:

```text
1c291f80a8efb9de632f6bc708a0aa73445bcf55cef82e2b09f409285e59ba9b  trickweb360-src-2026-12-13.tar.gz
```

В комплекте `REPORT-STATE-2026-12-13.md` с реестром, пином и командами. Второй архив содержит правки диагностики. В исходниках проекта остались прежние локальные изменения, не относящиеся к профилю.

## B. Время раскладки

Два вызова QueryPerformanceCounter вокруг функции измерили бы прошедшее время, включая вытеснение потока. В используемом XSDK `src/time.c` поддерживает CLOCK_REALTIME и два CLOCK_MONOTONIC, прочие идентификаторы возвращают EINVAL. API поточного CPU-времени в используемом интерфейсе XSDK не найден. Поэтому поле `layout=` осталось временем на стенке вокруг вызовов layout_document. Новая строка с недостоверным CPU-временем не добавлялась.

Первый кадр Linux: `layout=676.336` мс на стенке, отдельно от `netsurf: frame ms=173`, из которых `raster=163.785` мс. Это другой прогон, по нему нельзя разложить сообщённые 950 мс Xbox. `present=nan`: строка display про line counter относится к настройке скейлера. Старый CPU-таймер начинается после раскладки и заканчивается до upload, blit, resolve, ожидания буфера и vsync. Сходимость ≤5% для суммы раскладки, растра и present не установлена.

## C. Профиль GPU-вывода

Только в автономном Xbox L5 добавлена строка `perf: draws=… quad=… upload=… state=… submit=… flush=… upload_tex=… upload_bytes=…`. Она печатается после первой отправки и каждой перерисовки по стику. Время измеряется на CPU вокруг существующих вызовов. Оптимизации и изменения порядка вызовов отсутствуют.

- quad — подготовка и копирование 6 вершин, включая выделение буфера.
- upload — вызов tiled-upload. Внутренний барьер XSDK входит в этот интервал. Счётчик байтов учитывает входной поток RGBA без выравнивания памяти текстуры.
- state — привязки шейдеров, вершин и текстуры непосредственно перед draw. Этот бэкенд использует XSDK, без D3D Begin/End.
- submit — вызов xsdk_gpu_draw, количество вызовов выводится как draws.
- flush — отдельные барьер и инвалидации текстуры и вершин. Fence, инициализация объектов, resolve и ожидание показа за пределами указанных интервалов.

Пять стадий принадлежат выводу готовой поверхности. `raster` измеряет исполнение CPU plot-ops до этих стадий. Приравнивать их сумму к CPU raster по допуску 5% нельзя. На хосте SDL dummy этот Xenos-путь не выполняет. Замер кадра и десяти прокруток на Xbox ожидает физического прогона, поэтому время 0,80 мс на draw, доли и количество upload остаются неподтверждёнными.

### Первый кадр и 10 прокруток Linux

```text
netsurf: frame ops=3796 ms=173 drawn=152
L5 frame bitmaps=10 scroll=0
perf: layout=676.336 raster=163.785 present=nan ops=3796 draws=152
netsurf: frame ops=4020 ms=152 drawn=168
L5 frame bitmaps=10 scroll=80
perf: layout=0.000 raster=109.639 present=nan ops=4020 draws=168
netsurf: frame ops=4055 ms=116 drawn=177
L5 frame bitmaps=7 scroll=160
perf: layout=0.000 raster=114.920 present=nan ops=4055 draws=177
netsurf: frame ops=4378 ms=165 drawn=203
L5 frame bitmaps=6 scroll=240
perf: layout=0.000 raster=163.296 present=nan ops=4378 draws=203
netsurf: frame ops=2979 ms=133 drawn=210
L5 frame bitmaps=4 scroll=320
perf: layout=0.000 raster=130.655 present=nan ops=2979 draws=210
netsurf: frame ops=3096 ms=139 drawn=212
L5 frame bitmaps=4 scroll=400
perf: layout=0.000 raster=137.069 present=nan ops=3096 draws=212
netsurf: frame ops=3118 ms=190 drawn=208
L5 frame bitmaps=3 scroll=480
perf: layout=0.000 raster=134.782 present=nan ops=3118 draws=208
netsurf: frame ops=3352 ms=179 drawn=221
L5 frame bitmaps=0 scroll=560
perf: layout=0.000 raster=176.140 present=nan ops=3352 draws=221
netsurf: frame ops=3503 ms=128 drawn=231
L5 frame bitmaps=0 scroll=640
perf: layout=0.000 raster=126.131 present=nan ops=3503 draws=231
netsurf: frame ops=3420 ms=134 drawn=233
L5 frame bitmaps=0 scroll=720
perf: layout=0.000 raster=132.096 present=nan ops=3420 draws=233
netsurf: frame ops=3392 ms=171 drawn=245
L5 frame bitmaps=0 scroll=800
perf: layout=0.000 raster=169.607 present=nan ops=3392 draws=245
```

**Вердикт:** доминирующая стадия Xenos пока не определена. Порог 80% нужно сравнивать с измеренным временем вывода, а не с CPU raster. Если на Xbox upload будет крупнейшей стадией и upload_tex будет положительным в каждом кадре прокрутки, отдельный кандидат — кеш текстур. Если quad займёт свыше половины времени профилируемых стадий, первым предметом анализа станет подготовка геометрии. Порог для «Промта 8» и решение по атласу пока не подтверждены.

## Сборка для Xbox

Верификатор XEX2 подтвердил big-endian PPC и 108 страниц образа. VSX=0. SHA-256: 693da2a6a38930db97a58490f3ee93dbfbba93c093f5bd335bca9be2219e30c4. Распаковать XEX с CA и шрифтами, открыть Википедию, записать первый кадр и десять прокруток, нажать B. Снять строки perf: draws=… и соседние netsurf: frame.
