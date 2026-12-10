# TrickWeb360 — Test71-ffmpeg-css: H.264 через FFmpeg, MDN починен, очереди нет

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test71-ffmpeg-css/` (`latest` переключён)

```
default.xex   11 296 768 байт
sha256        7efd6fa8af70a9cf54f31f2181078f8844f1a3e021a12e239260750e137ed8dd
XEX2, PowerPC big-endian, 210 проверенных страниц образа — digests match
```

## 1. Очередь «загрузить позже» удалена полностью

В Test70 A во время загрузки клала адрес в `pending_url` и запускала навигацию сама —
в твоём логе это дало третью навигацию подряд и ощущение «кнопки не работают».

Сделано:
- `pending_url`, `APPLY_PENDING_NAVIGATION()` и обе строки лога удалены из `console.c`;
- submit-блок проверяет, жив ли хоть один поток навигации — по **всем** вкладкам
  (поток `worker` в программе один, и проверка только по активной вкладке оставляла дыру):

```c
if (submit) {
    bool worker_busy = atomic_load(&nav->alive);
    for (unsigned i = 0; i < TAB_LIMIT && !worker_busy; ++i)
        worker_busy = atomic_load(&tabs[i].nav.alive);
    if (worker_busy) {
        atomic_store(&nav->cancel, true);
        atomic_store(&layout_abort, true);
        submit = false;
        snprintf(page_hint, sizeof(page_hint), "Stopping the current load...  press A again");
        xsdk_log_write("input: navigation refused, worker still busy url=%s", nav->url);
    }
}
```

- B даёт обратную связь: `input: B cancels the running navigation` + подсказка
  `Cancelling… the page stays until it stops`;
- статус-строка на экранах: `Loading: <url> (B cancels)`.

Итог: **A во время загрузки = отмена**, никаких фоновых переходов, которые нельзя
ни увидеть, ни убить. Второе нажатие A открывает страницу, когда поток освободился.

## 2. MDN: найдена настоящая причина 90-секундного парса

Замер на x86 с **настоящими** MDN-стилями (поднял все 17 CSS-файлов, отдельный
хост-стенд `tools/host_css.cpp`):

| вариант | `layout: parse ms` (x86) |
|---|---|
| разметка без CSS вообще | 120 |
| разметка + CSS без санитайзера (6 файлов, как в Test70) | 1043 |
| разметка + все 16 CSS без санитайзера | ~1043 |
| разметка + все 16 CSS **с санитайзером** | **305** |

Дело не в количестве файлов, а в их содержимом. `styles-global.css` MDN (и `load.php`
вики) содержит polyfill `light-dark()` от csstools — 16 блоков вида

```css
@supports not (color:light-dark(tan,tan)){ :root *{ --color-border-primary:var(--csstools-…); … } }
```

Селектор `:root *` — это «каждый узел документа», а внутри десятки `--переменных`.
litehtml не умеет ни `@supports`, ни custom properties, но правила всё равно применяет
ко всему дереву: только этот файл умножал парс на **7**. На Xenon (×22) это и были
60–90 с, за которые страница не успевала открыться, — и именно поэтому «отмена» не
помогала: парс gumbo извне не прерывается.

Реализовано: `markup_css_sanitize()` в `markup_prune.c/h`, вызывается из `import_css()`
перед тем как отдать текст litehtml:
- выбрасывает `@supports`, `@property`, `@keyframes`, `@counter-style`,
  `@font-palette-values`, `@font-feature-values`;
- разворачивает `@layer`, `@container`, `@scope` — содержимое остаётся обычными правилами;
- убирает объявления `--имя: значение;`;
- страховки: если съедено больше 1/8 файла — отдаём исходный текст, но без `@supports`;
  если терять нечего (< 1 КБ) — текст не трогаем вовсе.

Проверка `tools/css_check.c` на реальных файлах (баланс фигурных скобок сходится —
движок не получает обрезанный блок):

```
styles-global.545b9476…   25163 →  9643  блоки 121/121 → 87/87   @supports 16→0  OK
wiki.css                 128315 → 126512 блоки 987/987 → 964/964  @supports  4→0  OK
```

Заодно лимит CSS поднят до 18 файлов / 1 МБ (MDN подключает 17; из-за прежнего лимита 6
половина страницы оставалась без стилей).

## 3. H.264 через FFmpeg: Baseline/Main/High — при том что `video_mp4.c` не тронут

Новый каталог `gui-sources/native/h264_ffmpeg/`:
- `h264bsd_decoder.h` — тот же API, что у h264bsd: те же имена функций, те же коды возврата,
  `storage_t` как ручка, размеры в макроблоках (вызывающий код умножает их на 16);
- `h264bsd_ffmpeg.c` — реализация поверх libavcodec: `avcodec_send_packet` на Annex-B буфер,
  `avcodec_receive_frame`, упаковка YUV420P в плотную раскладку h264bsd (stride = MB×16,
  затем U, затем V), окно из `AVFrame.crop_*` (или из расхождения coded/display),
  `videoFullRangeFlag` из `color_range`, матрица из `colorspace`,
  `AV_CODEC_FLAG_LOW_DELAY` (соответствует `noOutputReordering = 1`).

`video_mp4.c`, `video_range.c`, `audio_wav.c`, `deps/h264bsd` — не изменены. Переключение
делает CMake: `-DXB360_H264_FFMPEG=ON` (стоит в `scripts/configure-release.sh`). С `OFF`
собирается прежний h264bsd, то есть откат — одна опция конфигурации, без отката кода.

Проверка готового XEX:

```
h264bsd-символы декодера     0     (старого декодера в бинарнике нет)
ff_h264_*                    120    (декодер FFmpeg слинкован)
h264bsdDecode                T      (это наш шим)
```

Побочно сняты ворота Baseline в HLS (`video_hls.c`): плейлист принимает
`avc1.42 / 4d / 4f / 64 …`, проверка профиля пропускает Baseline/Main/High, текст ошибки —
`HLS needs H.264 Baseline/Main/High up to 1280 x 720.`

## 4. Попутно: pruner больше не порезает `<pre>`

В `markup_prune.c` верbatim-состояние было одним флагом, и `</code>` внутри `<pre>`
гасил его — остаток блока кода терял переносы строк. Теперь это стек имён
(`verbatim_push`/`verbatim_pop`). Проверка на MDN:

```
исходник      блоков pre=2  переносов внутри=21
после prune   блоков pre=2  переносов внутри=21
```

## 5. Что проверить на консоли

1. **MDN** → `layout: parse ms=` вместо 90 с должен быть ~6–8 с (на x86 305 мс × ~22);
   страница в стилях, `layout: css budget hit` если и появится, то с `applied=17`.
2. **A во время загрузки** → `input: navigation refused, worker still busy url=…`,
   внизу `Stopping the current load… press A again`; второй A открывает страницу.
   Строк `A queued while loading` и `queued navigation starts` в логе больше не будет.
3. **H.264 High profile**: `about:video` и любой MP4 High/Main (например 720p с CABAC) —
   раньше «Unsupported MP4», теперь картинка. Если вдруг пойдёт медленнее, чем в Test70, —
   скажи: вернём `-DXB360_H264_FFMPEG=OFF` и попробуем другой вариант.
4. **Гифки и `<pre>`-блоки** кода на MDN/vcitaem — переносы строк на месте.

## 6. Откат

```
console.c.bak-noqueue-141002                → очередь A (возврат к поведению Test70)
layout_litehtml.cpp.bak-csslimits-141002    → лимиты CSS 18/1 МБ
markup_prune.c/h.bak-csssanitize-*          → санитайзер CSS
layout_litehtml.cpp.bak-csssanitize-141914   → вызов санитайзера из import_css
markup_prune.c.bak-prenesting-144118        → verbatim-стек <pre>/<code>
video_hls.c.bak-hls-profile-144454          → ворота Baseline в HLS
gui-sources/native/h264_ffmpeg/ + CMakeLists → FFmpeg-шим H.264 (или -DXB360_H264_FFMPEG=OFF)
```
