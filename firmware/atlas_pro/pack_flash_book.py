# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import os
import sys
Import('env')
project=Path(env.subst('$PROJECT_DIR')).resolve()
sys.path.insert(0,str(project))
from compress_book import compress
from compress_zones import build
if env.subst('$PIOENV') not in ('h752_europe','h752_search'):
    compress(project)
else:
    # A plain build uses the SD edition for all reads. Select a matching
    # read-only acceleration pack explicitly for the current build.
    if os.environ.get('LILY_SD_FAST'):
        lab=project/'.pio'/'codec-lab'
        if not (lab/'include/lz4.h').is_file() or not (lab/'src/lz4.c').is_file():
            raise RuntimeError('Prepare the LZ4 sources. See docs/field-codecs.md')
        env.Append(CPPPATH=[str(lab/'include')], CPPDEFINES=['H752_SD_FAST'])
        if not os.environ.get('LILY_CODEC_TRIAL'):
            env.BuildSources('$BUILD_DIR/page-lab', str(lab/'src'), src_filter='+<lz4.c>')
    if os.environ.get('LILY_CODEC_TRIAL'):
        lab=project/'.pio'/'codec-lab'
        if not (lab/'include/pages.h').is_file():
            raise RuntimeError('Prepare the decoder lab and run tools/field_atlas/page_codec_trial.py')
        env.Append(CPPPATH=[str(lab/'include')], CPPDEFINES=['H752_PAGE_CODECS','ZSTD_DISABLE_ASM'])
        env.BuildSources('$BUILD_DIR/page-lab', str(lab/'src'), src_filter='+<lz4.c> +<zstddecode.c>')
    # Private, opt-in delay experiment. Keep the aggregate tables in the
    # ignored build directory and include the exact counts in flash.
    darwin=os.environ.get('LILY_DARWIN_TRIAL')
    if darwin:
        lab=project/'.pio'/'darwin'
        lab.mkdir(parents=True,exist_ok=True)
        tables=[]
        for i,event in enumerate(('arrival','pass')):
            raw=(Path(darwin)/f'{event}-1.dp01').read_bytes()
            if raw[:8]!=b'DP01'+bytes([i,0,1,0]) or len(raw)>65536:
                raise ValueError(f'Check {event} training counts')
            tables.append(f'static constexpr uint8_t darwin_{event}[]={{\n')
            for pos in range(0,len(raw),32):
                tables.append(','.join(map(str,raw[pos:pos+32]))+',\n')
            tables.append('};\n')
        target=lab/'darwin_fixture.h'
        text=''.join(tables)
        if not target.is_file() or target.read_text()!=text:
            target.write_text(text)
        env.Append(CPPPATH=[str(lab)], CPPDEFINES=['H752_DARWIN_TRIAL'])
    cache=os.environ.get('LILY_FAST_ATLAS')
    source=Path(cache).read_bytes() if cache else b'QAT1'
    sys.path.insert(0,str(project.parents[1]/'tools'/'field_atlas'))
    from fast_atlas import check_cache
    check_cache(source)
    target=project/'quick.bin'
    if not target.is_file() or source!=target.read_bytes():
        target.write_bytes(source)
build(project)
