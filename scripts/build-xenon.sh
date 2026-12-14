#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
prefix=$(realpath -m "${NETSURF_BUILD_DIR:-${XENON_LIBS:-$root/xenon-libs}/netsurf}")
sources=$(realpath -m "${NETSURF_DEPS_DIR:-${DEPS:-$root/deps}/netsurf-p0}")
toolchain="${XSDK_TOOLCHAIN:-$root/xsdk-gcc}"
cross="${CROSS_COMPILE:-$toolchain/bin/powerpc-xsdk-elf-}"
jobs="${JOBS:-4}"
export PATH="${HOST_TOOLS_DIR:-$root/host-tools/usr/bin}:$root/host-tools/bin:$PATH"
export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig"
unset PKG_CONFIG_PATH

for tool in git curl tar make cc pkg-config gperf perl sha256sum "${cross}gcc" "${cross}ar" "${cross}ranlib" "${cross}nm"; do
    command -v "$tool" >/dev/null || { echo "Missing tool: $tool" >&2; exit 1; }
done
mkdir -p "$prefix" "$sources"

fetch() {
    local repo=$1 revision=$2 dest="$sources/$1"
    if [[ ! -d "$dest/.git" ]]; then
        git init -q "$dest"
        git -C "$dest" remote add origin "https://github.com/netsurf-browser/$repo.git"
    fi
    if ! git -C "$dest" cat-file -e "$revision^{commit}" 2>/dev/null; then
        git -C "$dest" fetch --depth 1 origin "$revision"
    fi
    git -C "$dest" switch --detach "$revision"
}
fetch buildsystem b38fe7146aa3af08881ba9d6817f19ee7abe4a86
fetch libwapcaplet 74e49210e9c56381c1e60aea309dc80074a54ede
fetch libparserutils c9971265064b194505c6cd398dbdef8788725de7
fetch libhubbub 68989e60c786f1ee490db95c44769c368d135262
fetch libcss 0c4f51901a152ae551987aabdb7881c4f55cdc08
fetch libdom e4150b65e4e77d6e028912c5cdae084b3a564c93
fetch libnsbmp 3406e7e0bfb5a8edc73af1cd4ae39553907514fb
fetch netsurf dccab3d3ac9ab76e3b8c12aec0f9923687401551

make -C "$sources/buildsystem" install PREFIX="$prefix"
make_library() {
    local lib=$1 flags=$2
    shift 2
    make -C "$sources/$lib" -j"$jobs" install PREFIX="$prefix" HOST=powerpc-xsdk-elf \
        CC="${cross}gcc" AR="${cross}ar" RANLIB="${cross}ranlib" \
        PKGCONFIG=pkg-config GPERF="$(command -v gperf)" OPTCFLAGS="$flags" "$@"
}
target_flags="-O2 -mcpu=cell -mno-vsx -DNDEBUG"
make_library libwapcaplet "$target_flags"

# Supply real iconv to parserutils. The top-level header target runs libcharset first.
iconv="$sources/libiconv-1.18"
if [[ ! -f "$iconv/configure" ]]; then
    curl -fsSL --retry 2 https://ftp.gnu.org/pub/gnu/libiconv/libiconv-1.18.tar.gz \
        -o "$sources/libiconv-1.18.tar.gz"
    (cd "$sources"; echo '3b08f5f4f9b4eb82f151a7040bfd6fe6c6fb922efe4b1659c66ea933276965e8  libiconv-1.18.tar.gz' | sha256sum -c -)
    tar -xf "$sources/libiconv-1.18.tar.gz" -C "$sources"
fi
(cd "$iconv"; CC="${cross}gcc" AR="${cross}ar" RANLIB="${cross}ranlib" CFLAGS="$target_flags" \
    ./configure --host=powerpc-none-eabi --disable-shared --enable-static --disable-nls --prefix="$prefix")
make -C "$iconv" lib/localcharset.h
make -C "$iconv/lib" -j"$jobs"
install -m 644 "$iconv/lib/.libs/libiconv.a" "$prefix/lib/libnetsurf-iconv.a"
make_library libparserutils "$target_flags -DBUILDING_LIBICONV=0 -isystem $iconv/include"
make_library libhubbub "$target_flags"
(
    patch_file="$root/scripts/patches/libcss-p6c-mask-background.patch"
    patch -d "$sources/libcss" -p1 < "$patch_file"
    trap 'patch -R -d "$sources/libcss" -p1 < "$patch_file"' EXIT
    make_library libcss "$target_flags"
)
make_library libnsbmp "$target_flags"
make_library libdom "$target_flags" WITH_EXPAT_BINDING=no WITH_LIBXML_BINDING=no WITH_HUBBUB_BINDING=yes

layout_include="$prefix/layout-include"
mkdir -p "$layout_include/dom/bindings" "$prefix/obj"
# Fallback for the pinned Hubbub binding headers, after the installed headers.
ln -sfnT "$sources/libdom/bindings/hubbub" "$layout_include/dom/bindings/hubbub"
netsurf="$sources/netsurf"
layout_overlay="$prefix/obj/layout-overlay"
for unit in layout box_construct; do
    source="content/handlers/html/$unit.c"
    install -D -m 644 "$netsurf/$source" "$layout_overlay/$source"
done
patch -d "$layout_overlay" -p1 < "$root/scripts/patches/netsurf-l2-space-split.patch"
patch -d "$layout_overlay" -p1 < "$root/scripts/patches/netsurf-l2-adjacent-text.patch"
objects=()
for unit in box_construct box_inspect box_manipulate box_normalise font layout layout_flex table; do
    object="$prefix/obj/$unit.o"
    source="$netsurf/content/handlers/html/$unit.c"
    if [[ $unit == layout || $unit == box_construct ]]; then
        source="$layout_overlay/content/handlers/html/$unit.c"
    fi
    "${cross}gcc" -std=gnu11 -O2 -mcpu=cell -mno-vsx -DNDEBUG -D_DEFAULT_SOURCE \
        '-DNETSURF_BUILTIN_LOG_FILTER="level:WARNING"' \
        '-DNETSURF_BUILTIN_VERBOSE_FILTER="level:VERBOSE"' \
        -I"$root/xenon-libs/compat" -I"$prefix/include" -I"$layout_include" \
        -I"$netsurf" -I"$netsurf/include" -I"$netsurf/content/handlers" \
        -iquote "$netsurf/content/handlers/html" \
        -c "$source" -o "$object"
    objects+=("$object")
done
archive="$prefix/lib/libnetsurf-layout.a"
"${cross}ar" rcs "$archive" "${objects[@]}"
symbols=$("${cross}nm" --defined-only "$archive")
for symbol in dom_to_box layout_document; do
    grep -E " T $symbol$" <<< "$symbols"
done
printf 'NetSurf layout: %s\n' "$archive"
