# Отчёт A13 — формальности и релиз v1.0.0 (15.12.2026)

**Цель:** закрыть формальности и подготовить релиз v1.0.0: реестр патчей,
L2 signoff, релизный комплект, README, архив исходников + REPORT-STATE,
GitHub Release, черновик поста.
**Итог:** комплект, исходники, документация и release notes готовы; XEX
пересобран один раз (`TrickWeb360-a13`, он же `release/v1.0.0/default.xex`);
L2 signoff и старт комплекта подтверждены на консоли. GitHub Release
**v1.0.0 опубликован**: <https://github.com/PS3Forever12/trickweb360/releases/tag/v1.0.0>
(XEX, sha256, архив исходников и его sha256).

## 1. Сборка и проверки

- XEX: `TrickWeb360-a13.xex` = `release/v1.0.0/default.xex`, 11 096 064 Б,
  SHA-256 `02fd5260b1b579bdba8d6cbe123bdf35683e35e4a22eff6ce636ac35ac4b11ea`.
- `verify-xb360.py`: XEX2, PowerPC big-endian, **211 страниц**, дайджесты
  совпадают; **VSX=0**, **VMX=1752**.
- Хост-тесты: `P8 host compat OK`, `A4 DOM HOST OK`, `A8 STORAGE HOST OK`.
- Изменение относительно A12 (`5e6785fc…`): в `console.c` добавлен разовый
  тестовый хук `game:/click.txt` для L2 signoff (клик A без геймпада, см. п. 2);
  в релизный комплект файл не входит, без него поведение не меняется.

## 2. L2 signoff: клик A на pspx.ru и фото-эквивалент

Подробно — `docs/reports/REPORT-L2-signoff-2026-12-15.md`.
Хук `game:/click.txt` (`auto` — первая ссылка в раскладке через
`browser_layout_click_target`) ставит указатель и нажимает A тем же путём,
что и геймпад. Лог (`A13-l2-click-pspx.log`):

```
site: downloaded t=475845 bytes=24339 status=200
click: injected at=664,16
input: A page pointer=1 aimed=1 at=664,16 panel=0
click: A href=https://www.pspx.ru/mag/index.php target=https://www.pspx.ru/mag/index.phpsite:js:24
site: downloaded t=479911 bytes=24339 status=200
exit: auto timer 20 s elapsed
exit: status 0
```

Фото-эквивалент: XBDM-кадр 640×480 `A13-l2-pspx-shot.png` (страница pspx.ru:
«Магазин», «Форум», «Оплата и доставка», карточка PlayStation Vita и т.д.;
снимок телефонирует при захвате).

## 3. Реестр патчей

`docs/PATCHES.md` переписан под v1.0.0: таблица «файл → патч → зачем →
лицензия» по строкам:

- действующий движок htmlayout (MIT, наши правки GPL-2.0-only):
  `include/htmlayout/htmlayout_c.h`, `src/c_api/htmlayout_c.cpp` (патчи
  `htmlayout-viewport-hit-test.patch` + `htmlayout-trickweb360.patch`),
  `src/css/cascade.cpp`, `src/css/length.cpp`, `src/css/length.h`,
  `src/layout/box.cpp` (`htmlayout-trickweb360.patch`, 6 файлов),
  `src/css/shorthand.cpp` (`htmlayout-grid-template.patch`) — итого 6 файлов
  основного патча + скриптовые патчи;
- NetSurf/L1-стенд (в XEX v1.0.0 не входит): `content/fetch.c` и др.
  (GPL-2.0-only), `content/llcache.c` (4 патча), `hlcache.c`, `layout.c`,
  `box_construct.c`; libcss `language.c` (MIT); PlutoVG `plutovg-blend.c` (MIT);
- таблица происхождения инструментов и лицензий сохранена.

## 4. Релизный комплект `release/v1.0.0/`

Состав (12 файлов, без `url.txt`, `upscale.txt`, `images.txt`):

| файл | размер | примечание |
|---|---:|---|
| `default.xex` | 11 096 064 | = `TrickWeb360-a13.xex` |
| `default.xex.sha256` | 78 | `02fd5260…  default.xex` |
| `cacert.pem` | 188 900 | корни HTTPS (обязателен) |
| `reader.ttf` | 759 720 | основной шрифт |
| `web-bold.ttf` | 705 684 | |
| `web-italic.ttf` | 635 416 | |
| `web-bolditalic.ttf` | 643 292 | |
| `web-mono.ttf` | 340 712 | |
| `settings.ini` | 784 | шаблон (прокси закомментирован) |
| `README.txt` | 6 758 | инструкция + 7 ограничений |
| `LICENSE` | 17 984 | GPL-2.0-only |
| `NOTICE` | 3 612 | уведомления |

Проверка на консоли по XBDM (чистая папка `HDD:\TrickWeb360-v100`, туда
залиты только 12 файлов комплекта; `default.xex` залит `xbdm_sync.py` со
сверкой SHA-256):

1. **Старт без каких-либо файлов-хуков** (только `exit.txt=12` на время
   теста): `device: prompt count=2 default=game:`, `proxy: disabled`,
   `cookies: jar=game:/cookies.txt entries=0 loaded=0`,
   `display: 1280x720 scaled to the 1920x1080 output`, `exit: auto timer 12 s
   elapsed`, `exit: status 0`; лог `default.log` создан в новой папке.
2. **Страница из комплекта** (временные `url.txt=https://example.com/`,
   `TrickWeb360-device.txt=root=game:`, `exit.txt=14`): `device: root=game:
   dir=game:/`, `site: downloaded t=900671 bytes=577 status=200`,
   `fonts: loaded regular=1 bold=1 italic=1 bi=1 mono=1 ms=277`,
   `layout: done ms=788 canvas=1280x720 decoded=0 css=1`,
   `exit: status 0`. HTTPS прошёл с `cacert.pem` из комплекта, шрифты
   прочитаны из папки XEX.
3. Временные файлы и созданные титулом `cookies.txt`, `TrickWeb360.log`,
   `cacert-updated.*` из тестовой папки удалены — там снова только 12 файлов
   комплекта (плюс пустой каталог `ls`, созданный хранилищем).

## 5. README и BUILD

- `README.md` переписан под v1.0.0: что это, версия/SHA-256, запуск,
  управление, `settings.ini` (прокси), что работает (A1–A12 + рендер/сеть/
  видео/дисплей), **честный список ограничений из 8 пунктов** (YouTube/VK/
  DRM/SPA; скорость ~10–12 с; неполный JS и iframe; частичный Grid/fallback;
  прокси без видео; нет скачивания/печати/тёмной темы; лицензионные
  отклонения Apache-2.0 и флейк сети; отсутствие NetSurf-пути), сборка,
  лицензия.
- `BUILD.md` и `docs/BUILD.md` обновлены: правильная цель сборки
  `TrickWeb360` → `build-release/TrickWeb360.xex`, порядок
  `build-deps.sh` → `build-vendor-libs.sh` → `build-htmlayout.sh` →
  `configure-release.sh`, `CURL_DISABLE_PROXY=OFF`, хост-стенд, упаковка
  комплекта/архива и команда GitHub Release.
- `release/v1.0.0/README.txt` — краткая инструкция для флешки с теми же
  7 ограничениями.

## 6. Исходники и REPORT-STATE

- `trickweb360-src-20261231.tar.gz` — дерево репозитория v1.0.0 без `.git`,
  `release/` (бинарный комплект) и `__pycache__`; контрольная сумма —
  в `trickweb360-src-20261231.tar.gz.sha256` рядом с архивом
  (`D:\1\TrickWeb360-release-v1.0.0\`). Распаковка проверена (см. итог в
  `REPORT-STATE-2026-12-31.md`).
- `docs/reports/REPORT-STATE-2026-12-31.md` — состояние на релиз: SHA-256,
  что закрыто (P0–P8, A1–A13), проверки, ограничения и долги.
- `docs/reports/RELEASE-NOTES-v1.0.0.md` — заметки для GitHub Release.

## 7. GitHub Release v1.0.0 — опубликовано

GitHub Release v1.0.0 создан через GitHub API (токен передан владельцем,
в файлы не записывался):

- <https://github.com/PS3Forever12/trickweb360/releases/tag/v1.0.0>
  (name «TrickWeb360 v1.0.0», notes — `RELEASE-NOTES-v1.0.0.md`);
- git: коммит `bd9121763db19ebc4ac903cb0fa01037674f5063` (A13) отправлен в
  новую ветку `release/v1.0.0` и тег `v1.0.0`; ветка `main` в репозитории
  осталась прежней (история Test99, не связана с локальной — не перезаписана);
- ассеты релиза (загружены, state=uploaded):
  `default.xex` (11 096 064 Б),
  `default.xex.sha256` (78 Б),
  `trickweb360-src-20261231.tar.gz` (7 267 491 Б),
  `trickweb360-src-20261231.tar.gz.sha256` (98 Б); sha256 архива —
  `ae239deab5dbff0fade3a37c167d72932e6d9667edc143b30ed7f795ed107a97`;
- тексты и команда публикации — `BUILD.md` п. 7, `RELEASE-NOTES-v1.0.0.md`.

## 8. Черновик поста

`docs/reports/POST-habr-reddit-gbatemp-v1.0.0.md`: Habr с заголовком
«Слесарь КИПиА сделал браузер для Xbox 360» (полный текст), английские
версии для Reddit (r/xbox360, r/homebrew) и GBAtemp. Во всех — честный
список ограничений и ссылки на релиз/исходники.

## Чек-лист приёмки

| пункт | статус |
|---|---|
| реестр патчей: файл → патч → зачем → лицензия (6 файлов + скриптовые патчи) | ✅ `docs/PATCHES.md` |
| L2 signoff: клик A → `click:` на pspx + PNG по XBDM | ✅ `REPORT-L2-signoff-2026-12-15.md`, `A13-l2-click-pspx.log`, `A13-l2-pspx-shot.png` |
| релизный комплект: один XEX, шрифты, `settings.ini`, `README.txt`; без `url.txt`/`upscale.txt`/`images.txt` | ✅ `release/v1.0.0/` (12 файлов) |
| комплект распаковывается на чистой флешке, XEX стартует | ✅ консоль, чистая папка `HDD:\TrickWeb360-v100`: устройство-экран → `exit: status 0`; страница `example.com` → `fonts loaded=…`, `status=200`, `exit: status 0` |
| README честный: 5–7 ограничений | ✅ 8 пунктов, в т.ч. YouTube/VK/DRM, ~12 с, Grid, iframe, прокси-видео, лицензии |
| `verify-xb360.py` зелёный, `VSX=0` | ✅ 211 страниц, digests match, VSX=0, VMX=1752 |
| архив `trickweb360-src-20261231.tar.gz` + REPORT-STATE | ✅ создан, распакован и проверен; `REPORT-STATE-2026-12-31.md` |
| GitHub Release v1.0.0 | ✅ <https://github.com/PS3Forever12/trickweb360/releases/tag/v1.0.0> (ветка `release/v1.0.0`, тег `v1.0.0`, 4 ассета) |
| черновик поста Habr/Reddit/GBAtemp | ✅ `POST-habr-reddit-gbatemp-v1.0.0.md` |
