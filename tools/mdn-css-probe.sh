#!/bin/bash
cd /root/mdn-css || exit 1
n=0
while read -r u; do
  f=$(basename "$u" | sed 's/?.*//')
  [ -s "$f" ] && continue
  curl -sSL --max-time 60 -o "$f" "$u" && n=$((n+1))
done < urls.txt
echo "скачано новых: $n"
ls -l | head -20
du -sh /root/mdn-css
echo '--- что внутри: современные конструкции ---'
for pat in '@layer' '@container' '@supports' '@media' '@keyframes' ':is(' ':where(' ':has(' '::part' 'var(' '[style' 'grid-template' 'subgrid' 'aspect-ratio' 'position: *sticky' 'content-visibility' 'container-type'; do
  printf '%-22s %s\n' "$pat" "$(grep -o -c "$pat" *.css 2>/dev/null | awk -F: '{s+=$2} END {print s+0}')"
done
echo '--- сколько всего правил (примерно) ---'
cat *.css | tr '}' '\n' | grep -c '{'
