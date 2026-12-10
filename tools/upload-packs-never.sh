#!/bin/bash
OUT=/root/trickweb360-context
: > /root/upload-links.txt
for f in CONTEXT-FULL.md SOURCES-1-core.md SOURCES-2-render.md SOURCES-3-net-media.md; do
  [ -f "$OUT/$f" ] || continue
  url=$(curl -sS --max-time 180 -X POST --data-urlencode "content@$OUT/$f" \
        --data 'lexer=_markdown&expires=never' -H 'Accept: text/plain' https://dpaste.org/api/ | tr -d '"\r\n')
  printf '%-24s %s\n' "$f" "$url" | tee -a /root/upload-links.txt
done
echo '--- проверка (размер = оригинал?) ---'
while read -r name url; do
  want=$(stat -c%s "$OUT/$name")
  got=$(curl -s -o /dev/null -w '%{size_download} %{http_code}' --max-time 120 -A 'Mozilla/5.0' "$url/raw")
  printf '%-24s want=%s got=%s\n' "$name" "$want" "$got"
done < /root/upload-links.txt
