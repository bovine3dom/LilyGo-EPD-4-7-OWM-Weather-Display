#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Send the bounded RAM diagnostic and its worker to the attached laptop. Run only on request."""
import argparse
import base64
import datetime as dt
import hashlib
from pathlib import Path
import subprocess as sp
import zlib

def stage(binary):
    op='range-'+dt.datetime.now(dt.timezone.utc).strftime('%Y%m%dT%H%M%SZ');lines=['import base64,hashlib,os,zlib,subprocess as sp','from pathlib import Path','os.umask(0o077)',f'op={op!r}',"p=Path.home()/'.local/state/lilygo-flash/incoming'/op;p.mkdir(exist_ok=False)"]
    if binary.name!='probe.bin' or not 1<=binary.stat().st_size<=8192:raise ValueError('select the H752 RAM probe')
    sha=hashlib.sha256(binary.read_bytes()).hexdigest()
    for path in (binary,Path(__file__).with_name('capture.py')):
        b=path.read_bytes();lines.extend([f'b=zlib.decompress(base64.b64decode({base64.b64encode(zlib.compress(b,9))!r}))',f'assert hashlib.sha256(b).hexdigest()=={hashlib.sha256(b).hexdigest()!r}',f'(p/{path.name!r}).write_bytes(b)'])
    lines.append(f"sp.run(['systemd-run','--user','--unit',op,'--collect','--property=RuntimeMaxSec=290','/usr/bin/python3',str(p/'capture.py'),str(p),'--run-ram-sha256',{sha!r}],check=True)")
    cmd=['ssh','-T','-p','2222'];options=['BatchMode=yes','StrictHostKeyChecking=yes','ConnectTimeout=5','ConnectionAttempts=1','ControlMaster=no','ControlPath=none','ClearAllForwardings=yes']
    for opt in options:cmd+=['-o',opt]
    script=('\n'.join(lines)+'\n').encode();print(f'{op}: {len(script)} bytes to laptop, {binary.stat().st_size} bytes to ESP RAM',flush=True)
    sp.run(cmd+['127.0.0.1','python3 -'],input=script,check=True,timeout=14);return op
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--run-ram',required=True,type=Path);print(stage(p.parse_args().run_ram))
