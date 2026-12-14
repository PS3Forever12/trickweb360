#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Проверка шейдеров увеличения (CAS, NIS, EASU) без консоли.

Берёт микрокод из gfx360/shaders/upscale_shaders.h и гоняет его в скалярном
симуляторе XSDK (xdis.simulate). Проверка простая и потому устойчивая: на
однородном поле любой фильтр обязан вернуть то же значение. Если шейдер
собран с ошибкой, потерял константу или сэмплер — тест это ловит.

    python3 tools/check-shaders.py <xsdk-dir> [header]
"""
import re
import struct
import sys
from pathlib import Path


def parse_header(text):
    shaders = {}
    for name, body in re.findall(r"(\w+)_hlsl_container\[\] = \{(.*?)\};", text, re.S):
        words = re.findall(r"0x[0-9A-Fa-f]+", body)
        shaders[name] = {"code": b"".join(struct.pack(">I", int(w, 16)) for w in words),
                         "literals": {}}
    for name, body in re.findall(r"(\w+)_hlsl_literals\[\] = \{(.*?)\};", text, re.S):
        if name not in shaders:
            continue
        for reg, values in re.findall(r"\{\s*(\d+),\s*\{([^{}]+)\}", body):
            shaders[name]["literals"][int(reg)] = [
                float(v.strip().rstrip("f")) for v in values.split(",")]
    return shaders


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: check-shaders.py <xsdk-dir> [header]")
    sdk = Path(sys.argv[1])
    header = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parents[1] / \
        "gui-sources/native/gfx360/shaders/upscale_shaders.h"
    sys.path.insert(0, str(sdk / "xenos-toolchain"))
    from xdis import simulate

    shaders = parse_header(header.read_text(encoding="utf-8"))
    failures = []

    def check(name, ok, detail=""):
        print(("PASS  " if ok else "FAIL  ") + name + (("  " + detail) if detail else ""))
        if not ok:
            failures.append(name)

    expected = {"cas_ps": "CAS", "nis_ps": "NIS", "easu_ps": "EASU"}
    for key, label in expected.items():
        entry = shaders.get(key)
        check("%s: микрокод найден" % label, bool(entry and len(entry["code"]) >= 64),
              "%d байт" % (len(entry["code"]) if entry else 0))
        if not entry:
            continue

        constants = dict(entry["literals"])
        constants[0] = [1.0 / 128.0, 1.0 / 128.0, 0.0, 0.0]   # размер текселя

        for uv, value in (((0.5, 0.5), 0.5), ((0.25, 0.75), 0.25), ((0.1, 0.9), 0.75)):
            def fetch(slot, coord, v=value):
                return [v, v, v, 1.0]
            result = simulate.run(entry["code"], {0: [uv[0], uv[1], 0.0, 0.0]}, constants,
                                  texture_fetch=fetch)
            out = result.exports[0]
            ok = all(abs(out[i] - value) < 0.02 for i in range(3))
            check("%s: однородное поле %.2f в (%.2f, %.2f) сохраняется" % (label, value, uv[0], uv[1]),
                  ok, str([round(out[i], 4) for i in range(3)]))

    print()
    print("итог: %d проверок, ошибок %d" % (len(expected) * 4, len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
