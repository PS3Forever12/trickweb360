# Чистая сборка в WSL2 / Ubuntu

1. В PowerShell запусти `wsl --install -d Ubuntu`. После установки распакуй архив в каталог внутри Linux-файловой системы и открой этот каталог в OpenCode из WSL.
2. Установи инструменты. Нужен CMake 3.25+.

```bash
sudo apt update
sudo apt install build-essential bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev curl xz-utils patch python3 cmake ninja-build git pkg-config
export DEPS="$PWD/deps" XSDK_TOOLCHAIN="$PWD/xsdk-gcc" XENON_LIBS="$PWD/xenon-libs"
bash scripts/fetch-deps.sh
```

3. Собери toolchain и libxsdk.a. Подробности и дополнительные инструменты описаны в `deps/xsdk/docs/GETTING_STARTED.md` из закреплённой ревизии.

```bash
(cd "$DEPS/xsdk" && PREFIX="$XSDK_TOOLCHAIN" WORK="$PWD/toolchain-work" JOBS="$(nproc)" tools/toolchain/build.sh)
make -C "$DEPS/xsdk" -j"$(nproc)" TOOLCHAIN="$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-"
bash scripts/build-deps.sh
```

4. Собери браузер и проверь XEX.

```bash
bash scripts/configure-release.sh
cmake --build build-release --target XB360-WEB --parallel
mv build-release/XB360-WEB.xex build-release/default.xex
sha256sum build-release/default.xex
python3 scripts/verify-xb360.py build-release/default.xex build-release/XB360-WEB
```

Скрипт конфигурации передаёт CMake все пути зависимостей, включая `CURL_XENON_DIR`, `MBEDTLS_XENON_DIR`, `LEXBOR_DIR`, `QUICKJS_DIR`, `LITEHTML_DIR`, `LITEHTML_BUILD_DIR`, `WEBP_DIR`, `STB_DIR`, `MINIMP3_DIR`, `MINIMP4_DIR`, `H264BSD_DIR` и `NUKLEAR_DIR`. `XSDK_TOOLCHAIN` указывает на префикс GCC, а `CMAKE_TOOLCHAIN_FILE` на `$DEPS/xsdk/cmake/xsdk.cmake`. Копия CMake-файлов XSDK в архиве справочная, активный toolchain берётся из клона XSDK.
