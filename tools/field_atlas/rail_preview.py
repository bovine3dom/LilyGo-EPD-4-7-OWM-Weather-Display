#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Render two rail views from the device page reader on the host. Output is a 540 x 960 one-bit PNG."""
import argparse
import json
from math import cos,radians
from pathlib import Path
import subprocess
from PIL import Image,ImageDraw,ImageFont

def make(card,reader,manifest,dest):
    m=json.loads(manifest.read_text());key=m['source_sha256'];im=Image.new('1',(540,960),1)
    draw=ImageDraw.Draw(im);font=ImageFont.load_default(size=17);small=ImageFont.load_default(size=14);title=ImageFont.load_default(size=23)
    def panel(bounds,frame,labels):
        w,s,e,n=[round(v*1e5) for v in bounds];left,top,right,bottom=frame
        c=cos(radians((n+s)/200000));k=min((right-left)/((e-w)*c),(bottom-top)/(n-s))
        def xy(lon,lat):
            return round((left+right)/2+(lon-(w+e)/2)*c*k),round((top+bottom)/2-(lat-(n+s)/2)*k)
        r=json.loads(subprocess.check_output([reader,card,key,*map(str,(w,s,e,n)),'auto','6000','--dump']))
        if r['status']!='ok':raise ValueError(r['status'])
        layer=Image.new('1',im.size,1);lines=ImageDraw.Draw(layer)
        if r['level']==-1:
            for _,_,x,y,u,v,flag in r['rows']:
                if flag&7<=1:lines.line([xy(x,y),xy(u,v)],fill=0)
        else:
            for x,y,side,h in r['rows']:
                mask=bytes.fromhex(h);p=side//32
                for j in range(32):
                    for i in range(32):
                        if mask[j*4+i//8] & (1<<(i%8)):
                            a,b=xy(x+i*p,y+(j+1)*p);z,v=xy(x+(i+1)*p,y+j*p)
                            lines.rectangle((a,b,max(a,z-1),max(b,v-1)),fill=0)
        im.paste(layer.crop(frame),frame[:2])
        for name,lon,lat,dx,dy in labels:
            x,y=xy(lon*1e5,lat*1e5);draw.ellipse((x-3,y-3,x+3,y+3),outline=0,fill=1,width=2)
            p=(x+dx,y+dy);draw.text(p,name,font=small,fill=0,stroke_width=2,stroke_fill=1)
        return {k:r[k] for k in ('level','emitted','cold_pages')}
    draw.text((16,8),'Britain and Ireland',font=title,fill=0)
    country=panel((-10.65,49.70,2.0,59.15),(16,44,522,601),[
        ('Edinburgh',-3.1883,55.9520,6,-18),('Belfast',-5.9400,54.5949,-47,-19),
        ('Dublin',-6.2480,53.3524,-45,1),('Cardiff',-3.1807,51.4759,-44,3),('London',-.1260,51.5310,6,0)])
    draw.line((16,610,524,610),fill=0);draw.text((16,620),'Newry to Dundalk',font=title,fill=0)
    border=panel((-6.525,53.975,-6.30,54.214),(50,659,490,922),[
        ('Newry',-6.36253,54.18866,7,-11),('Dundalk',-6.41252,54.00114,7,-10)])
    draw.text((16,934),'Rail data © OpenStreetMap contributors · ODbL 1.0',font=small,fill=0)
    im.save(dest,optimize=True)
    return dict(pixels=im.size,bits_per_pixel=1,country=country,border=border)
if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__)
    for n in ('card','reader','manifest','output'):a.add_argument(n,type=Path)
    p=a.parse_args();print(json.dumps(make(p.card,p.reader,p.manifest,p.output),indent=2))
