# SPDX-License-Identifier: GPL-3.0-only
"""Build the display resources without a route, railway, terrain or timetable."""
from pathlib import Path
import struct
import sys
import textwrap
import zlib

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / 'tools/field_atlas'))
from font import Font
from mapterhorn_grid import LON0, LAT0, MX, MY
from pack import write


def build(path):
    parts = {'PROJ': struct.pack('<dddd', LON0, LAT0, MX, MY)}
    fonts = {n: Font(f'Spleen{n}') for n in (16, 24, 32)}
    for n, tag in [(16, 'FONT'), (24, 'F024'), (32, 'F032')]:
        def face(chars):
            return b''.join(np.packbits(np.asarray(fonts[n].mask(c)) > 0).tobytes() for c in chars)
        parts[tag] = face(map(chr, range(32, 127)))
        parts[f'UX{n}'] = face('ÄÖÜäöüéè')
    page = Image.new('1', (540, 960), 1)
    y = 30

    def paragraph(text, size=16):
        nonlocal y
        font = fonts[size]
        for line in textwrap.wrap(text, width=960 // size, break_long_words=False):
            w, h = font.mask(line).size
            assert 28 + w <= 536 and y + h <= 944
            font.draw(page, (28, y), line)
            y += h + 4
        y += 12

    paragraph('Map sources', 32)
    paragraph('Railways, stations and coastlines', 24)
    paragraph('© OpenStreetMap contributors. Open Database License 1.0. openstreetmap.org/copyright')
    paragraph('Places and water', 24)
    paragraph('GeoNames · CC BY 4.0 · geonames.org. Selected and projected. Inland water: Natural Earth.')
    paragraph('Relief and contours', 24)
    paragraph('Mapterhorn and its data providers. Heights projected, interpolated and compressed. mapterhorn.com/attribution')
    paragraph('Timetables', 24)
    paragraph('See FIELDATLAS/credits on the SD card for the sources and licences for this edition.')
    paragraph('Clock zones', 24)
    paragraph('timezone-boundary-builder (OSM, ODbL 1.0); IANA tzdb.')
    paragraph('Typeface', 24)
    paragraph('Spleen by Frederic Cambus · BSD 2-Clause.')
    raw = page.transpose(Image.Transpose.ROTATE_90).tobytes('raw', '1;I')
    assert len(raw) == 64800
    parts['INFO'] = zlib.compress(raw, 9)
    write(path, parts)


if __name__ == '__main__':
    build(HERE / 'ui.bin')
