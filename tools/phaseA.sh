#!/bin/bash
N=/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native
cd "$N" || exit 1

echo '════════ A.1  БАГ #1 — очередь A ════════'
grep -n 'queued_url\|A queued\|queued navigation starts\|APPLY_QUEUED_NAVIGATION' console.c
echo '--- объявление + макрос ---'
grep -n -B 3 -A 6 'char queued_url' console.c
grep -n -B 2 -A 14 'define APPLY_QUEUED_NAVIGATION' console.c
echo '--- места применения ---'
grep -n -B 8 -A 2 'APPLY_QUEUED_NAVIGATION();' console.c

echo
echo '════════ A.2  БАГ #2 — parse_ms / site_started_ms ════════'
grep -n 'site_started_ms\|parse_ms=\|first_paint_ms' console.c
echo '--- контекст каждого ---'
grep -n -B 4 -A 6 'site_started_ms = ' console.c
grep -n -B 12 -A 4 'site: metrics parse_ms' console.c

echo
echo '════════ A.3  БАГ #3 — css_deadline ════════'
grep -n 'css_deadline\|css_bytes\|css_skipped\|stylesheet_count\|deadline_armed\|arm_deadline\|resource_deadline\|hard_stop' layout_litehtml.cpp
echo '--- import_css целиком ---'
sed -n '/void import_css/,/^    }$/p' layout_litehtml.cpp

echo
echo '════════ A.4  БАГ #4 — memguard ════════'
grep -n 'LAYOUT_DOM_MULTIPLIER\|2097152\|layout_allowed_bytes\|layout_free_bytes\|allowed' console.c layout_litehtml.cpp | head -40
echo '--- функции guard ---'
sed -n '/layout_free_bytes/,/^}/p' console.c | head -40
sed -n '/layout_allowed_bytes/,/^}/p' console.c | head -50

echo
echo '════════ A.5  предыдущие фиксы на месте? ════════'
grep -n 'arm_deadline\|hard_stop\|resource_deadline' layout_litehtml.cpp | head -20
grep -n 'PREFETCH_DEADLINE_MS\|deadline' transport.c | head -20
grep -n 'pictures\[' layout_litehtml.cpp | head -10
