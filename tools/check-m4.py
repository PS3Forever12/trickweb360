#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Проверка M4 (радиусы, градиенты, тени) по готовому кадру web/m4.html.

Читает PNG без внешних библиотек (8-bit RGB/RGBA, фильтры 0-4) и проверяет
конкретные пиксели. Боксы находятся динамически — по строкам кадра, поэтому
тест не зависит от мелких сдвигов вёрстки (пробелы между inline-block и т. п.).

    python3 tools/check-m4.py <path/to/m4.png>
"""
import struct
import sys
import zlib

BG = (242, 242, 242)      # фон страницы m4.html
BLUE = (47, 111, 208)     # .r0/.r8/.r24/.rpill
TOL = 12


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit("не PNG: %s" % path)
    pos, width, height, channels, idat = 8, 0, 0, 0, bytearray()
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            width, height, depth, color = struct.unpack(">IIBB", body[:10])
            if depth != 8 or color not in (2, 6):
                raise SystemExit("ожидался 8-bit RGB/RGBA")
            channels = 3 if color == 2 else 4
        elif tag == b"IDAT":
            idat += body
        elif tag == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    rows, prev, src = [], bytearray(stride), 0
    for _ in range(height):
        kind = raw[src]
        line = bytearray(raw[src + 1:src + 1 + stride])
        src += 1 + stride
        if kind == 1:
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 0xFF
        elif kind == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif kind == 3:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif kind == 4:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                upleft = prev[i - channels] if i >= channels else 0
                line[i] = (line[i] + paeth(left, prev[i], upleft)) & 0xFF
        rows.append(line)
        prev = line
    return width, height, channels, rows


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: check-m4.py <png>")
    width, height, channels, rows = read_png(sys.argv[1])

    def pixel(x, y):
        i = x * channels
        line = rows[y]
        return line[i], line[i + 1], line[i + 2]

    def differs(p, q, tol=10):
        return max(abs(p[0] - q[0]), abs(p[1] - q[1]), abs(p[2] - q[2])) > tol

    def runs_at(y):
        """Непрерывные участки не-фона в строке y: [(start, end), ...]."""
        found, start = [], None
        for x in range(width):
            off = differs(pixel(x, y), BG)
            if off and start is None:
                start = x
            elif not off and start is not None:
                found.append((start, x - 1))
                start = None
        if start is not None:
            found.append((start, width - 1))
        return found

    def find_row(expect_at_least, min_y, max_y):
        for y in range(min_y, max_y):
            found = runs_at(y)
            if len(found) >= expect_at_least:
                return y, found
        return None, []

    failures = []
    counter = {"total": 0}

    def check(name, ok, detail=""):
        counter["total"] += 1
        print(("PASS  " if ok else "FAIL  ") + name + (("  " + detail) if detail else ""))
        if not ok:
            failures.append(name)

    # Ряд 1 — радиусы: ищем строку с четырьмя синими боксами.
    y1, row1 = find_row(4, 40, 130)
    check("радиусы: найден ряд из четырёх боксов", len(row1) >= 4, str(y1))
    if len(row1) >= 4:
        # Ширину боксов берём по середине (там скругление не режет край), а угол
        # проверяем в верхней строке — именно там видно, срезан он или нет.
        mid1 = runs_at(y1 + 30)
        if len(mid1) >= 4:
            first, third = mid1[0], mid1[2]
            start = pixel(first[0] + 1, y1 + 1)
            cut = pixel(third[0] + 1, y1 + 1)
            check("радиус 0: угол закрашен", differs(start, BG), str(start))
            check("радиус 24: центр — синий",
                  not differs(pixel((third[0] + third[1]) // 2, y1 + 20), BLUE, 40))
            check("радиус 24: угол срезан", differs(cut, BLUE, 40), str(cut))
        else:
            check("радиусы: средняя строка не найдена", False, str(len(mid1)))

    # Ряд 2 — градиенты: три бокса, ниже первого ряда.
    y2, row2 = find_row(3, y1 + 65, y1 + 95)
    check("градиенты: найден ряд из трёх боксов", len(row2) >= 3, str(y2))
    if len(row2) >= 3:
        v, h = row2[0], row2[1]
        vx = (v[0] + v[1]) // 2
        top, bottom = pixel(vx, y2 + 3), pixel(vx, y2 + 50)
        check("градиент 180deg: верх красный", top[0] > 150 and top[2] < 130, str(top))
        check("градиент 180deg: низ синий", bottom[2] > 120 and bottom[0] < 130, str(bottom))
        left, right = pixel(h[0] + 5, y2 + 25), pixel(h[1] - 6, y2 + 25)
        check("градиент 90deg: левый край красный", left[0] > 150 and left[2] < 130, str(left))
        check("градиент 90deg: правый край синий", right[2] > 120 and right[0] < 130, str(right))

    # Ряд 3 — тени: три белых бокса, у третьего жёсткая тень 4x4.
    y3, row3 = find_row(3, y2 + 65, y2 + 95)
    check("тени: найден ряд из трёх боксов", len(row3) >= 3, str(y3))
    if len(row3) >= 3:
        shadowed = row3[2]
        below = pixel(shadowed[1] - 2, y3 + 40)
        right_of = pixel(shadowed[1] + 2, y3 + 20)
        check("тень жёсткая: справа от бокса темно", sum(right_of) < 240, str(right_of))
        check("тень жёсткая: бокс остаётся белым", min(below) > 200, str(below))

    print()
    print("итог: %d проверок, ошибок %d" % (counter["total"], len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
