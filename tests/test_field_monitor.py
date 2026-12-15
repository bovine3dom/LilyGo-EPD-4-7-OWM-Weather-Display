# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import unittest
from unittest.mock import patch, Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/field_atlas"))
import tunnel_guard as tg
from get_power_trace import get
from trial_report import parse, deltas, render
from contextlib import redirect_stdout
from io import StringIO
from power_report import Row, battery_runs, comparisons, last_trace, report, wake_samples

PID = 223
def listeners(port=4000, other=False):
    return "".join(f'LISTEN 0 128 127.0.0.1:{p} 0.0.0.0:* users:(("sshd-session",pid={pid},fd=10))\n'
                   for p,pid in [(2222,PID), (port,PID+int(other))])

def transport(rx, ack, pid=PID):
    return f'ESTAB 0 0 10.1.1.1:22 10.2.2.2:35501 users:(("sshd-session",pid={pid},fd=7))\n  cubic lastrcv:{rx} lastack:{ack} retrans:1/5\n'

class Guard(unittest.TestCase):
    def test_owner(self):
        self.assertEqual(tg.owner(listeners()),PID)
        for v in (listeners(other=True),listeners(4010),listeners()+listeners(5000),listeners().replace("127.0.0.1","0.0.0.0")):
            self.assertIsNone(tg.owner(v))
        self.assertFalse(tg.stalled(transport(200000,120),PID))
        self.assertFalse(tg.stalled(transport(500000,600000,313),PID))
        self.assertTrue(tg.stalled(transport(250000,200000),PID))

    def test_release(self):
        def attempt(previous, ack, alive):
            stop=Mock()
            def info(*args,owners=False):return listeners() if "-Htlpn" in args else transport(300000,ack)
            with (patch.object(tg,"inspect",return_value=PID),patch.object(tg,"ss",side_effect=info),
                  patch.object(tg,"is_forward_only",return_value=True),patch.object(tg,"greeting",return_value=alive),
                  patch.object(tg.os,"pidfd_open",return_value=123),patch.object(tg.os,"close"),
                  patch.object(tg.signal,"pidfd_send_signal",stop)):
                result=tg.check(previous, True)
            return result, stop.call_count
        self.assertEqual(attempt(None,300000,False),(PID,0))
        self.assertEqual(attempt(PID,1000,False),(None,0))
        self.assertEqual(attempt(PID,300000,True),(None,0))
        self.assertEqual(attempt(PID,300000,False),(None,1))
        self.assertEqual(attempt(PID+1,300000,False),(PID,0))

class Power(unittest.TestCase):
    def sample(self,t,p=2,amps=-110,usb=0):return Row(t,0,0,0,0,0,4000,amps,amps,800,usb,int(p!=3),1,0,0,7,0,p)
    def test_report(self):
        rows=[self.sample(i*5000,p,-80 if p==3 else -110) for i in range(54) for p in (2+i//18,)]
        groups, bench, skipped, _=report(rows)
        self.assertAlmostEqual(bench[0,2].mean()-bench[0,3].mean(),120)
        self.assertEqual(len(bench),3)
        self.assertGreater(min(x.seconds for x in bench.values()),30)
        self.assertEqual(report([self.sample(0),self.sample(5000,usb=1)])[0],{})
        self.assertEqual(report([self.sample(0),self.sample(15000)])[0],{})
        a,b=self.sample(0)._replace(event=1), self.sample(900000)._replace(event=2,remaining=797)
        self.assertEqual(report([a,b])[3],[(900,12)])
    def test_repeated_supply_comparisons(self):
        def run(start, off):
            return [self.sample(start+i*5000,2+i//18,off if 18<=i<36 else -90) for i in range(54)]
        first, second = run(0, -85), run(300000, -70)
        gap = self.sample(275000, p=0, usb=1)
        self.assertEqual(list(comparisons(first[:36]+[gap]+second[18:])), [])
        trials = list(comparisons(first+[gap]+second))
        self.assertEqual([start for start, _, _ in trials], [0, 300000])
        self.assertEqual([[p.mas/p.seconds for p in group] for _, _, group in trials],
                         [[90, 85, 90], [90, 70, 90]])
    def test_single_step_sleep(self):
        a = self.sample(0xffffffff - 999)._replace(event=1, remaining=1499)
        b = self.sample(1075294, amps=-5)._replace(event=2, remaining=1498)
        self.assertEqual(report([a, b])[3], [])
        self.assertEqual(list(wake_samples([a, b])), [
            "Wake after 1076.3 s: gauge drop 1 mAh, current -5 mA, rolling average -5 mA."])
        self.assertEqual(list(wake_samples([a, b._replace(usb=1)])), [])
        self.assertEqual(list(wake_samples([a, b._replace(usb=-1)])), [])
        self.assertEqual(list(wake_samples([a, b._replace(ma=-32768, avg=-32768, remaining=-1)])), [])
        self.assertEqual(list(wake_samples([a, self.sample(0), b])), [])

    def test_endurance_returns_to_live_map(self):
        def point(t, **changes):
            return self.sample(t & 0xffffffff, 0)._replace(**changes)
        # Timed naps, wraparound, then a different view running continuously.
        rows = [point(i*60000, view=11, gps=i%2, remaining=900-i, frames=i*3) for i in range(-5, 6)]
        rows += [point(305000+i*5000, view=2, remaining=895-i) for i in range(3)]
        rows += [point(320000, usb=1), point(325000, view=2), point(400000, view=2)]
        runs = list(battery_runs(rows))
        self.assertEqual([r['view'] for r in runs], ['endurance', 'terrain', 'terrain', 'terrain'])
        self.assertEqual((runs[0]['seconds'], runs[0]['gps_samples'], runs[0]['mean_mA'], runs[0]['frames']),
                         (600, 6, 60, 30))
        self.assertEqual(runs[1]['seconds'], 10)
        self.assertIsNone(runs[1]['mean_mA'])
        self.assertEqual(list(battery_runs([])), [])
        self.assertEqual(list(battery_runs([point(1, event=1), point(2, remaining=-1)])), [])

    def test_data_only_export(self):
        r=self.sample(0);reply=("PWR1 begin boot=12345678 count=1\nPWR1 "+",".join(map(str,r))+"\nPWR1 end\n").encode()
        from unittest.mock import MagicMock
        sock=MagicMock()
        sock.__enter__.return_value=sock;sock.recv.side_effect=[b"\xff",reply]
        with patch("get_power_trace.socket.create_connection", return_value=sock):
            self.assertEqual(last_trace(get(4000).splitlines()),("12345678",[r]))
        sock.sendall.assert_called_once_with(b"b")
        sock.reset_mock();sock.recv.side_effect=[b""]
        with patch("get_power_trace.socket.create_connection", return_value=sock), self.assertRaises(ValueError):
            get(4000)
        sock.sendall.assert_not_called()
    def test_saved_tests(self):
        def step(i,name,mw,more='',sealed=1,skip=0):
            return f'BT2 step={i} load={name} sealed={sealed} skip={skip} ms=35000 uWms={mw*35000000} frames=8 paints=4 bases=0 draw_ms=0 clears=0 reads4k=0 fixes=0 '+more
        head="BT2 begin id=ab1092ef version=1 steps=8 closed=0"
        rows=[head,step(1,"Parked",300),step(2,"GPS + radio rail",340,"sx=0"),step(3,"LoRa RX + GPS rail",365,"sx=0"),
              step(4,"GPS + radio rail",350,"sx=0"),step(5,"Parked",310),step(6,"Near / 2 Hz",350),
              "BT2 sample=6,5000,4050,-103,57",step(7,"Near / 10 Hz",250,sealed=0),"BT2 end"]
        nap="BT2 nap_checkpoint id=ab1092ef boot=65934523 ms=600050 before_mAh=1100 latest_mAh=1099"
        sleep="BT2 sleep id=10345abe ms=5400410 before_mAh=1000 after_mAh=994"
        self.assertIsNone(parse(rows[:-1]+['BT2 end rows=7 samples=0'])[0])
        rows[-1]='BT2 end rows=7 samples=1'
        s,n,z=parse(rows+[nap,sleep]+[head,rows[2]]) # interrupted last export keeps prior complete snapshot
        self.assertEqual((len(s.stages),s.stages[5].samples,n[1],z[1]),(7,1,600050,5400410))
        pairs={(a,b):v for a,b,v,_ in deltas(s.stages)}
        self.assertAlmostEqual(pairs['LoRa RX + GPS rail','GPS + radio rail'],20)
        self.assertNotIn(('Near / 10 Hz','Near / 2 Hz'),pairs)
        for i in (1,3):s.stages[i].v['sx']=-707
        self.assertNotIn(('LoRa RX + GPS rail','GPS + radio rail'),{(a,b) for a,b,_,_ in deltas(s.stages)})
        with redirect_stdout(StringIO()) as out:render(rows+[nap,sleep])
        for token in ('6/8','partial','4.0 mA','End of sleep unverified'):self.assertIn(token,out.getvalue())
        # Preserve durable logs with a fresh empty ride trace after reboot, also for sleep-only tests.
        from unittest.mock import MagicMock
        tail="PWR1 begin boot=000031cd count=0\nPWR1 end\n"
        for text in ("\n".join(rows+[nap,sleep])+"\n",nap+"\n",sleep+"\n","ECO1 state=usb naps=3\n","SDPINS state=complete samples=16 expected=16\n",""):
            sock=MagicMock();sock.__enter__.return_value=sock;sock.recv.side_effect=[b"\xff",b"unrelated serial noise\n"+text.encode(),tail.encode()]
            with patch("get_power_trace.socket.create_connection", return_value=sock):
                self.assertEqual(get(4000),text+tail)
    def test_dump(self):
        r=self.sample(0)
        lines=["PWR1 begin boot=12345678 count=1","PWR1 "+",".join(map(str,r)),"PWR1 end"]
        self.assertEqual(last_trace(lines+lines[:2]),("12345678",[r]))
        self.assertIsNone(last_trace(lines[:1]+["PWR1 end"]))

if __name__=="__main__":unittest.main()
