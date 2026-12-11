# SPDX-License-Identifier: GPL-3.0-only
import io
import sys
import unittest
from datetime import date
from pathlib import Path
from zipfile import ZipFile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from clip import calendar, day_zero, split_calls, seconds
from bundle import call_flags
from match import Event, Position, infer, infer_editions

class RideBook(unittest.TestCase):
    def test_call_evidence(self):
        for pk,dr,expect in [(0,0,0),(0,1,0),(1,0,0),(1,1,2),(2,2,4),(1,3,4),(3,0,4)]:
            self.assertEqual(call_flags(pk,dr,0),expect)
            self.assertEqual(call_flags(pk,dr,1),expect|1)

    def test_calendar_exceptions(self):
        tmp=io.BytesIO()
        with ZipFile(tmp,'w') as z:
            z.writestr('calendar.txt','service_id,monday,tuesday,wednesday,thursday,friday,saturday,sunday,start_date,end_date\na,1,1,1,1,1,0,0,20260101,20261231\n')
            z.writestr('calendar_dates.txt','service_id,date,exception_type\na,20261210,2\nb,20261210,1\n')
        with ZipFile(tmp) as z:
            self.assertEqual(calendar(z,[date(2026,12,i) for i in (9,10,11,12)]),{'a':5,'b':2})
        self.assertEqual(seconds('25:07:04'),90424)
        self.assertEqual(day_zero(date(2026,3,29))-day_zero(date(2026,3,28)),23*3600)
        self.assertEqual(day_zero(date(2026,10,25))-day_zero(date(2026,10,24)),25*3600)

    def test_outside_calls_and_reversal(self):
        p={str(i):{'metres':1000*i} for i in (1,2,3)}
        r=[(i,(str(k),100*i,100*i+3,0,0,0) if k else None) for i,k in enumerate([1,2,3,2,0,1,3])]
        self.assertEqual([[x[0] for x in a] for a in split_calls(r[::-1],p)],[['1','2','3'],['3','2'],['1','3']])

    def data(self):
        t=day_zero(date(2026,12,10))
        runs={'x':dict(mask=2,line='IR',number='41',head='C',calls=[(11,900,930,0),(22,1500,1560,0),(33,2400,2400,0)]),
              'y':dict(mask=2,line='IC',number='7',head='C',calls=[(11,1200,1200,0),(33,2400,2400,0)])}
        return t,dict(days=[t-86400,t],chains={11:0,22:8000,33:20000},runs=runs)

    def test_stop_pattern_and_signed_delay(self):
        t,d=self.data();e=[Event(11,'departure',t+1110)]
        self.assertEqual(infer(d,e)['state'],'searching')
        # Arrival and departure at one platform count as a single stop.
        self.assertEqual(infer(d,[Event(22,'arrival',t+1680),Event(22,'departure',t+1740)])['state'],'searching')
        e.append(Event(22,'arrival',t+1680));res=infer(d,e,Position(8000,0,t+1680))
        self.assertEqual((res['state'],res['number'],res['last_event'],res['delay_s']),('matched','41','arrival',180))
        e=[Event(11,'departure',t+870),Event(22,'departure',t+1500)]
        self.assertEqual(infer(d,e)['delay_s'],-60)
        mid=infer(d,e,Position(14000,1,t+2100));self.assertEqual(mid['between_stops_bounds_s'],[-300,540])
        self.assertEqual((mid['estimated_passage_utc'],mid['estimated_delay_s'],mid['delay_s']),(t+1980,120,-60))
        held=infer(d,e,Position(14000,0,t+2220));self.assertEqual((held['estimated_delay_s'],held['delay_s']),(240,-60))
        for p in (Position(8100,1,t+2100),Position(14000,-1,t+2100)):
            self.assertNotIn('estimated_delay_s',infer(d,e,p))
        self.assertEqual(infer(d,[],Position(6600,-1,t+1400))['candidates'],0)
        self.assertNotIn('delay_s',infer(d,[],Position(6600,1,t+1400)))

    def test_shifted_indistinguishable_trains(self):
        t,d=self.data();r=d['runs']['x'];d['runs']['z']={**r,'number':'43','calls':[(k,a+600,b+600,f) for k,a,b,f in r['calls']]}
        e=[Event(11,'departure',t+1530),Event(22,'departure',t+2160)]
        res=infer(d,e);self.assertEqual((res['state'],res['candidates']),('ambiguous',2));self.assertNotIn('delay_s',res)
        self.assertEqual(infer(d,[Event(11,'departure',t+7000),Event(22,'departure',t+7630)])['candidates'],0)

    def test_edition_change_and_overlapping_packs(self):
        _,data=self.data();d=day_zero(date(2026,12,13));r=data['runs']['x']
        old=dict(data,days=[d-86400],meta=dict(feed_span=['20251214','20261212'],feed='20261209',first='2026-12-10'),
                 runs={'t00000':{**r,'number':'old','mask':1,'calls':[(k,86400+a,86400+b,f) for k,a,b,f in r['calls']]}})
        new=dict(data,days=[d-86400,d],meta=dict(feed_span=['20261213','20271211'],feed='20261209',first='2026-12-13'),
                 runs={'t00000':{**r,'number':'new','mask':2}})
        e=[Event(11,'departure',d+960),Event(22,'departure',d+1590)]
        result=infer_editions([old,new,new],e)
        self.assertEqual((result['state'],result['candidates']),('ambiguous',2))
        new['runs']={};result=infer_editions([old,new],e)
        self.assertEqual((result['number'],result['service_date'],result['delay_s']),('old','2026-12-12',30))

    def test_expired_pack_still_keeps_overnight_calls_for_next_edition(self):
        t,d=self.data();d['meta']=dict(first='2026-12-10',last='2026-12-12')
        # The previous service-day bit exists for overnight trains; it cannot extend the travel window backwards.
        e=[Event(11,'departure',t-86400+930)]
        self.assertEqual(infer(d,e)['state'],'schedule unavailable')

    def test_midnight_and_untimed_calls(self):
        t,d=self.data();r=d['runs']['x'];d['runs']={'x':{**r,'mask':1,'calls':[(k,86400+a,86400+b,f) for k,a,b,f in r['calls']]}}
        e=[Event(11,'departure',t+960),Event(22,'departure',t+1590)]
        self.assertEqual(infer(d,e)['day_index'],0)
        d['runs']['x']['calls'][1]=(22,87900,87960,1)
        self.assertEqual(infer(d,e)['candidates'],0)
        # A time beyond the feed cannot borrow a train from a prior weekday.
        self.assertEqual(infer(d,[Event(11,'departure',t+3*86400+960)])['candidates'],0)

if __name__=='__main__':unittest.main()
