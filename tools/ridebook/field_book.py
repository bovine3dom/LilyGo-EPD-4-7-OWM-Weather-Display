# SPDX-License-Identifier: GPL-3.0-only
"""Route the field itinerary through OSM and attach real, dated station calls."""
import argparse
from collections import defaultdict,Counter
from datetime import datetime,time,timedelta
import gzip
import hashlib
import heapq
import itertools
import json
import math
from pathlib import Path
import pickle
import struct
import zlib
from zoneinfo import ZoneInfo
from field_services import DATES
from field_lines import LINES,NARROW,controls,SITES,TURNBACKS
from corridor import xy,lonlat
from national import display
from pack import records

DIR=struct.Struct('<32s4i5I'); TZ=ZoneInfo('Europe/Zurich')

def passenger_stops(cache):
    # The simplified graph retains the original node IDs at way boundaries.
    import osmium
    for source in ('national/rail.osm.pbf','journey/riviera-rail.osm.pbf'):
        nodes=osmium.FileProcessor(cache/source).with_filter(osmium.filter.EntityFilter(osmium.osm.NODE))
        for n in nodes:
            if n.tags.get('railway')=='stop' and n.tags.get('train')!='no':
                yield n.id


class Rails:
    def __init__(self,pos,edges,narrow,stops=()):
        self.edges=edges;self.stops=stops
        self.pos=pos;self.adj=defaultdict(list);self.grid=defaultdict(list)
        for (a,b),f in edges.items():
            if f&4 or bool(f&8)!=narrow:continue
            w=math.dist(pos[a],pos[b])*(2 if f&2 else 1)
            self.adj[a].append((b,w));self.adj[b].append((a,w))
        for n in self.adj:
            x,y=pos[n];self.grid[x//1024,y//1024].append(n)
    def near(self,loc):
        p=xy(*loc);x,y=p
        near=sorted((math.dist(self.pos[n],p),n) for i in range(x//1024-2,x//1024+3) for j in range(y//1024-2,y//1024+3) for n in self.grid[i,j])
        if not near or near[0][0]>1700:raise ValueError(f'no rail near {loc} ({near[:1]})')
        return {k:d for d,k in near if d<=near[0][0]+120}
    def through(self,start,calls,end,incoming=None,reverse=False):
        # A nearby running line can pass above or below the platforms. Search
        # through a passenger stop to the next control with the incoming edge
        # in the state. Only a reversal at the call can retrace an edge.
        queue=[];cost={};prev={}
        def offer(state,d,parent):
            if d<cost.get(state,math.inf):
                cost[state]=d;prev[state]=parent
                heapq.heappush(queue,(d,state))
        for k,d in start.items():offer((0,k if incoming is None else incoming,k,reverse),d,None)
        best=math.inf;win=None
        while queue:
            d,state=heapq.heappop(queue)
            if d>=best:break
            if d!=cost[state]:continue
            i,a,b,turn=state
            if i==len(calls) and b in end:
                if d+end[b]<best:best=d+end[b];win=state
                continue
            if i<len(calls) and b in calls[i][0]:
                platforms,turnback=calls[i]
                offer((i+1,a,b,turnback),d+6*platforms[b],state)
            x,y=self.pos[b];u,v=self.pos[a]
            for k,w in self.adj[b]:
                j,l=self.pos[k]
                if a!=b and (x-u)*(j-x)+(y-v)*(l-y)<=0:
                    if not (turn and k==a):continue
                offer((i,b,k,False),d+w,state)
        if win is None:return []
        result=[]
        while win:
            if not prev[win] or prev[win][0]==win[0]:result.append(win[2])
            win=prev[win]
        return result[::-1]

    def route(self,via,turnbacks=()):
        targets=[self.near(loc) for _,loc in via];path=[];keep=set()
        for i,(name,_) in enumerate(via):
            if name in turnbacks:
                # The closest edge of the usual 120 m approach window cuts short a reversal.
                best=min(targets[i].values())
                targets[i]={k:d for k,d in targets[i].items() if d<=best+10}
        # Include consecutive multilevel calls in one search. The first
        # ordinary control beyond them disambiguates the last approach.
        calls={}
        for i in range(1,len(targets)-1):
            platform={k:d for k,d in targets[i].items() if k in self.stops and d<=120}
            if not platform:continue
            layers={self.edges[tuple(sorted((k,n)))]&1 for k in targets[i] for n,_ in self.adj[k]}
            if len(layers)>1:calls[i]=(platform,via[i][0] in turnbacks)
        j=0
        while j+1<len(targets):
            start,end=targets[j:j+2]
            if j+1 in calls:
                stop=j+2
                while stop in calls:stop+=1
                window=[calls[i] for i in range(j+1,stop)]
                leg=self.through({path[-1]:0} if path else start,window,targets[stop],
                                 path[-2] if len(path)>1 else None,via[j][0] in turnbacks)
                if leg:
                    for platform,turn in window:
                        if turn:keep.update(max(0,len(path)-1)+k for k,n in enumerate(leg) if n in platform)
                    path.extend(leg[1:] if path else leg)
                    j=stop
                    if via[j][0] in turnbacks:keep.add(len(path)-1)
                    continue
            goal=xy(*via[j+1][1]);dist={k:l for k,l in start.items()} if not path else {path[-1]:0}
            queue=[(d+math.dist(self.pos[k],goal),d,k) for k,d in dist.items()];heapq.heapify(queue);prev={};win=None
            while queue:
                _,d,k=heapq.heappop(queue)
                if d!=dist[k]:continue
                if k in end:win=k;break
                for n,w in self.adj[k]:
                    nd=d+w
                    if nd<dist.get(n,math.inf):dist[n]=nd;prev[n]=k;heapq.heappush(queue,(nd+math.dist(self.pos[n],goal),nd,n))
            if win is None:raise ValueError(f'unconnected leg {via[j][0]} to {via[j+1][0]}')
            leg=[win]
            while leg[-1] in prev:leg.append(prev[leg[-1]])
            path.extend(reversed(leg[:-1] if path else leg))
            j+=1
            if via[j][0] in turnbacks:keep.add(len(path)-1)
        clean=[]
        for i,n in enumerate(path):
            if len(clean)>1 and n==clean[-2] and i-1 not in keep:clean.pop()
            elif not clean or n!=clean[-1]:clean.append(n)
        return [self.pos[n] for n in clean]


class Spine:
    def __init__(self,points):
        self.p=points;self.s=[0.,*itertools.accumulate(math.dist(a,b) for a,b in zip(points,points[1:]))]
        self.grid=defaultdict(list)
        for i,((x,y),(u,v)) in enumerate(zip(points,points[1:])):
            for gx in range((min(x,u)-400)//1024,(max(x,u)+400)//1024+1):
                for gy in range((min(y,v)-400)//1024,(max(y,v)+400)//1024+1):self.grid[gx,gy].append(i)
    def near(self,p):
        x,y=p;best=(400**2,None)
        for i in self.grid.get((x//1024,y//1024),()):
            a,b=self.p[i],self.p[i+1];u,v=b[0]-a[0],b[1]-a[1];span=self.s[i+1]-self.s[i]
            if span<.5:continue
            frac=max(0,min(1,((x-a[0])*u+(y-a[1])*v)/(span*span)))
            err=(x-a[0]-frac*u)**2+(y-a[1]-frac*v)**2
            if err<best[0]:best=(err,self.s[i]+frac*span)
        return best[1]


def segments(seq,stations):
    part=[];direction=0
    for v in seq:
        if not v or v[0] not in stations:
            if len(part)>=2:yield tuple(part)
            part=[];direction=0;continue
        if part:
            diff=stations[v[0]][0]-stations[part[-1][0]][0]
            if abs(diff)<40 or v[1]<part[-1][2]:
                if len(part)>=2:yield tuple(part)
                part=[];direction=0
            elif direction and diff*direction<0:
                if len(part)>=2:yield tuple(part)
                part=[part[-1]];direction=0
            if part:direction=1 if diff>0 else -1
        part.append(tuple(v))
    if len(part)>=2:yield tuple(part)


def uid(feed,k):
    if feed=='CH' and k.isdigit() and int(k)<2**31:return int(k)
    return 0x80000000 | int.from_bytes(hashlib.blake2s((feed+':'+k).encode(),digest_size=4).digest(),'little')>>1


# Stop places shared by the two dated feeds. Use one Swiss anchor per platform area.
MILANO_IDS={'IT::StopPlace:railTRENITALIA:830001301':'8505307',    # Chiasso
            'IT::StopPlace:railTRENITALIA:830001307':'8301307',    # Como S. Giovanni
            'IT::StopPlace:otherTRENITALIA:830001700':'8301700'}   # Milano Centrale


def milano_eurocity(sets,stations,runs):
    """Keep local trains from the Swiss feed and use complete Italian EuroCity calls."""
    through=defaultdict(int)
    for src in sets:
        if src['publisher']!='IT':continue
        for name,days,seq in src['trips']:
            if not name.startswith('EC '):continue
            ends=[i for i,c in enumerate(seq) if c and MILANO_IDS.get(c[0]) in ('8505307','8301700')]
            if len(ends)!=2 or seq[ends[0]][0]==seq[ends[1]][0]:continue
            part=[]
            for c in seq[ends[0]:ends[1]+1]:
                key=MILANO_IDS.get(c[0]) if c else None
                if key not in stations or math.dist(stations[key][1:3],src['stations'][c[0]][:2])>400:
                    raise RuntimeError(f'Check the cross-border station for {name}: {c}')
                part.append((key,*c[1:]))
            through[name,tuple(part)]|=days
    if not through:raise RuntimeError('Supply the dated Italian EuroCity calls from Chiasso to Milano Centrale')
    by_name=defaultdict(list)
    for (name,whole),days in through.items():by_name[name].append((days,whole))
    for name,mask,calls in runs:
        for days,whole in by_name.get(name,()):
            if not days&mask:continue
            # A border terminal can publish only the arrival or only the departure.
            for j in range(len(whole)-len(calls)+1):
                if all(a[0]==b[0] and (a[1]==b[1] or a[2]==b[2]) for a,b in zip(calls,whole[j:])):
                    mask&=~days;break
        if mask:yield name,mask,calls
    for (name,calls),days in through.items():yield name,days,calls


def section(label,pub,spine,sets,out,report):
    stations={};rdata=[]
    for src in sets:
        if src['publisher']!=pub:continue
        station={}
        for k,(x,y,name) in src['stations'].items():
            # The GTFS point for Sanremo is the entrance, 429 m from the underground platforms.
            # Use OSM railway=halt 4995455516 between RFI stop_position nodes 9652941787/8.
            # The timetable still supplies the original stop ID, calls and dwell.
            if label=='Ponente' and pub=='IT' and k=='IT::StopPlace:railTRENITALIA:830004505':
                p=xy(7.7840193,43.826132)
                if math.dist((x,y),p)<650:x,y=p
            s=spine.near((x,y))
            if s is not None:station[k]=(round(s),x,y,name[:30].title() if name.isupper() else name[:30])
        for name,mask,seq in src['trips']:
            for calls in segments(seq,station):
                if abs(station[calls[-1][0]][0]-station[calls[0][0]][0])>=1500:
                    rdata.append((name,mask,calls));stations.update((v[0],station[v[0]]) for v in calls)
    if not stations:return False
    before=len(out)
    if label=='Milano' and pub=='CH':rdata=list(milano_eurocity(sets,stations,rdata))
    ordered=sorted(stations,key=lambda k:stations[k][0]);ranges=[ordered]
    if len(ordered)>48:ranges=[ordered[i:i+48] for i in range(0,len(ordered)-1,45)]
    for j,keys in enumerate(ranges):
        ix={k:i for i,k in enumerate(keys)};selected={k:stations[k] for k in keys};runs=defaultdict(list)
        for name,mask,calls in rdata:
            for seq in segments(calls,selected):
                if abs(selected[seq[0][0]][0]-selected[seq[-1][0]][0])<1500:continue
                key=name,seq;lanes=runs[key]
                for i,old in enumerate(lanes):
                    if not old&mask:lanes[i]|=mask;break
                else:lanes.append(mask)
        if not runs:continue
        lim0,lim1=stations[keys[0]][0]-450,stations[keys[-1]][0]+450
        i0=max(0,next((i for i,s in enumerate(spine.s) if s>=lim0),0)-1)
        i1=min(len(spine.s)-1,next((i for i,s in enumerate(spine.s) if s>=lim1),len(spine.s)-1))
        origin=spine.s[i0];path=[(x,y,float(s-origin)) for (x,y),s in zip(spine.p[i0:i1+1],spine.s[i0:i1+1])]
        strings=bytearray();txt={};pats={};calls=bytearray();rr=bytearray();sun=Counter()
        def add(s):
            b=display(s)[:31] or b'?'
            if b not in txt:txt[b]=len(strings);strings.extend(b+b'\0')
            return txt[b]
        rs=records('<IiiiH',((uid(pub,k),max(0,round(selected[k][0]-origin)),*selected[k][1:3],add(selected[k][3])) for k in keys))
        for (name,seq),masks in sorted(runs.items()):
            base=seq[0][1]
            pat=records('<BBHH',((ix[k],f,a-base,d-base) for k,a,d,f in seq))
            if pat not in pats:pats[pat]=len(calls)//6;calls.extend(pat)
            for mask in masks:
                rr.extend(struct.pack('<IIHHB',mask,base,pats[pat],add(name),len(seq)))
                if mask&16:
                    sun['active']+=1
                    if abs(selected[seq[0][0]][0]-selected[seq[-1][0]][0])>spine.s[-1]*.83:sun['long']+=1
        days=records('<II',((int(datetime.combine(d,time(),TZ).timestamp()),int(d.strftime('%Y%m%d'))) for d in DATES))
        start=int(datetime.combine(DATES[0],time(),TZ).timestamp());stop=int(datetime.combine(DATES[-1]+timedelta(days=1),time(),TZ).timestamp())
        body=days+rs+rr+calls+strings
        tag=int.from_bytes(hashlib.sha256(body).digest()[:8],'little')
        raw=struct.pack('<IIQ5H',start,stop,tag,len(DATES),len(keys),len(rr)//13,len(calls)//6,len(strings))+body
        table=b'RDT1'+struct.pack('<I',zlib.crc32(raw))+raw
        title=label+(f' {j+1}' if len(ranges)>1 else '');out.append((title,path,table))
        report[title]=dict(stations=len(keys),runs=len(rr)//13,sunday=dict(sun),length_km=round(path[-1][2]/1000,1),source=pub)
        if label=='Milano' and pub=='CH':report[title]['supplement']='IT EuroCity'
        print(title,report[title],flush=True)
    return len(out)>before


def build(cache,out):
    d=cache/'journey'
    with (d/'network.pickle').open('rb') as f:pos,edges=pickle.load(f)
    stops=set(passenger_stops(cache))
    rail=[Rails(pos,edges,narrow,stops) for narrow in (False,True)]
    sets=[]
    for f in sorted(d.glob('calls-*.json.gz')):
        with gzip.open(f,'rt') as s:sets.append(json.load(s))
    aliases={'Zürich':'Zürich HB','Basel':'Basel SBB','Altstetten':'Zürich Altstetten','Brugg':'Brugg AG',
             'Rheinfelden':'Rheinfelden','Burgdorf':'Burgdorf','Küssnacht':'Küssnacht am Rigi','Rapperswil':'Rapperswil SG',
             'St Gallen':'St. Gallen','Klosters':'Klosters Platz','Genova PP':'Genova Piazza Principe','Nice Ville':'Nice-Ville'}
    def norm(n):return ''.join(ch for ch in display(n).decode('latin1').lower() if ch.isalnum())
    sites=defaultdict(list);names_by_id={}
    for b in sets:
        for k,(x,y,name) in b['stations'].items():
            sites[norm(name)].append((x,y));names_by_id.setdefault(uid(b['publisher'],k),display(name.title() if name.isupper() else name)[:31])
    def control(key):
        p=SITES[key];orig=xy(*p);options=sites[norm(aliases.get(key,key))]
        if options:
            v=min(options,key=lambda a:math.dist(a,orig))
            if math.dist(v,orig)<6500:return lonlat(*v)
        return p
    parts=[];report={};missing={}
    for name,(pub,_) in LINES.items():
        try:
            path=rail[name in NARROW].route([(k,control(k)) for k,_ in controls(name)],TURNBACKS.get(name,()));s=Spine(path)
            for provider in pub.split(','):
                if section(name,provider,s,sets,parts,report):break
            else:missing[name]='no eligible runs'
        except ValueError as e:missing[name]=str(e)
    if missing:raise ValueError(f'Incomplete field timetable: {missing}')
    directory=bytearray();data=bytearray();start=8+len(parts)*DIR.size
    for name,path,t in parts:
        x,y,_=zip(*path);off=start+len(data);data.extend(records('<iif',path));at=start+len(data)
        packed=zlib.compress(t,9);data.extend(packed)
        directory.extend(DIR.pack(display(name),min(x),min(y),max(x),max(y),off,len(path),at,len(packed),len(t)))
    idx=start+len(data);data+=records('<I32s',sorted(names_by_id.items()))
    raw=struct.pack('<4sHH',b'JNY1',len(parts),DIR.size)+directory+data+struct.pack('<4sII',b'STN1',idx,len(names_by_id))
    dst=b'ZLB1'+struct.pack('<I',len(raw))+zlib.compress(raw,9)
    out.write_bytes(dst);print(len(dst),'flash bytes;',len(raw),'PSRAM bytes; missing:',missing,flush=True)
    (d/'field-services.json').write_text(json.dumps(dict(lines=report,missing=missing,bytes=len(dst),raw=len(raw)),ensure_ascii=False,indent=2)+'\n')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('cache',type=Path);p.add_argument('output',type=Path)
    a=p.parse_args();build(a.cache,a.output)
