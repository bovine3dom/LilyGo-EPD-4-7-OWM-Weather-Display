# SPDX-License-Identifier: GPL-3.0-only
import struct
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from nav_health import U32, lines, ride, serial
from test_flight_report import row


def rf(ms,q=0,good=8):return f'RF ms={ms} q={q} listed=10 cn=9 ge25={good} groups=03'
def nav(ms,result='ok'):return f'RXNAV ms={ms} part=gps result={result} ack=1 values=9,0,9,8,2,1'


class Health(unittest.TestCase):
    def test_signal_window_and_counts(self):
        start=U32-11000
        rows=['POWER boot=a',rf(start),rf(start),rf(U32-1000),rf(3999),nav(4000),nav(9500),
              'GNSS baud=9600 gga=10 fix=0 bad=1','GNSS baud=9600 gga=14 fix=0 bad=2',
              rf(33000),rf(43000,6),nav(43002,'layout'),'POWER boot=b',nav(2000),rf(2001,1)]
        r=serial(enumerate(rows));self.assertEqual(r['radio']['samples'],6)
        self.assertEqual(r['longest_observed_four_at_25_without_fix_s'],15)
        self.assertEqual((r['radio_gaps_over_16s'],r['radio']['measured_fix'],r['gga_counter_increases'],r['serial_checksum_error_increases']),(1,1,4,1))
        self.assertEqual(r['survey']['gps'],{'ok':3,'layout':1})
        self.assertEqual(r['four_at_25_without_fix']['survey']['gps'],{'ok':1})

    def test_panel_idle_uses_completed_frames(self):
        def sample(ms,frames,light=0,q=0):return rf(ms,q)+f' frames={frames} light={light}'
        r=serial(enumerate([sample(1000,1),sample(6000,2),sample(11000,2),sample(16000,2),sample(16000,2),
                            sample(21000,2,1),sample(26000,2),sample(55000,2),sample(59000,2,0,1),
                            'POWER boot=b',sample(6000,2)]))
        self.assertEqual(r['unchanged_panel_light_off_no_fix_s'],10)
        self.assertIsNone(serial(enumerate([rf(1),rf(5001)]))['unchanged_panel_light_off_no_fix_s'])

    def test_receiver_clock_and_solution_vs_nmea(self):
        def orbit(ms,clock,state):return f'RXNAV ms={ms} rx_ms={clock} part=orbits result=ok ack=1 values={state},32,22,0,0,0'
        r=serial(enumerate(['POWER boot=a',rf(1000),orbit(1001,U32-1000,1),orbit(3001,999,1),
                            rf(12000),orbit(12001,250,6),orbit(18501,6750,7),
                            'POWER boot=b',orbit(101,10,1),rf(5000,6),orbit(5005,U32,2)]))
        self.assertEqual(r['position_states'],{1:3,2:1,6:1,7:1})
        self.assertEqual(r['position_states_by_nearby_gga_quality'],{0:{1:2,6:1},6:{2:1}})
        c=r['receiver_uptime'];self.assertEqual((c['short_pairs'],c['observed_drops']),(3,1))
        self.assertEqual(c['first'],dict(badge_ms=1001,receiver_ms=U32-1000))
        self.assertEqual(c['last'],dict(badge_ms=101,receiver_ms=10));self.assertEqual(r['radio']['receiver_estimate'],1)

    def test_rotated_records_and_time_bounds(self):
        def record(sec,b):return struct.pack('<QH',1000*sec,len(b))+b
        with tempfile.TemporaryDirectory() as d:
            a,b=(Path(d)/k for k in ('serial.log.1','serial.log'))
            a.write_bytes(b'LGS1'+record(1,b'private line\n')+record(2,b'RF ms='))
            b.write_bytes(b'LGS1'+record(3,b'25 q=0\r\n')+record(4,b'late\n')+record(5,b'torn')[:-1])
            self.assertEqual(list(lines([a,b],2,3)),[(3,'RF ms=25 q=0')])

    def test_offline_nonpositions_and_failed_poll(self):
        with tempfile.TemporaryDirectory() as d:
            f=Path(d)/'trip.ride';f.write_bytes(row(2,1000,systems=3,quality=0,listed=7,signals=6,good_signals=5)+
                row(9,1100,flags=130,systems=3,quality=0,listed=7,signals=6,good_signals=5,x_m=7,y_m=0,
                    measured_chain_or_unused_m=6,prior_chain_m=5,measured_dmps=1,scheduled_dmps=0)+
                row(9,2100,flags=128+32+4,x_m=9999)+row(9,3100,flags=129,quality=0,x_m=1,receiver_tod_ms=1000000))
            r=ride(f);self.assertEqual(r['radio'],{'samples':1,'no_fix':1,'signal_reports':1,'four_signals_at_25_without_fix':1})
            self.assertEqual(r['four_at_25_without_fix']['measurements']['gps']['valid_range']['last'],1)
            self.assertEqual(r['survey']['hardware'],{'nack':1});self.assertNotIn('hardware',r['measurements'])
            self.assertIsNone(r['serial_checksum_error_increases']);self.assertEqual(r['position_states_by_nearby_gga_quality'],{0:{1:1}})
            self.assertIsNone(r['receiver_uptime']['observed_drops'])

if __name__=='__main__':unittest.main()
