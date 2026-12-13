# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import os
import sys
Import('env')
project=Path(env.subst('$PROJECT_DIR')).resolve()
sys.path.insert(0,str(project))
from compress_book import compress
from compress_zones import build
if env.subst('$PIOENV') != 'h752_europe':
    compress(project)
else:
    # A plain build uses the SD edition for all reads. Select a matching
    # read-only acceleration pack explicitly for the current build.
    cache=os.environ.get('LILY_FAST_ATLAS')
    source=Path(cache).read_bytes() if cache else b'QAT1'
    if source[:4]!=b'QAT1' or len(source)>4400000:
        raise ValueError('Check LILY_FAST_ATLAS or regenerate the cache')
    target=project/'quick.bin'
    if not target.is_file() or source!=target.read_bytes():
        target.write_bytes(source)
build(project)
