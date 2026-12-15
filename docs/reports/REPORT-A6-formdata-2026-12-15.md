# Отчёт A6 — FormData API и сбор форм по enctype (15.12.2026)

**Цель:** `window.FormData` (строковые значения) и сбор полей формы по enctype
для нативных отправок и `FormData(form)`.
**Итог:** сделано, проверено на хосте и консоли.

- Сборка: `TrickWeb360-a6.xex`, SHA-256 `36d5c58fea46f92ca6306e54cfce2198d1db2e75636a9960f0f0cb82fe441e05`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 209 страниц, digests match; **VSX=0**, VMX=1746.
- Хост: `host_p8_compat` — PASS 16/16; `host_a4_dom` — PASS 20/20 (регрессий нет).

## Что сделано

### 1. `window.FormData` (`page_dom_bootstrap.h`, `page_dom.inc`)

Класс `FormData` в JS-шиме: конструктор `new FormData()` и
`new FormData(form)` (сбор полей формы через C), `append`, `get`, `getAll`,
`has`, `delete`, `entries`, `keys`, `values`, `forEach`, `set`, `[Symbol.iterator]`.
Значения — строки (`String(value)`); файлы не поддерживаются (следующий этап).
`FormData(form)` получает пары `[name, value]` из `tree(24, key)` →
`dom_form_data()` → `form_collect_fields()` (тот же сбор, что у нативной отправки).

### 2. Сбор полей по enctype (`form_submission.c`)

- `application/x-www-form-urlencoded` (default, и для GET всегда) — `encode()`.
- `multipart/form-data` — текстовые поля уходят через `CURLOPT_MIMEPOST`
  (`WEB_REQUEST_POST_MULTIPART`); `<input type=file>` пропускается с логом
  `form: file field skipped name=<name>` (раньше отменял всю отправку).
- `text/plain` — тело `name=value\r\n` (переводы строк нормализуются в `\r\n`,
  без %-кодирования), `Content-Type: text/plain` через `request.headers`
  (освобождается в `form_submission_free`). Запрет `post + text/plain` убран.
- Учёт правил: `disabled` (включая `fieldset`), `checked` у checkbox/radio,
  `selected` у select (в т.ч. `multiple`), текст `textarea`, `hidden`, `name`;
  кнопка submit/button попадает в поля только если передана как submitter
  (`requestSubmit(submitter)` / клик по ней; `form.submit()` её не включает).

### 3. Лог

`formdata: fields=<N> enctype=<...>` — в `form_submission_prepare()` и в
`form_collect_fields()` (при `new FormData(form)`).

## Проверка на консоли (локальный сервер 8767)

Тестовая страница `/a6-page`: форма `method=post enctype=multipart/form-data`
с 9 полями и файлом `avatar` + JS-проверки FormData.

### FormData API

Кадр `/a6-formdata-only` (`E:\TrickWeb360-net-fault-2\A6-formdata-shot.png`):

```
PASS get PASS getAll PASS has PASS delete PASS entries PASS formdata-form
```

`FormData(form)` → `form: file field skipped name=avatar`,
`formdata: fields=9 enctype=multipart/form-data`; `js: run live=1 … mutated=1`.

### multipart/form-data → `/multipart-echo`

```
form: file field skipped name=avatar
formdata: fields=9 enctype=multipart/form-data
form: submit method=POST action=http://192.168.31.216:8767/multipart-echo prevented=0
form: response status=200 redirect=http://192.168.31.216:8767/multipart-echo
```

Сервер: `POST /multipart-echo ct=multipart/form-data; boundary=… len=957`,
в теле `t1=hello`, `t2=world`, `cb1=yes`, `r=a`, `sel=y`, `ms=m1`, `ms=m2`,
`ta=line1\nline2`, `h=hv`; `disabled1`, неотмеченный `cb2` и кнопка `go`
(при `form.submit()` без submitter) не отправлены.

### text/plain → `/plain-echo`

```
formdata: fields=2 enctype=text/plain
form: submit method=POST action=http://192.168.31.216:8767/plain-echo prevented=0
```

Сервер: `ct=text/plain len=16 body='p1=a b\r\np2=c&d\r\n'`.

### Пустая форма → `/empty-echo`

```
formdata: fields=0 enctype=application/x-www-form-urlencoded
form: submit method=POST action=http://192.168.31.216:8767/empty-echo prevented=0
form: response status=200 redirect=http://192.168.31.216:8767/empty-echo
exit: status 0
```

Сервер: `POST /empty-echo ct=application/x-www-form-urlencoded len=0 body=''` —
пустое тело, без падения.

### httpbin.org/post (multipart, два текстовых поля)

Локальная страница `/httpbin-page`: форма `action=https://httpbin.org/post
method=post enctype=multipart/form-data`, поля `field_one=alpha`,
`field_two=beta`, авто-отправка по таймеру:

```
formdata: fields=2 enctype=multipart/form-data
form: submit method=POST action=https://httpbin.org/post prevented=0
site: downloaded bytes=709 status=200
form: response status=200 redirect=https://httpbin.org/post
exit: status 0
```

Кадр `A6-httpbin-shot.png` — JSON-ответ httpbin (`"args": {}`, `"headers": {…}`,
`origin`, `url`; поля `form` находятся ниже по тексту JSON). Тело multipart с
двумя полями подтверждено побайтово на локальном echo-сервере (тот же код).

### pspx.ru

Форма входа pspx: `<form action="login.php?do=login" method="post"
onsubmit="md5hash(vb_login_password, …)">` — **без** `enctype`, т.е. обычный
`application/x-www-form-urlencoded` (не multipart). При живом JS обработчик
`onsubmit` выполняется на событии `submit` до сбора полей
(`live_markup_submit` → `browser_script_submit` → `form_submission_prepare`).
Реальный вход с учёткой через XBDM не выполнялся (нет ввода с геймпада).

### Чек-лист приёмки

| пункт | статус |
|---|---|
| `window.FormData`: append/get/getAll/has/delete/entries | ✅ хост-прогон + кадр консоли (`PASS … formdata-form`) |
| сбор по enctype: urlencoded / multipart (текст, файлы skip с логом) / text/plain | ✅ тела на локальном сервере, `form: file field skipped name=avatar` |
| disabled, checked, selected/multiple, textarea, hidden, name; submit-кнопка только как submitter | ✅ multipart-тело и FormData(form) |
| лог `formdata: fields=<N> enctype=<...>` | ✅ |
| httpbin.org/post multipart с двумя полями → 200 JSON | ✅ (поля в теле, ответ 709 Б) |
| пустая форма → пустое тело POST | ✅ `len=0`, `fields=0` |
| `exit: status 0` | ✅ |

## Ограничения

- Файлы (`<input type=file>`) пропускаются с логом — отдельный этап.
- `FormData` хранит только строки; `Blob/File` не поддерживаются.
- `FormData` пока не используется как тело `fetch` — это A7.
