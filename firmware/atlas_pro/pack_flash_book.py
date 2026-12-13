# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
Import('env')
project=Path(env.subst('$PROJECT_DIR')).resolve()
sys.path.insert(0,str(project))
from compress_book import compress
from compress_zones import build
if env.subst('$PIOENV') != 'h752_europe':
    compress(project)
build(project)
