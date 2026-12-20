# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/field_atlas'))
from card import install,editions,object_at,copy_edition
from host_edition import publish
sys.path.insert(0,str(ROOT/'tools/ridebook'))
from long_calendar import typical

class Offline(unittest.TestCase):
    def test_interrupted_copy_and_recovery(self):
        with tempfile.TemporaryDirectory() as d:
            base=Path(d);card=base/'card';card.mkdir();ride=card/'my-ride';ride.write_bytes(b'ride')
            a=base/'a';b=base/'b';a.write_bytes(b'old rails');b.write_bytes(b'timetable')
            self.assertEqual(install(card,{'map':a,'times':b},dry=True),1)
            root=card/'FIELDATLAS';self.assertFalse(root.exists())
            self.assertEqual(install(card,{'map':a,'times':b}),1)
            first=editions(root)[0][2];a.write_bytes(b'new rails')
            def fail(stage):
                if stage==point:raise InterruptedError()
            for point in ('object','manifest'):
                with self.assertRaises(InterruptedError):install(card,{'map':a},checkpoint=fail)
                self.assertEqual(editions(root)[0][2],first)
            self.assertEqual(install(card,{'map':a}),2)
            current=editions(root)[0][2];self.assertEqual(current['layers']['times'],first['layers']['times'])
            self.assertEqual(install(card,{'map':a}),2)
            object_at(root,current['layers']['map']['sha256']).write_bytes(b'bad rails')
            self.assertEqual(editions(root)[0][2],first)
            self.assertEqual(ride.read_bytes(),b'ride')
    def test_usb_scan_reads_shared_objects_once(self):
        import card
        with tempfile.TemporaryDirectory() as d:
            base=Path(d);target=base/'card';target.mkdir()
            rails=base/'rails';rails.write_bytes(b'rails')
            times=base/'times';times.write_bytes(b'old')
            install(target,{'map':rails,'times':times})
            times.write_bytes(b'new')
            install(target,{'times':times})
            root=target/'FIELDATLAS'
            shared=object_at(root,card.digest(rails))
            with patch('card.digest',wraps=card.digest) as reads:
                self.assertEqual(install(target,{'map':rails,'times':times},dry=True),2)
                self.assertEqual(sum(call.args==(shared,) for call in reads.call_args_list),1)
            # Equal length and an earlier valid plan must still trigger a fresh check.
            shared.write_bytes(b'wrong')
            self.assertEqual(len(editions(root,check=False)),2)
            self.assertFalse(editions(root))
            with self.assertRaisesRegex(ValueError,'recover'):
                install(target,{'map':rails,'times':times})
    def test_prepared_edition_is_opt_in(self):
        with tempfile.TemporaryDirectory() as d:
            base=Path(d);stage=base/'stage';target=base/'scratch';stage.mkdir();target.mkdir()
            note=base/'note';note.write_text('Source credits');r=base/'terrain';r.write_bytes(b'grid')
            scenery=base/'scenery-note';scenery.write_text('GeoNames / Natural Earth / OpenStreetMap')
            ride=target/'ride';ride.write_bytes(b'ride');layers={'europe-terrain':r,'terrain-credits':note,'scenery-credits':scenery}
            layers.update({'rail-notices':note,'rail-sources':note,'planet-rail-credits':note})
            install(stage,layers);self.assertEqual(copy_edition(stage,target,1),1)
            self.assertEqual(list(target.iterdir()),[ride])
            with self.assertRaises(ValueError):copy_edition(stage,target,5,True)
            with self.assertRaises(ValueError):copy_edition(stage,stage,1,True)
            self.assertEqual(copy_edition(stage,target,1,True),1);self.assertEqual(copy_edition(stage,target,1,True),1)
            self.assertEqual(editions(stage/'FIELDATLAS')[0][2],editions(target/'FIELDATLAS')[0][2])
            credits=target/'FIELDATLAS/credits';alias,=credits.glob('Mapterhorn-*.txt');self.assertEqual(alias.read_bytes(),note.read_bytes())
            places,=credits.glob('Scenery-*.txt');self.assertEqual(places.read_bytes(),scenery.read_bytes())
            for ext in ('md','json','gz'):
                alias,=credits.glob('*.'+ext);self.assertEqual(alias.read_bytes(),note.read_bytes())
            places.write_text('keep');self.assertRaises(ValueError,copy_edition,stage,target,1,True)
            self.assertEqual(ride.read_bytes(),b'ride')
    def test_published_edition_can_leave_the_build_directory(self):
        with tempfile.TemporaryDirectory() as d:
            base = Path(d)
            source = base / 'times'
            source.write_bytes(b'old')
            install(base, {'times': source})
            root = base / 'FIELDATLAS'
            _, slot, previous = editions(root)[0]
            source.write_bytes(b'new')
            link = base / 'alias'
            link.symlink_to(source)
            ready = base / 'ready'
            publish(root, previous, slot, 2, ready, {'times': link})
            link.unlink()
            source.unlink()
            stage = ready / 'FIELDATLAS'
            generation, _, manifest = editions(stage)[0]
            self.assertEqual(generation, 2)
            payload = object_at(stage, manifest['layers']['times']['sha256'])
            self.assertFalse(payload.is_symlink())
            self.assertEqual(payload.read_bytes(), b'new')

    def test_badge_manifest_limit(self):
        with tempfile.TemporaryDirectory() as d:
            base=Path(d);card=base/'card';card.mkdir();a=base/'file';a.write_bytes(b'grid')
            self.assertEqual(install(card,{'europe-terrain':a}),1)
            with self.assertRaisesRegex(ValueError,'manifest limit'):
                install(card,{f'tile-{n}':a for n in range(200)})
            self.assertEqual(len(editions(card/'FIELDATLAS')),1)

    def test_full_card_and_profile_evidence(self):
        with tempfile.TemporaryDirectory() as d:
            dest=Path(d);a=dest/'map';a.write_bytes(b'abc')
            with patch('card.shutil.disk_usage') as disk:
                disk.return_value.free=0
                with self.assertRaises(ValueError):install(dest,{'ch':a})
            self.assertFalse((dest/'FIELDATLAS').exists())
        # Four Thursdays; one special Friday. A single added departure stays on its real date.
        days={(2,3):[0,7,14,21],(2,4):[1,8,15,22]}
        self.assertEqual(typical(2,days),bytes(12))
        mask=(1<<7)|(1<<14)|(1<<21)|2
        p=typical(mask,days);self.assertEqual(p[1],1<<3);self.assertEqual(sum(p),1<<3)

if __name__=='__main__':unittest.main()
