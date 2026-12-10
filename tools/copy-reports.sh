#!/bin/bash
SRC="/mnt/c/Users/PS3Forever/Documents/Проект по умолчанию"
DST=/root/xb360-web-src/XB360-WEB-SRC/docs/reports
mkdir -p "$DST"
count=0
for f in "$SRC"/отчёт_Test*.md "$SRC"/стратегия_развития_браузера.md; do
  [ -f "$f" ] || continue
  cp -f "$f" "$DST/"
  count=$((count+1))
done
echo "скопировано файлов: $count"
ls "$DST" | tail -20
