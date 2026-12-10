#!/bin/bash
cd /root/xb360-web-src/XB360-WEB-SRC || exit 1
echo '--- AGENTS.md: проверочные строки ---'
grep -c 'вся обработка страницы обёрнута' AGENTS.md
grep -n 'Test70-cancel-fix\|0b. Публичное зеркало\|6b. Что чинилось\|Одна навигация за раз\|Метрики перехода\|memguard (Test70)' AGENTS.md | head -12
echo
echo '--- HANDOFF.md ---'
grep -n 'Test70-cancel-fix\|github.com/PS3Forever12\|Что починено в Test70\|Test71-video\|Test72-webm\|Test73-bidi' docs/HANDOFF.md | head -12
echo
echo '--- ONLINE.md ---'
head -20 docs/ONLINE.md
echo
echo '--- git status ---'
git status --short | head -12
git status --short | wc -l
