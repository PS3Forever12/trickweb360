# Чистая сборка TrickWeb360 v1.0.0 в WSL2 / Ubuntu

Проверено в WSL2 Ubuntu 26.04 (x86_64), кросс-тулчейн `powerpc-xsdk-elf-gcc`
15.3.0 из `deps/xsdk`.

## 1. Инструменты

```bash
sudo apt update
sudo apt install build-essential bison flex texinfo libgmp-dev libmpfr-dev \
  libmpc-dev curl xz-utils patch python3 cmake ninja-build git pkg-config
```

Архив исходников распакуйте в каталог внутри Linux-файловой системы и
перейдите в него. Переменные окружения:

```bash
export DEPS="$PWD/deps"
export XSDK_TOOLCHAIN="$PWD/xsdk-gcc"
export XENON_LIBS="$PWD/xenon-libs"
```

## 2. Зависимости и тулчейн

```bash
bash scripts/fetch-deps.sh
( cd "$DEPS/xsdk" && PREFIX="$XSDK_TOOLCHAIN" WORK="$PWD/toolchain-work" \
    JOBS="$(nproc)" tools/toolchain/build.sh )
make -C "$DEPS/xsdk" -j"$(nproc)" TOOLCHAIN="$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-"
```

`scripts/fetch-deps.sh` клонирует пины из `scripts/deps.tsv` (включая
htmlayout, lexbor, quickjs, curl-xenon, mbedtls-xenon и др.).

## 3. Кросс-библиотеки

```bash
bash scripts/build-deps.sh          # zlib, brotli, nghttp2, litehtml, FFmpeg (aac+h264)
bash scripts/build-vendor-libs.sh   # libjpeg-turbo, zlib-ng, sheenbidi, harfbuzz, opus, ffmpeg
bash scripts/build-htmlayout.sh     # htmlayout + патчи вендора -> xenon-libs/htmlayout
```

`build-htmlayout.sh` накладывает `scripts/patches/htmlayout-viewport-hit-test.patch`,
`htmlayout-grid-template.patch` и `htmlayout-trickweb360.patch` (см.
`docs/PATCHES.md`) и печатает `VMX/VSX` по библиотекам (ожидается `VSX=0`).

## 4. Конфигурация и сборка XEX

```bash
bash scripts/configure-release.sh
cmake --build build-release --target TrickWeb360 --parallel "$(nproc)"
python3 scripts/verify-xb360.py build-release/TrickWeb360.xex build-release/TrickWeb360
```

`configure-release.sh` выставляет движок `htmlayout`
(`-DXB360_LAYOUT_ENGINE=htmlayout`), `CURL_DISABLE_PROXY=OFF` (прокси A10),
`XB360_ENABLE_GZIP=ON`, `XB360_ENABLE_BROTLI=ON`, `USE_NGHTTP2=ON`,
`XB360_H264_FFMPEG` и все пути к `$DEPS` / `$XENON_LIBS` (переменные выше
должны быть заданы). Результат: `build-release/TrickWeb360.xex`
(в релизе — `release/v1.0.0/default.xex`).

Ожидаемые строки `verify-xb360.py`: `XEX2, PowerPC big-endian, Xbox PE`,
`211 verified image pages`, `Header, import and image digests match.`
VSX-проверка: `powerpc-xsdk-elf-objdump -d` по `.a`/объектам (в релизе
`VSX=0`, `VMX=1752`).

## 5. Хостовые тесты (опционально, без консоли)

```bash
bash tools/build-host-render.sh          # x86-стенд рендера build-host-render/host-render
build-host-render/host-render page.html out.png file:///.../page.html 1280 720
```

В `tools/` также лежат `host_hl.cpp`, `host_css.cpp`, `host_images.c`,
`host_a4_dom.c`, `host_a8_storage.c`, `host_p8_compat.c` и др. (сборка —
по образцу `build-host-render.sh`, x86 gcc + системный libcurl).

## 6. Релизный комплект и архив исходников

```bash
# комплект для флешки (без url.txt / upscale.txt / images.txt):
# default.xex, default.xex.sha256, cacert.pem, reader.ttf, web-*.ttf,
# settings.ini, README.txt, LICENSE, NOTICE  -> release/v1.0.0/
tar --exclude=.git --exclude=release --exclude=__pycache__ \
    --exclude='*.bak-*' -czf trickweb360-src-20261231.tar.gz .
sha256sum default.xex trickweb360-src-20261231.tar.gz
```

Проверка XEX: `sha256sum default.xex` должен совпасть с
`default.xex.sha256` и значением из `README.md` / `REPORT-STATE`.

## 7. Публикация GitHub Release v1.0.0

Нужен `GH_TOKEN` (scope `repo`) и `gh` (или curl к GitHub API):

```bash
export GH_TOKEN=…
gh release create v1.0.0 \
  release/v1.0.0/default.xex \
  release/v1.0.0/default.xex.sha256 \
  trickweb360-src-20261231.tar.gz \
  --repo PS3Forever12/trickweb360 --title 'TrickWeb360 v1.0.0' \
  --notes-file docs/reports/RELEASE-NOTES-v1.0.0.md
```

Зеркало исходников: `export GH_TOKEN=… && bash tools/push-github.sh "v1.0.0"`.
