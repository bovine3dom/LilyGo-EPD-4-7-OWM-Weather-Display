# SPDX-License-Identifier: GPL-3.0-only
"""Route policies for the passenger timetable. Match the published route_type, not a train name."""
import json
from zipfile import ZipFile

PASSENGER = frozenset((2, 100, 101, 102, 103, 105, 106, 107, 108, 109, 111, 113, 114, 116, 117))
EXTRA = {
    # Trams, street cable trams, metro, urban railway and monorail.
    'urban': frozenset((0, 1, 5, 12, 400, 401, 402, 403, 404, 405, *range(900, 907))),
    'funicular': frozenset((7, 1400)),
}


def policy(also=()):
    return PASSENGER.union(*(EXTRA[name] for name in also))


def subset_manifest(path):
    """The small manifest is optional on an original Nigiri export."""
    name = 'rail-manifest.json'
    if path.is_dir():
        file = path/name
        if not file.exists():
            return None
        if file.stat().st_size > 2**20:
            raise ValueError('Oversize rail subset manifest')
        return json.loads(file.read_bytes())
    with ZipFile(path) as z:
        if name not in z.namelist():
            return None
        if z.getinfo(name).file_size > 2**20:
            raise ValueError('Oversize rail subset manifest')
        return json.loads(z.read(name))


def source_policy(path, edition, also=None):
    selected = policy(also or ())
    m = subset_manifest(path)
    if m is None:
        return selected
    if m['format'] != 'nigiri-rail-gtfs-v1' or m['edition'] != edition.lower():
        raise ValueError('Rail subset belongs to another edition')
    retained = frozenset(m['route_types'])
    if not PASSENGER <= retained <= policy(EXTRA):
        raise ValueError('Unknown rail subset profile')
    if also is None:
        return retained
    if not selected <= retained:
        raise ValueError('Requested route types are absent from this rail subset')
    return selected


def profile_options(parser):
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--also',action='append',choices=sorted(EXTRA),help='add modes to passenger rail')
    group.add_argument('--passenger-only',action='store_const',const=(),dest='also',
                       help='use the base passenger profile even on an expanded rail subset')
