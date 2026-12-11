# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from rail_shadows import compatible,portals,replay,report,Shadow,SURFACE,TUNNEL

def line(t,n=17,cn=6,q=0,g=3,groups='03',ms=None):
    return t,'RF ms=%d listed=%d cn=%d ge25=%d groups=%s q=%d' % (t*1000 if ms is None else ms,n,cn,g,groups,q)
def path(a,b):return [(0,a,SURFACE),(a,b,TUNNEL),(b,155,SURFACE)]

class ShadowTest(unittest.TestCase):
    def feed(self,seq):return replay(seq,path(25,70),0)
    def test_paired_fade_with_no_position(self):
        rows=[line(t) if t<25 or t>=70 else line(t,cn=1,g=1) for t in range(0,91,5)]
        c,ev,open_end=self.feed(rows)
        self.assertEqual(ev,[Shadow((20,25),(65,70))]);self.assertIsNone(open_end)
        self.assertEqual(c[TUNNEL]['zero listed'],0);self.assertEqual(c[TUNNEL]['two or fewer signals'],9)
        self.assertEqual(c[SURFACE]['measured fix'],0)
        self.assertEqual(compatible(ev[0],list(portals(path(26,72))),3),[(26,72)])
        self.assertFalse(compatible(ev[0],[(24,100)],3))
        self.assertFalse(list(portals([(0,20,'unknown'),(20,40,TUNNEL),(40,120,SURFACE)])))
    def test_gaps_and_open_ends(self):
        cold=[line(t,cn=0,g=0) for t in range(0,46,5)]; open_=[line(t) for t in range(50,81,5)]
        self.assertFalse(self.feed(cold+open_)[1]);self.assertFalse(self.feed(cold)[2])
        good=[line(t) for t in range(0,21,5)]; weak=[line(t,cn=1,g=0) for t in range(25,56,5)]
        self.assertEqual(self.feed(good+weak)[2],(20,25));self.assertFalse(self.feed(good+weak[:2]+open_)[1])
        for gap in [[line(60,groups='00')],[(58,'GNSS supply requested=0 observed=0')],[(58,'POWER light sleep boot=123')],
                    [line(60,cn=0,g=0,ms=1)],[(60,'RF ms=invalid')],[(60,'GPS source=Walensee replay')],[]]:
            finish=[line(t) for t in range(65 if gap else 85,111,5)]
            self.assertFalse(self.feed(good+weak+gap+finish)[1])
    def test_buffered_uart_and_clock_wrap(self):
        # The host delivers two reports together and its oscillator differs by 200 ppm.
        # Three consecutive five-second reports span exactly ten seconds on the badge.
        rows=[]
        for t in range(0,71,5):
            ms=(2**32-8000+t*1000)&0xffffffff
            stamp=1000+(40 if t==35 else t)*.9998
            rows.append((stamp,line(t,ms=ms,**({'cn':1,'g':0} if 15<=t<60 else {}))[1]))
        self.assertEqual(self.feed(rows)[1],[Shadow((1010,1015),(1055,1060))])
        # A long host/UTC discontinuity or missing sensor reports still breaks the event.
        self.assertFalse(self.feed([(w+(60 if i>=7 else 0),s) for i,(w,s) in enumerate(rows)])[1])
        self.assertFalse(self.feed(rows[:6]+rows[9:])[1])

    def test_positive_fix_and_missing_signals(self):
        def state(**kw):return report(dict(t.split('=') for t in line(0,**kw)[1].split()[1:]))
        self.assertEqual(state(n=0,cn=0,g=0),'weak');self.assertEqual(state(cn=1,g=0,q=1),'middle')
        self.assertEqual(state(cn=-1,g=-1),'unknown');self.assertEqual(state(cn=0,g=0,groups='00'),'unknown')
        self.assertEqual(state(cn=1,g=1,q=6),'weak')
if __name__=='__main__':unittest.main()
