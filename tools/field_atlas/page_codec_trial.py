#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Prepare checked SD page samples for the optional S3 codec trial."""
import argparse
from pathlib import Path
import zlib

from card import editions, object_at
from field_codec_trial import Encoders
from plan_sd_reads import LAYERS, PAGE, sample_indices


def prepare(root, count):
    generation, _, manifest = editions(root, check=False)[0]
    enc = Encoders()
    rows, blob = [], bytearray()
    try:
        for layer in LAYERS:
            obj = object_at(root, manifest['layers'][layer]['sha256'])
            total, remainder = divmod(obj.stat().st_size, PAGE)
            if remainder or total < count:
                raise ValueError(f'Check pages in {layer}')
            sizes = [0]*4
            sectors = [0]*4
            with obj.open('rb') as f:
                for index in sample_indices(total, count):
                    f.seek(index*PAGE)
                    data = f.read(PAGE)
                    raw, streams = enc.encode(zlib.compress(data))
                    if len(raw) != PAGE or raw != data:
                        raise ValueError(f'Check data at {layer} page {index}')
                    spans = []
                    for i, block in enumerate((raw, streams[1], streams[3], streams[4])):
                        spans.append(f'{{{len(blob)},{len(block)}}}')
                        sizes[i] += len(block)
                        sectors[i] += (len(block)+511)//512
                        blob.extend(block)
                    rows.append(f'{{"{layer}",{index},0x{zlib.crc32(raw):08x}u,{{'+','.join(spans)+'}},')
            print(layer, 'bytes', sizes, 'sectors', sectors)
    finally:
        enc.close()
    print('generation', generation, 'samples', len(rows), 'total bytes', len(blob))
    yield 'static constexpr PageSample samples[]={'
    yield from rows
    yield '};'
    yield 'static const uint8_t bytes[]={'
    for i in range(0, len(blob), 32):
        yield ','.join(map(str, blob[i:i+32]))+','
    yield '};'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', type=Path)
    parser.add_argument('header', type=Path)
    parser.add_argument('--samples', type=int, default=10, choices=range(1, 17))
    args = parser.parse_args()
    args.header.write_text('\n'.join(prepare(args.stage/'FIELDATLAS', args.samples))+'\n')


if __name__ == '__main__':
    main()
