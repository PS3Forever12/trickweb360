#!/bin/bash
cd /root
for page in mdn habr wiki amd; do
  [ -f "/root/$page.html" ] || continue
  orig=$(/root/host_count "https://example.com/$page" "/root/$page.html" 2>&1 | grep -E 'x86 layout ms')
  new=$(/root/host_count "https://example.com/$page" "/root/cpruned-$page.html" 2>&1 | grep -E 'x86 layout ms')
  printf '%-8s orig: %s\n         pruned: %s\n' "$page" "$orig" "$new"
done
