#!/bin/bash
N=/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native
cd "$N" || exit 1
echo "=== #1 queued_navigation УДАЛЕНА? ==="
grep -n 'queued_url\|APPLY_QUEUED_NAVIGATION\|A queued while loading\|queued navigation starts' console.c || echo 'OK: очереди нет'
echo
echo "=== #1 pending навигация + защита от второго потока ==="
grep -n 'pending_url\|APPLY_PENDING_NAVIGATION\|A during load -> cancel\|nav->alive\|atomic_bool alive' console.c
echo
echo "=== #2 site_started_ms / метрика ==="
grep -n 'site_started_ms\|site: navigation started\|site_pending = ' console.c
echo
echo "=== #3 css_deadline УДАЛЕН? ==="
grep -n 'css_deadline' layout_litehtml.cpp || echo 'OK: css_deadline убран'
grep -n 'css_budget_logged\|stylesheet_count >= 6\|css_bytes >= 512' layout_litehtml.cpp
echo
echo "=== #4 memguard ==="
grep -n 'LAYOUT_DOM_MULTIPLIER\|2097152\|2 \* 1024 \* 1024\|allowed =' console.c
echo
echo "=== Test59/68 фиксы на месте (не сломали) ==="
grep -n 'arm_deadline\|hard_stop\|resource_deadline' layout_litehtml.cpp | head -6
grep -n 'PREFETCH_DEADLINE_MS' transport.c | head -3
grep -n 'layout_abort' console.c | head -6
echo
echo "=== бэкапы этой сборки ==="
ls -1 | grep -E 'bak-(cancel|parsems|cssbudget|memguard)-'
