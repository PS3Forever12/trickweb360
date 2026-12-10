#!/bin/bash
set -e
mkdir -p /root/mdn-css && cd /root
url='https://developer.mozilla.org/en-US/docs/Web/CSS/CSS_Flexible_Box_Layout'
curl -sSL --compressed --max-time 90 -A 'Mozilla/5.0 (Xbox 360)' -o /root/mdn-latest.html "$url"
ls -l /root/mdn-latest.html
echo '--- ссылки на стили ---'
grep -o '<link[^>]*rel="stylesheet"[^>]*>' /root/mdn-latest.html | head -20
python3 - <<'PY'
import re, urllib.parse, pathlib
html = pathlib.Path('/root/mdn-latest.html').read_text(encoding='utf-8', errors='replace')
links = re.findall(r'<link[^>]+rel=["\']stylesheet["\'][^>]*>', html, re.I)
hrefs = []
for tag in links:
    m = re.search(r'href=["\']([^"\']+)["\']', tag)
    if m:
        hrefs.append(urllib.parse.urljoin('https://developer.mozilla.org/', m.group(1)))
print(len(hrefs), 'stylesheet links')
for h in hrefs:
    print(' ', h)
pathlib.Path('/root/mdn-css/urls.txt').write_text('\n'.join(hrefs))
PY
