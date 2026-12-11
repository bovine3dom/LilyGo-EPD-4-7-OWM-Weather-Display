# SPDX-License-Identifier: GPL-3.0-only
"""Offline service inference. Keep station observations and estimated passage times separate."""
from dataclasses import dataclass
from datetime import datetime
from statistics import median
from zoneinfo import ZoneInfo

EARLY, LATE = -8*60, 45*60   # search priors in seconds; outside them the correct answer can be unknown

@dataclass(frozen=True)
class Event:
    station: int
    kind: str  # arrival or departure, measured by the user/device
    utc: int

@dataclass(frozen=True)
class Position:
    metres: int    # distance along the corridor from Zürich HB, at a real fix
    direction: int # +1 or -1
    utc: int


def fit_events(calls, base, events):
    prev=(-1,0);residuals=[]
    for ev in events:
        field={'arrival':1,'departure':2}[ev.kind]
        indices=[i for i,c in enumerate(calls) if c[0]==ev.station and (i,field)>prev and not (c[3]&3)]
        if not indices:return None
        i=indices[0];prev=(i,field);residuals.append(ev.utc-base-calls[i][field])
    if any(x<EARLY or x>LATE for x in residuals):return None
    if residuals:
        tolerance=120+min(120,(events[-1].utc-events[0].utc)/30)
        if max(residuals)-min(residuals)>tolerance:return None
    return residuals


def near_position(calls,chain,base,p):
    for a,b in zip(calls,calls[1:]):
        s,e=chain[a[0]],chain[b[0]]
        if (not p.direction or (e-s)*p.direction>0) and min(s,e)-250<=p.metres<=max(s,e)+250:
            # Deliberately use a time bracket: the timetable gives no speed profile within a leg.
            if base+a[1]+EARLY<=p.utc<=base+b[2]+LATE:return True
    return False


def passage(calls,chain,base,p,last_station):
    """Scheduled time at a real fix; use track distance and exclude platform dwell."""
    if any(abs(p.metres-chain[k])<=315 for k,_,_,_ in calls):return None
    start=next(i for i,c in enumerate(calls) if c[0]==last_station)
    for a,b in zip(calls[start:],calls[start+1:]):
        s,e=chain[a[0]],chain[b[0]]
        if (a[3]|b[3])&1 or (p.direction and (e-s)*p.direction<=0) or b[1]<=a[2]:continue
        if min(s,e)<p.metres<max(s,e):
            left=base+a[2]; right=base+b[1]
            expected=left+int((right-left)*(p.metres-s)/(e-s)+0.5)
            return dict(estimated_delay_s=p.utc-expected,estimated_passage_utc=expected,
                        between_stops_bounds_s=[p.utc-right,p.utc-left],toward=b[0])
    return None


def _infer(books,events,position):
    if any(e.kind not in ('arrival','departure') for e in events) or any(b.utc<=a.utc for a,b in zip(events,events[1:])):raise ValueError('ordered real station events required')
    events=events[-8:];count=0;winner=None;distinct=len({e.station for e in events});books=list(books)
    if not events and position is None:return dict(state='searching',candidates=0,distinct_stations=0)
    now=position.utc if position else events[-1].utc
    civil=datetime.fromtimestamp(now,ZoneInfo('Europe/Zurich')).date().isoformat()
    ranges=[d['meta'] for d,_ in books if 'last' in d.get('meta',{})]
    if ranges and not any(m['first']<=civil<=m['last'] for m in ranges):
        return dict(state='schedule unavailable',candidates=0,distinct_stations=distinct)
    for data,allowed in books:
        for t,r in data['runs'].items():
            mask=r['mask']&allowed
            while mask:
                bit=mask&-mask;mask-=bit;i=bit.bit_length()-1;base=data['days'][i];calls=r['calls']
                if events and (events[0].utc<base+calls[0][1]+EARLY or events[-1].utc>base+calls[-1][2]+LATE):continue
                if position and not near_position(calls,data['chains'],base,position):continue
                delta=fit_events(calls,base,events)
                if delta is not None:
                    count+=1
                    if count==1:winner=(data,t,i,delta)
    answer=dict(state='searching' if not count or distinct<2 else 'ambiguous',candidates=count,distinct_stations=distinct)
    if count==1 and distinct>=2:
        data,t,i,delta=winner;r=data['runs'][t]
        service_date=datetime.fromtimestamp(data['days'][i]+43200,ZoneInfo('Europe/Zurich')).date()
        answer.update(state='matched',trip=t,day_index=i,service_date=str(service_date),edition=data.get('meta',{}).get('source_sha256'),
                      line=r['line'],number=r['number'],head=r['head'],last_event=events[-1].kind,station=events[-1].station,
                      at_utc=events[-1].utc,delay_s=delta[-1],median_event_delay_s=median(delta))
        if position and position.utc>=events[-1].utc:
            estimate=passage(r['calls'],data['chains'],data['days'][i],position,events[-1].station)
            if estimate is not None:answer.update(estimate)
    return answer


def infer(data,events,position=None):
    return _infer([(data,(1<<len(data['days']))-1)],events,position)


def infer_editions(books,events,position=None):
    """Combine corridor editions across midnight. Use one authoritative feed per service day."""
    owners={};zone=ZoneInfo('Europe/Zurich')
    for j,d in enumerate(books):
        m=d['meta'];lo,hi=m['feed_span'];rank=(m['feed'],m['first'])
        for i,base in enumerate(d['days']):
            service=datetime.fromtimestamp(base+43200,zone).strftime('%Y%m%d')
            if lo<=service<=hi and (base not in owners or rank>owners[base][0]):owners[base]=(rank,j,i)
    masks=[0]*len(books)
    for _,j,i in owners.values():masks[j]|=1<<i
    return _infer(zip(books,masks),events,position)


def example_train(data):
    def desired(r):return r['line'] in ('IR35','IC3') and r['mask']&2 and len(r['calls'])>=3 and r['calls'][0][0]==8503000 and r['calls'][-1][0]==8509000
    return sorted(((t,r) for t,r in data['runs'].items() if desired(r)),key=lambda v:(v[1]['line']!='IR35',abs(v[1]['calls'][0][2]-10*3600),v[0]))


def example(data,day):
    """Use a real timetable and a synthetic three-minute-late ride. Never use a passenger trace."""
    tz=ZoneInfo('Europe/Zurich');base=data['days'][1];chain=data['chains'];names=data['names']
    choices=example_train(data)
    if not choices:return dict(scenario='No end-to-end IR35/IC3 in this window')
    _,train=choices[0];history=[];steps=[]
    for k,_,dep,flag in train['calls']:
        if flag:continue
        utc=base+dep+180;history.append(Event(k,'departure',utc));res=infer(data,history,Position(chain[k],1,utc))
        steps.append(dict(station=names[k],published=datetime.fromtimestamp(base+dep,tz).strftime('%H:%M:%S'),
                          observed=datetime.fromtimestamp(utc,tz).strftime('%H:%M:%S'),state=res['state'],candidates=res['candidates'],delay_s=res.get('delay_s')))
        if len(steps)>=4:break
    return dict(scenario='Synthetic measured departures 180 s late',service_day=str(day),line=train['line'],number=train['number'],steps=steps)
