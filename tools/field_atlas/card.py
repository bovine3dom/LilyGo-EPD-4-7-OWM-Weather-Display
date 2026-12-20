# SPDX-License-Identifier: GPL-3.0-only
"""Install or verify offline atlas layers on a mounted card. All inputs are local files."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile

CHUNK=1024*1024
MAX_OBJECT=1024*1024*1024
NAME=re.compile(r'[a-z0-9][a-z0-9._-]{0,62}\Z')
HASH=re.compile(r'[0-9a-f]{64}\Z')


def digest(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


def body(obj):return json.dumps(obj,sort_keys=True,separators=(',',':'),ensure_ascii=True).encode()


def sync_dir(path):
    fd=os.open(path,os.O_RDONLY|os.O_DIRECTORY)
    try:os.fsync(fd)
    finally:os.close(fd)


def object_at(root,h):return root/'objects'/h[:2]/(h+'.bin')


def _checked(path, size, expected, seen):
    """Reuse a completed read of an unchanged object during this card scan."""
    st = path.stat()
    if st.st_size != size:
        return False
    if seen is None:
        return True
    key = path, st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns
    if key not in seen:
        seen[key] = digest(path)
    return seen[key] == expected


def editions(root,check=True):
    return _editions(root, {} if check else None)


def _editions(root, seen):
    good=[]
    for slot in (0,1):
        try:
            path=root/f'edition{slot}.json'
            if path.stat().st_size>8*1024*1024:continue
            envelope=json.loads(path.read_bytes());m=envelope['edition']
            if hashlib.sha256(body(m)).hexdigest()!=envelope['sha256'] or m['format']!=1:continue
            if type(m['generation'])!=int or m['generation']<=0 or not isinstance(m['layers'],dict) or not m['layers']:continue
            for key,entry in m['layers'].items():
                h=entry['sha256'];n=entry['bytes']
                if not NAME.fullmatch(key) or not HASH.fullmatch(h) or type(n)!=int or not 0<n<=MAX_OBJECT:raise ValueError()
                f=object_at(root,h)
                if not _checked(f,n,h,seen):raise ValueError()
            good.append((m['generation'],slot,m))
        except (OSError,ValueError,TypeError,KeyError):continue
    return sorted(good,reverse=True)


def timetable_layers(entries, motion=False, stations=False):
    for key, entry in entries.items():
        station = key == 'europe-stations' or key.endswith('-times')
        if (station and not motion) or (key.endswith('-motion') and not stations):
            yield key, entry


def packed_tables(root, layers):
    """Select only publisher-checked files bound to objects in this edition."""
    sums = root.parent / 'SHA256SUMS'
    if not sums.is_file():
        return {}
    wanted = {f"FIELDATLAS/fast/{e['sha256']}.lz4": e for _, e in timetable_layers(layers)}
    packs = {}
    for line in sums.read_text().splitlines():
        checksum, _, name = line.partition('  ')
        if name not in wanted:
            continue
        entry = wanted[name]
        h = entry['sha256']
        path = root / 'fast' / (h + '.lz4')
        if h in packs or not HASH.fullmatch(checksum) or not path.is_file() or digest(path) != checksum:
            raise ValueError(f'Check the packed timetable file: {name}')
        with path.open('rb') as f:
            header = f.read(44)
        if (header[:4] != b'TP01' or int.from_bytes(header[4:8], 'little') != entry['bytes']
                or int.from_bytes(header[8:12], 'little') != path.stat().st_size or header[12:].hex() != h):
            raise ValueError(f'Check the packed timetable source: {name}')
        packs[h] = path, checksum
    return packs


def install(mount,layers,dry=False,checkpoint=lambda _:None,*,companions=()):
    if not mount.is_dir() or not layers:raise ValueError('select a mounted directory and at least one layer')
    # One USB scan covers both manifest slots and the proposed installation.
    # Each invocation starts fresh. Always hash newly written files separately.
    seen={}
    root=mount/'FIELDATLAS';old=_editions(root,seen)
    if not old and any((root/f'edition{i}.json').exists() for i in (0,1)):raise ValueError('recover the existing card before installing')
    gen,slot,prev=old[0] if old else (0,1,{'layers':{}})
    entries=dict(prev['layers']);objects={}
    for key,path in layers.items():
        n=path.stat().st_size
        if not NAME.fullmatch(key) or not path.is_file() or not 0<n<=MAX_OBJECT:raise ValueError('select a local layer of 1 byte to 1 GiB')
        h=digest(path);entries[key]={'sha256':h,'bytes':n};target=object_at(root,h)
        if target.is_file() and _checked(target,n,h,seen):continue
        objects[h]=(path,n)
    copies=[(source,object_at(root,h),n,h,'object') for h,(source,n) in objects.items()]
    for source,dest,h in companions:
        n=source.stat().st_size
        if dest.is_file() and dest.stat().st_size==n and digest(dest)==h:continue
        copies.append((source,dest,n,h,'companion'))
    needed=sum(item[2] for item in copies)
    print(f'{needed:,} new data bytes; {len(objects)} changed objects; {len(copies)-len(objects)} companion files.')
    changed=entries!=prev['layers']
    if not changed and not copies:return gen
    m={'format':1,'generation':gen+int(changed),'layers':entries}
    data=body({'edition':m,'sha256':hashlib.sha256(body(m)).hexdigest()})+b'\n'
    if 'europe-terrain' in entries and (len(data)>16384 or m['generation']>0x7fffffff):
        raise ValueError('Edition exceeds the badge manifest limit')
    reserve=20*CHUNK if 'ride-index' in entries else CHUNK
    if shutil.disk_usage(mount).free<needed+reserve:raise ValueError('more free space is required for this edition')
    if dry:return m['generation']
    root.mkdir(exist_ok=True);sync_dir(mount)
    for source,dest,n,h,kind in copies:
        dest.parent.mkdir(parents=True,exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=dest.parent,suffix='.part',delete=False) as temp:
            path=Path(temp.name)
        try:
            with source.open('rb') as src,path.open('wb') as out:
                shutil.copyfileobj(src,out,CHUNK);out.flush();os.fsync(out.fileno())
            if path.stat().st_size!=n or digest(path)!=h:raise ValueError('layer verification failed')
            path.replace(dest);sync_dir(dest.parent);sync_dir(dest.parent.parent);checkpoint(kind)
        finally:path.unlink(missing_ok=True)
    sync_dir(root)
    if not changed:return gen
    dest=root/f'edition{1-slot}.json'
    with tempfile.NamedTemporaryFile(dir=root,suffix='.part',delete=False) as f:
        temp=Path(f.name);f.write(data);f.flush();os.fsync(f.fileno())
    try:
        checkpoint('manifest');temp.replace(dest);sync_dir(root)
    finally:temp.unlink(missing_ok=True)
    return gen+1


def copy_edition(source,mount,generation,apply=False):
    """Use a complete local edition as input. The default operation measures a copy."""
    a,b=source.resolve(),mount.resolve()
    if a.is_relative_to(b) or b.is_relative_to(a):raise ValueError('Select separate source and destination directories')
    root=source/'FIELDATLAS';ed=editions(root)
    if not ed or ed[0][0]!=generation:raise ValueError('Check the requested source edition and all its objects')
    layers={k:object_at(root,v['sha256']) for k,v in ed[0][2]['layers'].items()}
    companions=[(p,mount/'FIELDATLAS'/'fast'/p.name,checksum)
                for p,checksum in packed_tables(root,ed[0][2]['layers']).values()]
    for key,label,ext in (('terrain-credits','Mapterhorn','txt'),('scenery-credits','Scenery','txt'),
                          ('rail-notices','Rail','md'),('rail-sources','Sources','json'),
                          ('planet-rail-credits','Timetables','gz'),('trenitalia-credits','Trenitalia','md'),
                          ('rail-context-credits','Rail-context','txt')):
        note=layers.get(key)
        if note:
            alias=mount/'FIELDATLAS'/'credits'/(label+'-'+note.stem+'.'+ext)
            if alias.exists() and digest(alias)!=note.stem:raise ValueError('Recover the existing credit file first')
            companions.append((note,alias,note.stem))
    return install(mount,layers,dry=not apply,companions=companions)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    put=sub.add_parser('install');put.add_argument('mount',type=Path);put.add_argument('layers',nargs='+',metavar='NAME=FILE')
    put.add_argument('--dry-run',action='store_true');verify=sub.add_parser('verify');verify.add_argument('mount',type=Path)
    cp=sub.add_parser('from-edition',help='plan a copy from a verified local edition');cp.add_argument('source',type=Path);cp.add_argument('mount',type=Path)
    cp.add_argument('--generation',type=int,required=True);cp.add_argument('--apply',action='store_true',help='write and verify the local copy')
    a=p.parse_args()
    if a.command=='from-edition':print('Installed edition' if a.apply else 'Planned edition',copy_edition(a.source,a.mount,a.generation,a.apply))
    elif a.command=='verify':
        active=editions(a.mount/'FIELDATLAS')
        if not active:p.exit(1,'No complete edition found.\n')
        print(json.dumps(active[0][2],indent=2))
    else:
        layers={}
        for spec in a.layers:
            key,sep,path=spec.partition('=')
            if not sep or key in layers:p.error('supply each NAME=FILE once')
            layers[key]=Path(path)
        print('Planned edition' if a.dry_run else 'Installed edition',install(a.mount,layers,a.dry_run))
