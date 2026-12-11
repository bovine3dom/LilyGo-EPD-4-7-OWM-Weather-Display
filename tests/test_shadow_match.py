# SPDX-License-Identifier: GPL-3.0-only
"""Blind local-clock-independent RF replay on dated Italian and French trains, plus negative controls."""
from math import atan2,degrees
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from shadow_match import Candidate,Clock,ROOT,Shadow,catalogue,field_lines,from_fix,preference,rank,replay

class Scoring(unittest.TestCase):
    def test_evidence(self):
        def c(key,pairs,cover=((0,1000),)):return Candidate((key,),str(key),'test',0,tuple(pairs),cover)
        a,b=Shadow((98,103),(147,154)),Shadow((300,304),(375,380));pairs=[(100,150),(302,376)]
        true,wrong=c(1,pairs),c(2,[(100,150),(302,600)])
        rows=rank([a,b],[wrong,true]);self.assertEqual(rows[0].score.hits,2);self.assertEqual(preference(rows,2),true.key)
        self.assertIsNone(preference(rank([a],[true,wrong]),1));self.assertIsNone(preference(rank([],[true,wrong]),0))
        self.assertIsNone(preference(rank([a,b],[true,c(3,pairs)]),2)) # indistinguishable scheduled trains
        self.assertIsNone(preference(rank([a,b],[true,c(3,[],((0,160),))]),2)) # missing mapping is unknown
        surface=[Shadow((500,505),(530,535)),Shadow((700,705),(730,735))]
        self.assertIsNone(preference(rank([a,b,*surface],[true,wrong]),4)) # too many unexplained fades
        self.assertEqual(rank([a,b],[c(4,[(200,255)])],180)[0].score.hits,1) # one tunnel cannot count twice
        with self.assertRaises(ValueError):rank([a,a],[true])
    def test_portable(self):
        row=dict(id='agency:trip:date:path',label='Test',line='line',measured_delay_s=120,known_utc=[[0,500]],portal_pairs_utc=[[50,60],[220,250]])
        data=dict(format='rail-shadows-1',fix_utc=55,candidates=[row]);fix,cs=catalogue(data)
        self.assertEqual((fix,cs[0].pairs,cs[0].coverage),(55,((170,180),(340,370)),((120,620),)))
        for updates in [dict(measured_delay_s=float('nan')),dict(known_utc=[[0,100]]),dict(portal_pairs_utc=[[200,250],[240,270]])]:
            with self.assertRaises(ValueError):catalogue(dict(data,candidates=[dict(row,**updates)]))
        with self.assertRaises(ValueError):catalogue(dict(data,candidates=[row,row]))
    def test_direction_dwell_and_offsets(self):
        for a,b,c in [(0,1000,2000),(2000,1000,0)]:
            clock=Clock([(a,0,10,0),(b,110,170,0),(c,270,270,0)])
            self.assertEqual(clock.times(b),(110,170));self.assertEqual(clock.times((a+b)/2),(60,60));self.assertEqual(clock.times((b+c)/2),(220,220))
            self.assertEqual(clock.coverage([(0,2000,'tunnel')],120),((120,390),))
        self.assertIsNone(Clock([(0,0,0,0),(1000,90,90,1)]).times(500))

def scenario(lines,section,train,date,leg=0,directed=True):
    # Only the sensor simulator sees the target's name. The matcher sees a GPS fix, bearing and RF reports.
    route=next(l for l in lines if l.path.title==section);k=next(k for k,(_,d) in enumerate(route.days) if d==date);zero=route.days[k][0]
    rid,run=next((i,r) for i,r in enumerate(route.runs) if r[0]>>k&1 and route.text(r[3])==train)
    _,base,first,_,count=run;seq=route.calls[first:first+count]
    clock=Clock([(route.stops[n][1],zero+base+a,zero+base+d,f) for n,f,a,d in seq]);start=clock.calls[leg][0]*clock.dir
    step=(clock.calls[leg+1][0]-clock.calls[leg][0])*clock.dir;chain=start+clock.dir*min(900,abs(step)*.5)
    lon,lat=route.path.point(chain);fix=round(clock.times(chain)[0])+165
    x,y=route.path.point(chain+clock.dir*12);from corridor import xy
    a,b=xy(lon,lat);u,v=xy(x,y);bearing=degrees(atan2(u-a,v-b))%360
    hypotheses=from_fix(lines,fix,lon,lat,bearing=bearing if directed else None)
    target=next(c for c in hypotheses if c.key[:3]==(route.line_id,rid,date))
    windows=[]
    for i,(l,r) in enumerate(target.pairs):
        if l<fix+45 or r-l<38 or windows and l-windows[-1][1]<40:continue
        # Drift and receive-time jitter vary from one bore to the next. Skip every fourth usable bore.
        if i%4==3:continue
        shift=(i*17%27)-13;windows.append((l+shift,r+shift+(i*5%17)-8))
        if len(windows)==5:break
    if not windows:raise AssertionError('No usable tunnels on the fixture')
    reports=[]
    for t in range(int(windows[0][0])-40,int(windows[-1][1])+50,5):
        low=any(l<=t<r for l,r in windows);reports.append((t,'RF ms=%d listed=17 cn=%d ge25=%d groups=03 q=0'%((t-fix)*1000,1 if low else 6,1 if low else 3)))
    _,events,_=replay(reports,[],0);rows=rank(events,hypotheses);best=rows[0].score
    target_row=next(r for r in rows if r.candidate.key==target.key);pref=preference(rows,len(events))
    result=dict(service=train,section=section,after=route.text(route.stops[seq[leg][0]][-1]),bearing_known=directed,synthetic_pairs=len(events),dated_candidates=len(rows),target_pairs=target_row.score.hits,
                max_pairs=best.hits,same_pair_count=sum(r.score.hits==best.hits for r in rows),fully_covered=sum(r.covered==len(events) for r in rows),
                preference=next((r.candidate.label for r in rows if r.candidate.key==pref),None))
    return result

class FieldReplay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):cls.lines=field_lines(ROOT/'travel.bin',ROOT/'swiss.bin')
    def test_riviera(self):
        for section,train,leg,directed,expected in [('Ponente','IC 633',0,True,None),('Ponente','IC 633',1,True,'IC 633'),
                ('Ponente','IC 633',1,False,None),('Cote dAzur','C13 881207',0,True,'C13 881207'),('Cote dAzur','C13 881207',1,True,None)]:
            result=scenario(self.lines,section,train,20261213,leg,directed);print(result,flush=True)
            self.assertGreaterEqual(result['synthetic_pairs'],2);self.assertGreaterEqual(result['dated_candidates'],1 if section=='Ponente' and not leg else 2)
            self.assertEqual(result['target_pairs'],result['max_pairs']);self.assertGreaterEqual(result['target_pairs'],2)
            self.assertEqual(result['preference'],expected)
if __name__=='__main__':unittest.main()
