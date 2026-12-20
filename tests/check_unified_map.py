#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the field renderer and the GPS replay against the actual device assets."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1];APP=ROOT/'firmware/atlas_pro';FIELD=ROOT/'examples/field-atlas/switzerland'
sys.path[:0]=[str(APP),str(ROOT/'tools/field_atlas')]


def run(tmp,edition=None):
    from compress_book import compress
    from compress_zones import build
    build(APP)
    compress(APP);obj=tmp/'book.o';subprocess.run(['ld','-r','-b','binary','book_flash.bin','-o',obj],cwd=APP,check=True)
    def test(name,source,argv,extra=()):
        exe=tmp/name;subprocess.run(['g++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-pthread','-DH752_RAIL_BOOK','-Itests/atlas_fake','-Itests/h752_fake','tests/'+source,obj,'-Wl,-z,noexecstack','-lz',*extra,'-o',exe],cwd=ROOT,check=True)
        subprocess.run([exe,*argv],check=True)
    if edition:
        import check_europe_badge
        with tempfile.TemporaryDirectory(dir=tmp) as d:
            check_europe_badge.check(edition,Path(d))
    else:
        from test_evidence_contract import check as check_evidence
        check_evidence(tmp)
    test('pilot-index','test_pilot_index.cpp',[APP/'book.bin',APP/'year.bin'])
    subprocess.run([sys.executable,'tests/test_in_seat.py'],cwd=ROOT,check=True)
    test('boarding','test_boarding.cpp',[APP,tmp])
    test('map','test_swiss_map.cpp',[APP/'swiss.bin',tmp,APP/'scenic.bin',APP/'terrain.bin',FIELD/'terrain-detail.bin',APP/'lakes.bin',APP/'close.bin'])
    test('zones','test_world_clock.cpp',[APP/'zones.bin',APP/'zones_flash.bin'])
    test('endurance','test_endurance.cpp',[])
    test('endurance-binding','test_endurance_binding.cpp',[])
    test('receiver-link','test_receiver_link.cpp',[])
    shutdown=tmp/'reserve.RID'
    test('power-reserve','test_power_reserve.cpp',[shutdown])
    subprocess.run([sys.executable,'tests/test_ride_export.py',shutdown],cwd=ROOT,check=True)
    subprocess.run([sys.executable,'tests/test_endurance_report.py'],cwd=ROOT,check=True)
    test('leg-speed','test_leg_speed.cpp',[])
    test('rail-meets','test_rail_meets.cpp',[])
    test('station-process','test_station_process.cpp',[])
    test('line-limits','test_line_limits.cpp',[APP])
    test('platform-tracks','test_platform_tracks.cpp',[APP,tmp])
    subprocess.run([sys.executable,'tests/test_platform_tracks.py'],cwd=ROOT,check=True)
    subprocess.run([sys.executable,'tests/test_field_waypoint.py'],cwd=ROOT,check=True)
    test('field-radio','test_field_radio.cpp',[APP/'travel.bin',APP/'swiss.bin',APP/'portals.bin'])
    test('field-fusion','test_field_trips.cpp',[APP/'travel.bin',APP/'year.bin'])
    test('calendar','test_long_calendar.cpp',[APP/'year.bin'])
    test('passage','test_rail_passage.cpp',[])
    test('junctions','test_junction_picker.cpp',[APP/'travel.bin',APP/'year.bin'])
    test('junction-coverage','test_junction_coverage.cpp',[APP/'travel.bin',APP/'year.bin',APP/'places.bin'])
    test('rail-display','test_rail_display.cpp',[])
    test('rail-gap','replay_rail_motion.cpp',[APP,'20261213','Cap-d','1'])
    test('wide-network','test_wide_network.cpp',[])
    test('offline-log','test_ride_flight.cpp',[])
    test('sd-layout','test_card_layout.cpp',[])
    test('sd-sleep','test_sd_sleep.cpp',[])
    test('sd-park','test_sd_park.cpp',[])
    test('usb-command','test_usb_command.cpp',[])
    test('usb-drive','test_usb_drive.cpp',[],['-DH752_EUROPE'])
    test('usb-battery','test_usb_battery.cpp',[])
    power=tmp/'sd-power.ride'
    test('ride-media','test_ride_media.cpp',[power])
    test('journey-archive','test_journey_archive.cpp',[],['-Itests/atlas_history'])
    subprocess.run([sys.executable,'tests/test_sd_power_report.py',power],cwd=ROOT,check=True)
    test('gnss','test_gnss_health.cpp',[])
    test('sky-arc','test_sky_arc.cpp',[])
    shadow=tmp/'shadow.ride'
    test('flash-sky','test_flash_skyline.cpp',[APP,FIELD/'terrain-detail.bin',shadow])
    for script in ('test_shadow_report.py','test_sky_trace.py','test_sky_sequence.py','test_ride_brief.py','test_channel_residuals.py','test_line_pace.py','test_rail_signals.py','test_meet_trial.py','test_branch_trial.py'):
        subprocess.run([sys.executable,'tests/'+script],cwd=ROOT,env=dict(os.environ,SHADOW_FIXTURE=str(shadow)),check=True)
    raw=tmp/'casic.ride';test('raw-gnss','test_gnss_raw.cpp',[raw])
    subprocess.run([sys.executable,'tests/test_raw_gnss.py'],cwd=ROOT,env=dict(os.environ,RAW_GNSS_FIXTURE=str(raw)),check=True)
    subprocess.run([sys.executable,'tests/test_range_factor.py'],cwd=ROOT,check=True)
    subprocess.run([sys.executable,'tests/test_flight_report.py'],cwd=ROOT,check=True)
    subprocess.run([sys.executable,'tests/test_route_audit.py'],cwd=ROOT,check=True)
    subprocess.run([sys.executable,'tests/test_nav_health.py'],cwd=ROOT,check=True)
    test('energy-score','test_energy_score.cpp',[])
    test('masked-flight','test_flight_mask.cpp',[APP/'travel.bin',APP/'year.bin',APP/'replay.bin',APP/'places.bin'])
    test('route-estimate','test_route_estimate.cpp',[APP/'travel.bin',APP/'swiss.bin',APP/'portals.bin',tmp])
    test('choice','test_rail_identify.cpp',[])
    test('heights','test_rail_height.cpp',[APP/'heights.bin',APP/'travel.bin'])
    test('replay','test_gps_replay.cpp',[APP/'replay.bin',APP/'year.bin',APP/'places.bin',APP/'travel.bin',APP/'speeds.bin'])
    test('pcf-clock','test_pcf_clock.cpp',[])
    test('feedback','test_page_feedback.cpp',[tmp])
    test('menu','test_rail_menu.cpp',[APP/'book.bin',tmp,APP/'travel.bin',APP/'year.bin'])


def preview(tmp,dest):
    dest.mkdir(parents=True,exist_ok=True)
    from PIL import Image
    from font import Font
    from pack import Atlas
    from scenery import Scenery
    from render import Renderer
    src=ROOT/'examples/field-atlas/zurich-chur';r=Renderer(Atlas(src/'trip.atlas'),Scenery(src/'scenery.npz'))
    target,_=r.page(16786,1325,40,portrait=True,up=(.9991540312767029,-.04112378507852554),wide=True)
    actual=Image.open(tmp/'walensee-same-camera.pbm').convert('1');out=Image.new('1',(1096,1044),1)
    out.paste(target,(4,34));out.paste(actual,(552,34));font=Font('Spleen24');small=Font('Spleen16')
    font.draw(out,(8,4),'Walensee reference');font.draw(out,(556,4),'Shared device map');small.draw(out,(8,1000),'Same centre, bearing and 40 m/pixel. Device framebuffer at right.')
    small.draw(out,(8,1021),'© OpenStreetMap contributors · GeoNames · Copernicus DEM');out.save(dest/'unified-walensee.png')
    # The menu capture uses the real Spleen metrics and the same bounds checks as the badge.
    for name in ('density-map','density-stop','density-luzern','position-giswil','position-spiez','position-next','position-delay'):
        Image.open(tmp/(name+'.pbm')).save(dest/(name+'.png'))
    Image.open(tmp/'loading-terrain.pbm').save(dest/'loading-terrain.png')
    Image.open(tmp/'gps-replay-menu.pbm').save(dest/'scenic-menu.png')
    Image.open(tmp/'picker-ir26.pbm').save(dest/'picker-ir26.png')
    Image.open(tmp/'picker-ponente.pbm').save(dest/'picker-ponente.png')
    Image.open(tmp/'ir26-priority.pbm').save(dest/'ir26-priority.png')
    Image.open(tmp/'rail-height-map.pbm').crop((0,896,540,960)).save(dest/'rail-height-footer.png')


def flash_guard():
    from flash_app_local import check_map,map_write_needed,MAP_BYTES
    target=(FIELD/'terrain-detail.bin').read_bytes();blank=b'\xff'*MAP_BYTES
    assert map_write_needed(blank,target) and not map_write_needed(target+blank[len(target):],target)
    for wrong in (blank[:-1],b'1234'+blank[4:],blank[:-1]+b'!',target+bytes(MAP_BYTES-len(target))):
        try:map_write_needed(wrong,target)
        except ValueError:pass
        else:raise AssertionError('unsafe overwrite')
    bad=bytearray(target);bad[-13]^=0x40
    for wrong in (target[:32],bad,target+b'XYZ'):
        try:check_map(wrong)
        except ValueError:pass
        else:raise AssertionError('corrupt tile pack accepted')
    print('Guard preserves occupied, partial and unrecognised data partitions.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--preview-dir',type=Path)
    p.add_argument('--europe-edition',type=Path,help='directory that contains FIELDATLAS for the Europe replay')
    args=p.parse_args()
    with tempfile.TemporaryDirectory() as d:
        run(Path(d),args.europe_edition);flash_guard()
        if args.preview_dir:preview(Path(d),args.preview_dir)
