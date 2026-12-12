#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
prefix=$(realpath -m "${NETSURF_BUILD_DIR:-${XENON_LIBS:-$root/xenon-libs}/netsurf}")
sources=$(realpath -m "${NETSURF_DEPS_DIR:-${DEPS:-$root/deps}/netsurf-p0}")
sdk="${XSDK_SOURCE_DIR:-${DEPS:-$root/deps}/xsdk}"
toolchain="${XSDK_TOOLCHAIN:-$root/xsdk-gcc}"
cross="${CROSS_COMPILE:-$toolchain/bin/powerpc-xsdk-elf-}"
netsurf="$sources/netsurf"
nsutils="$sources/libnsutils"
revision=4f0b88241304d97e10c363b81f3cf959404da82b

test -f "$prefix/lib/libnetsurf-layout.a" || { echo 'Build NetSurf P0 first' >&2; exit 1; }
test -f "$sdk/include/netinet/in.h" || { echo 'Set XSDK_SOURCE_DIR to the XSDK checkout' >&2; exit 1; }

if [[ ! -d "$nsutils/.git" ]]; then
    git init -q "$nsutils"
    git -C "$nsutils" remote add origin https://github.com/netsurf-browser/libnsutils.git
fi
if ! git -C "$nsutils" cat-file -e "$revision^{commit}" 2>/dev/null; then
    git -C "$nsutils" fetch --depth 1 origin "$revision"
fi
git -C "$nsutils" switch --detach "$revision"

object_dir="$prefix/core-objects"
mkdir -p "$object_dir"
objects=()
compile() {
    local source=$1 name=$2
    printf 'COMPILE %s\n' "$name"
    local object="$object_dir/$name.o"
    "${cross}gcc" -std=gnu11 -O2 -mcpu=cell -mno-vsx -DNDEBUG -D_DEFAULT_SOURCE \
        -ffunction-sections -fdata-sections \
        '-DNETSURF_BUILTIN_LOG_FILTER="level:WARNING"' \
        '-DNETSURF_BUILTIN_VERBOSE_FILTER="level:VERBOSE"' \
        -I"$netsurf" -I"$netsurf/include" -I"$netsurf/content/handlers" \
        -I"$prefix/include" -I"$nsutils/include" -isystem "$sdk/include" \
        -c "$source" -o "$object"
    objects+=("$object")
}

units=(
    utils/log
    content/content content/hlcache content/llcache content/no_backing_store content/content_factory
    content/handlers/css/css content/handlers/css/select content/handlers/css/hints
    content/handlers/css/internal content/handlers/css/dump content/handlers/image/image_cache
    content/handlers/html/css content/handlers/html/html content/handlers/html/redraw
    content/handlers/html/form
    desktop/scrollbar desktop/textarea desktop/browser_window
    desktop/system_colour desktop/gui_factory desktop/netsurf
)
for unit in "${units[@]}"; do
    compile "$netsurf/$unit.c" "${unit//\//_}"
done
compile "$nsutils/src/time.c" libnsutils_time
compile "$nsutils/src/base64.c" libnsutils_base64
compile "$root/gui-sources/native/netsurf_l1_frontend.c" netsurf_l1_frontend
"${cross}ar" rcs "$prefix/lib/libnetsurf-core.a" "${objects[@]}"
