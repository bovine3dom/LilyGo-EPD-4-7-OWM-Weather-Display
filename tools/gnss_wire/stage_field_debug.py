#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Send a small verified app delta. Reuse the badge's field assets and the laptop's guarded flash worker."""
import argparse
import hashlib
import inspect
import zlib
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess as sp
import tempfile

SSH=['ssh','-T','-p','2222',*[v for s in ('BatchMode=yes','StrictHostKeyChecking=yes','ConnectTimeout=5','ConnectionAttempts=1','ControlMaster=no','ControlPath=none','ClearAllForwardings=yes') for v in ('-o',s)]]
HOST='127.0.0.1'; TABLE='bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce';ASSETS='book_flash zones swiss scenic terrain lakes close year travel heights portals'.split()
def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def embedded(image,name,data):
    if not data:return False
    if data in image:return True
    # The field build can keep the annual timetable as a ZYER book entry.
    # Require the identical input bytes in either representation.
    return (name=='year' and b'ZYER' in image and
            len(data).to_bytes(4,'little')+zlib.compress(data,9) in image)


def expand(image,layout):
    start,size,raw=layout[:3]
    if not (8<raw<=1600000 and 8<size<=1600000 and 0<=start<=len(image)-size):
        raise ValueError('journey range')
    data=image[start:start+size]
    if data[:4]!=b'ZLB1' or int.from_bytes(data[4:8],'little')!=raw:
        raise ValueError('journey header')
    plain=zlib.decompress(data[8:])
    if len(plain)!=raw or plain[:4]!=b'JNY1':
        raise ValueError('journey contents')
    seed=image[:start+8]+plain+image[start+size:]
    if len(layout)==4:
        # Derive the new DEDG stream from the installed ZEDG stream. Only the
        # reference dictionary changes. The worker verifies the entire target app.
        off,length,n=layout[3]
        if not (0<n<=800000 and n%9==0 and 0<length<=800000 and 0<=off<=len(image)-length):
            raise ValueError('edge range')
        edges=zlib.decompress(image[off:off+length])
        if len(edges)!=n:raise ValueError('edge length')
        delta=edges[:9]+bytes((x-y)&255 for x,y in zip(edges[9:],edges))
        seed+=zlib.compress(delta,9)
    return seed


def reconstruct(base,patch,out,layouts):
    # The same code runs before transfer and again on the laptop, before any USB access.
    if not layouts:
        sp.run(['zstd','-qdf','--patch-from='+str(base),patch,'-o',out],check=True)
        return
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        seed,decoded=Path(tmp)/'seed',Path(tmp)/'decoded'
        seed.write_bytes(expand(base.read_bytes(),layouts[0]))
        sp.run(['zstd','-qd','--patch-from='+str(seed),patch,'-o',decoded],check=True)
        if decoded.stat().st_size>0x640000+1600000:raise ValueError('decoded app size')
        b=decoded.read_bytes()
        start,size,raw=layouts[1]
        chunk=zlib.compress(b[start+8:start+8+raw],9)
        if len(chunk)+8!=size:raise ValueError('local zlib output differs')
        out.write_bytes(b[:start+8]+chunk+b[start+8+raw:])


def journey_layout(app,book):
    if app.count(book)!=1:raise ValueError('embedded journey identity')
    return [app.index(book),len(book),int.from_bytes(book[4:8],'little')]


def local(root,op,previous,project,commit,journey=False,prepare=False):
    for key in (op,previous):
        if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}',key):raise ValueError('operation ID')
    if op==previous or not re.fullmatch('[a-f0-9]{40}',commit):raise ValueError('source or base identity')
    d=root/op;old=root/previous;prior=json.loads((old/'manifest.json').read_text());app=d/'firmware.bin';delta=d/'app.patch.zst'
    if not 0<app.stat().st_size<=0x640000:raise ValueError('app exceeds bound')
    if prior['op_id']!=previous or sha(old/'firmware.bin')!=prior['sha256']['firmware.bin'] or prior['sha256']['partitions.bin']!=TABLE:raise ValueError('base app or layout')
    for name in ('boot_app0.bin','partitions.bin'):
        if sha(old/name)!=prior['sha256'][name]:raise ValueError('base '+name)
    worker=Path(__file__).resolve().parents[1]/'field_atlas/flash_app_local.py'
    if sha(worker)!=sha(old/worker.name):raise ValueError('guarded worker version changed')
    a=(old/'firmware.bin').read_bytes();b=app.read_bytes()
    layouts=[]
    for name in ASSETS:
        data=(project/(name+'.bin')).read_bytes()
        changed=journey and name in ('travel','heights','portals','book_flash')
        if (not changed and not embedded(a,name,data)) or not embedded(b,name,data):raise ValueError('embedded field data differs: '+name)
    if journey:
        rev=prior['firmware_source_commit']
        if not re.fullmatch('[a-f0-9]{40}',rev):raise ValueError('prior source')
        source=sp.check_output(['git','-C',project,'show',rev+':firmware/atlas_pro/travel.bin'])
        layouts=[journey_layout(a,source),journey_layout(b,(project/'travel.bin').read_bytes())]
        if b'DEDG' in (project/'book_flash.bin').read_bytes() and b'ZEDG' in a:
            import struct
            book=(project/'book.bin').read_bytes()
            for i in range(struct.unpack_from('<H',book,6)[0]):
                key,off,n,crc=struct.unpack_from('<4sIII',book,8+16*i)
                if key==b'EDGE':
                    edges=book[off:off+n]
                    if len(edges)!=n or zlib.crc32(edges)!=crc:raise ValueError('book edge section')
                    old_edges=zlib.compress(edges,9)
                    if a.count(old_edges)==1:
                        layouts[0].append([a.index(old_edges),len(old_edges),n])
                    break
    with tempfile.TemporaryDirectory(dir=d) as tmp:
        seed,target,out=Path(tmp)/'seed',Path(tmp)/'target',Path(tmp)/'check'
        if prepare and not delta.exists():
            seed.write_bytes(expand(a,layouts[0]) if layouts else a)
            target.write_bytes(expand(b,layouts[1]) if layouts else b)
            sp.run(['zstd','-q','--single-thread','-19','--patch-from='+str(seed),target,'-o',out],check=True)
            out.replace(delta)
        if not 0<delta.stat().st_size<=256*1024:raise ValueError('metered delta exceeds bound')
        reconstruct(old/'firmware.bin',delta,out,layouts)
        if sha(out)!=sha(app):raise ValueError('local reconstructed app')
    manifest={'op_id':op,'previous':previous,'prior_app_sha256':prior['sha256']['firmware.bin'],'port':prior['port'],'firmware_source_commit':commit,
              'sha256':{k:prior['sha256'][k] for k in ('boot_app0.bin','partitions.bin')}}
    manifest['sha256']['firmware.bin']=sha(app)
    if layouts:manifest['journey_layouts']=layouts
    m=d/'manifest.json'
    if m.exists() and json.loads(m.read_text())!=manifest:raise ValueError('operation already bound to another build')
    m.write_text(json.dumps(manifest,indent=2)+'\n');m.chmod(0o600)
    for name in ('boot_app0.bin','partitions.bin',worker.name):shutil.copyfile(old/name,d/name)
    return manifest,sha(delta),sha(worker)

REMOTE='''
import fcntl, hashlib, json, os, shutil, subprocess as sp, tempfile, zlib
from pathlib import Path
os.umask(0o077)
def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
state=Path.home()/'.local/state/lilygo-flash';op=m['op_id'];old=state/'incoming'/m['previous'];d=state/'incoming'/op;d.mkdir(mode=0o700,exist_ok=True)
lock=(d/'stage.lock').open('a+');fcntl.flock(lock,fcntl.LOCK_EX)
status=json.loads((state/'status.json').read_text());prior=json.loads((old/'manifest.json').read_text())
if (d/'started').exists():raise SystemExit('operation already started; inspect its local status')
if status.get('state')!='succeeded' or status.get('op_id')!=old.name or sha(old/'firmware.bin')!=m['prior_app_sha256'] or prior.get('port')!=m['port']:raise SystemExit('previous installation mismatch')
if sha(old/'flash_app_local.py')!=worker or not all(sha(old/k)==m['sha256'][k] for k in ('boot_app0.bin','partitions.bin')):raise SystemExit('base files mismatch')
ports=list(Path('/dev/serial/by-id').glob('*Espressif_USB_JTAG_serial_debug_unit*-if00'))
if ports!=[Path(m['port'])] or not ports[0].exists():raise SystemExit('badge USB identity unavailable')
if mode=='preflight':
    print('present' if (d/'app.patch.zst').exists() and sha(d/'app.patch.zst')==patch else 'send');raise SystemExit(0)
if sha(d/'app.patch.zst')!=patch:raise SystemExit('incomplete transfer')
reconstruct(old/'firmware.bin',d/'app.patch.zst',d/'app.tmp',m.get('journey_layouts'))
if not 0<(d/'app.tmp').stat().st_size<=0x640000 or sha(d/'app.tmp')!=m['sha256']['firmware.bin']:raise SystemExit('app reconstruction failed')
(d/'app.tmp').replace(d/'firmware.bin');(d/'manifest.json').write_text(json.dumps(m,indent=2)+'\\n')
for k in ('partitions.bin','boot_app0.bin','flash_app_local.py'):shutil.copyfile(old/k,d/k)
if mode=='start':sp.run(['systemd-run','--user','--collect','--unit=lilygo-'+op,'/usr/bin/python3',d/'flash_app_local.py',d],check=True)
'''
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--op',required=True);p.add_argument('--previous',required=True);p.add_argument('--project',required=True,type=Path);p.add_argument('--commit',required=True);p.add_argument('--journey',action='store_true')
    modes=p.add_mutually_exclusive_group()
    modes.add_argument('--start',action='store_true')
    modes.add_argument('--prepare-only',action='store_true',help='Create and verify the patch on this host. Keep all files here.')
    a=p.parse_args()
    root=Path.home()/'.cache/lily-field-atlas/operations';m,patch,worker=local(root,a.op,a.previous,a.project,a.commit,a.journey,a.prepare_only)
    if a.prepare_only:
        print(a.op,m['sha256']['firmware.bin'],(root/a.op/'app.patch.zst').stat().st_size,'patch bytes');return
    def remote(mode):
        script=f'm={m!r};patch={patch!r};worker={worker!r};mode={mode!r}\n'+inspect.getsource(expand)+inspect.getsource(reconstruct)+REMOTE
        return sp.run([*SSH,HOST,'python3 -'],input=script.encode(),stdout=sp.PIPE,check=True,timeout=18).stdout.strip()
    if remote('preflight')==b'send':
        data=(root/a.op/'app.patch.zst').read_bytes();print(f'{a.op}: sending {len(data)} patch bytes',flush=True)
        transfer=f'''import hashlib,os,sys,tempfile
from pathlib import Path
os.umask(0o077);p=Path.home()/'.local/state/lilygo-flash/incoming'/{a.op!r}/'app.patch.zst';data=sys.stdin.buffer.read({len(data)+1})
if len(data)!={len(data)} or hashlib.sha256(data).hexdigest()!={patch!r}:raise SystemExit('incomplete patch')
with tempfile.NamedTemporaryFile(dir=p.parent,delete=False) as f:f.write(data)
Path(f.name).replace(p)'''
        sp.run([*SSH,HOST,'python3 -c '+shlex.quote(transfer)],input=data,check=True,timeout=90)
    remote('start' if a.start else 'stage');print('Check this operation on the laptop before another launch.')
if __name__=='__main__':main()
