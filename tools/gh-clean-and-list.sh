#!/bin/bash
SRC=/root/xb360-web-src/XB360-WEB-SRC
tok='TOKEN_REDACTED'
for f in /root/*.sh /root/*.py; do
  [ -f "$f" ] || continue
  if grep -q "$tok" "$f" 2>/dev/null; then
    sed -i "s/${tok}[A-Za-z0-9]*/TOKEN_REDACTED/g" "$f"
    echo "вычищен: $(basename $f)"
  fi
done
grep -rl "$tok" /root 2>/dev/null | head -5 || echo 'в /root токена больше нет'
echo '--- что реально на GitHub ---'
curl -s --max-time 40 "https://api.github.com/repos/PS3Forever12/trickweb360/contents/" \
 | python3 -c "import json,sys; [print(f\"{d['type']:6} {d['name']}\") for d in json.load(sys.stdin)]"
echo '--- release-файлы ---'
curl -s --max-time 40 "https://api.github.com/repos/PS3Forever12/trickweb360/contents/release/Test70-cancel-fix" \
 | python3 -c "import json,sys; [print(f\"{d['size']:>9} {d['name']}\") for d in json.load(sys.stdin)]"
