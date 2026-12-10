#!/bin/bash
OUT=/root/trickweb360-context
: > /root/upload-links.txt
for f in CONTEXT-FULL.md SOURCES-1-core.md SOURCES-2-render.md SOURCES-3-net-media.md; do
  [ -f "$OUT/$f" ] || continue
  url=$(curl -sS --max-time 180 -X POST --data-urlencode "content@$OUT/$f" \
        --data 'lexer=_markdown&expires=2592000' -H 'Accept: text/plain' https://dpaste.org/api/ | tr -d '"\r\n')
  printf '%-26s %s\n' "$f" "$url" | tee -a /root/upload-links.txt
done
echo '--- проверка доступности ---'
while read -r name url; do
  code=$(curl -s -o /tmp/chk.txt -w '%{http_code} %{size_download}' --max-time 120 -A 'Mozilla/5.0' "$url/raw")
  printf '%-26s %s\n' "$name" "$code"
done < /root/upload-links.txt
