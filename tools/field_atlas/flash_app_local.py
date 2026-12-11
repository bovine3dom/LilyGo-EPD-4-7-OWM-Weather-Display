#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Laptop worker for the known H752-01 layout. Run in a detached user service."""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import zlib
import sys
import time


def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


MAP_OFFSET=0xc90000
MAP_BYTES=0x360000
TABLE_SHA='bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce'

def check_map(data):
    if not 52<=len(data)<=MAP_BYTES:raise ValueError('map size')
    magic,v,side,n,size,ic,pc,grid,res=struct.unpack_from('<4sHH6I',data)
    index=data[32:32+20*n]
    if (magic,v,side,size,grid,res)!=(b'ELV1',1,12288,len(data),0x43484731,0) or not 1<=n<=2500 or len(index)!=20*n or zlib.crc32(index)!=ic or zlib.crc32(data[32+20*n:])!=pc:
        raise ValueError('map header or checksum')
    pos=32+20*n;prev=None
    for x,y,cells,step,r,off,length,crc in struct.iter_unpack('<hhBBHIII',index):
        chunk=data[off:off+length]
        if (prev and (x,y)<=prev) or cells!=128 or step!=4 or r or off!=pos or not 0<length<=40000 or len(chunk)!=length or zlib.crc32(chunk)!=crc:
            raise ValueError('map tile')
        prev=x,y;pos+=length
    if pos!=len(data):raise ValueError('map tail')

def map_write_needed(previous,target):
    check_map(target)
    if len(previous)!=MAP_BYTES:raise ValueError('incomplete map backup')
    if previous==target+b'\xff'*(MAP_BYTES-len(target)):return False
    if previous!=b'\xff'*MAP_BYTES:raise ValueError('data partition contains other data; kept intact')
    return True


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
        detail='terrain-detail.bin' in manifest['sha256']
        names=['firmware.bin','partitions.bin','boot_app0.bin']+(['terrain-detail.bin'] if detail else [])
        if manifest['sha256']['partitions.bin']!=TABLE_SHA:raise ValueError('partition table identity')
        for name in names:
            if digest(folder/name)!=manifest['sha256'][name]:raise ValueError('staged checksum: '+name)
        target=(folder/'terrain-detail.bin').read_bytes() if detail else None
        if detail:check_map(target)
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
        if detail:
            backup=folder/'prior-map.bin'
            esp('read-flash',hex(MAP_OFFSET),str(MAP_BYTES),str(backup))
            if map_write_needed(backup.read_bytes(),target):
                esp('write-flash',hex(MAP_OFFSET),str(folder/'terrain-detail.bin'))
                esp('read-flash',hex(MAP_OFFSET),str(MAP_BYTES),str(folder/'verified-map.bin'))
                if map_write_needed((folder/'verified-map.bin').read_bytes(),target):raise ValueError('map readback')
            print('Terrain detail verified; original partition saved.',file=log)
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
