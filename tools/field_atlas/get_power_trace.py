#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Request the saved battery test and the live power trace through a free serial bridge."""
import argparse
from pathlib import Path
import socket
import time
from power_report import last_trace
from trial_report import parse as saved_test


def get(port, timeout=20):
    # The single-owner bridge sends an RFC2217/Telnet offer only after it grants the client slot.
    # No control negotiation is needed to send the single ASCII data byte.
    with socket.create_connection(("127.0.0.1", port), timeout=1.5) as s:
        if s.recv(1) != b"\xff":
            raise ValueError("bridge busy or device offline")
        s.sendall(b"b")
        data = bytearray()
        until = time.monotonic() + timeout
        while len(data) < 200000 and time.monotonic() < until:
            s.settimeout(max(.1, until-time.monotonic()))
            part = s.recv(8192)
            if not part:
                break
            data += part
            if b"PWR1 end" in data:
                start = data.find(b"PWR1 begin")
                if start >= 0:
                    markers = (b"BT2 begin id=", b"BT2 nap_checkpoint id=", b"BT2 sleep id=", b"ECO1 state=", b"SDPINS state=")
                    start = min([start]+[i for key in markers if (i:=data.find(key,0,start))>=0])
                    out = data[start:data.index(b"PWR1 end")+8].decode("ascii","replace")+"\n"
                    lines=out.splitlines()
                    if "BT2 begin id=" in out and saved_test(lines)[0] is None:
                        raise ValueError("incomplete saved battery test")
                    if last_trace(lines) is not None:
                        return out
                break
        raise ValueError("incomplete export")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output",type=Path)
    parser.add_argument("--port",type=int,default=4000)
    parser.add_argument("--wait",type=float,default=0,help="retry for this many seconds")
    args = parser.parse_args()
    until = time.monotonic()+max(0,args.wait)
    while True:
        try:
            dump = get(args.port)
            args.output.write_text(dump)
            print("Power trace:",args.output)
            return
        except (OSError,ValueError) as err:
            if time.monotonic()>=until:
                parser.exit(1,f"{err}. Send b in the existing console if it owns the bridge.\n")
        time.sleep(1)


if __name__=="__main__":
    main()
