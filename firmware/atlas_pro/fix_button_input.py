# SPDX-License-Identifier: GPL-3.0-only
"""Keep PCA pin 10 (the Pro's S3 button) an input from the first direction write."""
Import('env')
import hashlib
from pathlib import Path
root=Path(env.subst('$PROJECT_LIBDEPS_DIR'))/env.subst('$PIOENV')
paths=list(root.glob('*/src/epd1b_power.cpp'))
if len(paths)!=1:raise RuntimeError('Expected the pinned project-local EPD Painter dependency')
p=paths[0];data=p.read_bytes();old=b'for (int pin = 8; pin <= 13; ++pin) {'
new=old+b'\n    if (pin == 10) continue;  // Pro S3 function button (input)'
original=data.replace(new,old)
if hashlib.sha256(original).hexdigest()!='fe892c6f9679b0b7c5090808b777ae310b2c245fc2a5bfcfbf55c286b038bac0':
    raise RuntimeError('Review the power driver before using another revision')
if data==original:p.write_bytes(original.replace(old,new))
