#!/bin/bash
cd /root/libsrc
rm -rf libnsgif libnsbmp
for repo in libnsgif libnsbmp; do
  for url in "https://github.com/netsurf-browser/$repo" "https://gitlab.com/netsurf/$repo"; do
    echo "== $url"
    if timeout 150 git clone --depth 1 "$url" "$repo" 2>&1 | tail -1; then
      [ -d "$repo/include" ] && echo "OK $repo" && break
    fi
    rm -rf "$repo"
  done
done
ls -d libnsgif libnsbmp 2>/dev/null
