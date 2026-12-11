# Test99-fetch — патч 1/5: базовый fetch()

## Что сделано

| файл | изменение |
|---|---|
| `gui-sources/native/fetch.h` | новый: `fetch_init/shutdown/poll/cancel_all/register/unregister`, `fetch_note_js_busy`, `fetch_pending_count`, `fetch_is_busy` |
| `gui-sources/native/fetch.c` | новый: очередь 32 заявок, один worker-поток, 4 слота Response, `global.fetch`, `Response{status,ok,url,text(),json()}`, `fetch_poll()` |
| `gui-sources/native/transport.h/.c` | новый `transport_fetch_http()`; новый `REQUEST_FETCH` (30 c / connect 5 c, cookie-share, HTTP/2, редиректы, лимит 4 МиБ) |
| `gui-sources/native/page_script.c` | `fetch_register()` при создании runtime, `fetch_unregister()` при закрытии, `fetch_note_js_busy(1/0)` вокруг eval и клика, реальный `console.log` → `js: ...` в лог |
| `gui-sources/native/console.c` | `fetch_poll()` в кадре (когда `!working`), `fetch_cancel_all()` в `refetch_page()` |
| `gui-sources/native/CMakeLists.txt` | `fetch.c` в сборку + `XB360_QUICKJS=1` |

`video_mp4.c`, `audio_wav.c`, `video_range.c`, `h264bsd`, `renderer_lexbor.c`, HUD — не тронуты.

## Решения и почему

- **Синхронный curl из JS невозможен**: навигация уже занимает отдельный поток, а страница должна продолжать рисоваться. Поэтому одна заявка = один слот очереди, HTTP делает единственный worker.
- **`transport_fetch_http` живёт в transport.c**, а не в fetch.c: CA-файл, cookie-share с блокировками (`share_lock/share_unlock`), HTTP/2 и редиректы остаются в одном месте. fetch.c только ставит задачу.
- **`fetch_poll()` резолвит Promise и сразу крутит `JS_ExecutePendingJob`.** Без второго шага `await fetch(...)` остался бы pending навсегда: в простое микротаски в проекте никто не качает (они крутятся только после eval и после клика).
- **`fetch_poll()` не трогает runtime, пока идёт eval/клик** (`js_busy`): eval выполняется в навигационном потоке, и вызов JS из main loop одновременно с ним — гонка. В кадре poll стоит под `if (!working)`.
- **Лимит тела 4 МиБ**, а не 8: 8 МиБ + копия строкой в QuickJS = ~16 МиБ на один ответ при 512 МБ RAM.
- **Хранится 4 тела Response** (круговой буфер): старые освобождаются, память ограничена ~16 МиБ.

## Проверка сборки

- `cmake --build build-release --target TrickWeb360 -j4` → rc=0, без warning-ошибок
- `verify-xb360.py`: 186 image pages, «Header, import and image digests match»
- VSX: **0** (нет `lxv/stxv/xxswapd/lxvd2x`)
- XEX 9 605 120 байт, sha256 `0da29a257ac80565fa0e20d528ef18d9d7704d4e95ec60a82988b9fd9232f878`

## Как проверить на консоли

Положить `default.xex`, `cacert.pem`, шрифты. Открыть локальную страницу (или data: страницу) со скриптом:

```html
<script>
fetch('https://example.com')
  .then(r => r.text())
  .then(t => console.log('EXAMPLE status-ok len=' + t.length + ' head=' + t.slice(0, 40)))
  .catch(e => console.log('EXAMPLE FAIL ' + e.name + ': ' + e.message));

fetch('https://httpbin.org/json')
  .then(r => r.json())
  .then(j => console.log('JSON title=' + j.slideshow.title + ' status=' + j.slideshow.author))
  .catch(e => console.log('JSON FAIL ' + e.name + ': ' + e.message));
</script>
```

Ожидаемые строки в `default.log` (не раньше первого idle-кадра после загрузки):

```
js: EXAMPLE status-ok len=1256 head=<!doctype html>...
js: JSON title=Sample Slide Show status=Yours Truly
```

Что означает отказ:
- `js: EXAMPLE FAIL TypeError: curl 77: ... cacert.pem` — нет CA-файла рядом с XEX;
- `js: ... TypeError: fetch: network error` — сайт недоступен/таймаут 30 c;
- promise не резолвится вообще — poll не доходит (страница всё время `working`) либо JS занят.

`code`/`textContent` в шиме пока работают только для существующих узлов; вставка новых узлов — патч 6.

## Ограничения патча 1

- same-origin не проверяется (патч 5); `credentials`/cookies в fetch-запрос не передаются (патч 5, хотя cookie-share уже подключён на уровне curl);
- `text()`/`json()` возвращают значение сразу, а не Promise (`await` работает, `.then(r => r.text())` получит строку);
- тело запроса — только строка; заголовки — до 6 штук;
- `Response.headers` — пустой объект (патч 2);
- `AbortController` — патч 4.

## Дальше по плану

2/5 — заголовки ответа (Map: get/has/forEach), `arrayBuffer`, `blob`-заглушка.
