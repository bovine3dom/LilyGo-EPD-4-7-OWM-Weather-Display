# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the rollback handoff with two local homes and real rsync."""
import hashlib
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/field_atlas'))
from stage_app import ensure_rollback


class HandoffTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.vm = self.root / 'operations'
        for host in ('original', 'pocket'):
            (self.root / host).mkdir()
        shim = self.root / 'ssh'
        shim.write_text('''set -eu
cd "$(dirname "$0")/$1"
shift
if [ "$#" -eq 1 ]; then exec sh -c "$1"; fi
exec "$@"
''')
        self.ssh = ['sh', str(shim)]
        self.rsync = ['rsync', '-rt', '-e', shlex.join(self.ssh)]
        self.image = b'verified app'
        self.digest = hashlib.sha256(self.image).hexdigest()

    def target(self, host, op):
        return self.root / host / '.local/state/lilygo-flash/incoming' / op / 'firmware.bin'

    def test_round_trip(self):
        for host, op in [('pocket', 'installed-on-original'), ('original', 'installed-on-pocket')]:
            source = self.vm / op / 'firmware.bin'
            source.parent.mkdir(parents=True)
            source.write_bytes(self.image)
            ensure_rollback(self.vm, op, self.digest, self.ssh, self.rsync, host)
            target = self.target(host, op)
            self.assertEqual(target.read_bytes(), self.image)
            self.assertEqual(list(target.parent.iterdir()), [target])
            source.unlink()
            ensure_rollback(self.vm, op, self.digest, self.ssh, ['false'], host)

    def test_mismatch_and_incomplete_history_stop_transfer(self):
        source = self.vm / 'prior' / 'firmware.bin'
        source.parent.mkdir(parents=True)
        source.write_bytes(self.image)
        target = self.target('pocket', 'prior')
        target.parent.mkdir(parents=True)
        target.write_bytes(b'other app')
        with self.assertRaises(subprocess.CalledProcessError):
            ensure_rollback(self.vm, 'prior', self.digest, self.ssh, self.rsync, 'pocket')
        self.assertEqual(target.read_bytes(), b'other app')
        target.unlink()
        (target.parent / 'started').touch()
        with self.assertRaises(subprocess.CalledProcessError):
            ensure_rollback(self.vm, 'prior', self.digest, self.ssh, self.rsync, 'pocket')
        self.assertFalse(target.exists())

    def test_missing_or_corrupt_vm_image(self):
        for op in ('missing', 'corrupt'):
            if op == 'corrupt':
                (self.vm / op).mkdir(parents=True)
                (self.vm / op / 'firmware.bin').write_bytes(b'truncated')
            with self.assertRaises(SystemExit):
                ensure_rollback(self.vm, op, self.digest, self.ssh, self.rsync, 'pocket')
            self.assertFalse(self.target('pocket', op).parent.exists())

    def test_failed_connection_is_not_a_cache_miss(self):
        with self.assertRaises(subprocess.CalledProcessError):
            ensure_rollback(self.vm, 'prior', self.digest, ['false'], self.rsync, 'pocket')


if __name__ == '__main__':
    unittest.main()
