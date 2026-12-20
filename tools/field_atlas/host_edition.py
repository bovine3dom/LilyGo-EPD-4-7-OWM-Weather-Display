# SPDX-License-Identifier: GPL-3.0-only
"""Stage a new local generation. Link immutable objects on the build filesystem."""
import hashlib
import shutil

import card
import pack_times


def publish(root, previous, slot, generation, ready, changes):
    if not previous['generation'] < generation < 0x7fffffff or ready.exists():
        raise ValueError('Choose a higher generation and a fresh directory')
    dest = ready / 'FIELDATLAS'
    layers = dict(previous['layers'])
    for key, path in changes.items():
        layers[key] = dict(bytes=path.stat().st_size, sha256=card.digest(path))
    for key, ref in layers.items():
        obj = card.object_at(dest, ref['sha256'])
        if obj.exists():
            continue
        obj.parent.mkdir(parents=True, exist_ok=True)
        # A transfer must work after the build directory disappears.
        source = changes.get(key, card.object_at(root, ref['sha256']))
        obj.hardlink_to(source.resolve(strict=True))
    edition = dict(previous, generation=generation, layers=layers)
    digest = hashlib.sha256(card.body(edition)).hexdigest()
    manifest = card.body(dict(edition=edition, sha256=digest)) + b'\n'
    if len(manifest) > 16384:
        raise ValueError('Manifest exceeds the badge buffer')
    (dest / f'edition{1-slot}.json').write_bytes(manifest)
    if card.editions(dest) != [(generation, 1-slot, edition)]:
        raise ValueError('Output object verification failed')
    # Publish both kinds of lookup file on the build host. A timetable
    # object's digest also identifies its accelerator across generations.
    existing = card.packed_tables(root, layers)
    packed = {}
    for _, entry in card.timetable_layers(layers):
        h = entry['sha256']
        if h in packed:
            continue
        path = dest / 'fast' / (h + '.lz4')
        if h in existing:
            path.parent.mkdir(exist_ok=True)
            path.hardlink_to(existing[h][0].resolve(strict=True))
        else:
            pack_times.pack(card.object_at(dest, h), path, entry)
        packed[h] = path.stat().st_size
    shutil.copyfile(card.__file__, ready / 'card.py')
    files = sorted(p for p in ready.rglob('*') if p.is_file())
    (ready / 'SHA256SUMS').write_text(''.join(f'{card.digest(p)}  {p.relative_to(ready)}\n' for p in files))
    return dict(generation=generation, sha256=digest, objects=len(layers),
                bytes=sum(r['bytes'] for r in layers.values()),
                timetable_packs=len(packed), packed_bytes=sum(packed.values()))
