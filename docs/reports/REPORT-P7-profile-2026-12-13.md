# P7 — шаг 0, профиль кадра (13 декабря 2026)

Изменены `gui-sources/netsurf-l1/main.c` и `CMakeLists.txt` стенда. Обёртка линковщика вокруг `layout_document` суммирует фактическую раскладку до следующего CPU-кадра. `raster` измеряет исполнение списка в `netsurf_cpu_replay`. `ops` и `draws` — размер списка и количество отрисованных CPU-команд. Формат `netsurf: frame` и `display:` сохранён. Код вывода, GPU-проходы и атлас не менялись.

`display: the line counter reached …` печатается из `wait_for_scaler` XSDK при настройке видеорежима. Это не время вывода очередного кадра. `xsdk_present_end` ставит вывод в очередь. Дополнительный таймер вывода не введён; `present=nan` означает отсутствие покадрового значения.

## Десять кадров Linux

Живая Википедия, 1280×720. Один первый кадр и девять прокруток по 80 px через SDL dummy. Это замеры CPU на хосте. Во всех девяти кадрах прокрутки `layout=0.000`.

```text
netsurf: frame ops=3800 ms=12 drawn=153
L5 frame bitmaps=10 scroll=0
perf: layout=234.124 raster=10.702 present=nan ops=3800 draws=153
netsurf: frame ops=4024 ms=13 drawn=169
L5 frame bitmaps=10 scroll=80
perf: layout=0.000 raster=11.717 present=nan ops=4024 draws=169
netsurf: frame ops=4059 ms=14 drawn=178
L5 frame bitmaps=7 scroll=160
perf: layout=0.000 raster=12.874 present=nan ops=4059 draws=178
netsurf: frame ops=4382 ms=19 drawn=204
L5 frame bitmaps=6 scroll=240
perf: layout=0.000 raster=17.138 present=nan ops=4382 draws=204
netsurf: frame ops=2983 ms=19 drawn=211
L5 frame bitmaps=4 scroll=320
perf: layout=0.000 raster=17.705 present=nan ops=2983 draws=211
netsurf: frame ops=3100 ms=20 drawn=213
L5 frame bitmaps=4 scroll=400
perf: layout=0.000 raster=18.694 present=nan ops=3100 draws=213
netsurf: frame ops=3122 ms=18 drawn=209
L5 frame bitmaps=3 scroll=480
perf: layout=0.000 raster=16.815 present=nan ops=3122 draws=209
netsurf: frame ops=3356 ms=15 drawn=222
L5 frame bitmaps=0 scroll=560
perf: layout=0.000 raster=14.218 present=nan ops=3356 draws=222
netsurf: frame ops=3507 ms=15 drawn=232
L5 frame bitmaps=0 scroll=640
perf: layout=0.000 raster=14.110 present=nan ops=3507 draws=232
netsurf: frame ops=3420 ms=18 drawn=233
L5 frame bitmaps=0 scroll=720
perf: layout=0.000 raster=16.585 present=nan ops=3420 draws=233
```

## Сходимость

Первый кадр: раскладка 234,124 мс закончилась до запуска таймера `netsurf: frame`; эта строка показала 12 мс для записи команд и растра. Растеризация заняла 10,702 мс. Сложение этих чисел с покадровым present нельзя сравнивать с интервалом в 12 мс.

Для прокрутки raster занимает 90–95% от старого CPU-интервала по округлённым значениям лога. Остаток включает запись списка plot-ops и округление старого таймера до целых миллисекунд. GPU upload/blit, resolve, ожидание буфера, выдача swap и vsync в старый интервал не входят. Полная сходимость с порогом 5% и пороги принятия решений для Xenon не проверены.

**На хосте в первом кадре доминирует раскладка, при прокрутке — CPU-растр; на Xbox распределение ещё не измерено.**

## Xbox

XEX2, PowerPC big-endian, ELF entry `0x8260c340`, 108 проверенных страниц, дайджесты совпали, VSX=0. SHA-256 `6cdf353322449e0202087e8f00d2319a81c60a0ed19074d3ae29020a5741a4c4`. Консольного прогона этой сборки нет.

Распаковать комплект, запустить `TrickWeb360-P7-profile.xex` с URL Википедии из `netsurf-url.txt`, дождаться первого кадра, прокрутить левым стиком до девяти новых кадров и нажать B. Взять первый блок из 10 подряд пар `netsurf: frame` и `perf:`, соответствующие строки `L5 frame` и существующий `display:` как информацию о старте видеорежима. Чтобы завершить разложение полного кадра, нужно отдельно согласовать покадровый замер вывода и сопоставимый интервал полного кадра.
