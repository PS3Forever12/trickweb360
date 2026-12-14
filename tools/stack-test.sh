#!/bin/bash
cd /root
echo '## глубина вложенности HTML (макс. уровень вложенности тегов)'
python3 - <<'PY'
import re
for name in ('amd-prepass.html','wiki-prepass.html','habr-prepass.html'):
    try:
        s=open(name,encoding='utf-8',errors='replace').read()
    except FileNotFoundError:
        continue
    deep=0; depth=0; maxd=0; tags=0
    for m in re.finditer(r'<(/?)([a-zA-Z][a-zA-Z0-9-]*)([^>]*)>', s):
        closing, tag, rest = m.group(1), m.group(2).lower(), m.group(3)
        if tag in ('br','img','meta','link','input','hr','source','area','base','col','embed','param','track','wbr'):
            continue
        tags+=1
        if rest.rstrip().endswith('/'):
            continue
        if closing:
            depth=max(0,depth-1)
        else:
            depth+=1
            maxd=max(maxd,depth)
    print(f'{name:24s} tags={tags:6d} max_depth={maxd}')
PY

echo
echo '## layout при разных лимитах стека (как на консоли: navigate-поток 512 КБ)'
for kb in 512 1024 2048 8192; do
  out=$( (ulimit -s $kb; /root/host_count 'https://en.wikipedia.org/wiki/AMD' /root/amd-prepass.html) 2>&1 )
  code=$?
  printf 'stack=%5sKB  exit=%-3s  %s\n' "$kb" "$code" "$(echo "$out" | grep -E '^host:|Segmentation|core' | head -2 | tr '\n' ' ')"
done
