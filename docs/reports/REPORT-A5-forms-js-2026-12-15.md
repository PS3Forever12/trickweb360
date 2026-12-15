# Отчёт A5 — JS-формы end-to-end (15.12.2026)

**Цель:** события input/change/submit, `preventDefault`, нативная отправка
GET/POST, редирект, cookies. **Итог:** сделано, проверено на хосте и консоли.

- Сборка: `TrickWeb360-a5.xex`, SHA-256 `a4f46befe9d407253efe7f59ca73fa36c1ae3a17eb6972576d2f3fc01ade567a`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 209 страниц, digests match; **VSX=0**, VMX=1746.
- Хост: регрессия `host_p8_compat` — `PASS 16/16`, `host_a4_dom` — `PASS 20/20`.

## Что сделано

### 1. События и `preventDefault`

- `form.requestSubmit([submitter])` в JS-шиме (`page_dom_bootstrap.h`):
  `reportValidity()` → событие `invalid` на невалидных полях; затем событие
  `submit` (`bubbles:true, cancelable:true`, `event.submitter`); если
  `preventDefault()` вызван — нативная отправка отменена (`tree(23,…)` –
  блокировка), иначе `tree(19,…)` ставит отправку в очередь.
- `form.submit()` — без событий и валидации, как в браузере (готовит
  `form_submission` и ставит в очередь).
- События `input`/`change` при изменении поля (редактирование через клавиатуру,
  коммит значения) уже диспатчились (`browser_script_form_changed` →
  `nativeEvent` с `bubbles`); подтверждено на консольной странице:
  `events:input,change,submit-prevented,p1,invalid:user`.
- Валидация `required`: `reportValidity()`/`validate()` фаерит `invalid`
  (capture-обработчик на форме поймал `invalid:user`), `submit`-событие не
  уходит, нативная отправка заблокирована (`prevented=1`).

### 2–3. Нативная отправка GET/POST, cookies, редирект

- `page_script.c`: отложенная отправка `pending_submission`
  (`browser_script_take_pending_submission`, `browser_script_has_pending_submission`);
  `browser_script_timer_due` просыпает цикл при отложенной/заблокированной
  отправке; `browser_script_form_action/post()` — method/action последней формы
  (нужны и при `preventDefault`, когда форма не собирается).
- `console.c`: в ветке live-событий/таймера забирает отложенную отправку, ставит
  `nav->pending_form`, `nav->url = "site:js:" + url`, пересчитывает
  `native_form/native_post` (исправлен баг: они считались до обработки
  JS-отправки, из-за чего POST уходил как GET) и продолжает обычную навигацию:
  GET — query в URL, POST — urlencoded тело через `transport_web_request`,
  cookies — существующий общий cookie-jar (A1), редирект — `CURLOPT_FOLLOWLOCATION`.
- На пустой `submit` с кнопки (живой DOM) работает существующий путь
  `live_markup_submit` + `browser_script_submit`.

### 4. Логи (новые строки)

```
form: submit method=GET|POST action=<url> prevented=0|1
form: response status=<C> redirect=<url>
```

`prevented=1` — при `preventDefault`, провале валидации или отмене клика;
`form: response` печатается после ответа на нативную отправку формы
(`redirect` — итоговый URL после редиректов).

### 5. Хост-проверки

`host_p8_compat` (PASS 16/16, включая `form.submit()/reset`, `events`) и
`host_a4_dom` (PASS 20/20) — регрессий нет; `form.submit()` больше не просто
валидирует, а готовит отложенную отправку.

## Приёмка на консоли

Локальный тестовый сервер `D:\1\a5_server.py` (порт 8766; копия в комплекте
`A5-server.py`): `/form-page?case=…`, `/login` (POST → 302 + Set-Cookie,
`Location: /profile?from=login`), `/profile`, `/echo` (HTML-обёртка для
браузерной навигации с обработчиками).

### POST + cookies + редирект

Страница `form-page?case=post` (форма `method=post action=/login`, поля
`user=alice&pass=secret&tok=1`), JS по таймеру вызывает `form.submit()`:

```
form: submit method=POST action=http://192.168.31.216:8766/login prevented=0
сервер: POST /login 302 (Set-Cookie: sid=ok42; Path=/)
сервер: GET /profile?from=login 200
form: response status=200 redirect=http://192.168.31.216:8766/profile?from=login
exit: status 0
```

После выхода `cookies.txt` на приставке содержит
`192.168.31.216  FALSE  /  FALSE  0  sid  ok42` (A1 cookie-jar).

### GET + preventDefault + required

Страница `form-page?case=get` (форма `method=get action=/echo`,
`q=hello world`, `n=2`), `form.submit()` → сервер получил
`GET /echo?q=hello+world&n=2` и вернул HTML-страницу с двумя формами:

```
form: submit method=GET action=http://192.168.31.216:8766/echo prevented=0
form: response status=200 redirect=http://192.168.31.216:8766/echo?q=hello+world&n=2
js: run live=1 scripts=1 ran=1 mutated=0 ms=89
Live DOM: timer repainted the current document
form: submit method=POST action=http://192.168.31.216:8766/login prevented=1
exit: status 0
```

Кадр (`E:\TrickWeb360-net-fault-2\A5-chain-shot.png`):
`query=q=hello+world&n=2`, `events:input,change,submit-prevented,p1,invalid:user`
— сработали `input`/`change` на поле и форме, `submit` отменён
`preventDefault` (`prevented=1`, навигации на `/login` нет), пустое
`required`-поле заблокировало отправку с событием `invalid` на поле.

### Чек-лист

| пункт | статус |
|---|---|
| события input/change/submit на форме и потомках, submit всплывает, preventDefault отменяет отправку | ✅ `events:input,change,submit-prevented,p1,invalid:user`, `prevented=1` |
| нативная отправка: GET — query, POST — urlencoded тело, cookies, редирект, страница открывается | ✅ локальный сервер: POST /login → 302 → GET /profile → 200; `sid=ok42` в `cookies.txt` |
| логи `form: submit … prevented=0|1`, `form: response status=… redirect=…` | ✅ во всех рейсах |
| required / invalid | ✅ `invalid:user`, `prevented=1`, отправки нет |
| `exit: status 0` | ✅ |
| VSX=0, verify-xb360 зелёный, запретные файлы не тронуты | ✅ |

## Ограничения

- Реальный вход в pspx.ru/forum и habr.com с учётной записью через XBDM не
  выполнялся: нет ввода с геймпада/учётных данных. Механика логина
  (POST → cookie → 302 → профиль) проверена на том же коде путём локального
  сценария `/login → /profile`; сами страницы pspx/habr открывались в A3/A4
  с живым JS без падений.
- `FormData` и `fetch`/XHR в JS — этапы A6/A7 (по плану).
- После live-отправки формы URL сохраняет префикс `site:js:` (существующее
  поведение), поэтому следующая страница получает JS с `reason=prefix`.
