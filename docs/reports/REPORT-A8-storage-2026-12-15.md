# Отчёт A8 — localStorage / sessionStorage и выбор накопителя (15.12.2026)

**Цель:** `localStorage` с сохранением на диск по origin, `sessionStorage` в
памяти на документ, лимит 2 МБ с LRU, батчевая запись и flush при закрытии,
логи `storage:`, работа без файловой системы; плюс выбор накопителя при первом
запуске (game: по умолчанию, HDD/USB/MU если есть).
**Итог:** сделано, проверено на хосте и консоли.

- Сборка: `TrickWeb360-a8-dev2.xex` (10 993 664 Б), SHA-256
  `0c47b15992d4af08100247601808c3993db09bd0e34af135196de259a462e709`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 209 страниц, digests match;
  **VSX=0**, VMX=1747.
- Хост: `host_p8_compat` — `P8 host compat OK`; `host_a4_dom` — `A4 DOM HOST OK`;
  `host_a8_storage` — `A8 STORAGE HOST OK`.

## Что сделано

### `storage.c` / `storage.h` (новый модуль)

- `localStorage` — JSON-файл на origin: каталог данных выбранного накопителя,
  подкаталог `ls/`, имя `<host>.json` (порт входит в имя через `_`, http/https
  делят хранилище). Формат: `{"version":1,"origin":"...","entries":[["k","v"],...]}`,
  порядок `entries` — LRU (старые первыми).
- API: `getItem`, `setItem`, `removeItem`, `clear`, `key`, `length`.
- Квота **2 МБ на origin**: при переполнении вытесняются самые давние ключи
  (LRU по последнему обращению; `getItem` обновляет время использования).
- Запись батчем: изменения копятся в памяти (`dirty`), при закрытии документа
  (`browser_storage_close`) файл пишется, если были изменения или файла ещё нет;
  лог `storage: origin=<host> ls=<N> bytes=<B> flush=<T>ms` пишется всегда,
  `bytes` — размер файла на диске.
- `sessionStorage` — отдельный in-memory экземпляр на документ, при закрытии
  документа/навигации освобождается (вкладка-документ его не наследует).
- Файловая система недоступна → `storage: disabled reason=fs`, страница
  продолжает работать без исключений.

### `page_dom_bootstrap.h`, `page_script.c`

- `memoryStorage()` заменён на `nativeStorage(api)`: глобалы `__localStorage` /
  `__sessionStorage`, объект с `getItem/setItem/removeItem/clear/key/length`
  (поведение Web Storage: значения приводятся к строке).
- C-мост `storage_api_call` / `storage_api_new`; поля `storage` и
  `session_storage` в состоянии страницы.
- Для live-страницы с адресом открывается дисковое хранилище; предварительный
  прогон скриптов (до готовности страницы) работает в памяти. Закрытие — в
  обоих путях завершения/навигации.

### Выбор накопителя (`storage_device.c/h`, `device_screen.c/h`)

- `storage_device_init()` вызывается в `main` до `transport_start()`, поэтому
  cookies, settings.ini, js-whitelist и localStorage читаются уже с выбранного
  устройства.
- Список: **Game folder (`game:`)** — по умолчанию (папка, где лежит XEX),
  Hard disk (`hdd:`), USB drive (`usb0:`/`usb:`), Memory unit (`mu0:`/`mu:`) —
  только если корень устройства виден (`stat`).
- Выбор запоминается в `TrickWeb360-device.txt` (`root=<устройство>`): сначала
  ищется `game:/`, затем на каждом из устройств в `<root>/TrickWeb360/`; если
  `game:` только для чтения — выбор пишется на HDD.
- Первый запуск без конфига показывает экран выбора (`SCREEN_DEVICE`):
  D-pad/левый стик — выбор, A — использовать, B/Back — по умолчанию (Game folder).
  Текст центрируется по `xsdk_text_measure`, чтобы не обрезаться на 640×480 и
  1280×720.
- Логи: `device: prompt count=<N> default=game:`, `device: root=<root> dir=<dir>`,
  `device: selected root=<root> dir=<dir> config=ok|failed`,
  `device: config root=<root> unavailable`, `device: not writable root=<root>`.
- Каталог данных: `game:/` для Game folder, `<root>/TrickWeb360/` для остальных.
  `localStorage` → `<dir>ls/<origin>.json`, cookies → `<dir>cookies.txt`,
  `settings.ini` и `js-whitelist.txt` читаются из `<dir>` (запасные пути —
  `game:` и `hdd:/TrickWeb360/`).
- Для приёмки без нажатий: экран выбора подчиняется `game:/exit.txt`
  (таймер стартует сразу, страница на этом экране не открывается).

### Инструменты приёмки

- `tools/xbdm360.py`: таймаут сокета после рукопожатия поднят с 8 до 90 с
  (Wi-Fi приставки замирает посреди 11-МБ `sendfile`; при таймауте 8 с файл
  оставался нужной длины, но с нулевым хвостом — отсюда «Не удалось запустить
  игру»), добавлена команда `rm`.
- `D:\1\xbdm_sync.py`: заливка + чтение обратно + сверка SHA-256 с повторами.

## Проверка на хосте

```
P8 host compat OK
A4 DOM HOST OK
storage: origin=pspx.ru ls=1 bytes=55 flush=0ms
storage: origin=pspx.ru ls=0 bytes=46 flush=0ms
storage: origin=lru.example ls=10 bytes=2000150 flush=7ms
A8 STORAGE HOST OK
```

`host_a8_storage` проверяет: перезагрузку с диска, формат JSON, квоту 2 МБ
(10 значений по 200 КБ → `ls=10 bytes=2000150`, старые вытеснены по LRU),
`length/key/remove/clear`, sessionStorage в памяти.

## Проверка на консоли

Тестовый стенд: `D:\1\a8_server.py` на 8769 (`/a8-write`, `/a8-read`,
`/a8-next`), origin `http://192.168.31.216:8769`.

### Рейс 1 — экран выбора накопителя (без `url.txt`, `exit.txt=12`)

Кадр `a8_dev_shot4.png` (1280×720): «Where to save data?», пункты
`1. Game folder  game:` (выделен) и `2. Hard disk  hdd:`, подсказка внизу.

```
device: prompt count=2 default=game:
display: 1280x720 scaled to the 1920x1080 output
exit: auto timer 12 s elapsed
exit: status 0
```

Подключены только `game:` и `hdd:` (USB/MU не вставлены) — `count=2`.

### Рейс 2 — запись, накопитель по умолчанию (конфига нет)

`url.txt = js:http://192.168.31.216:8769/a8-write`, `exit.txt=20`:

```
device: prompt count=2 default=game:
cookies: jar=game:/cookies.txt entries=12 loaded=12
site: downloaded t=700409 bytes=1455 status=200
site: prepared t=700675
js: console A8 WRITE PASS clear | PASS get t | PASS get json | PASS length | PASS key0 | PASS key1 | PASS remove | PASS missing | PASS ss get | PASS ss length | PASS ss key | PASS ss remove | PASS ss clear | TOTAL 13/13
exit: auto timer 20 s elapsed
storage: origin=192.168.31.216:8769 ls=2 bytes=88 flush=160ms
cookies: saved entries=12 bytes=1084
exit: status 0
```

### Рейс 3 — чтение после перезапуска, выбран HDD

`TrickWeb360-device.txt = root=hdd:`, `url.txt = .../a8-read`:

```
device: root=hdd: dir=hdd:/TrickWeb360/
cookies: jar=hdd:/TrickWeb360/cookies.txt entries=12 loaded=12
js: console A8 READ PASS persist t | PASS persist json | PASS length | PASS session reset | PASS session empty | PASS session set | TOTAL 6/6
form: submit method=GET action=http://192.168.31.216:8769/a8-next prevented=0
storage: origin=192.168.31.216:8769 ls=2 bytes=88 flush=160ms
form: response status=200 redirect=http://192.168.31.216:8769/a8-next?from=read
js: console A8 NEXT PASS session after nav | PASS session empty after nav | PASS ls after nav | PASS json after nav | PASS ls length after nav | TOTAL 5/5
exit: auto timer 20 s elapsed
storage: origin=192.168.31.216:8769 ls=2 bytes=88 flush=116ms
cookies: saved entries=12 bytes=1084
exit: status 0
```

На диске: `HDD:\TrickWeb360\ls\192.168.31.216_8769.json`, 88 байт (`0x58`).
Конфиг снят после рейса, `url.txt`/`exit.txt` удалены с консоли.

### Рейс 4 — реальный pspx.ru

`url.txt = js:https://pspx.ru/`, конфига нет:

```
device: prompt count=2 default=game:
cookies: jar=game:/cookies.txt entries=12 loaded=12
site: downloaded t=786957 bytes=24339 status=200
js: policy nodes=609 enabled=1 reason=prefix
site: prepared t=788301
exit: auto timer 20 s elapsed
storage: origin=www.pspx.ru ls=0 bytes=50 flush=127ms
cookies: saved entries=13 bytes=1149
exit: status 0
```

Страница pspx.ru перенаправляется на `www.pspx.ru`; origin хранилища —
`www.pspx.ru`, пустое хранилище создано (50 Б) при закрытии.

## Чек-лист приёмки

| пункт | статус |
|---|---|
| localStorage на origin, файл `ls/<host>.json` | ✅ `HDD:\TrickWeb360\ls\192.168.31.216_8769.json` |
| `setItem` → перезапуск титула → `getItem` | ✅ рейс 2 (13/13) → рейс 3: `PASS persist t`, `PASS persist json` |
| sessionStorage жив в пределах вкладки | ✅ `PASS ss get/length/key`; `PASS session set` |
| sessionStorage умирает при навигации | ✅ `PASS session reset` после перезапуска; `PASS session after nav`, `PASS session empty after nav` |
| `clear/removeItem/key/length` | ✅ `PASS clear/remove/missing/key0/key1/length` |
| лимит 2 МБ, LRU | ✅ хост: 10×200 КБ → `ls=10 bytes=2000150`, старые вытеснены |
| лог `storage: origin=… ls=… bytes=… flush=…ms` | ✅ в каждом рейсе, в т.ч. при закрытии без изменений |
| flush при закрытии, батч | ✅ flush 116–160 мс на консоли, 7–8 мс на хосте |
| нет ФС → silent fail + `storage: disabled reason=fs` | ✅ код в `storage_save`/`storage_open`; на консоли не воспроизводилось (ФС есть) |
| выбор накопителя на первом запуске | ✅ рейс 1: экран и `device: prompt count=2 default=game:` |
| выбор запоминается и применяется | ✅ рейс 3: `device: root=hdd: dir=hdd:/TrickWeb360/`, `cookies: jar=hdd:/…` |
| по умолчанию — устройство с `game:` | ✅ рейсы 2, 4: `cookies: jar=game:/cookies.txt`, хранилище в `game:/ls` |
| pspx.ru: хранилище по origin `pspx.ru` | ⚠️ реальный `js:https://pspx.ru/` открыт, origin `www.pspx.ru` (редирект), `ls=0 bytes=50`; `setItem/getItem` на самом pspx.ru не выполнить через XBDM (нет ввода JS), сценарий проверен на локальном origin |
| `exit: status 0` | ✅ все рейсы |

## Ограничения и найденные дефекты

- **Прокси из settings.ini не работает**: libcurl собран с
  `CURL_DISABLE_PROXY=ON`, `CURLOPT_PROXY` возвращает
  `curl 48: CURLOPT_PROXY: An unknown option was passed in to libcurl`.
  `settings_load_proxy()` читает файл и логирует `settings: proxy=…`, но
  применить прокси нельзя, пока curl-xenon не пересобран без этой опции.
  Запись добавлена в `docs/reports/DEFECTS.md`. Проверка origin `pspx.ru`
  через локальный прокси из-за этого не выполнялась.
- Ветки выбора USB и MU не проверены на консоли: вставленных USB/MU не было
  (`device: prompt count=2`). Определение — по существованию корня
  `usb0:`/`usb:`/`mu0:`/`mu:`.
- `game:` и `hdd:` в этой конфигурации указывают в один каталог
  `HDD:\TrickWeb360`; различие путей подтверждено логами (`device:`, `cookies:
  jar=`), а не разными физическими дисками.
- Реальный ввод на pspx.ru через XBDM невозможен; `localStorage.setItem/getItem`
  на pspx.ru не выполнялся, эквивалентный сценарий проверен на локальном origin.
