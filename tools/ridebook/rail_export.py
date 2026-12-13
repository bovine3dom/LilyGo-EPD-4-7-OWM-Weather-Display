#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a source-shape, rail-only variant of the local Nigiri directory exporter.

Use a trusted Release build of the parallel export fork. Reuse its static
libraries and compiler options. All generated files go in a separate directory.
"""
import argparse
from pathlib import Path
import shlex
import subprocess

from rail_modes import PASSENGER
from transitous_bins import FILES


def adapt(src):
    text = src.read_text()

    def replace(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError(f'Check export fork: expected one {old!r} in {src}')
        text = text.replace(old, new)

    if src.name == 'export.cc':
        # The spatial route boxes and the older routed cache belong to
        # the journey planner. This export only resolves source offsets.
        a = text.index('{"shapes_data.bin"')
        b = text.index('}) {', a)
        replace(text[a:b], '{'+', '.join('"'+s+'"' for s in FILES[1:]))
    elif src.name == 'shapes_storage.cc':
        replace('  auto const p = (p_ / file);', '''
  auto const name = std::string_view{file};
  if (name.starts_with("shape_route_") || name.starts_with("routed_shapes_")) {
    return cista::mmap{};
  }
  auto const p = (p_ / file);''')
        replace('    case shape_source::kRouted:\n      return get_shape_from_data(routed_data_, local_shape_idx);',
                '    case shape_source::kRouted: return {};')
    elif src.name == 'export_gtfs.cc':
        # Filter after the source trip and accessibility boundaries are
        # set. A gap in a vehicle's stop sequence stays a gap.
        old = '      fn(exported_trip{'
        cases = ' '.join(f'case {v}:' for v in sorted(PASSENGER))
        replace(old, '''      auto const tr = trip_at(from);
      auto const source = tt.trip_id_src_[tt.trip_ids_[tr].front()];
      switch (to_idx(tt.route_ids_[source].route_id_type_[tt.trip_route_id_[tr]])) {
        '''+cases+''' break;
        default: return;
      }
'''+old)
    else:
        raise ValueError('Unknown source')
    return text


def build(src, build, out):
    if out == src or out == build:
        raise ValueError('Choose a distinct output directory')
    out.mkdir(exist_ok=True, parents=True)
    cmds = subprocess.check_output(['ninja', '-C', build, '-t', 'commands', 'nigiri-export'], text=True).splitlines()
    objects = []
    for name in ('exe/export.cc', 'src/shapes_storage.cc', 'src/gtfs_export/export_gtfs.cc'):
        original = src/name
        line, = [s for s in cmds if s.endswith(' -c '+str(original))]
        args = shlex.split(line)
        # Discard the original launcher and dependency outputs.
        flags = args[args.index('/usr/bin/c++')+1:args.index('-MD')]
        local = out/original.name
        local.write_text(adapt(original))
        obj = local.with_suffix('.o')
        subprocess.run(['c++', *flags, '-I'+str(original.parent), '-c', local, '-o', obj], cwd=build, check=True)
        objects.append(obj)
    link = shlex.split(cmds[-1])
    if link[:3] != [':', '&&', '/usr/bin/c++'] or link[-2:] != ['&&', ':']:
        raise ValueError('Check the static link command')
    start = link.index('CMakeFiles/nigiri-export.dir/exe/export.cc.o')
    stop = link.index('libnigiri.a')
    opts = [s for s in link[3:start] if not s.startswith('-Wl,--dependency-file=')]
    subprocess.run(['c++', *opts, *objects, '-o', out/'export-rail', *link[stop:-2]], cwd=build, check=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'build', 'out'):
        p.add_argument(name, type=Path)
    args = p.parse_args()
    build(args.source.resolve(), args.build.resolve(), args.out.resolve())
