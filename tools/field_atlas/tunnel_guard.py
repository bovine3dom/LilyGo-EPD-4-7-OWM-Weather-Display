#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Release only the badge's abandoned reverse SSH session. Run as the forwarding user on Linux."""
import argparse
import getpass
import os
from pathlib import Path
import re
import signal
import socket
import subprocess
import time

PORTS = {"127.0.0.1:2222", "127.0.0.1:4000"}
MIN_SILENCE = 120_000
SSH = re.compile(r'\("sshd(?:-session)?",pid=(\d+),')


def ss(*args, owners=False):
    # Some kernels hide sshd's socket descriptors from its authenticated user.
    cmd = (["sudo", "-n"] if owners else []) + ["/usr/bin/ss", *args]
    return subprocess.run(cmd, check=True, capture_output=True, text=True, timeout=4).stdout


def owner(rows):
    listeners = {}
    for line in rows.splitlines():
        p = line.split()
        if len(p) >= 5:
            listeners.setdefault(p[3], set()).update(map(int, SSH.findall(line)))
    owners = [listeners.get(k, set()) for k in PORTS]
    if len(owners[0]) != 1 or owners[0] != owners[1]:
        return None
    pid = next(iter(owners[0]))
    # Protect sessions that also own another forward.
    return pid if {k for k, v in listeners.items() if pid in v} == PORTS else None


def stalled(rows, pid=None):
    for block in re.split(r"(?m)^(?=ESTAB\s)", rows):
        if not block.strip():
            continue
        header = block.partition("\n")[0]
        if pid is not None and pid not in map(int, SSH.findall(header)):
            continue
        stats = dict(re.findall(r"\b(lastack|lastrcv):(\d+)", block))
        if min(int(stats.get(k, 0)) for k in ("lastack", "lastrcv")) >= MIN_SILENCE:
            return True
    return False


def is_forward_only(pid):
    proc = Path("/proc") / str(pid)
    cmd = (proc / "cmdline").read_bytes().split(b"\0")[0].decode().strip()
    if proc.stat().st_uid != os.getuid() or cmd not in {f"sshd-session: {getpass.getuser()}", f"sshd: {getpass.getuser()}@notty"}:
        return False
    return all(not p.read_text().strip() for p in (proc / "task").glob("*/children"))


def greeting():
    try:
        with socket.create_connection(("127.0.0.1", 2222), timeout=3) as s:
            with s.makefile("rb") as f:
                return f.readline(256).startswith(b"SSH-")
    except OSError:
        return False


def inspect():
    args = ("-Htin", "sport = :22")
    # A busy or connected laptop needs no probe and no privileged inspection.
    if not stalled(ss(*args)):
        return None
    pid = owner(ss("-Htlpn", owners=True))
    if pid is None or not is_forward_only(pid) or not stalled(ss("-Htinp", "sport = :22", owners=True), pid):
        return None
    return None if greeting() else pid


def check(previous, release):
    pid = inspect()
    if pid is None or pid != previous:
        return pid
    fd = os.pidfd_open(pid)
    try:
        # Recheck after the final greeting. An ACK from a healthy transport cancels release.
        if (is_forward_only(pid) and owner(ss("-Htlpn", owners=True)) == pid and not greeting()
                and stalled(ss("-Htinp", "sport = :22", owners=True), pid)):
            print("Abandoned badge forward", pid, "release" if release else "dry run", flush=True)
            if release:
                signal.pidfd_send_signal(fd, signal.SIGTERM)
    finally:
        os.close(fd)
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--release", action="store_true", help="send TERM after two failed checks on the same transport")
    args = parser.parse_args()
    previous = None
    print("Watching loopback forwards 2222 and 4000; silence threshold 120 s.", flush=True)
    while True:
        try:
            previous = check(previous, args.release)
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            previous = None
            print("Inspection unavailable:", type(error).__name__, flush=True)
        time.sleep(20)


if __name__ == "__main__":
    main()
