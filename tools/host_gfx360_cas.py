#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the shipped CAS microcode using XSDK's scalar shader simulator."""
import math
import re
import struct
import sys
from pathlib import Path


def main():
    sdk = Path(sys.argv[1])
    sys.path.insert(0, str(sdk / "xenos-toolchain"))
    from xdis import simulate

    root = Path(__file__).resolve().parents[1]
    header = (root / "gui-sources/native/gfx360/shaders/cas_shaders.h").read_text()
    words = header.split("cas_ps_hlsl_container[] = {", 1)[1].split("};", 1)[0]
    code = b"".join(struct.pack(">I", int(word, 16)) for word in re.findall(r"0x[0-9A-Fa-f]+", words))
    literals = header.split("cas_ps_hlsl_literals[] = {", 1)[1].split("};", 1)[0]
    constants = {int(reg): [float(v.strip().removesuffix("f")) for v in values.split(",")]
                 for reg, values in re.findall(r"\{ (\d+), \{ ([^{}]+) \}", literals)}
    constants[0] = [0.125, 0.125, 0, 0]

    for field in (lambda x, y: 0.5,
                  lambda x, y: 0.0,
                  lambda x, y: 1.0,
                  lambda x, y: 0.4 + (0.25 if x >= 0 else 0.0) + y * 0.025):
        taps = []

        def fetch(slot, coord):
            assert slot == 0
            x, y = [(v - 0.5) * 8 for v in coord[:2]]
            ix, iy = round(x), round(y)
            assert abs(x - ix) < 1e-5 and abs(y - iy) < 1e-5
            taps.append((ix, iy))
            v = field(ix, iy)
            return [v, v, v, 0.75]

        actual = simulate.run(code, {0: [0.5, 0.5, 0, 0]}, constants, texture_fetch=fetch).exports[0]
        all_samples = {(x, y) for x in (-1, 0, 1) for y in (-1, 0, 1)}
        assert len(taps) == 9 and set(taps) == all_samples
        ring = [field(0, -1), field(-1, 0), field(1, 0), field(0, 1)]
        cross = ring + [field(0, 0)]
        square = [field(x, y) for x, y in all_samples]
        lo, hi = min(cross) + min(square), max(cross) + max(square)
        amplitude = math.sqrt(max(0.0, min(1.0, min(lo, 2.0 - hi) / max(hi, 0.0001))))
        weight = -0.15 * amplitude
        expected = max(0.0, min(1.0, (field(0, 0) + weight * sum(ring)) / (1 + 4 * weight)))
        assert all(abs(a - b) <= 1e-5 for a, b in zip(actual, [expected] * 3 + [0.75], strict=True)), actual
    print("CAS microcode: 9 taps, flat fields, edge and alpha OK")


if __name__ == "__main__":
    main()
