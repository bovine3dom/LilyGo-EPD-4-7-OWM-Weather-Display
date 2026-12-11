# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
Import('env')
lab=Path(env.subst('$PROJECT_DIR')).resolve()/'.pio'/'codec-lab'
if not (lab/'src/zstddecode.c').is_file():raise RuntimeError('Prepare the optional decoder sources with tools/field_atlas/prepare_codec_probe.py')
env.Append(CPPPATH=[str(lab/'include')])
env.BuildSources('$BUILD_DIR/codec-lab',str(lab/'src'))
