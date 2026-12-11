#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Send a small verified app delta. Reuse the badge's field assets and the laptop's guarded flash worker."""
import argparse
import hashlib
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

def local(root,op,previous,project,commit):
    for key in (op,previous):
        if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}',key):raise ValueError('operation ID')
    if op==previous or not re.fullmatch('[a-f0-9]{40}',commit):raise ValueError('source or base identity')
    d=root/op;old=root/previous;prior=json.loads((old/'manifest.json').read_text());app=d/'firmware.bin';delta=d/'app.patch.zst'
    if not (0<delta.stat().st_size<=256*1024 and 0<app.stat().st_size<=0x640000):raise ValueError('app or metered delta exceeds bound')
    if prior['op_id']!=previous or sha(old/'firmware.bin')!=prior['sha256']['firmware.bin'] or prior['sha256']['partitions.bin']!=TABLE:raise ValueError('base app or layout')
    for name in ('boot_app0.bin','partitions.bin'):
        if sha(old/name)!=prior['sha256'][name]:raise ValueError('base '+name)
    worker=Path(__file__).resolve().parents[1]/'field_atlas/flash_app_local.py'
    if sha(worker)!=sha(old/worker.name):raise ValueError('guarded worker version changed')
    a=(old/'firmware.bin').read_bytes();b=app.read_bytes()
    for name in ASSETS:
        data=(project/(name+'.bin')).read_bytes()
        if not data or data not in a or data not in b:raise ValueError('embedded field data differs: '+name)
    with tempfile.TemporaryFile() as out:
        sp.run(['zstd','-q','-dc','--patch-from='+str(old/'firmware.bin'),delta],stdout=out,check=True);out.seek(0)
        if hashlib.file_digest(out,'sha256').hexdigest()!=sha(app):raise ValueError('local reconstructed app')
    manifest={'op_id':op,'previous':previous,'prior_app_sha256':prior['sha256']['firmware.bin'],'port':prior['port'],'firmware_source_commit':commit,
              'sha256':{k:prior['sha256'][k] for k in ('boot_app0.bin','partitions.bin')}}
    manifest['sha256']['firmware.bin']=sha(app)
    m=d/'manifest.json'
    if m.exists() and json.loads(m.read_text())!=manifest:raise ValueError('operation already bound to another build')
    m.write_text(json.dumps(manifest,indent=2)+'\n');m.chmod(0o600)
    for name in ('boot_app0.bin','partitions.bin',worker.name):shutil.copyfile(old/name,d/name)
    return manifest,sha(delta),sha(worker)

REMOTE='''
import fcntl, hashlib, json, os, shutil, subprocess as sp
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
sp.run(['zstd','-q','-df','--patch-from='+str(old/'firmware.bin'),d/'app.patch.zst','-o',d/'app.tmp'],check=True)
if not 0<(d/'app.tmp').stat().st_size<=0x640000 or sha(d/'app.tmp')!=m['sha256']['firmware.bin']:raise SystemExit('app reconstruction failed')
(d/'app.tmp').replace(d/'firmware.bin');(d/'manifest.json').write_text(json.dumps(m,indent=2)+'\\n')
for k in ('partitions.bin','boot_app0.bin','flash_app_local.py'):shutil.copyfile(old/k,d/k)
if mode=='start':sp.run(['systemd-run','--user','--collect','--unit=lilygo-'+op,'/usr/bin/python3',d/'flash_app_local.py',d],check=True)
'''
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--op',required=True);p.add_argument('--previous',required=True);p.add_argument('--project',required=True,type=Path);p.add_argument('--commit',required=True);p.add_argument('--start',action='store_true');a=p.parse_args()
    root=Path.home()/'.cache/lily-field-atlas/operations';m,patch,worker=local(root,a.op,a.previous,a.project,a.commit)
    def remote(mode):
        script=f'm={m!r};patch={patch!r};worker={worker!r};mode={mode!r}\n'+REMOTE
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
