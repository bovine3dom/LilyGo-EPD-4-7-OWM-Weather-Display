#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Cross-compile the read-only station lookup with the installed badge SDK and its File class."""
import argparse
import ast
import json
from pathlib import Path
import subprocess

def build(pkg,out):
    base=pkg/'framework-arduinoespressif32';sdk=base/'tools/sdk/esp32s3';chain=pkg/'toolchain-xtensa-esp32s3/bin'
    # Keep the header order of the installed PlatformIO board script.
    cfg=ast.parse((base/'tools/platformio-build-esp32s3.py').read_text())
    paths=next(n.value.elts for n in ast.walk(cfg) if isinstance(n,ast.keyword) and n.arg=='CPPPATH')
    inc=[base.joinpath(*(s.value for s in n.args[1:])) for n in paths if
         isinstance(n,ast.Call) and all(isinstance(s,ast.Constant) and isinstance(s.value,str) for s in n.args[1:])]
    inc.extend([sdk/'qio_opi/include',base/'cores/esp32',base/'variants/esp32s3',base/'libraries/FS/src'])
    out.parent.mkdir(parents=True,exist_ok=True)
    subprocess.run(['/usr/bin/ccache',chain/'xtensa-esp32s3-elf-g++','-std=gnu++17','-Os','-fno-exceptions','-fno-rtti',
                    '-ffunction-sections','-fdata-sections','-mlongcalls','-fstack-usage','-DARDUINO=10812','-DF_CPU=240000000L',
                    '-DARDUINO_ARCH_ESP32','-DESP_PLATFORM','-DESP32','-DHAVE_CONFIG_H','-D_GNU_SOURCE',
                    *['-I'+str(p) for p in inc],'-c',Path(__file__).with_name('compile_station_sd.cpp'),'-o',out],check=True)
    nm=subprocess.check_output([chain/'xtensa-esp32s3-elf-nm','-S','--radix=d',out],text=True)
    sizes={r[-1]:int(r[1]) for line in nm.splitlines() if (r:=line.split()) and r[-1] in ('stationCoreBudget','stationAdmitScratch')}
    assert len(sizes)==2 and sum(sizes.values())<65536
    routes=next(int(r[1]) for line in nm.splitlines() if (r:=line.split()) and r[-1]=='routeWorkingState')
    assert sum(sizes.values())+routes<65536
    tiles=next(int(r[1]) for line in nm.splitlines() if (r:=line.split()) and r[-1]=='mapWorkingState')
    assert tiles<9*1024
    print(json.dumps(sizes|dict(total_state_bytes=sum(sizes.values()),route_state_bytes=routes,with_route_bytes=sum(sizes.values())+routes,
                                rail_map_bytes=tiles,station_route_map_bytes=sum(sizes.values())+routes+tiles),indent=2))
if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('out',type=Path)
    a.add_argument('--packages',type=Path,default=Path.home()/'.platformio/packages')
    args=a.parse_args();build(args.packages,args.out)
