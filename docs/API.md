# XB360-WEB · API Test11

## Исходники

`native/console.c` — интерфейс Xbox 360, навигация, история и ввод.
`native/main.c` — CLI для проверки HTTP-транспорта на ПК.

| Заголовок | Контракт |
|---|---|
| `transport.h` | `transport_start` и `transport_stop` управляют libcurl. `fetch_page` возвращает 0 при успешной передаче, включая HTTP 404. Статус, MIME и конечный URL доступны в `struct page`. Тело ограничено 2 МиБ и освобождается через `free_page`. |
| `transport.h` | `normalize_page_url` добавляет HTTPS при отсутствии схемы. `resolve_page_link` разрешает ссылку от базового URL. Обе функции принимают HTTP(S), возвращают 0 при успехе и сохраняют выходной буфер при ошибке. |
| `renderer.h` | `render_html` выводит текст в буфер вызывающей стороны. `render_html_with_links` в сборке Lexbor также собирает до 32 уникальных ссылок и значение `<base href>`. |
| `certificates.h` | `browser_ca_file` выбирает локальный комплект CA. `refresh_browser_ca` получает обновление по HTTPS и проверяет PEM перед сохранением. |

На приставке приложение читает `url.txt` и `cacert.pem` рядом с XEX и пишет `XB360-WEB.log`.

## Сборка

В Linux или WSL нужны CMake 3.25+, Ninja и собранный XSDK. Ревизии Test11: XSDK `9e6de98`, curl-xenon `a6b70bd`, mbedtls-xenon `591b04a` (инициализировать подмодуль `framework`), Lexbor `e142a9b` (2.6.0), zlib `da607da` (1.3.2). zlib нужно собрать статически тем же PowerPC toolchain.

```sh
cmake -S native -B build-xenon -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$XSDK/cmake/xsdk.cmake" -DXSDK_TOOLCHAIN="$XSDK_TC" \
  -DCURL_XENON_DIR="$CURL_XENON" -DMBEDTLS_XENON_DIR="$MBEDTLS_XENON" \
  -DLEXBOR_DIR="$LEXBOR" -DZLIB_INCLUDE_DIR="$ZLIB_PPC/include" \
  -DZLIB_LIBRARY="$ZLIB_PPC/lib/libz.a"
cmake --build build-xenon --target XB360-WEB
```

[Руководство XSDK](https://github.com/xenosworks/xsdk/blob/9e6de98/docs/GETTING_STARTED.md)

## Лицензия

Лицензия исходников браузера ещё не выбрана. Если правообладатели хотят распространять проект под GNU GPL, нужно выбрать версию и подтвердить условия для сторонних зависимостей. В частности, Apache 2.0 у Lexbor совместима с GPLv3, а с GPLv2-only несовместима.
