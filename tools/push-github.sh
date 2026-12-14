#!/bin/bash
# Зеркалим текущее состояние репозитория на GitHub.
# Токен берётся только из окружения, в .git/config не попадает.
#   export GH_TOKEN=ghp_…   # scope: repo
#   bash tools/push-github.sh "TestNN: короткое описание"
set -e
SRC=${REPO_DIR:-}
if [ -z "$SRC" ]; then SRC=$(cd "$(dirname "$0")/.." && pwd); fi
cd "$SRC" || exit 1
: "${GH_TOKEN:?Нужен GH_TOKEN (export GH_TOKEN=…)}"
full=${GH_REPO:-PS3Forever12/trickweb360}
msg=${1:-"Test: обновление"}
export GIT_TERMINAL_PROMPT=0

git add LICENSE NOTICE LICENSES .gitignore AGENTS.md README.md BUILD.md DEPENDENCIES.md BIG_ENDIAN.md \
        cmake docs gui-sources scripts tools release 2>/dev/null || true
if ! git diff --cached --quiet; then
  git commit -m "$msg"
else
  echo 'нет изменений для коммита'
fi

git push -q "https://x-access-token:${GH_TOKEN}@github.com/${full}.git" main:main
git remote set-url origin "https://github.com/${full}.git" 2>/dev/null || true
grep -q 'x-access-token' .git/config && { echo 'ОШИБКА: токен попал в .git/config'; exit 1; }
echo "запушено в https://github.com/${full} ($(git log --oneline -1))"
