#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Laptop worker for the known H752-01 layout. Run in a detached user service."""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time


def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


def main(folder):
    os.umask(0o077);folder=folder.resolve();state=Path.home()/'.local/state/lilygo-flash'
    if folder.parent!=state/'incoming':raise ValueError('unexpected operation directory')
    manifest=json.loads((folder/'manifest.json').read_text()); started=time.time()
    lock=(state/'lock').open('a+');fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
    with (folder/'started').open('x') as f:f.write(str(started))  # an operation ID runs at most once
    unit='lilygo-serial.service';log=(folder/'flash.log').open('a',buffering=1)
    status={'op_id':folder.name,'pid':os.getpid(),'state':'running','started':started,'finished':None,'exit_code':None,'log':str(folder/'flash.log')}
    def save():
        for p in (folder/'status.json',state/'status.json'):
            tmp=p.with_suffix('.tmp');tmp.write_text(json.dumps(status)+'\n');tmp.replace(p)
    def run(*cmd):
        print(*cmd,file=log,flush=True);subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=120)
    stopped=False;save()
    try:
        for name in ('firmware.bin','partitions.bin','boot_app0.bin'):
            if digest(folder/name)!=manifest['sha256'][name]:raise ValueError('staged checksum: '+name)
        prior=state/'incoming'/manifest['previous']/'firmware.bin'
        if prior.parent.parent!=state/'incoming' or digest(prior)!=manifest['prior_app_sha256']:raise ValueError('previous deployment mismatch')
        if not (0<(folder/'firmware.bin').stat().st_size<=0x640000):raise ValueError('application slot size')
        port=Path(manifest['port']);ports=list(Path('/dev/serial/by-id').glob('*Espressif_USB_JTAG_serial_debug_unit*-if00'))
        if ports!=[port] or not port.exists():raise ValueError('USB identity changed')
        # All files and a restorable previous application exist locally before the port changes hands.
        stopped=True;run('systemctl','--user','stop',unit)
        def esp(*args):
            end=time.monotonic()+12
            while not port.exists() and time.monotonic()<end:time.sleep(.1)
            if not port.exists():raise RuntimeError('USB device unavailable')
            run('esptool','--chip','esp32s3','--port',str(port),'--baud','921600','--before','default-reset','--after','hard-reset',*args)
        esp('read-flash','0x8000',str((folder/'partitions.bin').stat().st_size),str(folder/'device-partitions.bin'))
        if digest(folder/'device-partitions.bin')!=manifest['sha256']['partitions.bin']:raise ValueError('installed partitions differ')
        esp('read-flash','0xe000','8192',str(folder/'device-ota.bin'))
        ota=(folder/'device-ota.bin').read_bytes()
        if ota not in ((folder/'boot_app0.bin').read_bytes(),bytes([255])*8192):raise ValueError('unknown active OTA selector')
        esp('read-flash','0x10000',str(prior.stat().st_size),str(folder/'rollback.bin'))
        if digest(folder/'rollback.bin')!=manifest['prior_app_sha256']:raise ValueError('installed app differs: stopped before write')
        esp('write-flash','0x10000',str(folder/'firmware.bin'))
        status.update(state='succeeded',exit_code=0)
    except Exception as exc:
        status.update(state='failed',exit_code=1,error=str(exc));print(str(exc),file=log)
    finally:
        if stopped:
            try:run('systemctl','--user','start',unit)
            except Exception as exc:status.update(state='failed',exit_code=1,error='restart serial: '+str(exc))
        status['finished']=time.time();save()
    return status['exit_code']


if __name__=='__main__':sys.exit(main(Path(sys.argv[1])))
