#!/bin/bash
set -e
SRC=/root/xb360-web-src/XB360-WEB-SRC
cd "$SRC" || exit 1
: "${GH_TOKEN:?GH_TOKEN required}"
full=PS3Forever12/trickweb360

# токен не должен оставаться в .git/config
git remote remove origin 2>/dev/null || true
git remote add origin "https://github.com/${full}.git"
grep -c 'ghp_\|x-access-token' .git/config || echo 'в .git/config токена нет'
git remote -v

echo '--- состояние на GitHub ---'
curl -s --max-time 40 -H "Authorization: Bearer $GH_TOKEN" "https://api.github.com/repos/${full}" \
 | python3 -c "import json,sys; d=json.load(sys.stdin); print('url:', d.get('html_url')); print('private:', d.get('private')); print('default_branch:', d.get('default_branch')); print('size KB:', d.get('size')); print('pushed_at:', d.get('pushed_at'))"
curl -s --max-time 40 -H "Authorization: Bearer $GH_TOKEN" "https://api.github.com/repos/${full}/commits?per_page=1" \
 | python3 -c "import json,sys; d=json.load(sys.stdin)[0]; print('HEAD:', d['sha'][:9], '|', d['commit']['message'].splitlines()[0])"
echo '--- описание репозитория ---'
curl -s --max-time 40 -X PATCH -H "Authorization: Bearer $GH_TOKEN" "https://api.github.com/repos/${full}" \
 -d '{"description":"TrickWeb360 — веб-браузер для оригинального Xbox 360 (PowerPC Xenon, XEX2). litehtml+gumbo, Lexbor, QuickJS-NG 0.18, curl-xenon+mbedTLS+nghttp2, PlutoSVG, HarfBuzz, WOFF2, zlib-ng, NetSurf GIF/BMP.","homepage":"https://raw.githubusercontent.com/PS3Forever12/trickweb360/main/AGENTS.md","has_wiki":false,"topics":["xbox-360","powerpc","xenon","browser","homebrew","xex","c","cpp"]}' \
 | python3 -c "import json,sys; d=json.load(sys.stdin); print('ok:', d.get('description','')[:60])"
