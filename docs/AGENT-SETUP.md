# Как подключить Codex (или другой агент) к этому проекту

## 1. Где лежит проект

```text
WSL (Ubuntu, root):   /root/xb360-web-src/XB360-WEB-SRC
Windows-путь:         \\wsl.localhost\Ubuntu\root\xb360-web-src\XB360-WEB-SRC
```

Тулчейн, исходники, `deps/`, `xenon-libs/` и `build-release/` — всё внутри этой папки,
никакого внешнего состояния для сборки нет (vendored-исходники тоже скопированы в `deps/`).

## 2. Что агент обязан прочитать первым

1. `AGENTS.md` в корне репозитория — правила, структура, текущее состояние, задачи.
2. `docs/HANDOFF.md` — что не закончено и очередь Test68+.
3. `docs/reports/отчёт_Test*.md` — история изменений по сборкам (13 файлов).
4. `стратегия_развития_браузера.md` (в `docs/reports/`) — план по скорости и функциям.

## 3. Запуск Codex

```bash
wsl -d Ubuntu -u root
cd /root/xb360-web-src/XB360-WEB-SRC
codex            # подхватит AGENTS.md автоматически
```

Если Codex запускается из Windows, укажи рабочую папку `\\wsl.localhost\Ubuntu\root\xb360-web-src\XB360-WEB-SRC`
или работай внутри WSL (второе надёжнее: сборка живёт там).

## 4. Команды, которые агенту нужно уметь выполнять

```bash
# конфигурация (все -D уже прописаны)
bash scripts/configure-release.sh

# сборка
cmake --build build-release --target TrickWeb360 --parallel 4

# проверка, что это валидный XEX для 360
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360

# пересборка внешних статических библиотек (zlib-ng, opus, sheenbidi, harfbuzz, ffmpeg+h264)
DEPS=$PWD/deps XENON_LIBS=$PWD/xenon-libs XSDK_TOOLCHAIN=$PWD/xsdk-gcc \
  bash scripts/build-vendor-libs.sh
```

Окружение для скриптов задаётся в `scripts/build-all.sh`:
`DEPS=$SRC/deps`, `XSDK_TOOLCHAIN=$SRC/xsdk-gcc`, `XENON_LIBS=$SRC/xenon-libs`.

## 5. Упаковка релиза (пример готового скрипта)

```bash
rel=/mnt/d/1/XB360-WEB-RELEASE/TestNN-<name>
mkdir -p "$rel"
cp build-release/TrickWeb360.xex "$rel/default.xex"
cp gui-sources/assets/reader.ttf gui-sources/assets/web-*.ttf "$rel/"
(cd "$rel" && sha256sum default.xex > default.xex.sha256)
ln -sfn TestNN-<name> /mnt/d/1/XB360-WEB-RELEASE/latest
```

- Готовые образцы упаковки: `tools/package-test6[2-7].sh`.

## 6. Куда смотреть при отладке

- Лог с консоли: `E:\XB360-WEB-Test40\default.log` (пишется на USB-накопитель рядом с `.xex`).
  Ключевые префиксы строк: `layout:`, `css:`, `html: prepass`, `prefetch:`, `input:`, `click:`,
  `gate:`, `site:`, `mem:`, `search:`, `page:`.
- Хост-тесты парсера (x86, без консоли): `tools/host_count.cpp`, `tools/host_stages.cpp`,
  `tools/host_png.cpp` + `tools/run-fonts-test.sh`. Шрифты для хоста лежат в `/root/game:/`.
- Точечные python-патчи как образец стиля правок: `tools/{abutton,linkhit,webfont,plutosvg,harfbuzz}-patch.py`.

## 7. Красные линии (не менять без явного запроса пользователя)

`gui-sources/native/video_mp4.c`, `audio_wav.c`, `video_range.c`, `deps/h264bsd/*`,
performance HUD, `renderer_lexbor.c` (парсер DDG), функция `browser_image_init`.

Порядок правки: сначала `cp file.c file.c.bak-<tag>-<HHMMSS>`, затем точечный diff
(python: `assert text.count(old) == 1`), затем сборка + `verify-xb360.py`,
затем отчёт `отчёт_TestNN-<name>.md`.

## 8. Рекомендуется (по желанию пользователя)

Репозиторий пока **не** под git. Для агента это минус: нет диффов и откатов. Если согласен —

```bash
cd /root/xb360-web-src/XB360-WEB-SRC
git init -b main
printf 'build-release/\nxenon-libs/work/\n*.bak-*\ndefault.log\n' > .gitignore
git add -A && git commit -m "Test67-quickjs018: plutosvg, woff2, harfbuzz, zlib-ng, quickjs-ng 0.18"
```

`deps/` и `xenon-libs/` лучше не коммитить целиком (тяжёлые), а держать в `.gitignore`
со списком нужных подкаталогов — или подключить как submodule по `scripts/deps.tsv`.
