#!/bin/bash
# Проверка токена без вывода его самого
tok=${GH_TOKEN:-}
if [ -z "$tok" ]; then echo 'NO TOKEN FILE'; exit 1; fi
curl -s --max-time 30 -H "Authorization: Bearer $tok" https://api.github.com/user \
  | python3 -c "import json,sys; d=json.load(sys.stdin); print('login:', d.get('login'), '| id:', d.get('id'), '| public_repos:', d.get('public_repos'))" 2>/dev/null \
  || echo 'TOKEN INVALID OR OFFLINE'
echo '--- scopes ---'
curl -sI --max-time 30 -H "Authorization: Bearer $tok" https://api.github.com/user | grep -i 'x-oauth-scopes'
echo '--- размер того, что пойдёт в репозиторий ---'
cd /root/xb360-web-src/XB360-WEB-SRC
du -sh gui-sources scripts docs tools README.md AGENTS.md 2>/dev/null
echo '--- каталоги, которые НЕ пойдут в git ---'
du -sh deps xenon-libs build-release xsdk-gcc 2>/dev/null
