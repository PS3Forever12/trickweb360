# Отчёт A10 — прокси socks5h/http для всех запросов (15.12.2026)

**Цель:** пользователь задаёт прокси (`socks5h://host:port` или `http://`) в
`settings.ini`, и он работает для всех запросов (fetch, CSS, картинки); DNS для
`socks5h` — на стороне прокси; cookie-jar A1 и llcache не сломаны; в логе
`proxy: mode=… host=… status=connected` / `proxy: disabled`.
**Итог:** сделано, проверено на хосте и консоли.

- Сборка: `TrickWeb360-a10.xex` (11 075 584 Б), SHA-256
  `7314245267ef99b8980d5e4fe1e89c98f9d646324d2137bbb372d775d49f269a`
- `verify-xb360.py`: XEX2, PowerPC big-endian, 210 страниц, digests match;
  **VSX=0**, VMX=1748.
- Хост: `P8 host compat OK`, `A4 DOM HOST OK`, `A8 STORAGE HOST OK`.

## Причина, почему A7-прокси не работал

`build-release` был сконфигурирован с `CURL_DISABLE_PROXY:BOOL=ON` — libcurl
собирался без прокси, `CURLOPT_PROXY` возвращал `curl 48` (запись была в
`DEFECTS.md` после A8). Исправлено: `build-release` переконфигурирован с
`-DCURL_DISABLE_PROXY=OFF`, в `curl/lib/curl_config.h` теперь
`/* #undef CURL_DISABLE_PROXY */`; в `scripts/configure-release.sh` добавлен
явный флаг `-DCURL_DISABLE_PROXY=OFF`. libcurl пересобран (SOCKS5 в этой
версии 8.23.0-DEV встроен, отдельного `CURL_DISABLE_SOCKS` нет); XEX вырос на
~81 КБ (10 993 664 → 11 075 584 Б). Запись в `DEFECTS.md` помечена «Закрыто A10».

## Что сделано (`gui-sources/native/transport.c`)

1. **settings.ini.** Ключи `proxy`, `http_proxy`, `https_proxy` (как в A7);
   файл читается с выбранного накопителя A8 (`storage_device_path`) с
   запасными `game:/settings.ini`, `hdd:/TrickWeb360/settings.ini`. Значение —
   `socks5h://host:port`, `socks5://`, `socks4a://`, `socks4://`, `http://`,
   `https://`; строка без схемы считается `http://`. Схема вне списка →
   `proxy: disabled reason=scheme`, запросы идут напрямую.
2. **Применение ко всем хэндлам.** `settings_proxy` подставляется в
   `CURLOPT_PROXY` в `configure_easy()` — через него идут страницы, `fetch()`
   (`web_request`), CSS, картинки, prefetch и CORS preflight; `gate_post` тоже
   через `configure_easy`. `socks5h://` в `CURLOPT_PROXY` — libcurl передаёт
   имя хоста прокси (DNS не утекает), `socks5://` — резолвит локально,
   `http://` — CONNECT/абсолютный URI.
3. **Лог.**
   - `proxy: mode=<mode> host=<host> status=connected` — после разбора и
     неблокирующей TCP-проверки связи с прокси (1,5 с) на старте
     (`transport_start` → `settings_load_proxy`);
   - `proxy: disabled` — прокси не задан; `proxy: disabled reason=scheme` —
     неизвестная схема; `status=unreachable` — TCP-проверка не прошла
     (запросы всё равно пробуют прокси);
   - прежняя строка `settings: proxy=<url>` сохранена.
4. **A1/A7 не затронуты.** cookie-jar (`cookie_jar_open/save`, `CURLSH`) не
   менялся; в проксируемых рейсах `cookies: jar=game:/cookies.txt entries=13
   loaded=13` и `cookies: saved entries=13 bytes=1149`. llcache — кеш в памяти
   по URL, curl/прокси не использует.

## Стенд (Linux/WSL + LAN-доступ с консоли)

- Прокси поднят в Linux-среде (WSL): `D:\1\a10\socks5d.py` — SOCKS5
  (`socks5h`: имя разрешает сам прокси; поддерживает `--upstream` и пул
  `--upstream-file` с ротацией) и HTTP-прокси (CONNECT + абсолютный URI);
  каждый запрос пишет `socks5: connect host=… port=… atyp=domain|ipv4
  upstream=…` в `D:\1\a10\proxy_wsl.log`.
- У WSL NAT-адрес, поэтому с консоли он недоступен напрямую: в Windows запущен
  `D:\1\a10\tcp_relay.py` — простой TCP-ретранслятор `192.168.31.216:8771 →
  127.0.0.1:1080` (SOCKS5) и `:8772 → 127.0.0.1:3128` (HTTP) через
  WSL localhost forwarding. Сам прокси-протокол и DNS — в Linux.
- Тестовая страница `D:\1\a9\ipcheck.html` делает
  `fetch('https://httpbin.org/ip')` и пишет результат в `console.log`
  (`js: console A10 IP …`); при обрыве делает до 10 повторов (публичные
  SOCKS5-апстримы нестабильны, см. ниже).

## Консоль

### Рейс 1 — pspx.ru через socks5h (локальный прокси, WSL)

`settings.ini`: `proxy = socks5h://192.168.31.216:8771`,
`url.txt`: `https://pspx.ru/`, `exit.txt`: 20.

```
settings: proxy=socks5h://192.168.31.216:8771
proxy: mode=socks5h host=192.168.31.216 status=connected
cookies: jar=game:/cookies.txt entries=13 loaded=13
site: downloaded t=4995418 bytes=24339 status=200
js: policy nodes=609 enabled=1 reason=whitelist
layout: done ms=1469 canvas=1280x720 decoded=33 css=1
layout: images requested=39 decoded=33 fetch_failed=0 decode_failed=0 skipped=0 drawn=353 culled=704 bg=0
cookies: saved entries=13 bytes=1149
exit: auto timer 20 s elapsed
exit: status 0
```

Лог прокси (`A10-proxy-pspx-socks5h.log`):

```
socks5: connect host=pspx.ru port=443 atyp=domain upstream=direct
socks5: connect host=www.pspx.ru port=443 atyp=domain upstream=direct
socks5: connect host=counter.yadro.ru port=443 atyp=domain upstream=direct
```

`atyp=domain host=pspx.ru` — имя ушло прокси (socks5h, DNS на стороне прокси);
страница 24 339 Б, 33 картинки и CSS загружены.

### Рейс 2 — CSS и картинка через socks5h

Страница `http://192.168.31.216:8769/proxyres.html` с `<link rel=stylesheet
href=proxy.css>` и `<img src=proxy.png>` (сервер 8769), тот же прокси:

```
settings: proxy=socks5h://192.168.31.216:8771
proxy: mode=socks5h host=192.168.31.216 status=connected
site: downloaded t=5135802 bytes=376 status=200
layout: css fetch=16 ms bytes=109 total=109 link
layout: css loaded=1 skipped=0 bytes=109
layout: images requested=1 decoded=1 fetch_failed=0 ... drawn=18
exit: status 0
```

В логе прокси на каждый ресурс отдельная строка
`socks5: connect host=192.168.31.216 port=8769 atyp=ipv4` (страница, CSS,
картинка) — CSS и изображения идут через прокси.

### Рейс 3 — без прокси (прямой IP)

`settings.ini` пустой, `url.txt = js:http://192.168.31.216:8769/ipcheck.html`;

```
proxy: disabled
cookies: jar=game:/cookies.txt entries=13 loaded=13
fetch: url=https://httpbin.org/ip method=GET status=200 bytes=33 ms=760
js: console A10 IP { "origin": "37.113.164.195" }
exit: auto timer 16 s elapsed
exit: status 0
```

### Рейс 4 — https://httpbin.org/ip через socks5h показывает IP прокси

Чтобы выходной IP отличался от прямого, локальный socks5h-прокси в WSL
запущен с пулом публичных SOCKS5-апстримов (`--upstream-file`, 34 адреса,
ротация по 6 на попытку; локальные адреса 192.168.x.x идут мимо пула —
`via=direct-lan`, иначе локальную тест-страницу публичный прокси не достанет).
Публичные прокси нестабильны, поэтому тест-страница делает повторы; успех —
на 5-й попытке:

```
settings: proxy=socks5h://192.168.31.216:8771
proxy: mode=socks5h host=192.168.31.216 status=connected
site: downloaded t=6124265 bytes=817 status=200
fetch: url=https://httpbin.org/ip method=GET status=0 bytes=0 ms=5026
js: console A10 IP RETRY try=1 err=TypeError: Network request failed
js: console A10 IP RETRY try=2 err=TypeError: Network request failed
js: console A10 IP RETRY try=3 err=TypeError: Network request failed
js: console A10 IP RETRY try=4 err=TypeError: Network request failed
fetch: url=https://httpbin.org/ip method=GET status=200 bytes=33 ms=5330
js: console A10 IP { "origin": "104.28.225.188" } try=5
exit: auto timer 45 s elapsed
exit: status 0
```

Лог прокси (`A10-proxy-pool-ip.log`): `socks5: connect host=httpbin.org
port=443 atyp=domain upstream=pool:34`, `socks5: upstream ok
103.131.104.125:10800`, `socks5: upstream ok 103.88.234.239:40011`,
`done host=httpbin.org port=443 via=upstream:…`.

| путь | origin в httpbin.org/ip |
|---|---|
| без прокси | `37.113.164.195` |
| через socks5h | `104.28.225.188` |

### Рейс 5 — режим `http://`

`settings.ini`: `proxy = http://192.168.31.216:8772` (HTTP-прокси в WSL):

```
settings: proxy=http://192.168.31.216:8772
proxy: mode=http host=192.168.31.216 status=connected
site: downloaded t=6228269 bytes=817 status=200
fetch: url=https://httpbin.org/ip method=GET status=200 bytes=33 ms=902
js: console A10 IP { "origin": "37.113.164.195" } try=1
exit: auto timer 30 s elapsed
exit: status 0
```

Лог прокси: `http-proxy: GET http://192.168.31.216:8769/ipcheck.html`,
`http-proxy: CONNECT httpbin.org:443`.

### Рейс 6 — `socks5://` (DNS локально, для контраста с socks5h)

`settings.ini`: `proxy = socks5://192.168.31.216:8771`, `https://pspx.ru/`:

```
settings: proxy=socks5://192.168.31.216:8771
proxy: mode=socks5 host=192.168.31.216 status=connected
site: downloaded t=6409210 bytes=24339 status=200
layout: done ms=1525 canvas=1280x720 decoded=33 css=1
exit: auto timer 20 s elapsed
exit: status 0
```

Лог прокси: `socks5: connect host=89.108.126.66 port=443 atyp=ipv4` — при
`socks5://` имя разрешил клиент и передал прокси IPv4; при `socks5h://` (рейс 1)
передаётся `atyp=domain`. Страница грузится в обоих режимах.

Логи рейсов и прокси: `D:\1\TrickWeb360-net-fault-2\A10-*.log`.
После прогонов `settings.ini` на консоли снова пустой, `url.txt`, `exit.txt`,
`TrickWeb360-device.txt` удалены.

## Чек-лист приёмки

| пункт | статус |
|---|---|
| settings.ini: `proxy = socks5h://host:port` (или `http://`) | ✅ `settings: proxy=…`, `proxy: mode=socks5h host=… status=connected` (также `http`, `socks5`) |
| при старте читается и ставится `CURLOPT_PROXY` каждому хэндлу | ✅ `settings_load_proxy` в `transport_start`, `configure_easy` → `CURLOPT_PROXY`; libcurl пересобран без `CURL_DISABLE_PROXY` |
| socks5h — DNS на стороне прокси | ✅ `socks5: connect host=pspx.ru port=443 atyp=domain`; `socks5://` — `atyp=ipv4`, HTTP — `CONNECT httpbin.org:443` |
| httpbin.org/ip через прокси показывает IP прокси | ✅ `104.28.225.188` (через socks5h) против `37.113.164.195` (прямо) |
| без прокси — прямой IP | ✅ `proxy: disabled`, `fetch: url=https://httpbin.org/ip … 200`, `37.113.164.195` |
| pspx.ru через socks5h грузится | ✅ 24 339 Б, status 200, 33 картинки, css=1 |
| CSS и картинки через прокси | ✅ рейс 2: `css loaded=1 bytes=109`, `images decoded=1`, обе — через `socks5: connect` |
| лог `proxy: mode=… host=… status=connected` / `proxy: disabled` | ✅ во всех рейсах |
| cookie-jar A1 не сломан | ✅ `cookies: jar=game:/cookies.txt entries=13 loaded=13`, `saved entries=13 bytes=1149` |
| llcache не через прокси | ✅ кеш в памяти по URL не менялся |
| `exit: status 0` | ✅ все 6 рейсов |

## Ограничения

- `video_range.c` (потоковое видео) имеет собственный curl-хэндл и по правилам
  этапа не редактировался — его запросы `CURLOPT_PROXY` не получают; на fetch,
  CSS, картинки, страницы и prefetch это не влияет.
- `proxy: … status=connected` — это TCP-проверка доступности прокси на старте
  (1,5 с), а не сквозной запрос; ошибки конкретных запросов видны в
  `fetch:`, `transport:` и `Network error:` строках.
- Публичные SOCKS5-апстримы для рейса 4 нестабильны (1 успех из ~3–5 попыток):
  ротация в тестовом прокси + повторы в тестовой странице. Для проверки «IP
  прокси ≠ прямой IP» это подходит; сам `socks5d.py` — стенд, не часть XEX.
- Стенд с консоли использует TCP-ретранслятор на ПК (`8771→1080`,
  `8772→3128`), потому что WSL в NAT; на реальной приставке с внешним прокси
  ретранслятор не нужен.
