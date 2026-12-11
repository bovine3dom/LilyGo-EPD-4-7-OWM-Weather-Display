#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check every GTFS table of a saved Nigiri rail subset before using it for another regional build."""
import argparse
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import re
from planet_rail import Source
from rail_modes import source_policy, subset_manifest


def verify(path, edition, expected_manifest=None):
    m = subset_manifest(path)
    if m is None:
        raise ValueError('Supply a prepared rail subset with rail-manifest.json')
    if not re.fullmatch('[a-fA-F0-9]{64}', edition):
        raise ValueError('Supply the SHA-256 of the source edition')
    source_policy(path,edition)
    with ExitStack() as stack:
        src = Source(path,stack)
        with src.raw('rail-manifest.json') as f:
            digest = hashlib.file_digest(f,'sha256').hexdigest()
        if expected_manifest and digest != expected_manifest.lower():
            raise ValueError('Different rail subset manifest')
        if set(m['files']) != src.names:
            raise ValueError('GTFS table names differ from the rail manifest')
        total = 0
        for name,expected in sorted(m['files'].items()):
            if src.size(name) != expected['bytes']:
                raise ValueError(f'Table size differs: {name}')
            with src.raw(name) as f:
                if hashlib.file_digest(f,'sha256').hexdigest() != expected['sha256']:
                    raise ValueError(f'Table SHA-256 differs: {name}')
            total += expected['bytes']
    return dict(edition=edition.lower(),rail_manifest_sha256=digest,verified_tables=len(src.names),gtfs_bytes=total)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('subset', type=Path);p.add_argument('--edition', required=True)
    p.add_argument('--manifest-sha256', help='also compare the complete subset manifest with a trusted copy')
    a = p.parse_args();print(json.dumps(verify(a.subset,a.edition,a.manifest_sha256),indent=2))
