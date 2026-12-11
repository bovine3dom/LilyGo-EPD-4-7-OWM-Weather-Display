# SPDX-License-Identifier: GPL-3.0-only
"""Deterministic GNSS and separate ground truth on the mapped reference path."""
import bisect
import csv
import itertools
import math
import random


class Trip:
    def __init__(self,atlas,reverse=False):
        ids=atlas.ride[::-1] if reverse else atlas.ride
        self.points=[atlas.nodes[n] for n in ids]
        lookup={(min(a,b),max(a,b)):(i,f) for i,(a,b,f) in enumerate(atlas.edges)}
        pairs=[lookup[min(a,b),max(a,b)] for a,b in zip(ids,ids[1:])]
        self.edges=[p[0] for p in pairs]; self.reference=set(self.edges)
        self.s=[0,*itertools.accumulate(math.dist(a,b) for a,b in zip(self.points,self.points[1:]))]
        self.gaps=[]
        for tunnel,group in itertools.groupby(enumerate(pairs),key=lambda p:bool(p[1][1]&1)):
            part=list(group); a=self.s[part[0][0]]; b=self.s[part[-1][0]+1]
            if tunnel and b-a>=350:self.gaps.append((a,b))

    def index(self,s):return max(0,min(len(self.edges)-1,bisect.bisect_right(self.s,s)-1))

    def at(self,s):
        i=self.index(s); a,b=self.points[i:i+2]; length=self.s[i+1]-self.s[i]
        ux,uy=(b[0]-a[0])/length,(b[1]-a[1])/length
        return a[0]+(s-self.s[i])*ux,a[1]+(s-self.s[i])*uy,ux,uy,self.edges[i]

    def chainage(self,x,y,indices):
        best=(math.inf,0)
        for i in indices:
            a,b=self.points[i:i+2];dx,dy=b[0]-a[0],b[1]-a[1]
            u=min(1,max(0,((x-a[0])*dx+(y-a[1])*dy)/(dx*dx+dy*dy)))
            best=min(best,((x-a[0]-u*dx)**2+(y-a[1]-u*dy)**2,self.s[i]+u*(self.s[i+1]-self.s[i])))
        return best[1]


def simulate(folder,atlas,trip):
    rng=random.Random(4703); lon,lat=atlas.meta['origin_lon_lat']; mx,my=atlas.meta['metres_per_degree']
    stops=sorted([trip.chainage(x,y,range(len(trip.edges))) for n,x,y in atlas.meta['via'] if n in ('Ziegelbrücke','Sargans')]+[trip.s[-1]])
    truth=[]; s=0; speed=0; dwell=5; stop=0
    with (folder/'gnss.csv').open('w',newline='') as gf,(folder/'truth.csv').open('w',newline='') as tf:
        gps=csv.writer(gf,lineterminator='\n'); tr=csv.writer(tf,lineterminator='\n')
        gps.writerow(('t','lon','lat','speed','course','sigma'));tr.writerow(('t','s','x','y','edge','speed','fix'))
        for t in range(12000):
            x,y,ux,uy,e=trip.at(s); sigma=7
            valid=not any(a<s<b for a,b in trip.gaps) or t==0 or s==trip.s[-1]
            if valid:
                noisy_v=max(0,speed+rng.gauss(0,.25)) if speed else 0
                gps.writerow((t,f'{lon+(x+rng.gauss(0,sigma))/mx:.8f}',f'{lat+(y+rng.gauss(0,sigma))/my:.8f}',
                              f'{noisy_v:.2f}',f'{math.degrees(math.atan2(ux,uy))+rng.gauss(0,1.2):.2f}',sigma))
            truth.append((s,x,y,e,speed,valid));tr.writerow((t,round(s,2),round(x,2),round(y,2),e,round(speed,2),int(valid)))
            if dwell:
                dwell-=1
                if not dwell and stop==len(stops): break
                continue
            distance=stops[stop]-s
            speed=min(120/3.6,speed+.75,math.sqrt(2*.8*distance))
            if speed>=distance:
                s=stops[stop];speed=0;stop+=1;dwell=18
            else:s+=speed
        else: raise ValueError('incomplete simulated trip')
    return truth
