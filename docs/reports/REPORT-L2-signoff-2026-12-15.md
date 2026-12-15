# L2 signoff — клик A на pspx.ru и фото-эквивалент (15.12.2026)

**Сборка:** `TrickWeb360-a13.xex` (релизный v1.0.0), SHA-256
`02fd5260b1b579bdba8d6cbe123bdf35683e35e4a22eff6ce636ac35ac4b11ea`,
211 страниц, digests match, VSX=0, VMX=1752.
**Стенд:** консоль 192.168.31.122; `url.txt = https://pspx.ru/`, `exit.txt = 20`,
`settings.ini` пуст, `TrickWeb360-device.txt = root=game:`.

## Клик A → `click:` в логе

Геймпад по XBDM не нажать, поэтому в `console.c` добавлен разовый файловый
хук приёмки `game:/click.txt` (по аналогии с `url.txt`/`exit.txt`): содержимое
`x,y` (пиксели экрана) или `auto` — найти первую ссылку в раскладке
(`browser_layout_click_target`) и подставить указатель в её точку. Дальше
клик идёт **тем же путём, что у геймпада**: `pointer` →
`page_point_of_pointer` → hit-test → `browser_layout_click_target` → строка
`click: A href=… target=…`. Файл жил только в тестовых рейсах и в релизный
комплект не входит.

Лог рейса (`A13-l2-click-pspx.log`):

```
proxy: disabled
site: downloaded t=475845 bytes=24339 status=200
layout: done ms=1703 canvas=1280x720 decoded=33 css=1
layout: done ms=2068 canvas=1280x720 decoded=33 css=1
click: injected at=664,16
input: A page pointer=1 aimed=1 at=664,16 panel=0
click: A href=https://www.pspx.ru/mag/index.php target=https://www.pspx.ru/mag/index.phpsite:js:24
site: downloaded t=479911 bytes=24339 status=200
layout: done ms=1170 canvas=1280x720 decoded=33 css=1
layout: done ms=1491 canvas=1280x720 decoded=33 css=1
exit: auto timer 20 s elapsed
exit: status 0
```

- pspx.ru загрузился (24 339 Б, 33 картинки, css=1), JS включён по белому
  списку (`reason=whitelist` в полном логе).
- Указатель `664,16` попал в ссылку «Магазин» (`/mag/index.php`), hit-test
  вернул `click: A href=… target=…`, после клика загрузка второй страницы
  прошла (24 339 Б, status=200), `exit: status 0`.
- `target=…index.phpsite:js:24` — существующий формат строки (к target
  дописываются префикс `site:js:` и id узла `24`, без разделителя); формат
  не менялся.

## Фото-эквивалент — PNG по XBDM

Рейс без `click.txt` (та же сборка, `https://pspx.ru/`, `exit.txt = 20`);
на 10-й секунде снят XBDM-кадр 640×480:

- `D:\1\TrickWeb360-net-fault-2\A13-l2-pspx-shot.png`

На кадре читается страница pspx.ru: «Магазин», «Форум», логотип PSP,
`info@pspx.ru`, «Оплата и доставка», «Рейтинг продаж PSV», карточка
«Sony PlayStation Vita Slim 3G/WiFi Black» и фотографии товаров.
XBDM-снимок телефонирует (читает кадр во время вывода) — это артефакт
захвата, не страницы.

## Итог

| пункт L2 signoff | статус |
|---|---|
| клик A → `click: A href=… target=…` на pspx.ru | ✅ `A13-l2-click-pspx.log` |
| фото-эквивалент PNG по XBDM | ✅ `A13-l2-pspx-shot.png` (640×480) |
| реестр патчей | ✅ `docs/PATCHES.md` (файл → патч → зачем → лицензия) |
| `exit: status 0` | ✅ оба рейса |
