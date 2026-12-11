#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Size Swiss-detail relief for the European chart. Print an offline plan. All coordinates use local arithmetic."""
import argparse
import json
from mapterhorn_grid import EUROPE, LAT0, LON0, MX, MY, SIDE, chart, source_box

HEIGHT_STEP, SHADE_STEP, REGION, ZOOM = 96, 32, 96, 11


def box(rect):
    # The existing packer rounds out to chart tile edges. A one-metre inset makes the round trip exact.
    x, y, e, n = rect
    bounds = [LON0+(x*SIDE+1)/MX, LAT0+(y*SIDE+1)/MY, LON0+(e*SIDE-1)/MX, LAT0+(n*SIDE-1)/MY]
    if chart(bounds) != rect:
        raise ValueError('Chart rectangle round trip')
    return bounds


def plan():
    west, south, east, north = chart(EUROPE)
    tiles = (east-west)*(north-south)
    per_height = 2*(SIDE//HEIGHT_STEP+1)**2  # 16-bit heights, including the shared outer vertices.
    per_shade = (SIDE//SHADE_STEP)**2//4     # Four field hatch tones, four cells per byte.
    regions = []
    for y in range(south, north, REGION):
        for x in range(west, east, REGION):
            e, n = min(east, x+REGION), min(north, y+REGION)
            # Keep source samples across each seam. One whole chart tile includes the field shade filter's two-cell halo.
            source = box((x-1, y-1, e+1, n+1))
            w, t, r, b = source_box(source, ZOOM)
            addressed = (r-w+1)*(b-t+1)
            if addressed > 40000:
                raise ValueError('Source selection exceeds the extractor limit')
            regions.append(dict(chart_tiles_wsen_exclusive=[x,y,e,n], output_bbox=box((x,y,e,n)),
                                source_bbox=source, source_tile_addresses=addressed))
    covered = sum((e-x)*(n-y) for x,y,e,n in (s['chart_tiles_wsen_exclusive'] for s in regions))
    if covered != tiles:
        raise ValueError('Incomplete coverage')
    return dict(bbox=EUROPE, grid_tiles=tiles, height_step_chart_m=HEIGHT_STEP, close_shade_step_chart_m=SHADE_STEP,
                source_zoom=ZOOM, regions=len(regions), largest_source_window_tiles=max(s['source_tile_addresses'] for s in regions),
                raw_height_bytes=tiles*per_height, raw_shade_bytes=tiles*per_shade,
                raw_relief_bytes=tiles*(per_height+per_shade), windows=regions)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--windows', action='store_true', help='include the source and output bounds for each region')
    args = p.parse_args(); result = plan()
    if not args.windows:
        del result['windows']
    print(json.dumps(result, indent=2))
