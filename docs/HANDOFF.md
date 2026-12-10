# HANDOFF — что делать прямо сейчас

См. `AGENTS.md` рядом (полный контекст проекта). Этот файл — «что делать в первые 10 минут».

## Состояние на момент передачи

- Текущий релиз: `/mnt/d/1/XB360-WEB-RELEASE/latest` → `Test78-zoom-displaynone-clickmap`
  (`default.xex` sha256 `3004b383ad699d12a4c59446b1c485bc0e501cee0d7818b7480e48e8380a5d7d`) — масштаб страницы (150 % по умолчанию, меню → Page zoom), пропуск display:none-поддеревьев, исправленные координаты клика, шрифты один раз на процесс, удалённая инъекция vbulletin, таймеры обхода DOM. Главная находка: движок для display:none возвращает нулевой БОКС, а не «нет бокса» — из-за этого всё скрытое рисовалось поверх.
  (`default.xex` sha256 `df9cdaf9e53548ffb669c372ab287a4717ef7026baa60b8b68f96957bb5b1f37`) — диагностический + обходной: трассы по элементам DOM и по декоду картинок, guard'ы NULL из C API, лимит глубины рекурсии 160, generic libjpeg вместо AltiVec, переключатель картинок в меню. Логи Test76: MDN открылась за 2.5 с (layout parse 508 мс), Wikipedia — фатал внутри обхода дерева сразу после second CSS fetch.
  (`default.xex` sha256 `9c55f4d39ecad0989475d9ecc11659d9471e450a3515211cd610a3c94161fbeb`) — экспериментальная сборка «стокового» рендера: lexbor + htmlayout вместо litehtml, самописный стрип CSS больше не вызывается; страница на весь экран, режим вывода спрашивается у приставки (VdQueryVideoMode) и интерфейс пересчитывается под него; лимиты страниц/кэша подняты. Откат: -DXB360_LAYOUT_ENGINE=litehtml
  (`default.xex` sha256 `47a4187084bd57c16f8052398f88b47ad5192a195eed78f4abc4d734b1f098d9`) — **исправлен фатал на Wikipedia**: `markup_css_sanitize` делал `strstr` по буферу CSS без NUL-терминатора и читал за концом кучи (поймано хост-репро под ASan на реальном `load.php` 207 916 б). AltiVec-JPEG возвращён (он был невиновен — в момент падения не было ни одного декода): 4288 VMX, VSX 0. Остались из Test71: H.264 через FFmpeg без правки `video_mp4.c`, лимит CSS 18 файлов/1 МБ, ОЧЕРЕДЬ A УДАЛЕНА (A во время загрузки = отмена), verbatim-стек в pruner; HLS принимает Main/High
- Публичное зеркало: https://github.com/PS3Forever12/trickweb360 (`main`, включает
  `release/Test78-zoom-displaynone-clickmap/`); ссылки для нейросетей — `docs/ONLINE.md`
- Цепочка последних сборок: Test65-links → Test66-visual-libs → Test67-quickjs018 →
  Test68-a-queue → Test69-speed-images → Test70-cancel-fix → Test71-ffmpeg-css → Test73-simd-fix → Test74-jpeg-generic-trace → Test75-wiki-crash-fix → Test76-fullrender-htmlayout → Test77-wiki-traces-jpeg-generic → **Test78-zoom-displaynone-clickmap** (все лежат в
  `/mnt/d/1/XB360-WEB-RELEASE/`, отчёты в `docs/reports/`)
- Артефакт сборки: `build-release/TrickWeb360.xex` (тот же, что в релизе)
- Все vendored-исходники уже внутри репозитория: `deps/{plutosvg,plutovg,woff2,zlib-ng,opus,sheenbidi,harfbuzz,libnsgif,libnsbmp}`
  (без `.git`), кросс-собранные `.a` — в `xenon-libs/{zlib-ng,opus,sheenbidi,harfbuzz,media}`
- `CMakeLists.txt` (gui-sources/native) знает все новые блоки: `PLUTOSVG_DIR/PLUTOVG_DIR`,
  `WOFF2_DIR`, `HARFBUZZ_DIR`, `SHEENBIDI_DIR`, `OPUS_DIR`, `LIBNSGIF_DIR/LIBNSBMP_DIR` —
  каждый под `if(EXISTS …)`, поэтому без них сборка остаётся прежней.
- Путь `/root/libsrc` больше НЕ участвует в сборке (проверено: `strings` ELF не содержит `/root/libsrc`).

## Первая проверка после подключения

```bash
cd /root/xb360-web-src/XB360-WEB-SRC
bash scripts/configure-release.sh 2>&1 | tail -5
cmake --build build-release --target TrickWeb360 --parallel 4
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
```

Если конфигурирование падает на `Missing Test40 release input` — не хватает переменных из
`scripts/deps.tsv` / `scripts/build-deps.sh` / `scripts/build-vendor-libs.sh` (запустить их).

## Что починено в Test70 (см. docs/reports/отчёт_Test70-cancel-fix.md)

1. `nav->alive` + `pending_url`: A больше не «становится в очередь», вторая навигация
   не стартует поверх живого потока (устранена гонка, портившая `nav->layout/nav->image`).
2. `site_pending/site_started_ms` ставятся на старте каждой навигации → `parse_ms` честный.
3. `css_deadline` удалён из `layout_litehtml.cpp` (был в конструкторе, съедал бюджет CSS
   до первого `import_css`), остались лимиты 6 файлов / 512 КБ.
4. `LAYOUT_DOM_MULTIPLIER 128 → 8`, потолок 2 МБ убран, нижняя граница 1 МБ.

Плюс пятая правка: `nav->alive = true` ставится до `pthread_create()` (и снимается при
неудачном создании) — иначе UI попадал в окно «поток ещё не начался» и запускал второй
поток на тот же `nav`.

Бэкапы: `console.c.bak-cancel-122406`, `console.c.bak-parsems-122417`,
`layout_litehtml.cpp.bak-cssbudget-122417`, `console.c.bak-memguard-122417`,
`console.c.bak-alive-race-131921`.

## Что ждёт ответа пользователя

1. Можно ли трогать `video_mp4.c` ради FFmpeg H.264 (High profile). Библиотека уже собрана —
   нужен только код-обвязка (`avcodec_send_packet`/`receive_frame` → `struct yuv_storage`).
2. Результат теста Test70 на консоли: `input: A during load -> cancel, pending url=…`,
   `input: pending navigation starts url=…` (и отсутствие строк `A queued`),
   `site: navigation started t=…`, `site: metrics parse_ms=` без чужих 90 секунд,
   `layout: css …` с `applied>0`, `layout: begin … allowed=` в мегабайтах.
   Лог: `E:\XB360-WEB-Test40\default.log`.
3. Побочный эффект Test69: документы ≥ 256 КБ теряют `<script>` целиком (ради −30 % парса).
   Если на каком-то сайте JS был нужен — сказать, понижу порог `drop_scripts`.

## Очередь задач (порядок предлагаю такой)

1. Test72-webm — минимальный EBML-демукс + libopus (звук из `.webm`)
2. Test72-webm — минимальный EBML-демукс + libopus (звук из `.webm`)
3. Test73-bidi — SheenBidi (смешанный RTL/LTR) + ICO через `ico_collection_*` из libnsbmp
4. Скорость, остаток — prune невидимых веток DOM, кэш разобранных стилей/DOM,
   отложенная загрузка картинок ниже вьюпорта, `LAYOUT_MARKUP_LIMIT` в `renderer_lexbor.c`
   (48 КБ — из-за него JS «гаснет» на больших страницах)

## Что появилось в Test68/Test69

- `gui-sources/native/markup_prune.c` + `.h` (Test69) — очистка разметки до парсинга:
  `<script>/<noscript>/<template>`, комментарии, `on*`/`aria-*`/ненужные `data-*`,
  схлопывание пробелов. Пороги: чистка ≥ 64 КБ, скрипты ≥ 256 КБ.
  Замеры на x86: MDN 220→168 мс, habr 88→71 мс, wiki 495→412 мс; PNG до и после — идентичны.
- `layout_litehtml.cpp` (Test69) — `struct glyph_cache` (8192 слота, арена 3 МБ, ключ
  гарнитура/размер/кодовая точка) и поле `size` в `struct font`; перерисовка при скролле
  быстрее в 1,4–2,4 раза (MDN 45→19 мс на 30 шагов).
- `console.c` (Test68/69) — стек воркера навигации 4 МБ вместо 512 КБ; `layout_abort`
  (B обрывает сетевые запросы layout'а); `queued_url` + `APPLY_QUEUED_NAVIGATION()`
  (A во время загрузки не молчит, а становится в очередь); статус-строка
  `Loading: … (B cancels, A queues)` на non-browser экранах.
- `image_decode.c` (Test69) — `decode_animated_gif_netsurf()` на libnsgif (disposal
  method + прозрачность + задержки, stb остался запасным) и `decode_bmp()` на libnsbmp
  (BMP раньше вообще не декодировались); для их `uint32`-пикселей добавлен
  `resample_argb32()`. Хост-проверка: `tools/host_images.c` (motion.gif → 4 кадра/640 мс,
  16x16 BMP → OK, jpeg/webp/svg не сломались).
- Инструменты в `tools/`: `host_scroll.cpp` (перерисовка при скролле), `host_render.cpp`
  (PNG-проверка), `prune_host.c`, `measure-glyphcache.sh`, `measure-prune-gain.sh`,
  `run-prune-host.sh`, `package69.sh`.

## Правила, которые нельзя терять

- Один фикс — один бэкап `file.bak-<tag>-<HHMMSS>`; правки точечные, не перезапись файла.
- Список «не трогать»: `video_mp4.c`, `audio_wav.c`, `video_range.c`, `deps/h264bsd`,
  performance HUD, `renderer_lexbor.c`, `browser_image_init`.
- После сборки обязательно `scripts/verify-xb360.py` и переключение `latest`.
- Отчёт `отчёт_TestNN-<name>.md` в `C:\Users\PS3Forever\Documents\Проект по умолчанию\`.
- Любое изменение ввода/рендера сопровождается строками `xsdk_log_write` — иначе по логу с
  консоли нельзя понять, что произошло.
