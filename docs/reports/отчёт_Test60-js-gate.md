# TrickWeb360 — Test60-js-gate

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test60-js-gate/` (`latest` переключён)
Включает все пять фиксов Test59 (#1 deadline, #2 prefetch, #3 DDG retry, #4 клики, #5 culled).

```
default.xex   9 101 312 байт
sha256        9cd2a00bf658870b0439da56ee88b857b7699d36bd43575ac96cacb71ec036dc
reader.ttf    759 720 байт (57f73e11… как в Test55..59)
```

```
XEX2, PowerPC big-endian, Xbox PE, ELF entry 0x82787c30, 165 verified image pages
Header, import and image digests match.
```

---

## 1. Кто на самом деле просит «включить JavaScript»

Это **не** страница форума. Прогон по реальным адресам (наши же заголовки, наш UA):

| Адрес | Ответ | Что внутри |
|---|---|---|
| `https://www.pspx.ru/` | 200, 24 339 | портал Sony PSP, обычный HTML |
| `https://www.pspx.ru/forum/` | 200, 149 328 | форум, обычный vBulletin |
| `https://www.pspx.ru/forumdisplay.php?f=433` | 200 | ок |
| **`https://www.pspx.ru/forum`** (без слэша) | **401**, 13 427 | **«Security Check»** — anti-bot с JS |
| частые клики по `…/mag/section.php?secid=NN` | **429**, 564 | rate limit nginx |
| `https://www.pspx.ru` + `Accept-Language`/куки | TLS-разрыв соединения | IP-троттлинг после краула |

В HTML форума и портала слова `noscript`/«please enable javascript» **не встречаются вообще**
(проверено grep по 158 КБ страницы) → сообщение не от vBulletin.

## 2. Анатомия gate (полный скрипт сохранён: `/root/pspx-gate-saved.html`)

```js
var postInitUrl = "/_gate_init";
var postUrl     = "/_gate_challenge";
var minDelay    = 5000;
…
xhr.open("POST", postInitUrl, true); xhr.setRequestHeader("Accept", "application/json"); xhr.send();
var data = JSON.parse(xhr.responseText);   token = data.token; ts = data.ts;
…
for (var end = nonce + 2000; nonce < end; nonce++)
    if (sha256(tok + ":" + nonce).substring(0, 4) === "0000") { cb(nonce); return; }   // PoW
…
var wait = minDelay - (Date.now() - initTime); if (wait > 0) setTimeout(trySubmit, wait);
xhr.open("POST", postUrl, true);
xhr.setRequestHeader("Content-Type", "application/x-www-form-urlencoded");
xhr.send("token=" + … + "&ts=" + … + "&nonce=" + …);
window.location.replace(window.location.href);
```

Почему штатный JS-путь браузера не спасает: `page_script.c` даёт только
`getElementById/querySelector/textContent/className/hidden/addEventListener`
(`page_script.c:350-378`). В движке нет `XMLHttpRequest`, `setTimeout`,
`requestAnimationFrame`, `navigator.*`, `window.location`, а `isBotEnv()` в скрипте gate
сам проверяет `navigator.webdriver`/`languages`. То есть выполнить этот чек кодом —
нереально; зато его протокол тривиален и воспроизводится на C.

## 3. Что сделано в Test60

### 3.1 Нативное прохождение gate (реальный фикс)
Новые файлы `gui-sources/native/gate.c` и `gate.h`; в `transport.c` добавлены
`gate_post()` и `transport_gate_solve()`:

1. `POST {origin}/_gate_init` с `Accept: application/json` (cookies — общий jar `CURLSH`);
2. разбор `{"token":"…","ts":…}` (`gate_json_text` принимает и кавычки, и число);
3. подбор `nonce`, где `sha256(token ":" nonce)` начинается с `0000`
   (`gate_find_nonce`, SHA-256 из mbedcrypto, лимит 20 млн итераций и 30 с);
4. пауза до `minDelay` = 5,2 с;
5. `POST {origin}/_gate_challenge` телом `token=…&ts=…&nonce=…` (`Accept: text/plain`);
6. перезапрос исходного адреса.

SHA-256 считается по байтам строки, hex собирается побайтово → big-endian корректен
(`digest[i] >> 4`, `digest[i] & 15`), без 32-битных трюков.

### 3.2 Стадии обхода в `console.c` (перед layout)
```
1) HTTP 429/503            → пауза 4 с и один повтор          (rate: …)
2) gate + URL без слэша    → повтор с «/»                     (gate: retry with trailing slash)
3) gate + тело с _gate_*   → transport_gate_solve + перезапрос (gate: PoW check / gate: solved, reload)
4) DDG anomaly             → цепочка провайдеров              (search: next provider)
```
Цепочка поиска: `html.duckduckgo.com/html/` → `lite.duckduckgo.com/lite/` → `www.bing.com/search`.
Bing выбран по замеру: 200, 7 блоков `class="b_algo"` с обычными `<h2><a href>` — без JS-челленджа.
DDG сейчас отдаёт 202 на все пять повторов подряд с датацентрового IP, поэтому одной
перезагрузки (фикс #3 из Test59) мало.

### 3.3 Детект и честная индикация
`gate_page_needs_js()` ищет метки: `_gate_init`, `_gate_challenge`, `security check`,
`browser verification`, `humansign`, `please enable javascript`, `anomaly.js`,
`challenge-form`, `verify you are human`, `unusual traffic`, `are you a robot`.

Если после всех обходов страница всё ещё gate — вверху экрана вместо тихой пустышки:

```
JS bot check: content may be missing. Graphics 1220 x 664. Left stick or D-pad: scroll.
```

### 3.4 Лог теперь содержит адрес
Было: `page: media_type_is_html=1 viewport=1220x664`.
Стало: `page: media_type_is_html=1 viewport=1220x664 url=https://www.pspx.ru/forum` —
без URL такие случаи вообще не диагностируются.

## 4. Проверки

Хостовой юнит-тест `gate.c` (15 проверок, все зелёные), включая разбор **сохранённого
настоящего gate-ответа pspx**:

```
ok token value = 'a1b2c3'          ok ts value = '1796849541'
ok token(b) = 'xy+9'               ok ts(b) = '12345'
ok json missing field = 0          ok origin value = 'https://www.pspx.ru'
ok needs_js(401 pspx gate) = 1     ok is_pow(pspx gate) = 1
ok needs_js(ordinary page) = 0     ok needs_js(ddg anomaly text) = 1
ALL OK
```

Сборка под Xenon: без `error:`/`warning:`, `gate.c` и `mbedcrypto` слинкованы
(`T transport_gate_solve`, `T gate_find_nonce`, `T mbedtls_sha256`).

Эндпоинты gate с этого IP сейчас за TLS-разрывом (я его и устроил краулом), поэтому
полный цикл init→PoW→challenge вживую отсюда не проверен — на домашнем IP консоли он
должен пройти; в логе будет видно по строкам `gate:`.

## 5. Что проверить на Xbox

1. **`https://www.pspx.ru/forum`** (без слэша, как в меню портала)
   ожидаем:
   ```
   page: … url=https://www.pspx.ru/forum
   HTTP/2 401
   gate: retry with trailing slash url=https://www.pspx.ru/forum/
   gate: retry with trailing slash answer HTTP 200 bytes=149328
   charset: windows-1251 -> utf-8 bytes=158817
   ```
   на экране — форум, плашки «JS bot check» быть не должно.
2. Быстрые повторы кликов → строки `rate: HTTP 429 … -> пауза 4 с` и `rate: retry answer HTTP 200`.
3. SEARCH → «xbox 360»: `search: provider=ddg challenge HTTP 202 -> retry once`, затем
   `search: next provider url=https://lite.duckduckgo.com/lite/?q=…` или `…bing.com/search?q=…`
   и обычная выдача со ссылками.
4. Регрессия эталона: Media → `av-test.mp4` → `video: dropped=0/240 yuv_path=gpu`
   (`video_mp4.c`, `audio_wav.c`, `renderer_lexbor.c` не тронуты).
5. Прочее из Test59: wiki/habr картинки, клик по меню pspx со скрытым курсором
   (`click: hidden pointer, following link at …`), `culled=` в метриках.

## 6. Осталось непрошедённым

- Если pspx начнёт отдавать gate и на `…/forum/`, придётся решать PoW в лоб — код для этого
  уже есть, но точный формат `/_gate_init`-ответа с чистого IP не подтверждён (жмём на
  домашний IP консоли).
- POST-формы vBulletin (логин с `md5hash`, поиск `do=process`) по-прежнему не отправляются:
  `collect_form` принимает только GET (`renderer_lexbor.c:258-266`).
- Bing/DDG Lite выдача рендерится как обычная страница, а не «красивым» списком:
  отдельный парсер результатов = правка `renderer_lexbor.c`, что под запретом.

## 7. Откат

```
transport.c.bak-gate-020529  transport.h.bak-gate-020529  CMakeLists.txt.bak-gate-020529
console.c.bak-gate-stages-020629
new files: gate.c gate.h
```

Чтобы вернуть Test59: удалить `gate.c/h`, восстановить три `.bak-gate-*` файла и
`console.c.bak-gate-stages-020629`, затем пересобрать.
