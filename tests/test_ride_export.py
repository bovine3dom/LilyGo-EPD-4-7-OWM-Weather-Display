# SPDX-License-Identifier: GPL-3.0-only
import struct
import sys
import unittest
import tempfile
import zlib
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from export_rides import TABLE, archive, checkpoints, decode, export, stations


fixture=None


class Export(unittest.TestCase):
    def test_device_checkpoint(self):
        if fixture is None:
            self.skipTest("Run tests/check_unified_map.py for the C++ fixture")
        ride,=checkpoints(fixture.read_bytes())
        self.assertEqual((ride['service'],ride['boot'],ride['tick_ms']),('IR35',7,10000))
        self.assertEqual((ride['charge_pct'],ride['elapsed_s'],ride['sequence']),(5,10,1))

    def test_journey_windows(self):
        def seal(body):
            return body + struct.pack('<I', zlib.crc32(body))
        header = bytearray(4092)
        struct.pack_into('<4sI', header, 0, b'RTJ1', 17)
        record = bytearray(73)
        struct.pack_into('<4sHBBIQ', record, 0, b'TRP1', 77, 1, 0, 17, 1797362800)
        header[24:101] = seal(record)
        header[743:749] = b'Z\xfcrich'
        struct.pack_into('<I', header, 2672, 73)
        limits = struct.pack('<40siiIII', b'Nice-Ville', 4340000, 720000, 1797444000, 0xfffffff0, 2)
        limits += struct.pack('<40siiIII', b'Shanklin', 5063000, -118000, 1797532260, 88259984, 1)
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'00000011.TRJ'
            path.write_bytes(seal(header))
            self.assertIsNone(archive(path)['replay'])
            cache = path.with_suffix('.BND')
            cache.write_bytes(seal(bytes(4) + limits))
            self.assertIsNone(archive(path)['replay'])
            cache.write_bytes(seal(seal(header)[-4:] + limits))
            saved = archive(path)
            self.assertEqual(saved['replay']['from']['name'], 'Nice-Ville')
            self.assertEqual(saved['replay']['from']['source'], 'timetable')
            self.assertEqual(saved['replay']['to']['time_utc'], '2026-12-17T18:31:00+00:00')
            self.assertEqual(saved['stations'][0]['name'], 'Zürich')
            self.assertEqual(saved['between_trains_s'], 73)
            cache.write_bytes(cache.read_bytes()[:-1])
            self.assertIsNone(archive(path)['replay'])
            header[3876:3996] = limits
            path.write_bytes(seal(header))
            self.assertEqual(archive(path), saved)
            header[3900] ^= 1
            path.write_bytes(header+path.read_bytes()[-4:])
            with self.assertRaises(ValueError):
                archive(path)

    def test_roundtrip(self):
        names=stations(TABLE);label=b'IR35 2363'
        head=struct.pack('<4sHBBIQIIQ',b'TRP1',64+len(label)+13,1,len(label),3,1796860800,20261210,645,1)
        body=head+struct.pack('<4I4H',120,115,68,47,82,110,122,0)+label+struct.pack('<IIIB',8503206,38,47,3)
        raw=body+struct.pack('<I',zlib.crc32(body))
        data=export(['ATLAS ready','TRP1 '+raw.hex(),'TRP1 '+raw.hex(),'TRP1 end'],names)
        self.assertEqual(len(data['rides']),1);r=data['rides'][0]
        self.assertEqual(r['missing_s'],5);self.assertEqual(r['stations'][0]['name'],'Wädenswil')
        self.assertTrue(r['stations'][0]['departure_seen']);self.assertEqual(r['service'],'IR35 2363')
        self.assertEqual(r['moving_kmh_bins']['p95'],122)
        def record(kind, index=0, payload=b'', boot=123):
            buf=bytearray(80)
            struct.pack_into('<5I',buf,0,0x31474c52,boot,765,1796860920,5)
            buf[16:16+len(payload)]=payload
            buf[70:76]=bytes([kind,0,index,2,len(payload),11])
            struct.pack_into('<I',buf,76,zlib.crc32(buf[:76]))
            return bytes(buf)
        pose=record(22)
        first,last=record(23,0,raw[:54]),record(23,1,raw[54:])
        good=pose+first+last
        for broken in (first+last,pose+last+first,pose+first,pose+first+record(23,1,raw[54:],456),
                       pose+first[:-1]+bytes([first[-1]^16])+last):
            rows=list(checkpoints(broken+good))
            self.assertEqual(len(rows),1)
            self.assertEqual((rows[0]['charge_pct'],rows[0]['tick_ms'],rows[0]['service']),(5,765,'IR35 2363'))
        for bad in (raw[:-1],raw[:-1]+bytes([raw[-1]^16])):
            with self.assertRaises(ValueError):decode(bad,names)


if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1].lower().endswith(('.rid','.ride')):
        fixture=Path(sys.argv.pop(1))
    unittest.main()
