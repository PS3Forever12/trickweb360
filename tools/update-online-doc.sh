#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
DOC="/mnt/c/Users/PS3Forever/Documents/Проект по умолчанию"
cd "$SRC" || exit 1

cat > docs/ONLINE.md <<'MD'
# Контекст TrickWeb360 в сети

## Основной источник — GitHub (публично, бессрочно)

**https://github.com/PS3Forever12/trickweb360** (ветка `main`)

| зачем нужен | ссылка |
|---|---|
| правила, структура, состояние проекта, очередь задач | https://raw.githubusercontent.com/PS3Forever12/trickweb360/main/AGENTS.md |
| что не закончено и первые команды после подключения | https://raw.githubusercontent.com/PS3Forever12/trickweb360/main/docs/HANDOFF.md |
| как подключить агента (Codex/Claude/Gemini) | https://raw.githubusercontent.com/PS3Forever12/trickweb360/main/docs/AGENT-SETUP.md |
| история сборок Test55…Test70 | https://github.com/PS3Forever12/trickweb360/tree/main/docs/reports |
| стратегию развития | https://raw.githubusercontent.com/PS3Forever12/trickweb360/main/docs/reports/%D1%81%D1%82%D1%80%D0%B0%D1%82%D0%B5%D0%B3%D0%B8%D1%8F_%D1%80%D0%B0%D0%B7%D0%B2%D0%B8%D1%82%D0%B8%D1%8F_%D0%B1%D1%80%D0%B0%D1%83%D0%B7%D0%B5%D1%80%D0%B0.md |
| код | https://github.com/PS3Forever12/trickweb360/tree/main/gui-sources/native |
| сборка/зависимости | https://raw.githubusercontent.com/PS3Forever12/trickweb360/main/scripts/configure-release.sh , https://raw.githubusercontent.com/PS3Forever12/trickweb360/main/scripts/deps.tsv |
| готовый XEX последнего теста | https://github.com/PS3Forever12/trickweb360/tree/main/release |

В git намеренно не входят (восстанавливаются скриптами): `deps/`, `xenon-libs/`,
`xsdk-gcc/`, `toolchain-work/`, `build-release/`, `bin/`, `*.bak-*`.

## Как дать это нейросети

1. **Модель с доступом к URL/репозиториям** — дай ссылку на `AGENTS.md` и скажи
   «прочитай AGENTS.md, затем docs/HANDOFF.md, потом нужные файлы из
   gui-sources/native».
2. **Модель без интернета** — скопируй целиком `AGENTS.md` (20 КБ) + нужный файл кода.
   Для вопросов по рендеру — `layout_litehtml.cpp` + `image_decode.c`; по кнопкам и
   загрузке — `console.c`; по скорости — `markup_prune.c`.
3. **Очень маленькое окно** — достаточно `AGENTS.md`, разделы 0–4 и 7.

## Зеркала в виде одноместных паст (на случай, если GitHub недоступен)

| файл | ссылка |
|---|---|
| CONTEXT-FULL (AGENTS + HANDOFF + AGENT-SETUP + все отчёты Test55…Test66 + стратегия + индекс sha256) | https://dpaste.org/g7dcg |
| SOURCES-1: console.c, renderer*, html_preprocess, markup_prune, charset | https://dpaste.org/Twz1f |
| SOURCES-2: layout_litehtml, image_decode, media_fit | https://dpaste.org/G0oaw |
| SOURCES-3: transport, gate, page_script, экраны | https://dpaste.org/8m4eN |
| резервное зеркало CONTEXT-FULL (чистый текст) | https://termbin.com/y5mz |

Сырой текст пасты — добавить `/raw` к URL. Пасты собраны до Test70; самый свежий
материал всегда в GitHub.

## Перезаливка после изменений

```bash
bash tools/build-context-pack.sh && bash tools/build-source-packs.sh && bash tools/upload-packs-never.sh   # пасты
git add -A && git commit -m "…" && git push            # GitHub (нужен токен с repo)
```

MD
cp -f docs/ONLINE.md "$DOC/контекст-в-сети.md"
echo 'docs/ONLINE.md обновлён'
