#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
cd "$SRC" || exit 1
: "${GH_TOKEN:?GH_TOKEN required}"
full=PS3Forever12/trickweb360

# история с toolchain-work (7 ГБ) не нужна — начинаем чистый репозиторий
rm -rf .git
git init -q -b main .
git config user.name "TrickWeb360"
git config user.email "trickweb360@users.noreply.github.com"
git config core.quotepath false

cat > .gitignore <<'IG'
# Каталоги, которые восстанавливаются скриптами:
# scripts/fetch-deps.sh, scripts/build-deps.sh, scripts/build-vendor-libs.sh,
# тулчейн (xsdk-gcc + toolchain-work) собираются tools/toolchain
xsdk-gcc/
toolchain-work/
deps/
xenon-libs/
build-release/
build-*/
bin/

# временные бэкапы правок
*.bak-*

# локальные логи и промежуточные объекты
default.log
*.o
*.obj
*.a
*.pdb
IG

mkdir -p release/Test70-cancel-fix
cp -f build-release/TrickWeb360.xex release/Test70-cancel-fix/default.xex
cp -f gui-sources/assets/reader.ttf gui-sources/assets/web-bold.ttf gui-sources/assets/web-italic.ttf \
      gui-sources/assets/web-bolditalic.ttf gui-sources/assets/web-mono.ttf release/Test70-cancel-fix/
(cd release/Test70-cancel-fix && sha256sum default.xex > default.xex.sha256 && sha256sum *.ttf > fonts.sha256)

git add .gitignore AGENTS.md README.md BUILD.md DEPENDENCIES.md BIG_ENDIAN.md cmake docs gui-sources scripts tools release
echo "файлов: $(git diff --cached --name-only | wc -l)"
git diff --cached --name-only | awk -F/ '{print $1}' | sort | uniq -c | sort -rn | head -10
git diff --cached --name-only | tr '\n' '\0' | xargs -0 stat -c '%s %n' 2>/dev/null | sort -rn | head -5
