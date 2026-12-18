#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read the last settled panel target over USB and save a portrait PNG."""
import argparse
import re
import time
import zlib
from pathlib import Path

from PIL import Image
import serial


def decode(lines):
    pixels = bytearray()
    header = None
    for line in lines:
        if line == b'INK busy':
            return None
        if match := re.fullmatch(rb'INK view=(\d+) bytes=64800 crc=([0-9a-f]{8})', line):
            header = int(match[1]), int(match[2], 16)
            pixels.clear()
        elif header and line == b'INK end':
            view, crc = header
            if len(pixels) != 64800 or zlib.crc32(pixels) != crc:
                raise ValueError('Panel checksum mismatch')
            raw = Image.frombytes('1', (960, 540), bytes(pixels), 'raw', '1;I')
            return view, raw.transpose(Image.Transpose.ROTATE_270)
        elif header and (match := re.fullmatch(rb'INK (\d+) ([0-9a-f]+)', line)):
            if len(pixels) != int(match[1]):
                raise ValueError('Missing panel data')
            data = iter(bytes.fromhex(match[2].decode()))
            for b in data:
                if b:
                    pixels.append(b)
                else:
                    pixels.extend(bytes(next(data)))
    return None


def capture(port, deadline):
    def lines():
        pending = b''
        while time.monotonic() < deadline:
            data = pending + port.read(max(1, port.in_waiting))
            *rows, pending = data.split(b'\n')
            for row in rows:
                yield row.strip()
    while time.monotonic() < deadline:
        port.write(b'X\n')
        result = decode(lines())
        if result:
            return result
        time.sleep(.2)
    raise TimeoutError('Wait for a settled page and check the USB cable')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('png', type=Path)
    p.add_argument('--port', required=True)
    a = p.parse_args()
    port = serial.serial_for_url(a.port, baudrate=115200, timeout=.2, do_not_open=True)
    port.dtr = port.rts = False
    with port:
        view, image = capture(port, time.monotonic() + 15)
    image.save(a.png)
    print(f'Panel view {view}: {a.png}')


if __name__ == '__main__':
    main()
