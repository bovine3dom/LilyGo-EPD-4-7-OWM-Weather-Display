# SPDX-License-Identifier: GPL-3.0-only
"""Host page renderer. Return a native 960 x 540 monochrome image."""
import math
import struct
import numpy as np
from PIL import Image, ImageDraw
from font import Font
from corridor import TUNNEL, SERVICE, LIGHT

W,H,MH=960,540,504


def intersects(a,b):
    return a[0]<=b[2] and b[0]<=a[2] and a[1]<=b[3] and b[1]<=a[3]


def inside(x,y,ring):
    odd=False
    for (a,b),(c,d) in zip(ring,ring[1:]):
        if (b>y)!=(d>y) and x<(c-a)*(y-b)/(d-b)+a:odd=not odd
    return odd


class Renderer:
    def __init__(self,atlas,scenery=None):
        self.atlas=atlas;self.scenery=scenery
        xs,ys=zip(*atlas.tiles);self.x0=min(xs)*64;self.y0=min(ys)*64
        self.relief=np.zeros(((max(ys)-min(ys)+1)*64,(max(xs)-min(xs)+1)*64),np.uint8)
        for (x,y) in atlas.tiles:
            raw=np.frombuffer(atlas.terrain((x,y)),np.uint8).reshape(64,16,1)
            shades=((raw >> np.array([6,4,2,0],np.uint8))&3).reshape(64,64)
            i=x*64-self.x0;j=y*64-self.y0;self.relief[j:j+64,i:i+64]=shades[::-1]
        self.rings=[];data=atlas.parts['WATR'];i=0
        while i<len(data):
            hole,n=struct.unpack_from('<BI',data,i);i+=5
            pts=list(struct.iter_unpack('<ii',data[i:i+8*n]));i+=8*n
            xs,ys=zip(*pts);bounds=(min(xs),min(ys),max(xs),max(ys))
            gazetteer=next((p for p in atlas.labels if not hole and p[2]==2 and p[3]>=450000 and
                            intersects(bounds,(p[0],p[1],p[0],p[1])) and inside(p[0],p[1],pts)),None)
            self.rings.append((hole,bounds,pts,gazetteer))
        self.small=Font('Spleen16'); self.large=Font('Spleen24')

    def page(self,cx,cy,scale,overview=False,reverse=False,caption=None,portrait=False,up=(0.,1.),wide=False):
        W,H,MH=(540,960,920) if portrait else (960,540,504)
        at=self.atlas;ux,uy=up
        def px(x,y):return round(W/2+((x-cx)*uy-(y-cy)*ux)/scale),round(MH/2-((x-cx)*ux+(y-cy)*uy)/scale)
        def world(sx,sy):
            a=(sx-W/2)*scale;b=(MH/2-sy)*scale
            return cx+a*uy+b*ux,cy-a*ux+b*uy
        corners=[world(x,y) for x in (0,W) for y in (0,MH)]
        xx,yy=zip(*corners);box=(min(xx),min(yy),max(xx),max(yy))
        hx=np.arange(W)[None,:];hy=np.arange(MH)[:,None]
        # Page-aligned ink lines have a stable phase for the same angle and scale.
        X=np.floor((cx*uy-cy*ux)/scale+hx-W/2).astype(int)
        Y=np.floor(-(cx*ux+cy*uy)/scale+hy-MH/2).astype(int)
        if overview:
            ink=np.zeros((MH,W),bool)
        else:
            h,w=self.relief.shape
            wx,wy=world(hx,hy)
            ix=np.floor(wx/32).astype(np.int32)-self.x0;iy=np.floor(wy/32).astype(np.int32)-self.y0
            tone=self.relief[np.clip(iy,0,h-1),np.clip(ix,0,w-1)]
            tone=np.where((iy>=0)&(iy<h)&(ix>=0)&(ix<w),tone,0)
            contours=False
            if wide and self.scenery is not None:
                height,east,south=self.scenery.ground(wx,wy)
                interval=200
                level=np.floor(height/interval)
                contours=np.zeros((MH,W),bool)
                contours[:,1:]|=np.diff(level,axis=1)!=0;contours[1:,:]|=np.diff(level,axis=0)!=0
                # Include sunlit faces. The contour interval represents actual elevation.
                slope=east*east+south*south
                light=(.7071+.5*east+.5*south)/np.sqrt(1+slope)
                tone=np.maximum((light<.64).astype('u1')+(light<.48)+(light<.25),
                                (slope>.27**2).astype('u1')+(slope>.72**2))
            pitch=16 if wide else 12
            ink=contours | ((tone>0)&((X+Y)%pitch==0)) | ((tone>1)&((X+Y)%pitch==pitch//2)) | ((tone>2)&((X-Y)%(12 if wide else 10)==0))
        water=Image.new('1',(W,MH));wd=ImageDraw.Draw(water);coasts=[];lake_names=[]
        for hole,bounds,points,gazetteer in self.rings:
            if intersects(box,bounds):
                coords=[px(*pt) for pt in points];wd.polygon(coords,fill=0 if hole else 1);coasts.append(coords)
                # A long lake's gazetteer point can be several pages away. Place
                # its name on the visible water of the same mapped polygon.
                if gazetteer and not overview and not (0<=px(*gazetteer[:2])[0]<W and 0<=px(*gazetteer[:2])[1]<MH):
                    for sx,sy in ((W//2,MH//5),(W//2,4*MH//5),(W//4,MH//4),(3*W//4,MH//4)):
                        point=world(sx,sy)
                        if inside(*point,points):
                            lake_names.append((*point,*gazetteer[2:]));break
        ink=np.where(np.asarray(water),((Y%13==0)&((X+(Y//13)*7)%31<3)),ink)
        watermap=Image.fromarray(np.logical_not(ink));d=ImageDraw.Draw(watermap)
        for coords in coasts:d.line(coords,fill=0,width=1)
        lines=[]
        for e in at.visible_edges(*box):
            a,b,flags=at.edges[e]
            if (overview or wide) and flags&(SERVICE|LIGHT):continue
            start,end=px(*at.nodes[a]),px(*at.nodes[b]);lines.append((start,end,flags))
        if overview or wide:
            for a,b,_ in lines:d.line((a,b),fill=0)
            pts=[px(*at.nodes[n]) for n in at.ride];d.line(pts,fill=1,width=7);d.line(pts,fill=0,width=3)
        else:
            for a,b,f in lines:d.line((a,b),fill=1,width=4 if f&(SERVICE|LIGHT) else 7)
            for a,b,f in lines:
                width=1 if f&(SERVICE|LIGHT) else 3
                if f&TUNNEL:
                    dx,dy=b[0]-a[0],b[1]-a[1];l=math.hypot(dx,dy)
                    for k in range(0,math.ceil(l),13):
                        end=min(k+8,l);d.line((a[0]+dx*k/l,a[1]+dy*k/l,a[0]+dx*end/l,a[1]+dy*end/l),fill=0,width=width)
                else:d.line((a,b),fill=0,width=width)
        # Prioritise stops, then lakes and populated places. Measure with the same font used to draw.
        labs=[(x,y,0,1_000_000,n) for n,x,y in at.meta['via'] if n!='Zimmerberg-Basistunnel'] if overview else sorted(at.labels+lake_names,key=lambda p:-p[3])
        if overview:labs+= [p for p in at.labels if p[2]==2 and p[4] in ('Walensee','Zürichsee')]
        if wide:labs=[p for p in labs if (p[2]==0 and p[3]>=1_000_000) or (p[2]==1 and p[3]>=1500) or (p[2]==2 and p[3]>=450000)]
        if wide and self.scenery is not None:
            peaks=self.scenery.summit_labels(box,cx,cy,scale,lambda x,y: 7<=px(x,y)[0]<W-7 and 7<=px(x,y)[1]<MH-7)
            labs=sorted(labs+peaks,key=lambda p:-p[3])
        rail=Image.new('1',(W,MH));rd=ImageDraw.Draw(rail)
        for a,b,_ in lines:rd.line((a,b),fill=1,width=13)
        sums=np.pad(np.asarray(rail).cumsum(0,dtype=np.int32).cumsum(1,dtype=np.int32),((1,0),(1,0)))
        marks=[px(x,y) for x,y,k,_,_ in labs if k==0 and 4<=px(x,y)[0]<W-4 and 4<=px(x,y)[1]<MH-4]
        peaks=[px(x,y) for x,y,k,_,_ in labs if k==3]
        obstacles=[(x-5,y-5,x+5,y+5) for x,y in marks+peaks]
        if portrait:
            obstacles.extend(((6,6,123,30),(0,MH-24,W,MH))) # reserve the flag and matched-trip drawer
        reserved=[];names=set();drawn=[]
        for x,y,kind,rank,name in labs:
            sx,sy=px(x,y)
            if not (4<=sx<W-4 and 4<=sy<MH-4):continue
            if name in names or (not overview and kind==1 and rank<300 and len(drawn)>6):continue
            font=self.large if kind==0 and (not overview or rank>=1_000_000) else self.small
            w,h=font.mask(name).size; choices=[]
            for j,(tx,ty) in enumerate(((sx+9,sy-13-h),(sx+9,sy+13),(sx-9-w,sy-13-h),(sx-9-w,sy+13),
                                        (sx+18,sy-h//2),(sx-18-w,sy-h//2),(sx-w//2,sy-17-h),(sx-w//2,sy+17))):
                rect=(tx-2,ty-2,tx+w+2,ty+h+2);l,t,r,b=rect
                if l<2 or t<2 or r>=W-2 or b>=MH-2 or any(intersects(rect,a) for a in reserved+obstacles):continue
                cost=int(sums[b,r]-sums[t,r]-sums[b,l]+sums[t,l]);choices.append((cost,j,tx,ty,rect))
            if choices:
                _,_,tx,ty,rect=min(choices);reserved.append(rect);names.add(name);drawn.append((tx,ty,name,font))
        for x,y in marks:d.ellipse((x-4,y-4,x+4,y+4),fill=1,outline=0,width=2)
        for x,y in peaks:d.polygon(((x,y-5),(x-5,y+4),(x+5,y+4)),fill=1,outline=0,width=2)
        for tx,ty,name,font in drawn:
            if wide and name.endswith(' m'):
                w,h=font.mask(name).size;d.rectangle((tx-2,ty-1,tx+w+1,ty+h),fill=1)
            font.draw(watermap,(tx,ty),name,halo=True)
        img=Image.new('1',(W,H),1);img.paste(watermap);d=ImageDraw.Draw(img);d.fontmode='1';d.line((0,MH,W,MH),fill=0)
        bar=max(v for v in (25,50,100,200,500,1000,2000,5000,10000,20000) if v<=scale*110)
        width=round(bar/scale);y=MH+17
        d.line((10,y,10+width,y),fill=0,width=2);d.line((10,y-4,10,y+3),fill=0);d.line((10+width,y-4,10+width,y+3),fill=0)
        self.small.draw(img,(18+width,y-8),f'{bar} m' if bar<1000 else f'{bar//1000} km')
        name='Chur - Zürich HB' if reverse else 'Zürich HB - Chur'
        if not portrait:self.small.draw(img,(185,y-8),caption if caption is not None else name+(' / Korridor' if overview else ' / GNSS replay'))
        credit='© OpenStreetMap contributors · GeoNames · Copernicus DEM'
        if portrait:
            # Leave the last eight panel rows white below the 32-pixel instrument strip.
            nx,ny=482,MH+16;d.ellipse((nx-12,ny-12,nx+12,ny+12),outline=0)
            d.line((nx,ny,nx-10*ux,ny-10*uy),fill=0,width=2)
            d.ellipse((nx-10*ux-2,ny-10*uy-2,nx-10*ux+2,ny-10*uy+2),fill=0)
            self.small.draw(img,(504,MH+8),'N')
        else:self.small.draw(img,(W-10-self.small.mask(credit).width,y-8),credit)
        return img,reserved
