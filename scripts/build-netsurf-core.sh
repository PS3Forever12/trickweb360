#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
prefix=$(realpath -m "${NETSURF_BUILD_DIR:-${XENON_LIBS:-$root/xenon-libs}/netsurf}")
sources=$(realpath -m "${NETSURF_DEPS_DIR:-${DEPS:-$root/deps}/netsurf-p0}")
sdk="${XSDK_SOURCE_DIR:-${DEPS:-$root/deps}/xsdk}"
toolchain="${XSDK_TOOLCHAIN:-$root/xsdk-gcc}"
cross="${CROSS_COMPILE:-$toolchain/bin/powerpc-xsdk-elf-}"
zlib_include="${ZLIB_INCLUDE_DIR:-${XENON_LIBS:-$root/xenon-libs}/zlib-ng/include}"
netsurf="$sources/netsurf"
nsutils="$sources/libnsutils"
revision=4f0b88241304d97e10c363b81f3cf959404da82b

test -f "$prefix/lib/libnetsurf-layout.a" || { echo 'Build NetSurf P0 first' >&2; exit 1; }
test -f "$sdk/include/netinet/in.h" || { echo 'Set XSDK_SOURCE_DIR to the XSDK checkout' >&2; exit 1; }
test -f "$zlib_include/zlib.h" || { echo 'Set ZLIB_INCLUDE_DIR to the Xenon zlib headers' >&2; exit 1; }

if [[ ! -d "$nsutils/.git" ]]; then
    git init -q "$nsutils"
    git -C "$nsutils" remote add origin https://github.com/netsurf-browser/libnsutils.git
fi
if ! git -C "$nsutils" cat-file -e "$revision^{commit}" 2>/dev/null; then
    git -C "$nsutils" fetch --depth 1 origin "$revision"
fi
expected_netsurf=dccab3d3ac9ab76e3b8c12aec0f9923687401551
actual_netsurf=$(git -C "$netsurf" rev-parse HEAD)
if [[ "$actual_netsurf" != "$expected_netsurf" ]]; then
    printf 'NetSurf pin mismatch: expected %s, got %s\n' "$expected_netsurf" "$actual_netsurf" >&2
    exit 1
fi
printf 'NetSurf HEAD: %s\n' "$actual_netsurf"
git -C "$nsutils" switch --detach "$revision"
printf 'libnsutils HEAD: %s\n' "$(git -C "$nsutils" rev-parse HEAD)"


utf8proc="$sources/utf8proc"
utf8proc_revision=a1b99daa2a3393884220264c927a48ba1251a9c6
if [[ ! -d "$utf8proc/.git" ]]; then
    git init -q "$utf8proc"
    git -C "$utf8proc" remote add origin https://github.com/JuliaStrings/utf8proc.git
fi
if ! git -C "$utf8proc" cat-file -e "$utf8proc_revision^{commit}" 2>/dev/null; then
    git -C "$utf8proc" fetch --depth 1 origin "$utf8proc_revision"
fi
git -C "$utf8proc" switch --detach "$utf8proc_revision"

nspsl="$sources/libnspsl"
nspsl_revision=fb372b56cc83b81143c677fee526c91c399596ae
if [[ ! -d "$nspsl/.git" ]]; then
    git init -q "$nspsl"
    git -C "$nspsl" remote add origin https://github.com/netsurf-browser/libnspsl.git
fi
if ! git -C "$nspsl" cat-file -e "$nspsl_revision^{commit}" 2>/dev/null; then
    git -C "$nspsl" fetch --depth 1 origin "$nspsl_revision"
fi
git -C "$nspsl" switch --detach "$nspsl_revision"
make -C "$nspsl" -j"${JOBS:-4}" install PREFIX="$prefix" HOST=powerpc-xsdk-elf \
    CC="${cross}gcc" AR="${cross}ar" RANLIB="${cross}ranlib" \
    OPTCFLAGS='-O2 -mcpu=cell -mno-vsx -DNDEBUG'

object_dir="$prefix/core-objects"
mkdir -p "$object_dir"
(cd "$netsurf"; perl tools/git-testament.pl "$netsurf" "$object_dir/testament.h")
# Patch copies of selected TUs so the pinned upstream tree stays clean.
overlay="$object_dir/overlay"
for unit in content/hlcache.c content/llcache.c content/fetch.c desktop/gui_factory.c desktop/browser_window.c content/urldb.c utils/file.c; do
    install -D -m 644 "$netsurf/$unit" "$overlay/$unit"
done
(cd "$overlay"; patch -p1 < "$root/scripts/patches/netsurf-p1-memory-only.patch")
(cd "$overlay"; patch -p1 < "$root/scripts/patches/netsurf-p6b-llcache-diagnostics.patch")
(cd "$overlay"; patch -p1 < "$root/scripts/patches/netsurf-p6b-query-validators.patch")
(cd "$overlay"; patch -p1 < "$root/scripts/patches/netsurf-p6c-http-cache-policy.patch")
(cd "$overlay"; patch -p1 < "$root/scripts/patches/netsurf-p6e-llcache-revalidation.patch")
(cd "$overlay"; patch -p1 < "$root/scripts/patches/netsurf-p6c-hlcache-diagnostics.patch")
objects=()
compile() {
    local source=$1 name=$2
    shift 2
    printf 'COMPILE %s\n' "$name"
    local object="$object_dir/$name.o"
    "${cross}gcc" -std=gnu11 -O2 -mcpu=cell -mno-vsx -DNDEBUG -D_DEFAULT_SOURCE \
        -ffunction-sections -fdata-sections \
        '-DNETSURF_BUILTIN_LOG_FILTER="level:WARNING"' \
        '-DNETSURF_BUILTIN_VERBOSE_FILTER="level:VERBOSE"' \
        -I"$object_dir" -I"$netsurf" -I"$netsurf/include" -I"$netsurf/content/handlers" \
        -I"$prefix/include" -I"$nsutils/include" -I"$utf8proc" -isystem "$zlib_include" -isystem "$sources/libiconv-1.18/include" -isystem "$sdk/include" \
        "$@" -c "$source" -o "$object"
    objects+=("$object")
}

units=(
    utils/log utils/nsoption utils/corestrings utils/talloc utils/file
    utils/messages utils/nscolour utils/time utils/url utils/utf8 utils/utils
    utils/ssl_certs utils/libdom utils/hashtable utils/idna utils/bloom
    utils/useragent utils/nsurl/nsurl utils/nsurl/parse utils/punycode
    utils/http/cache-control utils/http/content-type utils/http/generics
    utils/http/parameter utils/http/primitives utils/http/content-disposition
    utils/http/strict-transport-security
    content/content content/hlcache content/llcache content/no_backing_store content/content_factory
    content/textsearch content/fetch content/mimesniff
    content/fetchers/data content/fetchers/resource
    content/handlers/css/css content/handlers/css/select content/handlers/css/hints
    content/handlers/css/internal content/handlers/css/dump content/handlers/image/image_cache
    content/handlers/image/image content/handlers/text/textplain
    content/handlers/html/css content/handlers/html/html content/handlers/html/redraw
    content/handlers/html/form
    desktop/scrollbar desktop/textarea desktop/browser_window
    content/handlers/html/box_textarea content/handlers/html/box_special content/handlers/html/css_fetcher
    content/handlers/html/dom_event content/handlers/html/forms
    content/handlers/html/imagemap content/handlers/html/interaction
    content/handlers/html/object content/handlers/html/redraw_border
    content/handlers/html/script content/handlers/html/textselection
    content/handlers/javascript/none/none
    desktop/browser_history desktop/frames desktop/selection desktop/knockout desktop/bitmap
    desktop/plot_style desktop/system_colour desktop/gui_factory desktop/netsurf
    desktop/version desktop/page-info desktop/textinput desktop/print desktop/save_text desktop/searchweb desktop/download
)
for unit in "${units[@]}"; do
    source="$netsurf/$unit.c"
    if [[ -f "$overlay/$unit.c" ]]; then
        source="$overlay/$unit.c"
    fi
    compile "$source" "${unit//\//_}"
done
compat="$root/xenon-libs/compat"
compile "$overlay/content/urldb.c" content_urldb \
    -include "$compat/netsurf_inet.h" -Dinet_pton=trickweb360_inet_pton -Dinet_aton=trickweb360_inet_aton
compile "$compat/netsurf_inet.c" netsurf_inet
compile "$utf8proc/utf8proc.c" utf8proc
compile "$nsutils/src/time.c" libnsutils_time
compile "$nsutils/src/base64.c" libnsutils_base64
compile "$root/gui-sources/native/netsurf_l1_frontend.c" netsurf_l1_frontend
"${cross}ar" rcs "$prefix/lib/libnetsurf-core.a" "${objects[@]}"
