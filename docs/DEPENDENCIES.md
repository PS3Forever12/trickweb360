# Зависимости Test45

Ниже фактические ревизии сборки. Скрипт клонирует их и фиксирует checkout.
Общий профиль XSDK GCC — PowerPC big-endian, статическая линковка, `-mcpu=cell -fno-pic`, Release с `-DNDEBUG`.
CMake обычно применяет `-O3`, h264bsd явно использует `-O2`. Глобальные `-maltivec -mabi=altivec` не входили в профиль Test45. Для FFmpeg AltiVec отключён.
Gumbo v0.10.1 берётся из vendored дерева litehtml `src/gumbo` той же ревизии. mbedTLS берётся из указанного Xenon-форка.

| Каталог | URL для git clone | Коммит | Сборка |
|---|---|---|---|
| xsdk | https://github.com/xenosworks/xsdk.git | `9e6de98f6b5d737bce0fecd2864edae94bdd2637` | целевой GCC PowerPC big-endian и libxsdk.a |
| curl-xenon | https://github.com/xenosworks/curl-xenon.git | `a6b70bd06820e1c625f47fe0e592e08c5daaa6b4` | static, профиль Release XSDK |
| mbedtls-xenon | https://github.com/xenosworks/mbedtls-xenon.git | `591b04adbec4bc5582649601f4407506a610162b` | static, framework через submodule |
| lexbor | https://github.com/lexbor/lexbor.git | `e142a9b495064cd718cf442ffe23b51ea089d9d6` | static, профиль Release XSDK |
| quickjs | https://github.com/quickjs-ng/quickjs.git | `6a9fe9af5ca0bf7c49ae697edef44864272317d1` | static, профиль Release XSDK |
| litehtml | https://github.com/litehtml/litehtml.git | `6efc9c9af579b6d20c84ce95d8098c9e9850a46d` | static, без Cairo/Pango, Gumbo встроен |
| nghttp2 | https://github.com/nghttp2/nghttp2.git | `534b74b72524e962c18c7146470914632ca7eb2d` | static, ENABLE_LIB_ONLY=ON |
| brotli | https://github.com/google/brotli.git | `db24a98aed38a16de78cc05ca15cdd8dc2a0d92d` | static, профиль Release XSDK |
| zlib | https://github.com/madler/zlib.git | `da607da739fa6047df13e66a2af6b8bec7c2a498` | static, zlibstatic |
| libwebp | https://github.com/webmproject/libwebp.git | `4fa21912338357f89e4fd51cf2368325b59e9bd9` | static, профиль Release XSDK |
| minimp3 | https://github.com/lieff/minimp3.git | `48e3a085f0e1a99446b34614e1e7f17f09dc2e82` | встроен, MINIMP3_NO_SIMD |
| minimp4 | https://github.com/lieff/minimp4.git | `741a704744895416258daef4a789965c528130c2` | заголовок, локальные изменения через CMake |
| h264bsd | https://github.com/oneam/h264bsd.git | `42bcb5d753ad86d84903354bf3c68423c28adb7b` | -O2 -DNDEBUG, без PowerPC ASM |
| stb | https://github.com/nothings/stb.git | `6b5799bae8a1fe3792691ef4b72ae26434c3e799` | включён в приложение |
| nuklear | https://github.com/Immediate-Mode-UI/Nuklear.git | `4a6686d7460b1d2d5c4aae0c1e5d5e4c80c82f87` | включён в приложение |
| ffmpeg-test36 | https://github.com/FFmpeg/FFmpeg.git | `b591b1fc0f69af869a2462963b96ef8aeeb456b6` | --arch=ppc --cpu=cell --disable-asm --disable-altivec --enable-small |
