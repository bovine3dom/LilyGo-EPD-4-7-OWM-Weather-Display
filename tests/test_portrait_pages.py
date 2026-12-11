# SPDX-License-Identifier: GPL-3.0-only
"""Test the actual baked pages in both travel directions at 120 km/h."""
import os
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path
try:
    import numpy as np
except ImportError:
    np=None

ROOT=Path(__file__).resolve().parents[1]
BOOK=ROOT/'firmware/atlas_pro/book-reference.bin'

@unittest.skipUnless(BOOK.exists() and np is not None,'install replay dependencies and run make_book.py --reference-pages')
class Portrait(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        b=BOOK.read_bytes();magic,version,n=struct.unpack_from('<4sHH',b)
        assert magic==b'FATL' and version==1
        cls.parts={}
        for tag,off,size,crc in struct.iter_unpack('<4sIII',b[8:8+16*n]):
            data=b[off:off+size];assert zlib.crc32(data)==crc;cls.parts[tag]=data
        cls.pages=np.array(list(struct.iter_unpack('<iiffffiII',cls.parts[b'PRT2'])))
        cls.path=np.array(list(struct.iter_unpack('<fff',cls.parts[b'PATH'])))

    def test_planes(self):
        imgs=self.parts[b'IMGS']
        for x,y,z,ux,uy,s,d,off,n in self.pages:
            self.assertAlmostEqual(ux*ux+uy*uy,1,places=5)
            self.assertEqual(len(zlib.decompress(imgs[int(off):int(off+n)])),64800)
        self.assertEqual(len(self.parts[b'F024']),95*36)
        self.assertEqual(len(self.parts[b'F032']),95*64)

    def test_scenery_and_footer_bounds(self):
        for d in (-2,2):
            scenic=self.pages[self.pages[:,6]==d];self.assertGreater(len(scenic),10)
            self.assertTrue(np.all(scenic[:,2]==40))
            for s in np.arange(0,self.path[-1,2],500):
                p=scenic[np.argmin(abs(s-scenic[:,5]))];x,y=np.interp(s,self.path[:,2],self.path[:,0]),np.interp(s,self.path[:,2],self.path[:,1])
                u=270+((x-p[0])*p[4]-(y-p[1])*p[3])/40;v=460-((x-p[0])*p[3]+(y-p[1])*p[4])/40
                self.assertTrue(24<u<516 and 52<v<874)
        self.assertEqual(len(zlib.decompress(self.parts[b'INFO'])),64800)
        # Native framebuffer: logical X = 539 - native Y; logical Y = native X.
        imgs=self.parts[b'IMGS']
        for p in self.pages:
            off,n=map(int,p[-2:]);r=np.frombuffer(zlib.decompress(imgs[off:off+n]),np.uint8).reshape(540,120)
            self.assertFalse(r[539-455:540-168,928//8:944//8].any(),'base ink under live footer')
            self.assertFalse(r[:,952//8:].any(),'case inset must stay white')
        with np.load(ROOT/'examples/field-atlas/zurich-chur/scenery.npz',allow_pickle=False) as data:
            import json
            peaks=json.loads(str(data['peaks']))
            self.assertIn(('Falknis',2562),[(n,z) for _,_,z,n in peaks])
            self.assertGreater(data['height'].max()-data['height'].min(),2000)

    def test_emitted_instruments(self):
        from PIL import Image
        samples=[
            ((112,24,1,131,0,0,'','14:37'),'112 km/h  24%  ⚡ 2h10'),
            ((75,47,2,241,1,0,'','14:38'),'75 km/h  47%  ~4h00 left'),
            ((-1,100,3,0,0,0,'',''),'-- km/h  100%  full'),
            ((-1,47,0,-1,0,1,'BOOT to wake',''),'Asleep  47%'),
        ]
        p=next(p for p in self.pages if p[6]==1 and p[2]>3 and p[5]>50000)
        off,n=map(int,p[-2:]);base=zlib.decompress(self.parts[b'IMGS'][off:off+n]);font=self.parts[b'FONT']
        glyphs=np.unpackbits(np.frombuffer(font,np.uint8)).reshape(95,16,8)
        bolt=np.unpackbits(np.array([0,0,6,12,24,48,126,12,24,48,32,64,0,0,0,0],np.uint8)).reshape(16,8)
        np.testing.assert_array_equal(bolt.any(1),glyphs[ord('2')-32].any(1))
        def logical(blob):
            native=np.unpackbits(np.frombuffer(blob,np.uint8)).reshape(540,960)
            return np.rot90(native,-1)
        def run(exe,cfg,raw):
            return subprocess.check_output([exe,*map(str,cfg)],input=font+raw)
        blank=logical(base);prev=base;strips=[]
        with tempfile.TemporaryDirectory() as d:
            exe=Path(d)/'compose'
            subprocess.run(['g++','-std=c++17','-O2',ROOT/'tests/portrait_samples.cpp','-o',exe],check=True)
            for cfg,line in samples:
                result=run(exe,cfg,prev);new=logical(result)
                left=np.concatenate([bolt if c=='⚡' else glyphs[ord(c)-32] for c in line.ljust(31)+cfg[-1].ljust(5)],axis=1)
                np.testing.assert_array_equal(new[928:944,168:456],left)
                expected=blank.copy();expected[928:944,168:456]=left
                if cfg[-2]:
                    # The wake hint may change only the allocated in-map rectangle.
                    self.assertTrue(new[6,6:12+8*len(cfg[-2])].all())
                    expected[6:30,6:12+8*len(cfg[-2])]=new[6:30,6:12+8*len(cfg[-2])]
                np.testing.assert_array_equal(new,expected)
                strips.append(new[920:]);prev=result
        if path:=os.getenv('FIELD_ATLAS_PREVIEW_STRIP'):
            Image.fromarray(np.vstack(strips)==0).save(path)

    def test_rides(self):
        px,py,scale,ux,uy,chain,dirs,*_=self.pages.T
        path=self.path
        for direction in (1,-1):
            ss=np.arange(0,path[-1,2],120/3.6)
            if direction<0:ss=ss[::-1]
            current=0;changes=[];visible=[]
            for t,(s,x,y) in enumerate(zip(ss,np.interp(ss,path[:,2],path[:,0]),np.interp(ss,path[:,2],path[:,1]))):
                u=270+((x-px)*uy-(y-py)*ux)/scale;v=460-((x-px)*ux+(y-py)*uy)/scale
                if current and 82<=u[current]<=458 and 336<=v[current]<=814:continue
                ok=(dirs==direction)&(u>=24)&(u<=516)&(v>=52)&(v<=874)
                self.assertTrue(ok.any(),(direction,s))
                cost=((u-270)/170)**2+((v-655)/240)**2+((s-chain)/750)**2+1.6*np.log2(scale/3.2)**2
                new=int(np.argmin(np.where(ok,cost,np.inf)))
                if new!=current:
                    changes.append(t);current=new
                    if min(s,path[-1,2]-s)>3500:
                        ahead=s+direction*np.arange(0,3501,25)
                        xx=np.interp(ahead,path[:,2],path[:,0])-px[new];yy=np.interp(ahead,path[:,2],path[:,1])-py[new]
                        iu=270+(xx*uy[new]-yy*ux[new])/scale[new];iv=460-(xx*ux[new]+yy*uy[new])/scale[new]
                        clipped=np.where((iu<0)|(iu>=540)|(iv<0)|(iv>=920))[0]
                        visible.append(25*(clipped[0] if len(clipped) else len(iu)))
            median=np.median(np.diff(changes));ahead=np.median(visible)
            print(f'direction={direction:+d}: median page {median:.0f} s, continuous railway ahead {ahead:.0f} m')
            self.assertTrue(20<=median<=45);self.assertGreater(ahead,1100)
if __name__=='__main__':unittest.main()
