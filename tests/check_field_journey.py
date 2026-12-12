# SPDX-License-Identifier: GPL-3.0-only
"""Compare field timetable calls with the cached, dated GTFS extractions."""
from collections import Counter,defaultdict
from datetime import date
import gzip
import json
from pathlib import Path
import struct
import sys
import zlib
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/ridebook'))
from field_book import DIR,MILANO_IDS,uid
from field_services import DATES
from national import display


MILA,GENO,VENT,NICE='MILANO CENTRALE','GENOVA PIAZZA PRINCIPE','VENTIMIGLIA','NICE-VILLE'

def visit(seq,places):
    calls=[]
    for name,arr,dep in seq:
        if ('VENTIMIGLIA' if name=='VINTIMILLE' else name)==places[len(calls)]:
            calls.append((arr,dep))
            if len(calls)==len(places):return tuple(calls)


# Public station IDs for the Saturday rides. The closed pair can be part of a longer train.
SATURDAY={b'Rigi':(8505004,8505000),b'Engelberg':(8505000,8508399),display('Brünig'):(8505000,8507492),
          b'Thunersee':(8507492,8507000)}
def leg_calls(calls,pair):
    ends=[i for i,c in enumerate(calls) if c and c[0] in pair]
    for i,j in zip(ends,ends[1:]):
        if calls[i][0]!=calls[j][0]:yield tuple(calls[i:j+1])


def check(directory,pack):
    providers=json.loads((directory/'field-services.json').read_text())['lines']
    src=defaultdict(lambda:defaultdict(list));direct=set();covered=set()
    border=defaultdict(int);packed_border=defaultdict(int);partials=[]
    saturday=1<<DATES.index(date(2026,12,12));expected=defaultdict(Counter);packed=defaultdict(Counter)
    riviera=set();french=set();east=set();west=defaultdict(set);packed_french=set()
    for f in sorted(directory.glob('calls-*.json.gz')):
        with gzip.open(f) as stream:a=json.load(stream)
        pub=a['publisher'];ids={k:uid(pub,k) for k in a['stations']}
        for name,mask,seq in a['trips']:
            key=display(name)[:31];calls=[(ids[v[0]],*v[1:]) if v else None for v in seq]
            for i,c in enumerate(calls):
                if c:src[pub][key,c].append((calls,i,mask))
            if pub=='CH' and mask&saturday:
                for section,pair in SATURDAY.items():
                    expected[section].update((key,leg) for leg in leg_calls(calls,pair))
            if mask&16 and pub in ('IT','FR'):
                seq_times=((a['stations'][c[0]][2].upper(),c[1],c[2]) for c in seq if c)
                legs=visit(seq_times,(MILA,GENO,VENT) if pub=='IT' else (VENT,NICE))
                if legs:(riviera if pub=='IT' else french).add((key,*legs))
            if pub=='IT' and name.startswith('EC '):
                names=[a['stations'][c[0]][2].upper() if c else '' for c in seq]
                if 'CHIASSO' in names and 'MILANO CENTRALE' in names:
                    lo,hi=sorted([names.index('CHIASSO'),names.index('MILANO CENTRALE')])
                    complete=tuple((int(MILANO_IDS[c[0]]),*c[1:]) for c in seq[lo:hi+1])
                    border[key,complete]|=mask
            if pub=='IT' and mask&16:
                dep=None
                for v in seq:
                    if not v:continue
                    place=a['stations'][v[0]][2].upper()
                    if place=='GENOVA PIAZZA PRINCIPE':dep=v[2]
                    if place=='VENTIMIGLIA' and dep is not None:direct.add((key,dep,v[1]))
    raw=zlib.decompress(pack.read_bytes()[8:]);lines=struct.unpack_from('<H',raw,4)[0];dated=0
    for i in range(lines):
        t,*_,off,n,_=DIR.unpack_from(raw,8+i*DIR.size);name=t.split(b'\0')[0]
        pub=next(v['source'] for k,v in providers.items() if display(k)==name)
        b=zlib.decompress(raw[off:off+n]);nd,ns,nr,nc,nz=struct.unpack_from('<5H',b,24)
        sa=34+8*nd;ra=sa+18*ns;pa=ra+13*nr;st=b[-nz:]
        assert [d for _,d in struct.iter_unpack('<II',b[34:sa])]==[int(d.strftime('%Y%m%d')) for d in DATES]
        def txt(j):return st[j:st.index(0,j)]
        stops=[(struct.unpack_from('<I',b,sa+18*k)[0],txt(struct.unpack_from('<H',b,sa+18*k+16)[0])) for k in range(ns)]
        for j in range(nr):
            mask,base,ptr,nm,count=struct.unpack_from('<IIHHB',b,ra+j*13);key=txt(nm)
            calls=[];named=[];dep=None
            for k in range(ptr,ptr+count):
                ix,f,a,d=struct.unpack_from('<BBHH',b,pa+6*k);sid,sname=stops[ix];calls.append((sid,base+a,base+d,f))
                if mask&16 and name in (b'Giovi',b'Ponente',b'Cote dAzur'):named.append((sname.decode('latin1').upper(),base+a,base+d))
                if name==b'Ponente' and mask&16:
                    if sname.upper()==b'GENOVA PIAZZA PRINCIPE':dep=base+d
                    if dep is not None and sname.upper()==b'VENTIMIGLIA':covered.add((key,dep,base+a))
            if name in SATURDAY and mask&saturday:
                packed[name].update((key,leg) for leg in leg_calls(calls,SATURDAY[name]))
            if named:
                legs=visit(named,{b'Giovi':(MILA,GENO),b'Ponente':(GENO,VENT),b'Cote dAzur':(VENT,NICE)}[name])
                if legs and name==b'Giovi':east.add((key,*legs))
                if legs and name==b'Ponente':west[key,legs[0]].add(legs[1])
                if legs and name==b'Cote dAzur':packed_french.add((key,*legs))
            allowed=0
            for real,at,days in src[pub][key,calls[0]]:
                if real[at:at+count]==calls:allowed|=days
            if name==b'Milano' and key.startswith(b'EC '):
                full=key,tuple(calls)
                if full in border:
                    assert not packed_border[full]&mask,('duplicate',key,mask)
                    packed_border[full]|=mask;allowed|=border[full]
                else:partials.append((key,mask,calls))
            assert not mask&~allowed,(name,key,mask,allowed)
            dated+=mask.bit_count()
    for section,(start,end) in SATURDAY.items():
        wanted,got=expected[section],packed[section];assert wanted==got,(section,wanted-got,got-wanted)
        directions=Counter()
        for (_,calls),count in got.items():directions[calls[0][0]]+=count
        assert directions[start] and directions[end]
        print(f'Saturday {section.decode("latin1")}: all {directions[start]} outward and {directions[end]} return trains match the source, call for call.')
    joined={(key,start,genova,end) for key,start,genova in east for end in west[key,genova]}
    assert riviera and riviera<=joined,'Missing a Milano–Genova–Ventimiglia through service'
    assert french and french==packed_french,'Missing a Ventimiglia–Nice through service'
    print(f'Sunday through services: {len(riviera)} Milano–Genova–Ventimiglia; {len(french)} Ventimiglia–Nice-Ville.')
    assert border and all(mask&~packed_border[k]==0 for k,mask in border.items()),'Missing dated Chiasso–Milano EuroCity calls'
    for key,mask,calls in partials:
        for (train,seq),days in border.items():
            if key!=train or not days&mask or len(calls)>=len(seq):continue
            for j in range(len(seq)-len(calls)+1):
                assert not all(a[0]==b[0] and (a[1]==b[1] or a[2]==b[2]) for a,b in zip(calls,seq[j:])),('duplicate short EuroCity',key,mask)
    south=sum(bool(mask&16) and seq[0][0]==8505307 for (_,seq),mask in border.items())
    north=sum(bool(mask&16) and seq[-1][0]==8505307 for (_,seq),mask in border.items())
    assert south and north
    print(f'Chiasso–Milano Centrale: all {sum(m.bit_count() for m in border.values())} source EuroCity run/dates; Sunday: {south} southbound and {north} northbound.')
    print(f'{lines} field tables; {dated} run/dates agree with contiguous original calls, times and flags.')
    print('Sunday Genova Piazza Principe -> Ventimiglia:',len(covered),'of',len(direct),'published through trains.')
    def h(t):return f'{t//3600:02}:{t//60%60:02}'
    for num,d,a in sorted(covered,key=lambda x:x[1]):print(num.decode('latin1'),h(d),h(a))
    if direct-covered:print('Missing through:',sorted(direct-covered))
    assert direct and covered==direct, 'Every published through train must include the Sanremo tunnel.'

if __name__=='__main__':check(Path(sys.argv[1]),Path(sys.argv[2]))
