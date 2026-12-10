# TrickWeb360 — AGENTS.md (контекст для агента/Codex)

Этот файл — точка входа. Если ты (Codex/OpenCode/Claude) подключаешься к проекту впервые,
читай его целиком, потом `docs/HANDOFF.md` и свежие отчёты в
`C:\Users\PS3Forever\Documents\Проект по умолчанию\` (Windows) / `/mnt/c/Users/PS3Forever/Documents/Проект по умолчанию/` (WSL).

## 0. Что это

`TrickWeb360` — браузер для оригинального Xbox 360 (PowerPC Xenon, XEX2), собранный поверх
`xsdk` (https://github.com/xenosworks/xsdk). Рендер сайтов — `litehtml` + `gumbo` в
собственном software-canvas (без GPU-шрифтов), сеть — `curl-xenon` + `mbedtls-xenon` +
`nghttp2` (HTTP/2), изображения — `libjpeg-turbo`, `libwebp`, `stb`, `PlutoSVG`, `WOFF2`.
Тесты называются `TestNN-<имя>` и складываются в релизную папку на диске `D:`.

## 0b. Публичное зеркало

Репозиторий на GitHub: **https://github.com/PS3Forever12/trickweb360** (ветка `main`,
публичный). Там же `release/Test78-zoom-displaynone-clickmap/` с готовым XEX и шрифтами.
Ссылки для нейросетей и способ перезаливки — `docs/ONLINE.md`. В git не входят
`deps/`, `xenon-libs/`, `xsdk-gcc/`, `toolchain-work/`, `build-release/` — они
восстанавливаются скриптами из `scripts/`.

## 1. Окружение

```text
Репозиторий (WSL):      /root/xb360-web-src/XB360-WEB-SRC
Исходники приложения:   gui-sources/native/          (console.c, layout_litehtml.cpp, image_decode.c, transport.c …)
Сборка:                 build-release/               (Ninja, XB360_RELEASE=ON)
Тулчейн:                xsdk-gcc/  (powerpc-xsdk-elf-gcc 15.3.0, есть g++/C++17)
Внешние библиотеки:     deps/        (исходники, см. scripts/deps.tsv)
                        xenon-libs/  (уже cross-собранные .a: zlib, zlib-ng, brotli, nghttp2,
                                       litehtml, media/ffmpeg, opus, sheenbidi, harfbuzz)
Релизы (Xbox):          /mnt/d/1/XB360-WEB-RELEASE/TestNN-<name>/{default.xex,default.xex.sha256,*.ttf}
                        /mnt/d/1/XB360-WEB-RELEASE/latest → текущий тест
Лог с консоли:          E:\XB360-WEB-Test40\default.log   (пишется на флешку рядом с .xex)
Отчёты (Windows):       C:\Users\PS3Forever\Documents\Проект по умолчанию\отчёт_TestNN-*.md
```

Запуск команд из Windows идёт через WSL: `wsl.exe -d Ubuntu -u root -- bash -lc "…"`.
Важно: в PowerShell `$(…)`, `<'heredoc'>` и двойные кавычки ломаются — пиши скрипт в файл
(`write`) и запускай `tr -d '\r' < /root/script.sh > /root/run.sh && bash /root/run.sh`.

## 2. Как собрать и проверить

```bash
cd /root/xb360-web-src/XB360-WEB-SRC
bash scripts/configure-release.sh                 # полный конфигурирующий вызов (все -D)
cmake --build build-release --target TrickWeb360 --parallel 4
grep -nE 'error:|undefined reference|FAILED' /path/to/build.log
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
```

Строка `xenia_scan: N instructions Xenia skips` — НЕ ошибка сборки (это про эмулятор).
Релиз: скопировать `build-release/TrickWeb360.xex` → `<release>/default.xex`, положить рядом
`reader.ttf web-bold.ttf web-italic.ttf web-bolditalic.ttf web-mono.ttf` (из
`gui-sources/assets/`), `sha256sum default.xex > default.xex.sha256`, переключить
`ln -sfn TestNN-<name> /mnt/d/1/XB360-WEB-RELEASE/latest`. Образцы: `tools/package-test6[2-9].sh`,
`tools/package-test70.sh`.

**Зеркало на GitHub** (публичный репозиторий `PS3Forever12/trickweb360`, ветка `main`): после
каждого нового теста — `export GH_TOKEN=…` и `bash tools/push-github.sh "TestNN: …"`. Скрипт
коммитит `AGENTS.md docs gui-sources scripts tools release cmake` и пушит, токен в
`.git/config` не оставляет. Ссылки для нейросетей — `docs/ONLINE.md`.

Хост-тесты (x86, быстро проверить парсер/шрифты до сборки на консоль):
`tools/host_count.cpp`, `tools/host_stages.cpp`, `tools/host_png.cpp` линкуются с
`litehtml-host/liblitehtml.a` + `libgumbo.a` + `layout_host.o` (см. `tools/run-fonts-test.sh`).
Шрифты для хоста лежат в `/root/game:/` (в браузере путь `game:/…ttf`).

## 3. Правила работы (соблюдай обязательно)

1. **Один фикс — один бэкап.** Перед правкой файла: `cp file.c file.c.bak-<tag>-<HHMMSS>`.
   Правки делай точечными (diff), а не перезаписью файла; в python-патче проверяй
   `count(old) == 1` и падай иначе.
2. **Не трогать без прямого запроса:** `video_mp4.c`, `audio_wav.c`, `video_range.c`,
   `deps/h264bsd/*`, performance HUD, `renderer_lexbor.c` (парсер DDG), `browser_image_init`.
3. **Big-endian**: цвета `0xAARRGGBB`, `reader.ttf` (не ` DejaVuSans.ttf`), `h264_output=planar`.
4. После сборки — `verify-xb360.py`, и только потом говорить «готово».
5. Отчёт по каждому тесту — markdown в папке «Проект по умолчанию» + путь к релизу и sha256.
6. Если поведение меняешь в кнопках — обязательно добавляй строки в лог (`xsdk_log_write`),
   иначе по логу с консоли невозможно понять, что произошло.
7. **Лицензии.** Наш код — CC BY-NC 4.0 (`LICENSE`), условия компонентов — в `LICENSES/`
   и `LICENSES/THIRD-PARTY.md`, обязательства по перераспространению — в `NOTICE`.
   Не удаляй из файлов комментарии с авторским правом, не вырезай `LICENSES/` из
   релизной папки и не добавляй в проект компонентов, лицензия которых требует GPL
   (у нас из-за этого FFmpeg собирается с `--disable-gpl`). Если добавляешь библиотеку —
   сразу положи её текст лицензии в `LICENSES/` и строку в таблицу.

## 4. Текущее состояние (Test78-zoom-displaynone-clickmap — это `latest`)

| тест | что внутри | sha256 |
|---|---|---|
| Test62-css-budget | бюджет CSS 5 с / 512 КБ, стадии `layout: parse/render/canvas/paint` | `a442c913e33c1fde…` |
| Test63-abutton | кнопка A перестала «молчать», `Y` = меню, `B` отменяет загрузку | `bbd9677265951650…` |
| Test64-fonts | 5 TTF вместо одного reader.ttf | `433652494811be45…` |
| Test65-links | `browser_layout_click_target` бьёт по соседним точкам (±6/±12/±20 px); A при промахе НЕ открывает PAGE LINKS (Start = ссылки) | `37b937ed02bf3b87…` |
| Test66-visual-libs | PlutoSVG+Plutovg вместо nanosvg, WOFF2-декодер + `@font-face`, HarfBuzz для сложного текста, zlib-ng вместо zlib | `39e6d9689d566139…` |
| Test67-quickjs018 | + QuickJS-NG 0.11.0 → **0.18.0** | `511e0caed0e31c02…` |
| Test68-a-queue | A во время загрузки не молчит (очередь), B обрывает сетевые запросы layout | `b200179dfdd73116…` |
| Test69-speed-images | `markup_prune.c` (−19…−47 % байт, −17…−24 % парса), кэш глифов (скролл ×1,4–2,4), стек навигации 4 МБ, GIF через libnsgif и BMP через libnsbmp | `63eba5c7bdab2e2d…` |
| Test70-cancel-fix | отмена вместо очереди A (+ запрет второго потока на тот же `nav`, флаг ставится до `pthread_create`), честный `parse_ms`, `css_deadline` удалён, memguard без потолка 2 МБ | `455c46a1b3a6982b…` |
| Test71-ffmpeg-css | H.264 через FFmpeg (Baseline/Main/High) поверх API h264bsd без правки `video_mp4.c`; санитайзер CSS `markup_css_sanitize()` (MDN: parse 1043→305 мс на x86); лимит CSS 18 файлов/1 МБ; очередь A удалена совсем (A = отмена); verbatim-стек в pruner; HLS принимает Main/High | `7efd6fa8af70a9cf…` |
| Test72-simd | AltiVec SIMD на Xenon: libjpeg-turbo `WITH_SIMD=1` (2794 VMX-инстр.) и zlib-ng VMX (`adler32_vmx`+`slide_hash_vmx`, форсированный `HAVE_VMX`, без runtime-детекта и без POWER8/9); в XEX 4350 VMX и **0 VSX**. ⚠️ В этой сборке libjpeg был собран БЕЗ `WITH_JPEG8=ON` — `JPEG_LIB_VERSION 62` против 80 у заголовков (ABI-рассинхрон). Исправлено в Test73 |
| **Test73-simd-fix** | libjpeg пересобран с родными опциями (`WITH_JPEG8=ON`, `JPEG_LIB_VERSION 80`, diff jconfig — только `WITH_SIMD`) + AltiVec; zlib оставлен generic (VMX недостижим без Linux auxv runtime-детекта); санитайзер CSS также режет `@media print`; в XEX 4288 VMX, 0 VSX | `7e734627a6d3f7eb…` |
| Test74-jpeg-generic-trace (диагностика, не для тестов) | **диагностический**: AltiVec-JPEG выключён (подставлен generic `libjpeg.a`, diff jconfig — только `WITH_SIMD`; в XEX 1486 VMX вместо 4288, VSX 0), к wikistrip-санитайзеру это не относится; добавлены трассы `css sanitize begin`, `parse begin stylesheets=`, `image decode begin url=` — обрыв лога укажет фазу. Итог: краш был не в SIMD (в момент падения не было ни одного декода), сборка больше не нужна | `8624392c3b1b8e11…` |
| **Test75-wiki-crash-fix** | **Фатал Wikipedia исправлен**: `markup_css_sanitize` сканировал CSS без NUL-терминатора (`strstr(css, "@media print")` читал за концом кучи) — поймано хост-репро на реальном wiki-CSS 207 916 б под ASan/UBSan; фикс — `memchr` + копия с терминатором. AltiVec-JPEG возвращён (он был невиновен): 4288 VMX, VSX 0; трассы фаз остались | `47a4187084bd57c1…` |

Размер XEX вырос 9,11 МБ → 11,35 МБ (PlutoVG + HarfBuzz + WOFF2). 211 проверенных страниц образа.

## 4b. Три вещи, которые реально решают в Test71

1. **Причина «MDN не открывается» — CSS, а не сеть и не парс gumbo сам по себе.**
   `styles-global.css` MDN и `load.php` вики содержат polyfill `light-dark()`:
   `@supports … { :root *{ --x: var(…) } }`. litehtml не поддерживает `@supports` и
   custom properties, но применяет правила к каждому узлу → парс вырастает в 7 раз
   (x86: 120 мс без CSS → 1043 мс с CSS). На Xenon это 60–90 с, и прервать парс извне
   нельзя. Лечит `markup_css_sanitize()` в `markup_prune.c` (см. ниже), вызывается из
   `browser_layout::import_css()` перед отдачей текста litehtml.
2. **`markup_css_sanitize(css, length, &out_size)`** — выбрасывает `@supports/@property/@keyframes/@counter-style/@font-palette-values/@font-feature-values`,
   разворачивает `@layer/@container/@scope`, убирает объявления `--имя: …`. Возвращает
   NULL, если менять нечего. Проверка баланса `{}` и отсутствия `@supports`: `tools/css_check.c`.
3. **H.264 через FFmpeg** — `gui-sources/native/h264_ffmpeg/{h264bsd_decoder.h,h264bsd_ffmpeg.c}`:
   API h264bsd один в один (Annex-B на вход, YUV420 packed «Y|U|V» со stride=MB×16 на выход,
   размеры в макроблоках, коды `H264BSD_RDY/PIC_RDY/ERROR`), внутри — libavcodec.
   Включается `-DXB360_H264_FFMPEG=ON` (стоит в `scripts/configure-release.sh`);
   с `OFF` — прежний h264bsd. `video_mp4.c` не редактирован ни в том, ни в другом случае.

## 4c. GPU и SIMD: что реально работает и где выигрыш

GPU в браузере уже используется, но не для вёрстки страницы:
- **present/resolve**: каждый кадр собирается в CPU-canvas (`layout_litehtml.cpp`),
  затем `xsdk_gpu_set_target` + `xsdk_gpu_resolve` выкладывает его в системную
  поверхность, `xsdk_present_end()` показывает. Текстовый/UI-слой (xsdk_text_draw)
  тоже GPU-глифы.
- **Видео YUV** (`XB360_VIDEO_GPU_YUV`): плоскости идут прямо в GPU-текстуры
  (`draw_video_yuv`, 3 текстуры L8, один вызов `xsdk_gpu_draw`).
- **Просмотр картинок**: `browser_image_draw_rect` -> `xsdk_texture_upload` +
  один квад на GPU (`image_view.c`).

Полный GPU-рендер страницы (litehtml рисует в CPU-буфер 1220×664×4 = 3,1 МБ)
значит переписать canvas-адаптер litehtml на текстуры по типам примитивов
(fill/text/image/градиенты/клипы) — это отдельный крупный проект, в рамках
текущей архитектуры ускорения почти не даст: тяжёлые места — парсинг/layout и
глифы, а не финальный блит.

Реальный выигрыш даёт **AltiVec (VMX) на CPU**. В Test72:
- libjpeg-turbo: `WITH_SIMD=1 -maltivec` -> 2794 VMX-инструкции в libjpeg.a;
- zlib-ng: `HAVE_VMX=ON` форсировано (проба ищет Linux `getauxval`, на bare-metal
  не работает), `WITH_RUNTIME_CPU_DETECTION=OFF`, `WITH_POWER8/9=OFF`, `-mno-vsx`
  -> `adler32_vmx` + `slide_hash_vmx` в библиотеке;
- в итоговом XEX: 4350 VMX-инструкций, **0 VSX** (VSX на Xenon нет — уронил бы приставку).

FFmpeg по-прежнему собран с `--disable-altivec` (H.264/AAC — скалярный C):
его PPC-SIMD рассчитан на POWER8/VSX, включать без аудита инструкций нельзя.

## 5. Как устроены ключевые места

- **Ввод** — `gui-sources/native/console.c`, цикл `while (running)`, обработчик `pressed`:
  `INPUT_GAMEPAD_A/B/X/Y/START/BACK/DPAD_*`, стики. Экраны (home/search/media/site)
  обрабатываются до блока страницы, и A на них не блокируется загрузкой.
- **Одна навигация за раз (Test70)** — `struct navigation.alive` ставит сам поток
  (`navigate()` на входе/выходе). submit-блок: если `alive` — отменить
  (`nav->cancel` + `layout_abort`) и запомнить цель в `pending_url`;
  `APPLY_PENDING_NAVIGATION()` запускает её, как только поток умер. Очереди в
  несколько целей нет, и второй поток на тот же `nav` не создаётся (в Test68 это
  портило `nav->layout`/`nav->image`). Логи: `input: A during load -> cancel, pending url=…`,
  `input: pending navigation starts url=…`, `input: A on page while loading url=…`.
- **Метрики перехода** — `site_pending`/`site_started_ms` ставятся в submit-блоке на старте
  каждой навигации (не в обработчике экрана), поэтому `site: metrics parse_ms=` = реальное
  время этого перехода; рядом логируется `site: navigation started t=… url=…`.
  `toolbar` (enum `ADDRESS, PREVIOUS, FORWARD, RELOAD, HOME, OPEN_LINKS, NEW_TAB, CLOSE_TAB,
  ZOOM, DIAGNOSTICS, SEARCH_PAGE`) — D-pad ←/→ двигает его только при видимой адресной строке.
- **Клик по странице** — `page_click_at_last_pointer()` → `browser_layout_click_target()`
  (`layout_litehtml.cpp`): litehtml `on_mouse_over/on_lbutton_down/up`, затем ручной поиск
  `<a href>` / `<img src>` по родительским элементам, затем сетка смещений (Test65).
- **Парс/графика** — `layout_litehtml.cpp`: `browser_layout_open_viewport()` (дедлайны:
  `hard_stop` 20 с, `resource_deadline` 8 с (взводится `arm_deadline()` при первом запросе
  ресурса), лимиты CSS: 18 файлов и 1 МБ (Test71; раньше 6/512 КБ — из-за чего MDN был без стилей) — временнóго `css_deadline` больше нет (Test70),
  `page_limit` — см. memguard ниже,
  стадии логируются как `layout: parse/render/canvas/paint ms=…`.
- **Очистка разметки** — `markup_prune.c/h` (Test69). Вызывается из `html_preprocess()`
  перед lexbor-парсингом: выкидывает `<script>/<noscript>/<template>`, комментарии,
  `on*`/`aria-*`/ненужные `data-*` и пустые пробелы. Пороги: чистка ≥ 64 КБ,
  вырезание скриптов ≥ 256 КБ (малые страницы сохраняют JS). Внутри
  `pre/textarea/style/code/kbd/samp` ничего не меняется. В логе: `html: pruned bytes=…`.
- **Кэш глифов** — `struct glyph_cache` в `layout_litehtml.cpp` (8192 слотов, арена 3 МБ,
  сброс при переполнении), ключ = (гарнитура, размер, кодовая точка). Используется в
  `draw_text()`; при промахе кэша — обычный `stbtt_MakeCodepointBitmap`.
- **Отмена загрузки** — `nav->cancel` + `layout_abort` (файловый static в `console.c`):
  B ставит оба флага, `load_layout_style`/`load_layout_image` начинают возвращать NULL,
  а `navigate()` проверяет флаг после download, перед layout и после layout.
  Парс gumbo прервать нельзя — поэтому A во время `working` не молчит, а складывает
  выбор в `queued_url` (`APPLY_QUEUED_NAVIGATION()` в начале цикла).
- **Изображения** — `image_decode.c`: JPEG через libjpeg-turbo (со scale-on-load
  1/2, 1/4, 1/8), WebP через libwebp(+demux), SVG через **PlutoSVG/PlutoVG**,
  GIF через **libnsgif** (disposal method, прозрачность, задержки; старый stb-путь
  остался запасным), BMP через **libnsbmp** (`decode_image` раньше BMP не пропускал
  вовсе). Обе NetSurf-библиотеки отдают `uint32`-пиксели → для них отдельный
  `resample_argb32()`, потому что `resample_argb()` читает байты RGBA.
- **Шрифты** — `struct typeface` (stb_truetype), массив `faces[TYPEFACE_COUNT]`
  (regular/bold/italic/bold-italic/mono из `game:/…ttf`) + `web_faces[4]` для `@font-face`
  (woff2 → TTF). Выбор — `face_for()`: сначала гарнитуры сайта, потом weight/style, потом mono
  по имени family. HarfBuzz подключён точечно: `complex_text()` детектит
  Arabic/Hebrew/Indic/Thai/Khmer/Myanmar, для них `shape_text()` + `stbtt_MakeGlyphBitmap`;
  латиница/кириллица идут старым путём (скорость скролла не упала).
- **Сеть** — `transport.c`: in-memory RAM-кэш (160 слотов), cookies через `CURLOPT_COOKIEFILE ""`,
  HTTP/2 через nghttp2, gzip/brotli через curl.
- **Обход anti-bot (pspx)** — `gate.c` + `transport_gate_solve()`: `POST /_gate_init` → JSON
  `{token, ts}` → PoW `sha256(token ":" nonce)` с 4 нулями в hex → пауза ≥5 с →
  `POST /_gate_challenge` → перезапрос. В логе строки начинаются с `gate:`.
- **Поиск** — цепочка `html.duckduckgo.com/html` → `lite.duckduckgo.com/lite` →
  `www.bing.com/search` (см. `search_screen.c`, строки `search: provider=…`).
- **JS** — `page_script.c` (QuickJS-NG 0.18). API намеренно крошечный:
  `__text/__setText/__hidden/__setHidden/__class/__setClass/__nodeId/__has`. `navigator`,
  `setTimeout`, `XMLHttpRequest`, `location`, `window` — нет. Поэтому сайты, требующие JS,
  не работают (плашка `JS bot check: content may be missing`).
  С Test69 важно: для документов ≥ 256 КБ `markup_prune` выкидывает `<script>` целиком —
  на больших страницах JS не исполняется вовсе (ради −30 % времени парса). Если сайт
  начал вести себя иначе из-за этого — порог в `html_preprocess()` (`drop_scripts`).

## 6. Что известно про производительность (замеры на консоли + хосте)

- `layout: parse` — главная стоимость. Wikipedia `Xbox_360` (1,12 МБ HTML): parse 11 758 мс
  против 384–520 мс на x86, то есть ×22…×30. `render+canvas+paint` — всего ~1,5 с.
- Test69 убрал часть этого: `markup_prune` даёт −19…−47 % байт и −17…−24 % времени парса
  (x86: MDN 220→168 мс, habr 88→71 мс, wiki 495→412 мс), кэш глифов ускоряет перерисовку
  при скролле в 1,4–2,4 раза (MDN 45→19 мс за 30 шагов). Стек потока навигации поднят до 4 МБ.
- Память не проблема: `free=338…450MB`, guard (`layout_allowed_bytes`) всегда упирается в
  потолок `allowed=2097152`, то есть ограничения фактически не срабатывали.
- Потенциал байтового prune почти выбран (habr 46,8 %, MDN 35,6 %, wiki 23,0 % реально
  вырезано). Дальше: prune невидимых веток DOM, кэш разобранных стилей/DOM между
  переходами, отложенная загрузка картинок ниже вьюпорта.
- **memguard (Test70)**: `layout_allowed_bytes() = (free − 24 МБ) / LAYOUT_DOM_MULTIPLIER`,
  `LAYOUT_DOM_MULTIPLIER = 8`, нижняя граница 1 МБ, **потолка нет**. Важно: сравнивается с
  размером HTML, а не с DOM — при 448 МБ свободно разрешено ~4,6 МБ HTML.
- **Не решено**: парс gumbo (6–13 с) не прерываем — `nav->cancel` проверяется только после
  download, перед layout и после layout; отсюда «отмена по B ощущается с задержкой».
- Хост-инструменты для замеров: `tools/host_count.cpp` (время layout), `tools/host_scroll.*`
  (перерисовка при скролле), `tools/prune_host.c` (байты prune), `tools/host_render.cpp`
  (PNG для визуальной проверки), скрипты `tools/measure-*.sh`.

## 6c. Что чинилось в Test71 (по логу Test70)

| Test76-fullrender-htmlayout | Стоковый рендер: lexbor (HTML5/DOM) + htmlayout (CSS L3/L4/L5, flex, grid, hit-test) вместо litehtml и вместо самописного стрипа CSS; страница на ВЕСЬ экран, разрешение спрашивается у приставки (VdQueryVideoMode) и все метрики HUD пересчитываются (16:9/4:3/16:10/5:4 в меню → Screen mode); лимиты подняты (HTML 8 MiB, CSS 2 MiB/файл, кэш 64 MiB, guard /3); хост-замеры: MDN parse 296→48 мс, wiki 2168→715 мс; в XEX 0 символов litehtml, VSX 0 | `9c55f4d39ecad098…` |
| Test77-wiki-traces-jpeg-generic | после фатала Wikipedia на Test76: в обход DOM поставлены трассы (`layout: tree at=… depth=… tag=…`, `layout: image begin bytes=… url=…`, `layout: image ready/rejected`), guard'ы на NULL из C API движка и предел глубины рекурсии 160; AltiVec-JPEG возвращён в generic (SIMD никогда не был подтверждён на консоли: VMX 4361→1559, VSX 0); в меню появился переключатель **Images: on/off** (страница читается и без картинок); в XEX 0 символов litehtml и 0 jsimd_altivec | `df9cdaf9e53548ff…` |
| **Test78-zoom-displaynone-clickmap** | разбор лога Test77: шрифты грузятся ОДИН раз (−0,8 с на страницу — `dom ms≈810` был константой для 15 КБ и 774 КБ), настоящий page zoom (150 % по умолчанию, меню → Page zoom, CSS-вьюпорт = поверхность/zoom, глифы растеризуются крупно, SVG — под конечный размер, увеличение билинейное), клики переведены на page_point_of_pointer (из-за старой схемы `media_fit` `aimed at=278,289` превращалось в `missed at 61,123`), пропуск поддеревьев по computed `display:none` (нулевой бокс от движка не равен «скрыто»! — nobox=0 при 26 810 элементах; хост: MDN 10, wiki 327 отсечений), удалена инъекция vbulletin `* {float:none!important}`, лимиты: CSS 32→64 файла, SVG 64→512 КиБ, и таймеры обхода (`layout: walk text/attr/image/api`) — 12 с habr всё ещё без имени причины | `3004b383ad699d12…` |
| симптом | причина | фикс |
|---|---|---|
| A ждала очереди, «загрузка вне страницы» | `pending_url` + `APPLY_PENDING_NAVIGATION` | очередь удалена; submit проверяет `alive` по всем вкладкам: занято → отмена + `input: navigation refused, worker still busy` |
| MDN не открывался 60–90 с | polyfill `@supports … :root * { --x: var(…) }` в styles-global.css: правила применялись к каждому узлу, парс ×7 | `markup_css_sanitize()` в `markup_prune.c`, вызов из `import_css()`; лимит CSS поднят до 18 файлов/1 МБ |
| ролики High profile = «Unsupported MP4» | h264bsd умеет только Baseline/CAVLC | `gui-sources/native/h264_ffmpeg/` — прослойка с API h264bsd поверх libavcodec, `-DXB360_H264_FFMPEG=ON`; `video_mp4.c` не тронут |
| `<pre><code>` терял переносы | pruner гасил verbatim-флаг на `</code>` | стек verbatim-имён `verbatim_push/verbatim_pop` |

## 6b. Что чинилось в Test70 (по логу Test69)

| симптом из лога | причина | что сделано |
|---|---|---|
| `input: A queued while loading (site)` → 30 с ожидания → `input: queued navigation starts` | очередь + **гонка**: `submit` из поиска запускал второй `start_navigation()` на живой `nav`, два потока писали `nav->layout/image/page` | очереди нет; `nav->alive`; при занятом потоке — cancel + `pending_url`, старт строго после завершения потока |
| `site: metrics parse_ms=101778` | `site_started_ms` ставился только в обработчике экрана сайтов и переживал отмену/чужие переходы | тайминги в submit-блоке на старте каждой навигации, `elapsed` только при `site_started_ms != 0` |
| `layout: css budget hit applied=0 bytes=0, rest skipped` (`css=0` на pspx) | `css_deadline = now+5s` в **конструкторе** → истекал до первого `import_css`; плюс `css_skipped` рос и от неудачных загрузок | `css_deadline` удалён; лимиты 6 файлов / 512 КБ; сообщение о бюджете отдельно от `css failed` |
| `allowed=2009536/2097152` при `free=269…448MB` | `min((free−24МБ)/128, 2МБ)` — guard сравнивает HTML, а не DOM, и всегда упирался в потолок | `LAYOUT_DOM_MULTIPLIER 128→8`, потолок убран, нижняя граница 192 КБ→1 МБ |

## 7. Открытые задачи (по приоритету)

1. **FFmpeg H.264 вместо h264bsd** (High profile). `libavcodec.a` уже пересобран с
   `--enable-decoder=h264` (аргументы в `scripts/build-vendor-libs.sh`). Нужна правка
   `video_mp4.c` (замена `h264bsdInit/Decode/NextOutputPicture/PicWidth/CroppingParams/
   VideoRange/MatrixCoefficients` на `avcodec_send_packet/receive_frame` + YUV420 →
   `struct yuv_storage`). **Требует явного согласия пользователя** — файл в списке «не трогать».
2. **WebM + Opus**: свой минимальный EBML-демукс (Header/Info/Tracks/Cluster/SimpleBlock) +
   `opus_decode` в int16. `libopus.a` собран (fixed-point), в `CMakeLists.txt` блок `OPUS_DIR` есть.
3. **ICO** через `ico_collection_*` из libnsbmp (GIF/BMP уже сделаны в Test69; ICO пока не
   распознаётся — `decode_image` пропускает только png/jpeg/gif/bmp).
4. **SheenBidi** для смешанного RTL/LTR в `layout_litehtml.cpp` (HarfBuzz решает порядок
   только внутри одного сегмента).
5. **Скорость, остаток**: prune невидимых веток DOM, кэш разобранных стилей/DOM между
   переходами, отложенная загрузка картинок ниже вьюпорта, `LAYOUT_MARKUP_LIMIT`
   в `renderer_lexbor.c` (48 КБ — из-за него JS «гаснет» на больших страницах).
6. **POST-формы vBulletin** (`md5hash`, поиск `do=process`): `collect_form` собирает только GET.
7. **Побочный эффект Test69**: документы ≥ 256 КБ теряют `<script>` целиком (ради −30 % парса).
   Если пользователь сообщит о сломанном JS на конкретном сайте — понизить порог
   `drop_scripts` в `html_preprocess()` или выключить вырезание выборочно.

## 8. Что НЕ решено / гипотезы

- Краш Wikipedia/AMD на консоли в Test61 так и не воспроизведён с новыми логами; RAM и
  глубина стека исключены хост-замерами (вложенность 27–38, layout падает только по лимиту
  2 МБ, стек навигации теперь 4 МБ). Нужен повтор на Test70: строки `layout: begin … free=`
  + стадии, либо обрыв лога.
- Полный цикл gate вживую не проверен: pspx режет TLS/HTTP по IP после краула
  (`UNEXPECTED_EOF_WHILE_READING`, 429). Проверять с консоли по строкам `gate:`.
- `Test57-perf-cache` — сборка параллельной сессии, в цепочку TestNN не входит.

## 9. Инструменты (лежат в репозитории, `tools/`)

```text
tools/package-test6[2-7].sh                 — упаковка релизов (копир+sha256+latest+verify)
tools/host_count.cpp host_stages.cpp host_png.cpp — хост-замеры парсера/шрифтов (x86)
tools/run-fonts-test.sh stack-test.sh       — сборка и запуск хост-тестов, проверка стека
tools/measure-prune.py                      — потенциал prune DOM
tools/{abutton,linkhit,webfont,plutosvg,harfbuzz}-patch.py — образцы точечных python-патчей
tools/fetch-libs.sh fetch2.sh fetch3.sh fetch-netsurf.sh    — как скачивались vendored-библиотеки
```

Хост-тесты читают шрифты из `game:/…ttf`; на x86 это каталог `/root/game:/` (копии
`gui-sources/assets/*.ttf`).
