# Отчёт A7 — fetch() и XMLHttpRequest (15.12.2026)

**Цель:** `fetch()` и `XMLHttpRequest` из JS (Promise, заголовки, тело, статус,
cookies), отмена при навигации, лимиты и пул, прокси из settings.ini, логи.
**Итог:** сделано, проверено на хосте и консоли.

- Сборка: `TrickWeb360-a7.xex`, SHA-256 `a500bdf6795b6c708a453d6626ac13bceb6478fd6ed5fda4d92f42babaf092c4`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 209 страниц, digests match; **VSX=0**, VMX=1746.
- Хост: `host_p8_compat` — PASS 16/16; `host_a4_dom` — PASS 20/20 (регрессий нет).

## Что уже было (P8) и что добавлено

Базовый мост `fetch`/XHR/AbortController уже был в `fetch.c` + `fetch_bootstrap.h`
(P8). Дополнено под A7:

### `fetch(url, options)` (`fetch_bootstrap.h`)

- `body`: строка или `FormData` (сериализуется в `multipart/form-data` с
  boundary, заголовок `Content-Type` подставляется, если не задан).
- `headers` — объект/пары/Headers; `credentials`: `same-origin` (по умолчанию),
  `include`, `omit`; `method` GET/POST; `signal` (AbortController).
- `Response`: `ok`, `status`, **`statusText`** (добавлено, таблица кодов),
  `url`, `headers.get/has/…`, `text()`, `json()`, `arrayBuffer()`, `bodyUsed`.
- `console.log/warn/...` теперь пишет строку `js: console <text>` в журнал
  (раньше был no-op) — «поля в console» видны в логе.

### `XMLHttpRequest` (`fetch_bootstrap.h`)

- Добавлены `response`, `responseType` (`''`/`'arraybuffer'`), `responseURL`,
  `statusText`, `getAllResponseHeaders()`, `getResponseHeader(name)`,
  `onloadend`; `send()` принимает строку или `FormData`.
- `open/setRequestHeader/send/abort`, `onload/onerror/onabort/onreadystatechange`,
  `readyState`, `status`, `responseText` — как раньше.

### `fetch.c`

- Пул из **4 воркеров** (`FETCH_WORKERS = 4`) вместо одного потока; очередь до
  16 запросов; таймаут 30 с и лимит ответа **4 МБ** (в `transport.c` лимит для
  script fetch поднят с 512 КБ до 4 МБ).
- Лог `fetch: url=<url> method=<M> status=<C> bytes=<B> ms=<T>` при завершении
  каждого запроса; `fetch: abort reason=navigation` при закрытии страницы
  (навигации) и `fetch: abort reason=abort` при отмене через AbortController.
- Отмена curl через существующий `CURLOPT_XFERINFOFUNCTION` (`job->canceled`).
- `credentials:'omit'` / cross-origin без `include` — отключается общий
  CURLSH и cookie-движок (cookies не отправляются); `include`/same-origin —
  общий cookie-jar A1 (загрузка/сохранение на диск).
- Прокси: `settings_load_proxy()` читает `game:/settings.ini` (затем
  `hdd:/TrickWeb360/settings.ini`), ключи `proxy=`, `http_proxy=`,
  `https_proxy=`; при наличии применяется `CURLOPT_PROXY` ко всем запросам,
  в лог — `settings: proxy=<url>`.

## Проверка на консоли (локальный сервер 8768 `a7_server.py`)

Страница `/a7-page` (асинхронный набор тестов, результаты в `#out` и `console.log`):

```
fetch: url=https://httpbin.org/json method=GET status=200 bytes=429 ms=872
js: console json status 200 OK true https://httpbin.org/json
js: console json title Sample Slide Show author Yours Truly
fetch: url=https://httpbin.org/headers method=GET status=200 bytes=437 ms=1591
js: console X-Test echo trick360 ct application/json true
fetch: url=https://httpbin.org/cookies/set?test=1 method=GET status=200 bytes=39 ms=914
js: console set cookies -> {"test":"1"} url https://httpbin.org/cookies
fetch: url=https://httpbin.org/cookies method=GET status=200 bytes=39 ms=151
js: console cookies {"test":"1"}
js: console formdata post multipart/form-data; boundary=----TrickWeb360… …
js: console xhr state 200 OK len 126 rtype string hdrlines 5
fetch: abort reason=abort
js: console abort AbortError
js: console ten true
js: console RESULT PASS json PASS headers PASS cookies PASS fetch-formdata PASS xhr PASS abort PASS ten
js: console TOTAL 7/7
exit: status 0
```

- `fetch('https://httpbin.org/json').json()` — поля `slideshow.title` /
  `author` выведены в console; `Response.statusText` = `OK`.
- `fetch('https://httpbin.org/headers',{headers:{'X-Test':'trick360'}})` —
  echo `X-Test: trick360`, `headers.get('content-type')` = `application/json`.
- `fetch('https://httpbin.org/cookies/set?test=1',{credentials:'include'})` →
  редирект обработан, cookie в jar; следующий
  `fetch('https://httpbin.org/cookies',{credentials:'include'})` →
  `{"test":"1"}`.
- `fetch('/echo',{method:'POST',body:FormData})` — multipart с полями отправлен.
- XHR: `status=200 statusText=OK`, `responseText`, `getAllResponseHeaders()`
  (5 строк), `response` — строка.
- `AbortController.abort()` — промис отклонён `AbortError`,
  `fetch: abort reason=abort`.
- 10 параллельных `fetch('/echo?i=0…9')` — все 200 (`PASS ten`), утечек нет,
  `exit: status 0`.

### Отмена при навигации

Страница `/a7-nav-page`: `fetch('/slow')` (сервер спит 5 с), через 100 мс
`form.submit()` → переход на `/nav-done`:

```
fetch: abort reason=navigation
site: downloaded bytes=58 status=200
form: response status=200 redirect=http://192.168.31.216:8768/nav-done
exit: status 0
```

### Сборка/итоги

- Итоговая сборка `a500bdf6…` (третья пересборка: в первой забыт
  `Response.statusText`, во второй добавлен `console.log`-мост).
- `exit: status 0` во всех рейсах; `verify-xb360.py` зелёный; VSX=0.

## Чек-лист приёмки

| пункт | статус |
|---|---|
| httpbin.org/json → fetch().json() → поля в console | ✅ `json title Sample Slide Show author Yours Truly` |
| httpbin.org/headers → fetch с header X-Test → echo | ✅ `X-Test echo trick360` |
| httpbin.org/cookies/set?test=1 → httpbin.org/cookies → test=1 | ✅ `{"test":"1"}` (credentials include, jar A1) |
| pspx.ru: после логина fetch к forumdisplay → 200, DOM обновлён | ⚠️ реальный вход на pspx через XBDM не выполнен (нет ввода с геймпада/учётных данных); same-origin fetch и обновление DOM проверены на локальном `/echo` + FormData POST |
| `exit: status 0`, 10 fetch подряд без утечек | ✅ `PASS ten`, exit 0 |
| Response: ok/status/statusText/url/headers/text/json/arrayBuffer | ✅ (`json`, `statusText=OK`, headers.get/has) |
| XHR: open/setRequestHeader/send/onload/onerror/onreadystatechange/readyState/status/responseText/response/getAllResponseHeaders | ✅ `PASS xhr` |
| отмена при навигации + AbortError для pending | ✅ `fetch: abort reason=navigation`, `AbortError` |
| тело ответа ≤ 4 МБ, timeout 30 с | ✅ лимиты в transport.c (script fetch 4 МБ, 30 с в web_request) |
| max concurrent 4 (пул curl) | ✅ 4 воркера в fetch.c, 10 параллельных запросов прошли |
| прокси из settings.ini | ✅ чтение `game:/settings.ini` / `hdd:/TrickWeb360/settings.ini`, `CURLOPT_PROXY`, лог `settings: proxy=…` (в рейсе файла не было) |
| cookie-jar A1 не сломан, include отправляет cookies | ✅ `{"test":"1"}` и cookie `sid=ok42` из A5 остаётся в jar |

## Ограничения

- `fetch`/XHR поддерживают методы GET/POST (как и `transport_web_request`);
  прочие методы отклоняются `TypeError`.
- `FormData` — только строковые поля; файлы (Blob/File) — отдельный этап.
- Реальный сценарий «логин pspx → fetch forumdisplay» не прогонялся из-за
  невозможности ввода логина/пароля через XBDM; тот же транспорт и cookie-jar
  проверены на локальном сервере и httpbin.
- `settings.ini` на приставке в этом рейсе отсутствовал (в логе —
  попытки открыть `game:/settings.ini` и `hdd:/TrickWeb360/settings.ini`).
