#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
cd "$SRC" || exit 1
: "${GH_TOKEN:?GH_TOKEN required}"
full=PS3Forever12/trickweb360

git commit -q -F - <<'MSG'
Test70-cancel-fix: отмена вместо очереди A, честный parse_ms, CSS-бюджет без css_deadline, memguard без потолка 2 МБ

Четыре бага из лога Test69 (E:\XB360-WEB-Test40\default.log):

1. A во время загрузки. Убрана очередь (queued_url/APPLY_QUEUED_NAVIGATION).
   Теперь submit-блок проверяет nav->alive: если поток навигации жив — текущая
   загрузка отменяется (nav->cancel + layout_abort), цель остаётся в pending_url,
   и навигация стартует сама, как только поток освободится. Второй поток на тот
   же nav больше не создаётся (именно он портил nav->layout/nav->image в Test68).
   Логи: "input: A during load -> cancel, pending url=…",
   "input: pending navigation starts url=…".
2. site: metrics parse_ms=101778. site_pending/site_started_ms теперь ставятся в
   submit-блоке на старте каждой навигации (а не в обработчике экрана сайтов) и
   сбрасываются при отмене; elapsed считается только при site_started_ms != 0.
   Новый лог: "site: navigation started t=… url=…".
3. layout: css budget hit applied=0. css_deadline из конструктора удалён: он
   отсчитывался до парса и съедал бюджет до первого import_css (тот же класс
   бага, что был у resource_deadline до Test59). Остались реальные лимиты:
   6 файлов и 512 КБ; сообщение о бюджете больше не печатается из-за неудачной
   загрузки файла.
4. memguard. LAYOUT_DOM_MULTIPLIER 128 → 8, потолок 2 МБ убран, нижняя граница
   192 КБ → 1 МБ. Guard сравнивает размер HTML с (free − 24 МБ)/8, поэтому при
   free=448 МБ разрешено ~4,6 МБ HTML (было всегда 2 МБ), при free=269 МБ ~3,0 МБ.

Релиз: release/Test70-cancel-fix/ (default.xex 11 399 168 байт,
sha256 ae7eee57c6efdc5a374cd08f16740b51141aa82a0ce129aeb4bd06465a74b83d, reader.ttf
57f73e11… как в Test55–Test69, web-*.ttf).

В репозитории также: AGENTS.md (правила и состояние), docs/ (HANDOFF, AGENT-SETUP,
ONLINE, отчёты Test55…Test69, стратегия), tools/ (хост-замеры и патчи), scripts/
(configure/build/fetch-deps). deps/, xenon-libs/, xsdk-gcc/, toolchain-work/,
build-release/ — в .gitignore, восстанавливаются скриптами.
MSG
git log --oneline -1
git count-objects -v | head -4
size=$(du -sh .git | cut -f1)
echo "размер .git: $size"

git remote remove origin 2>/dev/null || true
git remote add origin "https://x-access-token:${GH_TOKEN}@github.com/${full}.git"
git push -q --force -u origin main
git remote set_url origin "https://github.com/${full}.git"
echo '--- pushed ---'
git remote -v | sed 's|//x-access-token:[^@]*@|//TOKEN@|'
