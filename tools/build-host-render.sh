#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
deps=${DEPS:-"$PWD/deps"}
work=${HOST_BUILD_DIR:-"$PWD/build-host-render"}
jobs=${JOBS:-4}
mkdir -p "$work"
work=$(cd "$work" && pwd)
cmake -S "$deps/lexbor" -B "$work/lexbor" -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/lexbor" --target lexbor_static --parallel "$jobs"
patch="$PWD/scripts/patches/htmlayout-viewport-hit-test.patch"
if ! git -C "$deps/htmlayout" apply --reverse --check "$patch"; then
    git -C "$deps/htmlayout" apply --check "$patch"
    git -C "$deps/htmlayout" apply "$patch"
fi
cmake -S "$deps/htmlayout" -B "$work/htmlayout" -DCMAKE_BUILD_TYPE=Release \
    -DHTMLAYOUT_BUILD_TESTS=OFF -DCMAKE_CXX_STANDARD=20
cmake --build "$work/htmlayout" --parallel "$jobs"
cmake --install "$work/htmlayout" --prefix "$work/prefix"
read -r -a curl_flags <<< "$(pkg-config --cflags --libs libcurl)"
svg_flags=(-I"$deps/plutovg/include" -I"$deps/plutosvg/source" -DPLUTOVG_BUILD_STATIC -DPLUTOSVG_BUILD_STATIC)
images=()
for source in gui-sources/native/image_decode.c "$deps/plutosvg/source/plutosvg.c" "$deps/plutovg/source/"*.c; do
    object="$work/${source##*/}.o"
    cc -O2 -std=gnu17 -I"$deps/stb" "${svg_flags[@]}" -c "$source" -o "$object"
    images+=("$object")
done
cc -O2 -std=gnu17 -ffunction-sections -fdata-sections -Igui-sources/native -I"$deps/lexbor/source" \
    -c gui-sources/native/form_submission.c -o "$work/form_submission.o"
c++ -O2 -std=c++17 -Igui-sources/native -I"$deps/stb" -I"$deps/lexbor/source" \
    -I"$work/prefix/include" tools/host_render.cpp gui-sources/native/layout_htmlayout.cpp \
    "${images[@]}" "$work/form_submission.o" -Wl,--gc-sections "$work/prefix/lib/"libhtmlayout{_c,_layout,_css}.a \
    "$work/lexbor/liblexbor_static.a" "${curl_flags[@]}" -lm -pthread -o "$work/host-render"
printf '%s\n' "$work/host-render"
