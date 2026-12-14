# SOURCE — TrickWeb360, 2026-12-14

Коммит проекта: `a45ae65b963eb574d98ed6b1145453ff92805e51` (P8 / L6, шаг 3).

Распакуйте оба архива в один каталог. Основной архив содержит исходники проекта и закреплённый NetSurf в `deps/netsurf-p0/netsurf`. Второй содержит остальные деревья `deps/`. Оба архива имеют этот файл. В них нет Git-метаданных, сборок или XEX. Исходные совместимые заголовки и C-код из `xenon-libs/compat` сохранены в `source-support/compat`. Реестр изменений — `docs/PATCHES.md`, файлы — `scripts/patches/`, лицензии — `LICENSES/`.

## Пины

Пины веток WOFF2, Opus и SheenBidi разрешены в SHA на момент упаковки. Пин libjpeg-turbo 3.1.0 зафиксирован для комплекта. Это снимок исходников, побитовая идентичность сборкам прежних этапов не заявляется. Родительские gitlink-пины приведены отдельными строками.

| Каталог в deps | Upstream | Коммит или хеш архива |
|---|---|---|
| `xsdk` | https://github.com/xenosworks/xsdk | `9e6de98f6b5d737bce0fecd2864edae94bdd2637` |
| `curl-xenon` | https://github.com/xenosworks/curl-xenon | `a6b70bd06820e1c625f47fe0e592e08c5daaa6b4` |
| `mbedtls-xenon` | https://github.com/xenosworks/mbedtls-xenon | `591b04adbec4bc5582649601f4407506a610162b` |
| `lexbor` | https://github.com/lexbor/lexbor | `e142a9b495064cd718cf442ffe23b51ea089d9d6` |
| `quickjs` | https://github.com/quickjs-ng/quickjs | `6ec23107805f2bec02cd06d70eceee037c6095b9` |
| `litehtml` | https://github.com/litehtml/litehtml | `6efc9c9af579b6d20c84ce95d8098c9e9850a46d` |
| `nghttp2` | https://github.com/nghttp2/nghttp2 | `534b74b72524e962c18c7146470914632ca7eb2d` |
| `brotli` | https://github.com/google/brotli | `db24a98aed38a16de78cc05ca15cdd8dc2a0d92d` |
| `zlib` | https://github.com/madler/zlib | `da607da739fa6047df13e66a2af6b8bec7c2a498` |
| `libwebp` | https://github.com/webmproject/libwebp | `4fa21912338357f89e4fd51cf2368325b59e9bd9` |
| `minimp3` | https://github.com/lieff/minimp3 | `48e3a085f0e1a99446b34614e1e7f17f09dc2e82` |
| `minimp4` | https://github.com/lieff/minimp4 | `741a704744895416258daef4a789965c528130c2` |
| `h264bsd` | https://github.com/oneam/h264bsd | `42bcb5d753ad86d84903354bf3c68423c28adb7b` |
| `stb` | https://github.com/nothings/stb | `6b5799bae8a1fe3792691ef4b72ae26434c3e799` |
| `nuklear` | https://github.com/Immediate-Mode-UI/Nuklear | `4a6686d7460b1d2d5c4aae0c1e5d5e4c80c82f87` |
| `ffmpeg-test36` | https://github.com/FFmpeg/FFmpeg | `b591b1fc0f69af869a2462963b96ef8aeeb456b6` |
| `plutosvg` | https://github.com/sammycage/plutosvg | `fd8a080b3d0bccc41f1ae708d3785e7f08398a58` |
| `plutovg` | https://github.com/sammycage/plutovg | `557a81886f082cd57532cab0a9880e8393ecf52c` |
| `libnsgif` | https://github.com/netsurf-browser/libnsgif | `b9e3b0aadce374cce45c34feb55ad73a3381ff98` |
| `libnsbmp` | https://github.com/netsurf-browser/libnsbmp | `3406e7e0bfb5a8edc73af1cd4ae39553907514fb` |
| `woff2` | https://github.com/google/woff2 | `4edca8e204ce91eb79a0d4064a3801c075bb971e` |
| `zlib-ng` | https://github.com/zlib-ng/zlib-ng | `860e4cff7917d93f54f5d7f0bc1d0e8b1a3cb988` |
| `opus` | https://github.com/xiph/opus | `8d6e81ca73c0d9258400e13ba508a34f65f6fba6` |
| `sheenbidi` | https://github.com/Tehreer/SheenBidi | `ad1e91b4fc0f70480bd817931c05699837b1b7fb` |
| `harfbuzz` | https://github.com/harfbuzz/harfbuzz | `7b27c8edd46c674e01dd226fa9e1aa7549f5c436` |
| `htmlayout` | https://github.com/wlejon/htmlayout | `69c24c9d9b1bfb28240f638a041ef727a333b12f` |
| `netsurf-p0/buildsystem` | https://github.com/netsurf-browser/buildsystem | `b38fe7146aa3af08881ba9d6817f19ee7abe4a86` |
| `netsurf-p0/libwapcaplet` | https://github.com/netsurf-browser/libwapcaplet | `74e49210e9c56381c1e60aea309dc80074a54ede` |
| `netsurf-p0/libparserutils` | https://github.com/netsurf-browser/libparserutils | `c9971265064b194505c6cd398dbdef8788725de7` |
| `netsurf-p0/libhubbub` | https://github.com/netsurf-browser/libhubbub | `68989e60c786f1ee490db95c44769c368d135262` |
| `netsurf-p0/libcss` | https://github.com/netsurf-browser/libcss | `0c4f51901a152ae551987aabdb7881c4f55cdc08` |
| `netsurf-p0/libdom` | https://github.com/netsurf-browser/libdom | `e4150b65e4e77d6e028912c5cdae084b3a564c93` |
| `netsurf-p0/netsurf` | https://github.com/netsurf-browser/netsurf | `dccab3d3ac9ab76e3b8c12aec0f9923687401551` |
| `netsurf-p0/libnsutils` | https://github.com/netsurf-browser/libnsutils | `4f0b88241304d97e10c363b81f3cf959404da82b` |
| `netsurf-p0/libnspsl` | https://github.com/netsurf-browser/libnspsl | `fb372b56cc83b81143c677fee526c91c399596ae` |
| `netsurf-p0/utf8proc` | https://github.com/JuliaStrings/utf8proc | `a1b99daa2a3393884220264c927a48ba1251a9c6` |
| `mbedtls-xenon/framework` | https://github.com/Mbed-TLS/mbedtls-framework | `dde0c4a0e448a0552f18817dcea633bb851fd288` |
| `libjpeg-turbo` | https://github.com/libjpeg-turbo/libjpeg-turbo | `20ade4dea9589515a69793e447a6c6220b464535` |
| `quickjs/test262` | https://github.com/tc39/test262 | `e4fbf57745c6aae3d1f12f181ecef78b1665d812` |
| `nghttp2/third-party/mruby` | https://github.com/mruby/mruby | `31ebcb349eb1c4749e3dcbd554db5f12bcd6b5e5` |
| `nghttp2/third-party/neverbleed` | https://github.com/tatsuhiro-t/neverbleed | `8a91f9be3438d70b7cd005f8e9dfb418894c5c06` |
| `nghttp2/tests/munit` | https://github.com/ngtcp2/munit | `114805e1bab0222574b5eb3a92461ad5216647ed` |
| `nghttp2/third-party/urlparse` | https://github.com/ngtcp2/urlparse | `59b068a7618a256c6823b0b9801b61d1d04677a3` |
| `plutosvg/plutovg` | https://github.com/sammycage/plutovg | `bbd91f0d06a71491691b36330f29dffa4af87ccf` |
| `woff2/brotli` | https://github.com/google/brotli | `db24a98aed38a16de78cc05ca15cdd8dc2a0d92d` |
| `netsurf-p0/libiconv-1.18` | https://ftp.gnu.org/pub/gnu/libiconv/libiconv-1.18.tar.gz | SHA-256 `3b08f5f4f9b4eb82f151a7040bfd6fe6c6fb922efe4b1659c66ea933276965e8` |

Тулчейн XSDK закрепляет binutils 2.47, GCC 15.3.0 и newlib 4.6.0.20260123. URL, SHA-256 и патчи тулчейна находятся в `deps/xsdk/tools/toolchain/build.sh`.

## Команды чистой сборки NetSurf L5

Инструкция для Linux/WSL, CMake 3.25+, с сетью для метаданных исходников и загрузок тулчейна. На стоп-точке эти команды не запускались. Рабочие каталоги создаются рядом с исходниками. Чтобы штатные скрипты с проверкой Git HEAD заработали на извлечённых снимках, метаданные NetSurf и его библиотек нужно восстановить из upstream. Остальным архивным исходникам для этого пути Git не нужен.

```bash
sudo apt install build-essential bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev curl xz-utils patch python3 perl cmake ninja-build git pkg-config gperf
export DEPS="$PWD/deps" XSDK_TOOLCHAIN="$PWD/xsdk-gcc" XENON_LIBS="$PWD/xenon-libs"
export NETSURF_DEPS_DIR="$PWD/build-netsurf-pins" NETSURF_BUILD_DIR="$XENON_LIBS/netsurf"
mkdir -p "$XENON_LIBS/compat" "$NETSURF_DEPS_DIR"
cp -R source-support/compat/. "$XENON_LIBS/compat/"
cp -R "$DEPS/netsurf-p0/libiconv-1.18" "$NETSURF_DEPS_DIR/"
(cd "$DEPS/xsdk" && PREFIX="$XSDK_TOOLCHAIN" WORK="$XSDK_TOOLCHAIN/../toolchain-work" JOBS=4 bash tools/toolchain/build.sh)
make -C "$DEPS/xsdk" -j4 TOOLCHAIN="$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-"
bash scripts/build-deps.sh
ZLIB_INCLUDE_DIR="$XENON_LIBS/zlib/include" bash scripts/build-xenon.sh
ZLIB_INCLUDE_DIR="$XENON_LIBS/zlib/include" bash scripts/build-netsurf-core.sh

toolchain="$DEPS/xsdk/cmake/xsdk.cmake"
zlib="$XENON_LIBS/zlib/lib/libz.a"
cmake -S "$DEPS/harfbuzz" -B build-harfbuzz -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-mno-vsx -DBUILD_SHARED_LIBS=OFF \
  -DHB_BUILD_UTILS=OFF -DHB_BUILD_TESTS=OFF -DHB_HAVE_FREETYPE=OFF
cmake --build build-harfbuzz --target harfbuzz --parallel 4

cmake -S gui-sources/native -B build-transport -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
  -DCMAKE_BUILD_TYPE=Release -DXB360_LAYOUT_ENGINE=litehtml \
  -DLITEHTML_DIR="$DEPS/litehtml" -DLITEHTML_BUILD_DIR="$XENON_LIBS/litehtml" \
  -DCURL_XENON_DIR="$DEPS/curl-xenon" -DMBEDTLS_XENON_DIR="$DEPS/mbedtls-xenon" \
  -DWEBP_DIR="$DEPS/libwebp" -DBUILD_CURL_EXE=OFF -DBUILD_SHARED_LIBS=OFF \
  -DBUILD_TESTING=OFF -DCURL_USE_MBEDTLS=ON -DCURL_USE_OPENSSL=OFF -DCURL_USE_LIBPSL=OFF \
  -DZLIB_INCLUDE_DIR="$XENON_LIBS/zlib/include" -DZLIB_LIBRARY="$zlib" \
  -DXB360_ENABLE_BROTLI=ON -DBROTLI_INCLUDE_DIR="$DEPS/brotli/c/include" \
  -DBROTLIDEC_LIBRARY="$XENON_LIBS/brotli/libbrotlidec.a" \
  -DBROTLICOMMON_LIBRARY="$XENON_LIBS/brotli/libbrotlicommon.a" \
  -DUSE_NGHTTP2=ON -DNGHTTP2_USE_STATIC_LIBS=ON \
  -DNGHTTP2_INCLUDE_DIR="$XENON_LIBS/nghttp2/include" \
  -DNGHTTP2_LIBRARY="$XENON_LIBS/nghttp2/lib/libnghttp2.a"
cmake --build build-transport --target libcurl_static webp --parallel 4
net="$PWD/build-transport"
curl_libs="$net/curl/lib/libcurl.a;$net/mbedtls/library/libmbedtls.a;$net/mbedtls/library/libmbedx509.a;$net/mbedtls/library/libmbedcrypto.a;$net/mbedtls/3rdparty/p256-m/libp256m.a;$net/mbedtls/3rdparty/everest/libeverest.a;$XENON_LIBS/brotli/libbrotlidec.a;$XENON_LIBS/brotli/libbrotlicommon.a;$XENON_LIBS/nghttp2/lib/libnghttp2.a;$zlib"
cmake -S gui-sources/netsurf-l1 -B build-l5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
  -DCMAKE_BUILD_TYPE=Release -DNETSURF_HTTP_BRIDGE=ON -DNETSURF_CPU_FRAME=ON \
  -DNETSURF_SOURCE_DIR="$NETSURF_DEPS_DIR/netsurf" -DNETSURF_PREFIX="$NETSURF_BUILD_DIR" \
  -DL1_ZLIB="$zlib" -DL1_STB_INCLUDE="$DEPS/stb" \
  -DL1_HARFBUZZ_INCLUDE="$DEPS/harfbuzz/src" -DL1_HARFBUZZ_LIBRARY="$PWD/build-harfbuzz/libharfbuzz.a" \
  -DL4_CURL_INCLUDE="$DEPS/curl-xenon/include" -DL4_CURL_LIBRARIES="$curl_libs" \
  -DL5_PLUTOVG_DIR="$DEPS/plutovg" -DL5_PLUTOSVG_DIR="$DEPS/plutosvg" \
  -DL5_IMAGE_WEBP_DIR="$DEPS/libwebp" \
  -DL5_IMAGE_WEBP_LIBRARIES="$net/webp/libwebp.a;$net/webp/libsharpyuv.a"
cmake --build build-l5 --target TrickWeb360-L1 --parallel 4
python3 scripts/verify-xb360.py build-l5/TrickWeb360-L1.xex build-l5/TrickWeb360-L1
sha256sum build-l5/TrickWeb360-L1.xex
```

Старый профиль HTMLayout описан в `BUILD.md` и `scripts/configure-release.sh`. У него отдельные наборы статических библиотек и параметров; этот профиль не является эталоном L5.

## Хост Linux (CPU-путь)

Подготовьте нативный префикс NetSurf L1 с теми же пинами и патчами.
Префикс должен содержать libnetsurf-core, libnetsurf-layout, libnetsurf-iconv,
libcss, libdom, libhubbub, libparserutils, libwapcaplet, libnspsl и libnsbmp.
Укажите его абсолютный путь в NETSURF_HOST_PREFIX. Не используйте PPC-префикс.

```bash
sudo apt install build-essential cmake ninja-build pkg-config zlib1g-dev libcurl4-openssl-dev libharfbuzz-dev libwebp-dev
: "${NETSURF_HOST_PREFIX:?Укажите нативный префикс NetSurf}"
DEPS="$PWD/deps"
hostlib="$(cc -print-multiarch)"
cmake -S gui-sources/netsurf-l1 -B build-host-l5 -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DNETSURF_HTTP_BRIDGE=ON -DNETSURF_CPU_FRAME=ON \
  -DNETSURF_SOURCE_DIR="$DEPS/netsurf-p0/netsurf" -DNETSURF_PREFIX="$NETSURF_HOST_PREFIX" \
  -DL1_ZLIB="/usr/lib/$hostlib/libz.so" -DL1_STB_INCLUDE="$DEPS/stb" \
  -DL1_HARFBUZZ_INCLUDE=/usr/include/harfbuzz -DL1_HARFBUZZ_LIBRARY="/usr/lib/$hostlib/libharfbuzz.so" \
  -DL5_PLUTOVG_DIR="$DEPS/plutovg" -DL5_PLUTOSVG_DIR="$DEPS/plutosvg" \
  -DL5_IMAGE_WEBP_DIR="$DEPS/libwebp" -DL5_IMAGE_WEBP_LIBRARIES="/usr/lib/$hostlib/libwebp.so"
cmake --build build-host-l5 --target TrickWeb360-L1 --parallel 4
```

Команды хоста и консоли на стоп-точке не запускались.

## Нативный хостовый стенд P8

Из корня распакованного комплекта на Linux. Требуются платформенные curl и mbedcrypto, а также CMake, Ninja и C-компилятор. Этот стенд использует отдельный Lexbor-путь.

```bash
sudo apt install build-essential cmake ninja-build libcurl4-openssl-dev libmbedtls-dev
cmake -S deps/lexbor -B build-host-lexbor -G Ninja \
  -DLEXBOR_BUILD_STATIC=ON -DLEXBOR_BUILD_SHARED=OFF \
  -DLEXBOR_BUILD_TESTS=OFF -DLEXBOR_BUILD_EXAMPLES=OFF
cmake --build build-host-lexbor --target lexbor_static -j4
q="$PWD/deps/quickjs"
s="$PWD/gui-sources/native"
q_sources=("$q/quickjs.c" "$q/dtoa.c" "$q/libregexp.c" "$q/libunicode.c")
if test -f "$q/cutils.c"; then q_sources+=("$q/cutils.c"); fi
cc -std=gnu11 -O1 -D_GNU_SOURCE -ffunction-sections -fdata-sections \
  -I"$q" -I"$PWD/deps/lexbor/source" -I"$s" \
  tools/host_p8_compat.c "$s/"{renderer_lexbor,page_script,fetch,form_submission,transport,gate}.c \
  "${q_sources[@]}" build-host-lexbor/liblexbor_static.a \
  -Wl,--gc-sections -lcurl -lmbedcrypto -lm -pthread -o build-host-lexbor/p8-compat
build-host-lexbor/p8-compat
```

Команды предназначены для воспроизведения после извлечения архивов. На стоп-точке сборки и стенд не запускались.
