# TrickWeb360 — Test59-allfixes (фиксы #1, #2, #3, #4, #5)

Дата: 2026-12-10
Основание: план `deepseek_markdown_20261209_5c04a5.md` + анализ 8 багов
Релиз: `/mnt/d/1/XB360-WEB-RELEASE/Test59-allfixes/` (`latest` переключён)

```
default.xex   9 097 216 байт
sha256        1fd8a42988c6c48d68fc6c84cfa27c396ecdece4d6e6bd32bcac1e9ea07a051e
reader.ttf    759 720 байт  (sha256 57f73e11f51999432bf7ab22ce55b6f945d5eca1bf824404cfa9ec2e3718c84e)
```

```
XEX2, PowerPC big-endian, Xbox PE, ELF entry 0x827864c8, 165 verified image pages
Header, import and image digests match.
```

Сборка: `cmake --build build-release --target TrickWeb360 --parallel 4` — без `error:` и без
новых `warning:`. `xenia_scan: 116 instructions` — не ошибка (анализатор Xenia).

---

## Отчёт по форме Фазы I

```
Фиксы применены:
  #1 deadline arm (arm_deadline + grace 20 + hard_stop 20s + import_css guard)  OK
  #2 prefetch 6000 + CSS_PREFETCH_LIMIT 32→8                                     OK
  #3 DDG: retry при 202/401/429 в двух местах; hint-заголовки НЕ удалены         OK (с отклонением, см. ниже)
  #4 fragment-фильтр "#..." + клик при скрытом курсоре                            OK
  #5 culled-счётчик + culled в статистике и в логе                                OK

Сборка:   OK
Упаковка: OK
Путь:     /mnt/d/1/XB360-WEB-RELEASE/Test59-allfixes/default.xex
Размер:   9097216 bytes
SHA256:   1fd8a42988c6c48d68fc6c84cfa27c396ecdece4d6e6bd32bcac1e9ea07a051e
```

---

## Что именно изменено

### #1 — deadline больше не «сгорает» на парсинге
`layout_litehtml.cpp`

```
179: const clock::time_point hard_stop = clock::now() + std::chrono::seconds(20);
180: bool deadline_armed = false;   181: void arm_deadline() { ... 8 с от первого запроса ... }
341: arm_deadline();
342: if (image_requested > 20 && clock::now() >= resource_deadline) { ++image_deadline_skipped; return 0; }
346: if (clock::now() >= hard_stop) return 0;
525: import_css: (...) || (deadline_armed && clock::now() >= resource_deadline)
```

Дедлайн взводится при **первом** запросе ресурса, а не в конструкторе; первые 20 картинок
пробуются всегда; `hard_stop` 20 с — страховка от 20 × 6 с таймаутов. `import_css` больше не
отказывается грузить CSS «вслепую», пока дедлайн не взведён.

### #2 — prefetch короче
`transport.c:827` → `PREFETCH_DEADLINE_MS = 6000` (было 9000).
`html_preprocess.c:258` → `CSS_PREFETCH_LIMIT = 8` (было 32): из inline `<style>` прогревается
не более 8 `url(...)`.

### #3 — DDG: retry вместо Mojeek
`console.c`

```
434: static bool search_challenge_status(long status)   /* 202, 401, 429 */
439: static bool duckduckgo_search_address(const char *address)
445: static void search_challenge_pause(void)           /* nanosleep 2 с */
473: retry в google→ddg fallback (load_search_results)
875: retry для прямого DDG URL (SEARCH submit идёт сюда)
```

В логе появится:

```
search: provider=ddg challenge HTTP 202 -> retry once
search: provider=ddg retry HTTP 200 bytes=34226
search: provider=ddg links=10
```

**Отклонение от плана (важно): hint-заголовки НЕ удалял.** Причина:
`transport.c:403` — `bool resource = kind >= REQUEST_RESOURCE;`, а `DPR/Viewport-Width/Save-Data`
добавляются только `if (resource)` (`transport.c:426-431`). Запрос страницы поиска идёт через
`fetch_page(... REQUEST_PAGE)` (`transport.c:522`) и `fetch_browser_page(... REQUEST_BROWSER)`
(`:559`), то есть **в DDG-запросе этих заголовков никогда не было** — их удаление не могло повлиять
на 202. Заодно они полезны для картинок (CDN видит `DPR: 1`/`Save-Data: on` и отдаёт лёгкий
вариант), поэтому removing их ухудшил бы трафик. Если всё равно нужно убрать — это
`transport.c:428-430`, три строки.

### #4 — клики
`layout_litehtml.cpp:719`:

```diff
- if (href && *href && std::strcmp(href, "#") != 0) {
+ if (href && *href && href[0] != '#') {
```

Все `#top`, `#post1305877` (14 штук на pspx) больше не считаются ссылкой → нет ложной
перезагрузки страницы на collapse-кнопках.

`console.c` — новая функция `page_click_at_last_pointer()` (`:1503`, плюс заглушка без
`XB360_LAYOUT` на `:1536`), флаг `pointer_aimed` (`:1889`, `:1956`) и ветка A при скрытом
курсоре (`:2224`):

```c
if (!pointer.visible) {
    if (!pointer_aimed || !page_click_at_last_pointer(nav, &pointer, width, height,
                                                     media_aspect, &submit))
        action = toolbar;
}
```

После прокрутки D-pad нажатие A теперь ведёт по ссылке в последней позиции курсора
(лог: `click: hidden pointer, following link at 612,304`). `pointer_aimed` нужен, чтобы первый
A на свежей странице (курсор по умолчанию в центре и не показывался) не привёл к случайному
переходу — как и раньше, откроется тулбар.

### #5 — culled (только диагностика)
`layout_litehtml.cpp:172` (`unsigned image_culled = 0;`), `:412` (инкремент в ветке
`area.left >= area.right || ...`), `:644` (`stats->culled`), `layout_litehtml.h:23`
(`unsigned culled;`), `console.c:1050` — строка лога:

```
layout: images requested=474 decoded=22 fetch_failed=0 decode_failed=0 deadline=452 \
budget_skipped=0 drawn=6 draw_skipped=0 culled=16
```

Теперь `drawn=0` при `decoded=9` читается однозначно: либо `culled` (всё ниже фолда — норма),
либо `draw_skipped` (не хватило бюджет отрисовки — проблема).

---

## Отклонения и замечания к плану

| Пункт плана | Что сделано | Почему |
|---|---|---|
| #3 «убрать DPR/Viewport-Width/Save-Data» | **не сделано**, вместо этого retry | эти заголовки не отправлялись на запросы страниц (`transport.c:403, 426-431, 522, 559`), удаление не лечило 202 и ухудшило бы отдачу картинок |
| #5 «строку лога править вручную» | сделано полностью (struct + header + лог) | иначе счётчик не видно |
| #4 «если функции нет — создать» | создана + `pointer_aimed` | функция отсутствовала; без флага первый A кликал бы в центр страницы |
| `cp Test53b-height/reader.ttf` | взят `gui-sources/assets/reader.ttf` | sha Test53b = `3fdf69ca…`, а Test55–58 = `57f73e11…`; иначе шрифт рассинхронизировался бы с предыдущими сборками |
| «НЕ увеличивать pictures[48]» | не трогал, в дереве сейчас `pictures[128]` | значение поднято в Test56/58, в логах Test57/58 OOM нет; правило устарело — скажи, если вернуть 48 |
| #2 CSS_PREFETCH_LIMIT 32→8 | сделано по плану | минус: на Wikipedia/MDN прогрев inline-CSS фонов сократится с 29 до 8 URL |

---

## Риски

1. Grace в 20 картинок при худшей сети = до 20 × 6 с; сверху отрезается `hard_stop` 20 с.
2. Retry DDG блокирует поток навигации на 2 с (`nanosleep`) — интерфейс продолжает отрисовку,
   статус «Loading...» остаётся.
3. Клик при скрытом курсоре может перейти по ссылке, если последняя позиция курсора была над
   ссылкой, а A нажимался «для меню» — меню открывается Start, как и раньше.
4. `href="#..."` больше не кликабельны: якорная навигация vBulletin стала мёртвой (раньше
   давала перезагрузку страницы).

---

## Что проверить на Xbox

1. `https://en.wikipedia.org/wiki/Xbox_360`
   → `layout: images requested=474 decoded>=20 deadline<=454 drawn>=5 culled=...`
   → на экране: логотип + infobox + 2–3 картинки.
2. `https://habr.com/ru/articles/`
   → `parse_ms < 12000` (было 18360), `prefetch: urls=... stored>=20`, `decoded>=15`.
3. `https://www.pspx.ru/forum/`
   → клик по теме/разделу после прокрутки D-pad даёт переход, в логе
   `click: hidden pointer, following link at ...`; клик по красной collapse-плашке
   больше **не** перезагружает страницу; `decoded>=40 drawn>=20`.
4. SEARCH → `xbox 360`
   → `search: provider=ddg challenge HTTP 202 -> retry once` →
   `search: provider=ddg retry HTTP 200` → `provider=ddg links>=8`.
5. Media → `av-test.mp4` → `video: dropped=0/240`, `yuv_path=gpu` (эталон не тронут:
   `video_mp4.c`, `audio_wav.c`, `renderer_lexbor.c` не изменялись).

---

## Откат

Бэкапы (каждый фикс — отдельный):

```
layout_litehtml.cpp.bak-deadline3-014248   (#1)
transport.c.bak-pref2-014257               (#2)
html_preprocess.c.bak-css-014257           (#2)
console.c.bak-ddg-retry-014408             (#3)
layout_litehtml.cpp.bak-frag-014531        (#4.1)
console.c.bak-click-hidden-014546          (#4.2)
console.c.bak-helper-order-014610          (#4.2, порядок функций)
layout_litehtml.cpp.bak-culled-014610      (#5)
layout_litehtml.h.bak-culled-014610        (#5)
console.c.bak-culled-014610                (#5)
```

Полный откат к состоянию до Test59:

```bash
cd /root/xb360-web-src/XB360-WEB-SRC/gui-sources/native
cp layout_litehtml.cpp.bak-20261209-212405 layout_litehtml.cpp
cp console.c.bak-20261209-212405 console.c
cp transport.c.bak-20261209-212405 transport.c
```

## Чек-лист плана

- [x] Фаза A: Mojeek не применён; DDG URL в 2 местах; deadline 8 с в конструкторе; `PREFETCH_DEADLINE_MS=9000`
- [x] #1 `arm_deadline` + `hard_stop` + `image_requested > 20` + guard в `import_css`
- [x] #2 `PREFETCH_DEADLINE_MS = 6000`, `CSS_PREFETCH_LIMIT = 8`
- [x] #3 DDG retry (2 места); hint-заголовки оставлены с объяснением
- [x] #4 `href[0] != '#'`, `page_click_at_last_pointer`, `pointer_aimed`
- [x] #5 `image_culled` → `stats.culled` → `culled=%u` в логе
- [x] Сборка: ошибок нет
- [x] Упаковка: Test59-allfixes/default.xex + sha256 + reader.ttf, `latest` переключён
- [x] Отчёт по форме Фазы I
- [ ] Пропущено по плану: #6 (причины fetch_failed), #7 (красный блок — контент сайта), #8 (POST-форма капчи)
