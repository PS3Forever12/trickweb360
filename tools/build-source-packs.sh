#!/bin/bash
# Собирает из ключевых исходников один markdown-пакет для загрузки в пастebin.
SRC=/root/xb360-web-src/XB360-WEB-SRC
N=$SRC/gui-sources/native
OUT=/root/trickweb360-context
mkdir -p "$OUT"
cd "$N" || exit 1

build_pack() {
  local out=$1; shift
  local title=$1; shift
  {
    echo "# TrickWeb360 — $title"
    echo
    echo "Собрано $(date -u +'%Y-%m-%d %H:%M UTC'). Релиз: Test69-speed-images,"
    echo "sha256 default.xex 63eba5c7bdab2e2d8aa75073357cc53f5f653ebafe743adefb79a3e884aaff68."
    echo "Правила, история сборок и замеры — CONTEXT-FULL.md (https://dpaste.org/kA4UM)."
    for f in "$@"; do
      [ -f "$f" ] || { echo; echo "### ОТСУТСТВУЕТ: $f"; continue; }
      echo
      echo '---'
      echo
      echo "## gui-sources/native/$f ($(wc -l < "$f") строк, $(stat -c%s "$f") байт)"
      echo
      echo '```c'
      cat "$f"
      echo '```'
    done
  } > "$out"
  printf '%-24s %8d байт  %5d строк\n' "$(basename "$out")" "$(stat -c%s "$out")" "$(wc -l < "$out")"
}

build_pack "$OUT/SOURCES-1-core.md" "исходники, часть 1: ввод и разметка страницы" \
  console.c renderer.h renderer.c renderer_lexbor.c html_preprocess.h html_preprocess.c \
  markup_prune.h markup_prune.c charset.h charset.c

build_pack "$OUT/SOURCES-2-render.md" "исходники, часть 2: рендер, шрифты, изображения" \
  layout_litehtml.h layout_litehtml.cpp image_decode.h image_decode.c media_fit.h media_fit.c

build_pack "$OUT/SOURCES-3-net-media.md" "исходники, часть 3: сеть, gate, JS, экраны" \
  transport.h transport.c gate.h gate.c page_script.h page_script.c \
  site_screen.h site_screen.c search_screen.h search_screen.c home_screen.h home_screen.c

echo
ls -l "$OUT"
