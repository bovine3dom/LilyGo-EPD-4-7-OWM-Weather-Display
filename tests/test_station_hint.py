# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from station_hint import APP,accepts,search,stations

class HintTest(unittest.TestCase):
    def test_smart_query(self):
        for key,name in [('lodz','Łódź'),('arth gold','Arth-Goldau'),('arthgold','Arth-Goldau'),('fluelen','Flüelen')]:
            self.assertTrue(accepts(key,name))
        self.assertFalse(accepts('GÖS','Göschenen'));self.assertFalse(accepts('Gö','Goschenen'))
    def test_installed_names(self):
        idx=stations(APP/'travel.bin',APP/'places.bin');self.assertEqual(len(idx),1941)
        self.assertEqual(search(idx,'goschenen')[0].name,'Göschenen')
        s=search(idx,'arthgold',{'arth-goldau':1000})[0];self.assertEqual(s.name,'Arth-Goldau')
        self.assertEqual(search(idx,'',near=s)[0].id,s.id);self.assertEqual(search(idx,''),[])
if __name__=='__main__':unittest.main()
