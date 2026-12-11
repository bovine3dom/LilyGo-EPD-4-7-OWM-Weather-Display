#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read the H752 ride log locally over USB after the trip. The read resets the badge."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import time
import zlib


def extract(data):
    if len(data)!=0x400000:raise ValueError('incomplete flash read')
    if struct.unpack_from('<5I',data)!=(0x31475244,0x240000,0x241000,0x640000,80) or zlib.crc32(data[:76])!=struct.unpack_from('<I',data,76)[0]:
        raise ValueError('ride-log header unavailable')
    start=4096;end=start
    while end+80<=len(data) and data[end:end+80]!=b'\xff'*80:end+=80
    return data[start:end]


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('output',type=Path);args=p.parse_args();os.umask(0o077)
    if args.output.exists():p.error('choose a new output file')
    root=Path.home()/'.local/state/lilygo-flash';lock=(root/'lock').open('a+');fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
    status=json.loads((root/'status.json').read_text());op=root/'incoming'/status['op_id'];manifest=json.loads((op/'manifest.json').read_text())
    if status['state']!='succeeded':p.error('check the latest flash operation')
    port=Path(manifest['port']);ports=list(Path('/dev/serial/by-id').glob('*Espressif_USB_JTAG_serial_debug_unit*-if00'))
    if ports!=[port] or not port.exists():p.error('connect the enrolled badge')
    def run(*cmd):subprocess.run(cmd,check=True,timeout=120)
    def read(address,size,file):
        end=time.monotonic()+12
        while not port.exists() and time.monotonic()<end:time.sleep(.1)
        run('esptool','--chip','esp32s3','--port',str(port),'--baud','921600','--before','default-reset','--after','hard-reset','read-flash',hex(address),str(size),str(file))
    with tempfile.TemporaryDirectory() as tmp:
        raw=Path(tmp)/'read.bin';table=(op/'partitions.bin').read_bytes();known='bd0f7954aca2ef7d925ee21aaa1f3dc8822d1d6ce5cbbd26a135e5886bfff6ce'
        if hashlib.sha256(table).hexdigest()!=known:p.error('unknown partition layout')
        try:
            run('systemctl','--user','stop','lilygo-serial.service');read(0x8000,len(table),raw)
            if raw.read_bytes()!=table:raise ValueError('installed partitions differ')
            read(0x890000,0x400000,raw);rows=extract(raw.read_bytes())
            with args.output.open('xb') as f:f.write(rows)
        finally:run('systemctl','--user','start','lilygo-serial.service')
    print(f'{len(rows)//80} record slots saved to {args.output}. The badge keeps the original.')

if __name__=='__main__':main()
