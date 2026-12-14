# Лицензии сторонних компонентов TrickWeb360

Полные тексты — в этой папке (`LICENSES/`). Здесь — что где лежит и что
придётся сделать, если вы распространяете сборку дальше. Собственный код
проекта — GPL-2.0-only (см. `../LICENSE`, `../NOTICE`). Архивный текст CC BY-NC 4.0
сохранён для прежних релизов проекта.

| компонент | лицензия | где лежит в дереве | файл текста | что требуется от распространяющего |
|---|---|---|---|---|
| FFmpeg (в сборке `--disable-gpl`, декодеры h264/aac, демуксеры mov/mpegts) | LGPL-2.1-or-later | `deps/ffmpeg-test36` (сборка: `xenon-libs/media`) | `LICENSE.FFmpeg.LGPL-2.1-or-later.txt` | сохранить LGPL-условия; дать исходники и скрипты сборки, чтобы можно было перелинковать (мы публикуем и то, и другое) |
| libmpeg2-альт: h264bsd (AOSP + модификации) | Apache-2.0 | `deps/h264bsd` | `LICENSE.h264bsd.Apache-2.0.txt` | сохранить NOTICE/текст лицензии |
| Lexbor (парсер HTML, prepass) | Apache-2.0 | `deps/lexbor` | `LICENSE.Lexbor.Apache-2.0.txt` | сохранить текст лицензии |
| htmlayout (действующий бэкенд браузера на P0) | MIT | `deps/htmlayout` | `LICENSE.HtmlLayout.MIT.txt` | сохранить уведомление |
| litehtml (CSS/layout/paint) | BSD-3 | `deps/litehtml` | `LICENSE.litehtml.BSD-3.txt` | сохранять уведомления об авторском праве |
| Gumbo (внутри litehtml) | Apache-2.0 | `deps/litehtml/src/gumbo` | `LICENSE.gumbo.Apache-2.0.txt` | сохранить текст лицензии |
| QuickJS-NG (JS) | MIT | `deps/quickjs` | `LICENSE.QuickJS.MIT.txt` | сохранить уведомление |
| curl-xenon (HTTP/1.1, HTTP/2, TLS-транспорт) | curl-style Permission Notice | `deps/curl-xenon` | `LICENSE.curl.COPYRIGHT-PERMISSION.txt` | сохранить текст уведомления |
| mbedTLS (TLS) | Apache-2.0 OR GPL-2.0-or-later (для GPLv2 применима ветка GPL) | `deps/mbedtls-xenon` | `LICENSE.mbedTLS.Apache-2.0-or-GPL-2.0.txt` | сохранить текст лицензии |
| nghttp2 (HTTP/2) | MIT | `deps/nghttp2` | `LICENSE.nghttp2.MIT.txt` | сохранить уведомление |
| zlib-ng (gzip; альтернатива `deps/zlib`) | zlib | `deps/zlib-ng`, `deps/zlib` | `LICENSE.zlib.txt`, `LICENSE.zlib-ng.txt` | сохранить уведомление, не выдавать за свой код |
| Brotli (br) | MIT | `deps/brotli` | `LICENSE.brotli.MIT.txt` | сохранить уведомление |
| libjpeg-turbo | IJG + BSD-3 (+ zlib для SIMD) | `deps/libjpeg-turbo` | `LICENSE.libjpeg-turbo.IJG-plus-BSD-3.txt` | сохранить README.ijg/уведомления; «эндорс»-пункт BSD-3 |
| libwebp | BSD-3 | `deps/libwebp` | `LICENSE.libwebp.BSD-3.txt` | сохранять уведомления |
| libnsgif, libnsbmp (NetSurf) | MIT | `deps/libnsgif`, `deps/libnsbmp` | `LICENSE.libnsgif.MIT.txt`, `LICENSE.libnsbmp.MIT.txt` | сохранить уведомление |
| stb (PNG/GIF/запись изображений) | Unlicense/MIT | `deps/stb` | `LICENSE.stb.MIT.txt` | ничего (общественное достояние), уведомление сохраняем |
| PlutoSVG, PlutoVG (SVG) | MIT | `deps/plutosvg`, `deps/plutovg` | `LICENSE.PlutoSVG.MIT.txt`, `LICENSE.PlutoVG.MIT.txt` | сохранить уведомление |
| WOFF2 (Google) | MIT | `deps/woff2` | `LICENSE.woff2.MIT.txt` | сохранить уведомление |
| HarfBuzz (шейпинг) | Old-MIT (с под-файлами) | `deps/harfbuzz` | `LICENSE.HarfBuzz.Old-MIT.txt` | сохранить уведомление |
| SheenBidi (биди; собран, подключается) | Apache-2.0 | `deps/sheenbidi` | `LICENSE.SheenBidi.Apache-2.0.txt` | сохранить текст лицензии |
| Opus (собран, подключается) | BSD-3 | `deps/opus` | `LICENSE.Opus.BSD-3.txt` | сохранять уведомления |
| minimp3, minimp4 | CC0 1.0 | `deps/minimp3`, `deps/minimp4` | `LICENSE.minimp3.CC0.txt`, `LICENSE.minimp4.CC0.txt` | ничего (отказ от прав) |
| Nuklear (UI, в сборке не участвует) | MIT | `deps/nuklear` | `LICENSE.nuklear.MIT.txt` | сохранить уведомление |
| xsdk (системный слой Xbox 360, © 2026 Mena) | MIT | `deps/xsdk` | `LICENSE.xsdk.MIT.txt` | сохранить уведомление |
| DejaVu Sans (`reader.ttf`, `web-*.ttf`) | Bitstream Vera License + public domain изменения | `gui-sources/assets` | embedded в TTF + замечание в `../NOTICE` п.5 | нельзя продавать шрифт отдельно; изменённые версии переименовывать |

| libwapcaplet (NetSurf) | MIT | `deps/netsurf-p0/libwapcaplet` | `LICENSE.libwapcaplet.MIT.txt` | сохранить уведомление |
| libparserutils (NetSurf) | MIT | `deps/netsurf-p0/libparserutils` | `LICENSE.libparserutils.MIT.txt` | сохранить уведомление |
| libhubbub (NetSurf) | MIT | `deps/netsurf-p0/libhubbub` | `LICENSE.libhubbub.MIT.txt` | сохранить уведомление |
| libcss (NetSurf) | MIT | `deps/netsurf-p0/libcss` | `LICENSE.libcss.MIT.txt` | сохранить уведомление |
| libdom (NetSurf) | MIT | `deps/netsurf-p0/libdom` | `LICENSE.libdom.MIT.txt` | сохранить уведомление |
| NetSurf layout | GPL-2.0-only | `deps/netsurf-p0/netsurf` | `LICENSE.NetSurf.GPL-2.0.txt` | сохранить уведомления и предоставить соответствующие исходники при распространении |
| libnspsl (NetSurf) | MIT | `deps/netsurf-p0/libnspsl` | `LICENSE.libnspsl.MIT.txt` | сохранить уведомление |
| Public Suffix List (данные libnspsl) | MPL-2.0 | `public_suffix_list.dat` в libnspsl | `LICENSE.PublicSuffixList.MPL-2.0.txt` | сохранить условия распространения списка |
| libnsutils (NetSurf) | MIT | `deps/netsurf-p0/libnsutils` | `LICENSE.libnsutils.MIT.txt` | сохранить уведомление |
| utf8proc | MIT с уведомлениями данных Unicode | `deps/netsurf-p0/utf8proc` | `LICENSE.utf8proc.MIT.txt` | сохранить уведомления |
| GNU libiconv | LGPL-2.1-or-later для библиотеки | `deps/netsurf-p0/libiconv-1.18` | `LICENSE.libiconv.LGPL-2.1.txt` | сохранить уведомления и соблюдать условия LGPL при перераспространении |

Изменения NetSurf (включая llcache, space-split и adjacent-text) и libcss перечислены в [реестре патчей](../docs/PATCHES.md). Изменённые файлы сохраняют лицензии соответствующих upstream-проектов.

## Известные отклонения

h264bsd, Lexbor, Gumbo и SheenBidi распространяются под Apache-2.0.
Apache-2.0 несовместима с GPL-2.0-only для объединённой распространяемой
сборки. Смена лицензии собственного кода не разрешает распространение
монолитного XEX с несовместимыми компонентами. P0 собирает NetSurf отдельным
архивом. Для совместимого релиза требуется отдельно разрешить состав и
условия распространения связанных компонентов.

## Патенты

Ни одна из перечисленных лицензий не даёт патентных прав на форматы сжатия
(H.264/H.265, AAC и т. п.). Патентные пулы лицензируются отдельно; для личного
использования на собственном железе это обычно не создаёт вопросов, для
публичных и коммерческих сценариев вопрос патентов решается самостоятельно.

## Если сомневаетесь

Самая надёжная практика для сборки «всё в одном бинарнике» — держать полные
тексты лицензий рядом (эта папка), не удалять уведомления из исходников и
публиковать скрипты сборки, чтобы LGPL-части можно было пересобрать/перелинковать.
Именно так в этом репозитории и сделано.
