# Контекст TrickWeb360 в сети (для любой нейросети)

Собрано 2026-12-10 из сборки `Test69-speed-images`. Ссылки — dpaste.org,
срок хранения «never expires», доступ только по прямой ссылке (не индексируется).
Сырой текст: добавить `/raw` к URL.

| содержимое | размер | ссылка |
|---|---|---|
| **CONTEXT-FULL**: `AGENTS.md` (правила, структура, состояние), `docs/HANDOFF.md`, `docs/AGENT-SETUP.md`, все отчёты Test55…Test69, стратегия развития, индекс исходников с sha256 | 163 КБ | https://dpaste.org/g7dcg |
| **SOURCES-1 (ядро)**: `console.c`, `renderer.[ch]`, `renderer_lexbor.c`, `html_preprocess.[ch]`, `markup_prune.[ch]`, `charset.[ch]` | 214 КБ | https://dpaste.org/Twz1f |
| **SOURCES-2 (рендер)**: `layout_litehtml.[ch]`, `image_decode.[ch]`, `media_fit.[ch]` | 103 КБ | https://dpaste.org/G0oaw |
| **SOURCES-3 (сеть/JS/экраны)**: `transport.[ch]`, `gate.[ch]`, `page_script.[ch]`, `site_screen`, `search_screen`, `home_screen` | 85 КБ | https://dpaste.org/8m4eN |

Резервное зеркало CONTEXT-FULL (чистый текст): https://termbin.com/y5mz

## Как дать это нейросети

- Модель читает URL → дать ссылку на CONTEXT-FULL + нужную часть исходников, сказать
  «прочитай сначала контекст, потом код».
- Модель без интернета → скачать по `/raw` и вставить текст (CONTEXT-FULL ≈ 163 КБ ≈ 45–50 тыс.
  токенов; SOURCES-1 ≈ 214 КБ).
- Маленькое окно контекста → только CONTEXT-FULL для вопросов по плану/архитектуре;
  `SOURCES-2` для рендера/шрифтов, `SOURCES-3` для сети и JS.

## Что не выложено намеренно

`default.xex` и шрифты (тяжёлые бинарники), `deps/`, `xenon-libs/`, `build-release/` —
всё восстанавливается скриптами `scripts/fetch-deps.sh`, `scripts/build-deps.sh`,
`scripts/build-vendor-libs.sh` и `scripts/configure-release.sh`.

## Как перезалить после изменений

```bash
bash /root/build-context-pack-run.sh    # пересобирает CONTEXT-FULL.md
bash /root/build-source-packs-run.sh    # пересобирает SOURCES-1..3
bash /root/upload-packs-never-run.sh    # грузит на dpaste и печатает новые URL
```

Скрипты лежат в `tools/` (`build-context-pack.sh`, `build-source-packs.sh`,
`upload-packs.sh`, `upload-packs-never.sh`, `verify-links.sh`), сами пакеты —
в `/root/trickweb360-context/`, актуальные ссылки — в `docs/upload-links.txt`.
