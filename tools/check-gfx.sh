#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Проверка графики без консоли: M4-растр (радиусы/градиенты/тени) и три
# шейдера увеличения. Возвращает 0, только если обе группы зелёные.
#
#   tools/check-gfx.sh [путь к host-render] [путь к xsdk]
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
host_render=${1:-"$root/build-host-render/host-render"}
xsdk=${2:-"$root/deps/xsdk"}
page="$root/gui-sources/native/web/m4.html"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# host-render ищет шрифты рядом с рабочим каталогом.
for font in reader.ttf web-bold.ttf web-mono.ttf; do
    if [ -f "$root/gui-sources/assets/$font" ]; then cp "$root/gui-sources/assets/$font" "$work/"; fi
done

status=0
echo "== M4-растр =="
if [ ! -x "$host_render" ]; then
    echo "SKIP  нет host-render: соберите tools/build-host-render.sh"
else
    ( cd "$work" && "$host_render" "$page" "$work/m4.png" "file://$page" 1280 720 > "$work/m4.log" 2>&1 ) || {
        echo "FAIL  host-render не отрисовал страницу"; tail -3 "$work/m4.log"; status=1; }
    if [ -f "$work/m4.png" ]; then
        python3 "$root/tools/check-m4.py" "$work/m4.png" || status=1
    fi
fi

echo
echo "== Шейдеры увеличения =="
if [ ! -d "$xsdk/xenos-toolchain" ]; then
    echo "SKIP  нет xsdk в $xsdk"
else
    python3 "$root/tools/check-shaders.py" "$xsdk" || status=1
fi

echo
if [ "$status" -eq 0 ]; then echo "ИТОГ: gfx ок"; else echo "ИТОГ: есть ошибки"; fi
exit "$status"
