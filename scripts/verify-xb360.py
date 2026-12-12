# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import struct
import sys
from pathlib import Path

xex = Path(sys.argv[1]).read_bytes()
elf = Path(sys.argv[2]).read_bytes()
magic, flags, payload, reserved, security, count = struct.unpack_from(">4s5I", xex)
assert magic == b"XEX2" and flags == 1 and reserved == 0
assert 24 + count * 8 <= security < payload < len(xex)
options = dict(struct.unpack_from(">II", xex, 24 + 8 * n) for n in range(count))
entry, base = options[0x10100], options[0x10201]
assert elf[:6] == b"\x7fELF\x01\x02"
assert struct.unpack_from(">HHII", elf, 16) == (2, 20, 1, entry)

security_size, image_size = struct.unpack_from(">II", xex, security)
page_count, = struct.unpack_from(">I", xex, security + 0x180)
page_size = 0x10000
assert image_size == page_count * page_size
assert security_size == 0x184 + page_count * 24
assert security + security_size <= payload
assert hashlib.sha1(xex[security + 0x17c:payload] + xex[:security + 8]).digest() == xex[security + 0x164:security + 0x178]

fmt = options[0x3ff]
size, encryption, compression = struct.unpack_from(">IHH", xex, fmt)
assert 8 < size <= payload - fmt and size % 8 == 0
assert (encryption, compression) == (0, 1)
image = bytearray()
offset = payload
for start in range(fmt + 8, fmt + size, 8):
    data, zeros = struct.unpack_from(">II", xex, start)
    assert offset + data <= len(xex) and len(image) + data + zeros <= image_size
    image.extend(xex[offset:offset + data])
    image.extend(bytes(zeros))
    offset += data
assert offset == len(xex)
image.extend(bytes(image_size - len(image)))

digest = xex[security + 0x114:security + 0x128]
for index in range(page_count):
    start = security + 0x184 + index * 24
    descriptor = xex[start:start + 24]
    kind, = struct.unpack_from(">I", descriptor)
    assert kind in (17, 18, 19)
    page = image[index * page_size:(index + 1) * page_size]
    assert hashlib.sha1(page + descriptor).digest() == digest
    digest = descriptor[4:]
assert digest == bytes(20)

assert image[:4] == b"MZ\x90\x00"
pe, = struct.unpack_from("<I", image, 0x3c)
assert image[pe:pe + 4] == b"PE\0\0"
machine, = struct.unpack_from("<H", image, pe + 4)
entry_rva, = struct.unpack_from("<I", image, pe + 40)
subsystem, = struct.unpack_from("<H", image, pe + 92)
assert (machine, subsystem) == (0x1f2, 14)
assert entry == base + entry_rva and 0 < entry_rva < image_size
assert b"TrickWeb360" in image[:4096] or "TrickWeb360".encode("utf-16-be") in image[:4096]

imports = options[0x103ff]
length, strings_size, library_count = struct.unpack_from(">III", xex, imports)
assert imports + length == payload
names = xex[imports + 12:imports + 12 + strings_size]
assert b"xam.xex\0" in names and b"xboxkrnl.exe\0" in names
record = imports + 12 + strings_size
digest = xex[security + 0x12c:security + 0x140]
for _ in range(library_count):
    length, = struct.unpack_from(">I", xex, record)
    assert 40 <= length <= payload - record
    assert hashlib.sha1(xex[record + 4:record + length]).digest() == digest
    digest = xex[record + 4:record + 24]
    record += length
assert record == payload and digest == bytes(20)

print(f"XEX2, PowerPC big-endian, Xbox PE, ELF entry {entry:#x}, {page_count} verified image pages")
print("Header, import and image digests match.")
