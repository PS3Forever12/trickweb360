# TrickWeb360 — Test70-cancel-fix

Дата: 2026-12-10
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test70-cancel-fix/` (`latest` переключён)
GitHub: **https://github.com/PS3Forever12/trickweb360** (коммит `7fdb948c9`)

```
default.xex   11 399 168 байт
sha256        455c46a1b3a6982bed8572bc6caa5420c0a859a15d11d312c6e35c77ca0fe095
reader.ttf    57f73e11f5199943…  (та же гарнитура, что в Test55…Test69)
XEX2, PowerPC big-endian, 212 проверенных страниц образа — digests match
```

## Что чинилось (4 бага из лога Test69)

### 1. A во время загрузки: очередь убрана, теперь «отменил и стартуй»

Корень проблемы оказался глубже, чем «очередь бесит»: в Test68 `working` мог стать `false`
(или остаться `true`, а `submit` из поиска ничего не проверял), и `start_navigation()`
запускал **второй поток на тот же `nav`**. Два потока писали `nav->layout`, `nav->image`,
`page` — отсюда и «третья навигация сама по себе», и потенциальные краши.

Сделано:
* в `struct navigation` добавлен `atomic_bool alive` — его ставит сам поток
  (`navigate()` на входе = `true`, на выходе = `false`);
* submit-блок проверяет `alive`: если поток жив — текущая загрузка отменяется
  (`nav->cancel` + `layout_abort`), цель кладётся в `pending_url`, и **новая навигация
  не стартует, пока поток не завершился**; как только завершилась — стартует сама;
* `queued_url`, `APPLY_QUEUED_NAVIGATION` и строки `input: A queued while loading`,
  `input: queued navigation starts` **удалены**;
* новые строки лога:
  `input: A during load -> cancel, pending url=…`,
  `input: pending navigation starts url=…`,
  `input: A on page while loading url=…`;
* статус-строка на экранах: `Opening next: <url>` / `Loading: <url> (B cancels, A opens another)`;
* обработчики site/media больше не ветвятся по `working` — один механизм на все входы.

### 2. `site: metrics parse_ms=101778`

`site_pending/site_started_ms` ставились только в обработчике экрана сайтов и переживали
отмену и переход из поиска → в метрику попадало время предыдущей MDN-загрузки.
Теперь тайминги ставятся в submit-блоке на старте **каждой** навигации (и обнуляются,
если старт не удался), а `elapsed` считается только при `site_started_ms != 0`.
Добавлен лог `site: navigation started t=<мс> url=…` — по нему видно, что отсчёт свежий.

### 3. `layout: css budget hit applied=0 bytes=0, rest skipped`

`css_deadline` (5 с) взводился в конструкторе layout — то есть **до** парса, и на больших
страницах истекал раньше первого `import_css`: CSS не применялся вообще (pspx в Test69:
`css=0`, хотя файл лежал в кэше). Это ровно тот класс бага, что чинили в Test59 для
`resource_deadline`.

Сделано: `css_deadline` удалён, остались только настоящие лимиты — 6 файлов и 512 КБ.
Сообщение о бюджете больше не печатается из-за неудачной загрузки файла (для этого
отдельный счётчик).

### 4. memguard, который ничего не ограничивал

Было: `allowed = min((free − 24 МБ)/128, 2 МБ)`, и guard сравнивает это с **размером HTML**.
При `free=448 МБ` получается 3,4 МБ → срезается потолком 2 МБ; при `free=269 МБ` — 2,0 МБ.
То есть «разрешено» всегда ~2 МБ HTML, а страница в 2,5 МБ отклонялась, хотя консоль её тянет.

Сделано: `LAYOUT_DOM_MULTIPLIER` 128 → 8, потолок 2 МБ убран, нижняя граница 192 КБ → 1 МБ.
Стало: `free=448 МБ → allowed≈4,6 МБ`, `free=269 МБ → allowed≈3,0 МБ`. Лог тот же:
`layout: begin … free=…MB allowed=…`.

## Что в себя включает сборка

Test69 (markup_prune −19…−47 % байт, −17…−24 % парса; кэш глифов; стек навигации 4 МБ;
GIF через libnsgif, BMP через libnsbmp) + Test67/66 (QuickJS-NG 0.18, PlutoSVG, WOFF2,
HarfBuzz, zlib-ng, 5 TTF) + Test65 (терпимый к промахам клик).

## Как проверить

1. Открой MDN → нажми B → сразу A на любой сайт. В логе:
   `input: B cancels the running navigation`, затем
   `input: A during load -> cancel, pending url=site:https://…`,
   затем `navigation: cancelled by B, results discarded` и
   `input: pending navigation starts url=…` — **одной** навигации в момент времени.
2. `site: metrics parse_ms=` теперь сравнимо с `layout: done ms=` + время загрузки,
   без чужих 90 секунд.
3. pspx: `layout: css budget hit` либо исчезнет, либо будет `applied=1…N` —
   стиль должен применяться (проверь, что страница стала «зализанной», а не голой).
4. Большая страница (2–4 МБ HTML): смотри `allowed=` в `layout: begin` — теперь мегабайты,
   а не 2097152.

## GitHub

```
github.com/PS3Forever12/trickweb360            (176 файлов, ~8,9 МБ истории)
  AGENTS.md                      — правила, структура, состояние, очередь задач
  docs/HANDOFF.md                — что не закончено
  docs/AGENT-SETUP.md, docs/ONLINE.md
  docs/reports/отчёт_Test*.md    — история Test55…Test69 (+ этот отчёт)
  gui-sources/native/            — весь код (console.c, layout_litehtml.cpp, markup_prune.c, …)
  scripts/                        — configure-release.sh, build-deps.sh, build-vendor-libs.sh, deps.tsv
  tools/                          — хост-замеры (host_count/host_scroll/host_images/host_render/prune_host) и патчи
  release/Test70-cancel-fix/      — default.xex + sha256 + шрифты
```

Для любой нейросети достаточно дать:
`https://raw.githubusercontent.com/PS3Forever12/trickweb360/main/AGENTS.md`
и, при необходимости, `…/docs/HANDOFF.md`.

⚠️ **Токен, который ты прислал в чат, больше нигде не сохранён** (в `.git/config` его нет —
remote переведён на обычный HTTPS-URL, временные скрипты вычищены). Тем не менее он
засветился в переписке — лучше отзови его на GitHub (Settings → Developer settings →
Personal access tokens → Delete) и дай следующий, когда понадобится push снова.

### 5. Гонка при старте потока (дополнение к фиксу #1)

`nav->alive` ставился внутри тела потока — между `pthread_create()` и началом тела UI
успевал увидеть `alive == false` и снова запустил второй поток на тот же `nav`. Теперь флаг
ставится **до** `pthread_create()` в `start_navigation()` и снимается, если поток не создался
(иначе навигация встала бы навсегда). Бэкап: `console.c.bak-alive-race-131921`.

## Откат

```
console.c.bak-cancel-122406                → фикс #1
console.c.bak-parsems-122417               → фикс #2
layout_litehtml.cpp.bak-cssbudget-122417   → фикс #3
console.c.bak-alive-race-131921             → фикс #5 (alive до pthread_create)
console.c.bak-memguard-122417              → фикс #4
```
