#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""XBDM-клиент: залить сборку, запустить и читать журнал по сети.

Идея и последовательность команд взяты из revive360/devkit (MIT),
`src/revive360/xbdm.py`: тот же протокол, те же коды ответов. Здесь только
то, что нужно TrickWeb360: каталог, заливка, запуск с рабочим каталогом,
чтение журнала на ходу и снимок кадра.

Почему это важно: без XBDM каждая сборка = флешка + поездка к приставке.
С ним цикл «собрал -> залил -> посмотрел лог» идёт с ПК по локальной сети.

Протокол: TCP 730, приветствие `201`, команды CRLF, ответы трёхзначным кодом.
XBDM без пароля — только доверенная локальная сеть.
"""
import argparse
import json
import os
import re
import socket
import struct
import sys
import time
from pathlib import Path

PORT = 730


class XbdmError(Exception):
    pass


def console_path(value):
    """XBDM принимает только абсолютные пути с диском: HDD:, USB0:, GAME:."""
    if any(c in value for c in '"\r\n\0'):
        raise ValueError("в пути недопустимы кавычки и переводы строк")
    value = value.replace("/", "\\")
    m = re.match(r"^([A-Za-z][A-Za-z0-9]*):\\?(.*)$", value)
    if not m:
        raise ValueError("нужен абсолютный путь, например HDD:\\TrickWeb360\\")
    drive, rest = m.group(1).upper(), m.group(2).strip("\\")
    if drive in ("HDD1", "HDD"):
        drive = "HDD"
    return drive + ":\\" + rest if rest else drive + ":\\"


class Xbdm:
    def __init__(self, host, timeout=8):
        self.socket = socket.create_connection((host, PORT), timeout=timeout)
        try:
            self.expect(201)
        except BaseException:
            self.socket.close()
            raise
        # Wi-Fi приставки замирает на десятки секунд посреди 11-МБ sendfile:
        # с таймаутом 8 с заливка обрывалась и файл оставался нужной длины,
        # но с нулевым хвостом. Для команд после рукопожатия ждём дольше.
        self.socket.settimeout(90)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.socket.close()

    def _line(self):
        data = bytearray()
        while len(data) < 65536:
            byte = self.socket.recv(1)
            if not byte:
                raise XbdmError("соединение закрыто до конца строки")
            data += byte
            if data.endswith(b"\r\n"):
                return bytes(data[:-2])
        raise XbdmError("строка статуса длиннее 64 КиБ")

    def _exact(self, length):
        data = bytearray()
        while len(data) < length:
            part = self.socket.recv(min(65536, length - len(data)))
            if not part:
                raise XbdmError("соединение закрыто посреди передачи")
            data += part
        return bytes(data)

    def expect(self, wanted):
        line = self._line().decode("latin-1")
        if not re.match(r"^\d{3}[ -]", line):
            raise XbdmError("не статус: %r" % line)
        code = int(line[:3])
        if code != wanted:
            raise XbdmError("ждали %d, получили %s" % (wanted, line))
        return line[4:].lstrip("- ")

    def send(self, command):
        if any(c in command for c in "\r\n\0"):
            raise ValueError("в команде недопустимы разделители")
        self.socket.sendall(command.encode("latin-1") + b"\r\n")

    def ls(self, remote):
        self.send('dirlist name="%s"' % console_path(remote))
        self.expect(202)
        entries = []
        while True:
            line = self._line()
            if line == b".":
                return entries
            entries.append(line.decode("latin-1"))

    def mkdir(self, remote):
        self.send('mkdir name="%s"' % console_path(remote))
        try:
            self.expect(200)
        except XbdmError as error:
            if "410" not in str(error):
                raise

    def delete(self, remote):
        self.send('delete name="%s"' % console_path(remote))
        try:
            self.expect(200)
        except XbdmError as error:
            if "410" not in str(error):  # 410 — файла и так нет
                raise

    def put(self, local, remote):
        with Path(local).open("rb") as source:
            length = source.seek(0, 2)
            source.seek(0)
            self.send('sendfile name="%s" length=0x%x' % (console_path(remote), length))
            self.expect(204)
            sent = 0
            while sent < length:
                chunk = source.read(min(65536, length - sent))
                if not chunk:
                    raise XbdmError("локальный файл стал короче во время передачи")
                self.socket.sendall(chunk)
                sent += len(chunk)
            self.expect(200)

    def get(self, remote, local):
        self.send('getfile name="%s"' % console_path(remote))
        self.expect(203)
        length = struct.unpack("<I", self._exact(4))[0]
        data = self._exact(length)
        Path(local).write_bytes(data)
        return length

    def run(self, remote):
        title = console_path(remote)
        if not title.lower().endswith(".xex"):
            raise ValueError("run требует путь к .xex")
        folder = title.rsplit("\\", 1)[0] + "\\"
        self.send('magicboot title="%s" directory="%s"' % (title, folder))
        # Смена титула может закрыть соединение без статуса: отправка команды
        # ничего не доказывает, проверять надо по журналу и кадру.

    def screenshot(self, prefix):
        self.send("screenshot")
        self.expect(203)
        header = self._line().decode("latin-1")
        fields = {k: int(v, 0) for k, v in re.findall(r"(\w+)=(0x[0-9a-fA-F]+|\d+)", header)}
        size = fields.get("framebuffersize", fields.get("pitch", 0) * fields.get("height", 0))
        if not 0 < size <= 64 * 1024 * 1024:
            raise XbdmError("непонятный размер кадра: %s" % header)
        data = self._exact(size)
        Path(prefix + ".raw").write_bytes(data)
        Path(prefix + ".json").write_text(json.dumps(fields, indent=2), encoding="utf-8")
        return fields


def discover(network, timeout=0.35):
    """Быстрый скан /24 (или уже указанной сети): ищем приветствие 201."""
    base = network.rsplit(".", 1)[0]
    found = []
    for last in range(1, 255):
        host = "%s.%d" % (base, last)
        try:
            sock = socket.create_connection((host, PORT), timeout=timeout)
        except OSError:
            continue
        try:
            sock.settimeout(1.0)
            greeting = sock.recv(64)
            if greeting.startswith(b"201"):
                found.append(host)
        except OSError:
            pass
        finally:
            sock.close()
    return found


def udp_capture(port, seconds, path):
    """Живой журнал по UDP: xsdk шлёт его, если рядом с .xex есть net_log.txt.

    Файл журнала на приставке открыт титулом, и XBDM читать его не даёт
    (414 access denied), поэтому UDP — единственный способ видеть строки
    в реальном времени, пока приложение работает.
    """
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("0.0.0.0", port))
    sock.settimeout(1.0)
    deadline = time.time() + seconds
    with open(path, "wb") as out:
        while time.time() < deadline:
            try:
                data, _ = sock.recvfrom(65535)
            except socket.timeout:
                continue
            out.write(data[4:] if len(data) > 4 else data)
            out.flush()
    sock.close()


# Разтайлинг кадра Xenos: адресная функция из Xenia texture_address
# (BSD-3-Clause), перенос через revive360/devkit (MIT) screenshot.py.
def xenos_address(x, y, width):
    width = (width + 31) & ~31
    macro = ((y >> 5) * (width >> 5)) << 9
    micro = (y & 6) << 4
    base = macro + ((micro & ~15) << 1) + (micro & 15) + ((y & 8) << 5) + ((y & 1) << 4)
    macro = (x >> 5) << 9
    micro = (x & 7) << 2
    offset = base + macro + ((micro & ~15) << 1) + (micro & 15)
    return (((offset & ~511) << 3) + ((offset & 448) << 2) + (offset & 63) +
            ((y & 16) << 7) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6))


def write_png(prefix, info):
    """raw-буфер XBDM -> PNG: разтайлинг и выбор RGB из ARGB."""
    import zlib
    width = info.get("width", 0)
    height = info.get("height", 0)
    raw = Path(prefix + ".raw").read_bytes()
    if width <= 0 or height <= 0 or width * height > 4096 * 4096:
        raise XbdmError("непонятные размеры кадра")

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    rows = []
    for y in range(height):
        rgb = bytearray(width * 3)
        for x in range(width):
            off = xenos_address(x, y, width)
            if off + 4 > len(raw):
                raise XbdmError("кадр пришёл частичным")
            i = x * 3
            rgb[i] = raw[off + 2]
            rgb[i + 1] = raw[off + 1]
            rgb[i + 2] = raw[off]
        rows.append(b"\x00" + bytes(rgb))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(b"".join(rows), 6))
    png += chunk(b"IEND", b"")
    Path(prefix + ".png").write_bytes(png)
    return prefix + ".png"


def watch(host, remote, local, seconds, interval=4):
    """Читать журнал на ходу: xsdk держит файл с FILE_SHARE_READ."""
    deadline = time.time() + seconds
    shown = 0
    while time.time() < deadline:
        try:
            with Xbdm(host) as console:
                console.get(remote, local)
        except (OSError, XbdmError) as error:
            print("watch: %s" % error, file=sys.stderr)
        try:
            lines = Path(local).read_text(encoding="utf-8", errors="replace").splitlines()
        except OSError:
            lines = []
        for line in lines[shown:]:
            print(line, flush=True)
        shown = len(lines)
        time.sleep(interval)
    return shown


def deploy(args):
    host = args.host
    folder = console_path(args.dir)
    print("консоль %s, каталог %s" % (host, folder))
    log_path = args.log or "console.log"
    listener = None
    if args.udp:
        import threading
        Path(log_path).write_bytes(b"")
        listener = threading.Thread(target=udp_capture,
                                    args=(args.udp, args.seconds + 15, log_path), daemon=True)
        listener.start()
        print("слушаю журнал по UDP на порту %d -> %s" % (args.udp, log_path))
    with Xbdm(host) as console:
        parts = folder.rstrip("\\").split("\\")
        acc = parts[0] + "\\"
        for part in parts[1:]:
            acc = acc + part
            console.mkdir(acc)
            acc = acc + "\\"
        xex_remote = folder + "\\" + Path(args.xex).name
        size = Path(args.xex).stat().st_size
        print("заливаю %s (%d Б) -> %s" % (Path(args.xex).name, size, xex_remote))
        began = time.time()
        console.put(args.xex, xex_remote)
        print("залито за %.1f с" % (time.time() - began))
        for name in (args.assets or []):
            source = Path(name)
            console.put(str(source), folder + "\\" + source.name)
            print("залит %s" % source.name)
        if args.udp:
            net_log = Path("net_log.txt")
            net_log.write_text("%s %d\n" % (args.udp_host, args.udp), encoding="ascii")
            console.put(str(net_log), folder + "\\net_log.txt")
            print("net_log.txt: %s:%d" % (args.udp_host, args.udp))
        print("запускаю %s" % Path(args.xex).name)
        console.run(xex_remote)
    if listener:
        print("--- журнал (%.0f с) ---" % args.seconds)
        time.sleep(args.seconds)
        lines = Path(log_path).read_text(encoding="utf-8", errors="replace")
        print(lines)
        print("--- конец журнала (%d строк) ---" % len(lines.splitlines()))
        return
    if args.shot:
        time.sleep(1.0)
        with Xbdm(host) as console:
            info = console.screenshot(args.shot)
        print("кадр: %s (%s)" % (write_png(args.shot, info), info))


def main():
    parser = argparse.ArgumentParser(description="XBDM: заливка, запуск, журнал, кадр")
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("discover", help="найти консоль в сети")
    p.add_argument("--network", default="192.168.31.0")

    p = sub.add_parser("ls")
    p.add_argument("host")
    p.add_argument("remote")

    p = sub.add_parser("put")
    p.add_argument("host")
    p.add_argument("local")
    p.add_argument("remote")

    p = sub.add_parser("get")
    p.add_argument("host")
    p.add_argument("remote")
    p.add_argument("local")

    p = sub.add_parser("rm")
    p.add_argument("host")
    p.add_argument("remote")

    p = sub.add_parser("run")
    p.add_argument("host")
    p.add_argument("remote")

    p = sub.add_parser("shot")
    p.add_argument("host")
    p.add_argument("prefix")

    p = sub.add_parser("watch")
    p.add_argument("host")
    p.add_argument("remote")
    p.add_argument("local")
    p.add_argument("--seconds", type=float, default=60)
    p.add_argument("--interval", type=float, default=4)

    p = sub.add_parser("deploy", help="залить, запустить, прочитать журнал")
    p.add_argument("--host", required=True)
    p.add_argument("--dir", default="HDD:\\TrickWeb360")
    p.add_argument("--xex", required=True)
    p.add_argument("--assets", nargs="*", default=[])
    p.add_argument("--udp", type=int, default=0, help="порт UDP-журнала (0 — не слушать)")
    p.add_argument("--udp-host", default="192.168.31.216", help="IP этого ПК для net_log.txt")
    p.add_argument("--seconds", type=float, default=60)
    p.add_argument("--interval", type=float, default=4)
    p.add_argument("--log", default="")
    p.add_argument("--shot", default="")

    args = parser.parse_args()
    if args.command == "discover":
        hosts = discover(args.network)
        print("найдено: %s" % (", ".join(hosts) if hosts else "ничего"))
        return 0
    if args.command == "deploy":
        deploy(args)
        return 0
    with Xbdm(args.host) as console:
        if args.command == "ls":
            for entry in console.ls(args.remote):
                print(entry)
        elif args.command == "put":
            console.put(args.local, args.remote)
            print("залито: %s -> %s" % (args.local, args.remote))
        elif args.command == "get":
            size = console.get(args.remote, args.local)
            print("скачано %d Б -> %s" % (size, args.local))
        elif args.command == "rm":
            console.delete(args.remote)
            print("удалено: %s" % args.remote)
        elif args.command == "run":
            console.run(args.remote)
            print("команда запуска отправлена (проверять по журналу)")
        elif args.command == "shot":
            info = console.screenshot(args.prefix)
            print("кадр: %s %s" % (write_png(args.prefix, info), info))
    return 0


if __name__ == "__main__":
    sys.exit(main())
