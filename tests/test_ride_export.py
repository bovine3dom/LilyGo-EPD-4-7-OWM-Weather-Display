# SPDX-License-Identifier: GPL-3.0-only
import struct
import sys
import unittest
import zlib
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from export_rides import TABLE, decode, export, stations


class Export(unittest.TestCase):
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
        for bad in (raw[:-1],raw[:-1]+bytes([raw[-1]^16])):
            with self.assertRaises(ValueError):decode(bad,names)


if __name__=='__main__':unittest.main()
