#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Stage one H752 app, then optionally start its detached, guarded local write."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess


def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('build',type=Path);p.add_argument('--previous',required=True)
    p.add_argument('--previous-sha',required=True);p.add_argument('--usb',required=True);p.add_argument('--rsync-path',default='rsync')
    p.add_argument('--op',required=True,help='unique operation ID; reuse it to resume transfer')
    action=p.add_mutually_exclusive_group()
    action.add_argument('--start',action='store_true')
    action.add_argument('--local-only',action='store_true',help='Prepare checksummed files on this machine and stop before SSH')
    p.add_argument('--terrain-detail',type=Path,help='Install this ELV1 fine map in the verified empty data partition')
    p.add_argument('--firmware-commit',help='full Git commit for the supplied application source, when known')
    a=p.parse_args()
    if a.firmware_commit and not re.fullmatch(r'(?:[a-f0-9]{40}|[a-f0-9]{64})',a.firmware_commit):p.error('expected a full source commit ID')
    for value in (a.op,a.previous):
        if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}',value):p.error('invalid operation ID')
    if not re.fullmatch(r'[a-f0-9]{64}',a.previous_sha):p.error('expected previous app SHA-256')
    base=Path.home()/'.cache/lily-field-atlas/operations'/a.op;base.mkdir(parents=True,mode=0o700,exist_ok=True)
    image=a.build/'firmware.bin';table=a.build/'partitions.bin';ota=Path.home()/'.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin'
    # Confirm the exact board layout before staging any operation.
    if sha(table)!='bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce':p.error('unexpected partition table')
    manifest={'op_id':a.op,'previous':a.previous,'prior_app_sha256':a.previous_sha,'port':a.usb,'sha256':{f.name:sha(f) for f in (image,table,ota)}}
    if a.firmware_commit:manifest['firmware_source_commit']=a.firmware_commit
    if a.terrain_detail:
        from flash_app_local import check_map
        check_map(a.terrain_detail.read_bytes());manifest['sha256']['terrain-detail.bin']=sha(a.terrain_detail)
    m=base/'manifest.json'
    if m.exists() and json.loads(m.read_text())!=manifest:p.error('operation ID belongs to another build')
    for f in (image,table,ota,Path(__file__).with_name('flash_app_local.py')):shutil.copyfile(f,base/f.name)
    m.write_text(json.dumps(manifest,indent=2)+'\n')
    files=['manifest.json','flash_app_local.py','firmware.bin','partitions.bin','boot_app0.bin']
    if a.terrain_detail:
        shutil.copyfile(a.terrain_detail,base/'terrain-detail.bin');files.append('terrain-detail.bin')
    (base/'SHA256SUMS').write_text(''.join(f'{sha(base/k)}  {k}\n' for k in files));files+=['SHA256SUMS']
    if a.local_only:
        print('Local operation:',base)
        return
    ssh=['ssh','-o','BatchMode=yes','-o','StrictHostKeyChecking=yes','-o','ConnectTimeout=5','-p','2222'];host='127.0.0.1'
    dest=f'.local/state/lilygo-flash/incoming/{a.op}'
    def remote(cmd):subprocess.run(ssh+[host,cmd],check=True)
    print('Operation:',a.op,flush=True)
    remote(f'mkdir -p -m 700 {dest} && test ! -f {dest}/started')
    subprocess.run(['rsync','-rt','--partial','--append-verify','--timeout=30','--rsync-path='+a.rsync_path,'-e',shlex.join(ssh),
                    *[base/f for f in files],f'{host}:{dest}/'],check=True)
    remote(f'cd {dest} && sha256sum -c SHA256SUMS')
    if a.start:
        print('If SSH drops, inspect this operation on the laptop before another launch.',flush=True)
        remote(f'cd {dest} && systemd-run --user --collect --unit=lilygo-{a.op} /usr/bin/python3 "$PWD/flash_app_local.py" "$PWD"')


if __name__=='__main__':main()
