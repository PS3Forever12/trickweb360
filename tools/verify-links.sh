#!/bin/bash
for url in "https://dpaste.org/kA4UM/raw" "https://dpaste.org/kA4UM" "https://termbin.com/y5mz"; do
  code=$(curl -s -o /tmp/dl.txt -w '%{http_code} %{size_download}' --max-time 60 -A 'Mozilla/5.0' "$url")
  printf '%-34s %s  первые строки: %s\n' "$url" "$code" "$(head -c 80 /tmp/dl.txt | tr '\n' ' ')"
done
