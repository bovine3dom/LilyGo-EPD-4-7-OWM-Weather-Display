# SPDX-License-Identifier: GPL-3.0-only
"""Draw with the same bitmap glyphs as the weather firmware."""
from functools import lru_cache
from pathlib import Path
import re
import unicodedata
import zlib
import numpy as np
from PIL import Image,ImageFilter


class Font:
    def __init__(self,name):
        src=(Path(__file__).resolve().parents[2]/'fonts/spleen.h').read_text()
        def array(suffix):return src.split(f' {name}{suffix}[] = {{',1)[1].split('};',1)[0]
        data=bytes(int(v,16) for v in re.findall(r'0x(..)',array('Data')))
        glyphs=re.findall(r'\{([\d,-]+)\}',array('Glyphs'))
        self.h,ascent=map(int,re.search(rf'{name}Intervals,2,true,(\d+),(\d+),',src).groups())
        self.glyphs={}
        for ch,desc in zip([*range(32,127),*range(160,256)],glyphs,strict=True):
            w,h,advance,left,top,n,offset=map(int,desc.split(','))
            raw=np.frombuffer(zlib.decompress(data[offset:offset+n]),np.uint8).reshape(h,(w+1)//2)
            bits=np.stack((raw&15,raw>>4),axis=-1).reshape(h,-1)[:,:w]
            self.glyphs[chr(ch)]=(Image.fromarray(bits*17),left,ascent-top,advance)

    @lru_cache(maxsize=256)
    def mask(self,text):
        chars=[]
        for c in text.replace('–','-'):
            chars.extend(c if c in self.glyphs else unicodedata.normalize('NFKD',c).encode('ascii','ignore').decode() or '?')
        glyphs=[self.glyphs[ch] for ch in chars]
        img=Image.new('L',(sum(g[3] for g in glyphs),self.h)); x=0
        for glyph,left,top,advance in glyphs:
            img.paste(glyph,(x+left,top));x+=advance
        return img

    def draw(self,img,xy,text,halo=False):
        mask=self.mask(text);x,y=xy
        if halo:
            pad=Image.new('L',(mask.width+4,mask.height+4));pad.paste(mask,(2,2))
            img.paste(1,(x-2,y-2),pad.filter(ImageFilter.MaxFilter(5)))
        img.paste(0,(x,y),mask)
