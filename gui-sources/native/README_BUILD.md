# Чистая сборка XB360 WEB Test41

Нужны Linux, CMake 3.25+, Ninja, Python 3 и XSDK GCC для Xenon. Подготовьте
toolchain и `build/libxsdk.a` по [инструкции XSDK](https://github.com/xenosworks/xsdk/blob/main/docs/GETTING_STARTED.md).
Инициализируйте framework mbedTLS:

```bash
git -C "$DEPS/mbedtls-xenon" submodule update --init --recursive
```

`DEPS` указывает на каталог с исходниками библиотек, `XSDK_TOOLCHAIN` на
установку GCC, `XENON_LIBS` на каталог с кросс-собранными библиотеками.
Используйте PowerPC-архивы Brotli, zlib, nghttp2, litehtml/Gumbo и FFmpeg media,
собранные тем же GCC. В комплекте перелинковки есть точная конфигурация FFmpeg.
Для litehtml используйте тот же toolchain, статические библиотеки и отключите
тесты, Cairo и Pango. Приведённые флаги включают проверку обязательных
зависимостей при конфигурации, HTTP/2, gzip и Brotli.

```bash
cmake -S native -B build-41 -G Ninja \
  -DXB360_RELEASE=ON -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$DEPS/xsdk/cmake/xsdk.cmake" \
  -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
  -DCURL_XENON_DIR="$DEPS/curl-xenon" -DMBEDTLS_XENON_DIR="$DEPS/mbedtls-xenon" \
  -DLEXBOR_DIR="$DEPS/lexbor" -DQUICKJS_DIR="$DEPS/quickjs" \
  -DLITEHTML_DIR="$DEPS/litehtml" -DLITEHTML_BUILD_DIR="$XENON_LIBS/litehtml" \
  -DWEBP_DIR="$DEPS/libwebp" -DSTB_DIR="$DEPS/stb" -DMINIMP3_DIR="$DEPS/minimp3" \
  -DH264BSD_DIR="$DEPS/h264bsd" -DMINIMP4_DIR="$DEPS/minimp4" \
  -DXB360_ENABLE_HLS=ON -DAAC_FFMPEG_DIR="$XENON_LIBS/media" \
  -DXB360_ENABLE_GZIP=ON -DXB360_ENABLE_BROTLI=ON \
  -DZLIB_INCLUDE_DIR="$XENON_LIBS/zlib/include" -DZLIB_LIBRARY="$XENON_LIBS/zlib/lib/libz.a" \
  -DBROTLI_INCLUDE_DIR="$DEPS/brotli/c/include" \
  -DBROTLIDEC_LIBRARY="$XENON_LIBS/brotli/libbrotlidec.a" \
  -DBROTLICOMMON_LIBRARY="$XENON_LIBS/brotli/libbrotlicommon.a" \
  -DUSE_NGHTTP2=ON -DNGHTTP2_USE_STATIC_LIBS=ON \
  -DNGHTTP2_INCLUDE_DIR="$XENON_LIBS/nghttp2/include" \
  -DNGHTTP2_LIBRARY="$XENON_LIBS/nghttp2/lib/libnghttp2.a" \
  -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=OFF \
  -DCURL_USE_MBEDTLS=ON -DCURL_USE_OPENSSL=OFF -DCURL_USE_LIBPSL=OFF -DCURL_DISABLE_COOKIES=ON
cmake --build build-41 --target TrickWeb360 --parallel
sha256sum build-41/TrickWeb360.xex
```

Команды запускаются из `gui-sources/`. CMake использует `xsdk_add_xex`,
поэтому упаковка выполняется автоматически. Для ручной упаковки готового ELF:

```bash
python3 "$DEPS/xsdk/tools/elf2xex.py" --title-name TrickWeb360 \
  build-41/TrickWeb360 build-41/TrickWeb360.xex
```

Копируйте XEX вместе с файлами релиза. `reader.ttf` нужен для графического
режима, `cacert.pem` для HTTPS. `url.txt` задаёт стартовый адрес.
