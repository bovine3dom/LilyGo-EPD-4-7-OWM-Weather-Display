# SPDX-License-Identifier: GPL-3.0-only
"""Waypoints for the December 10–13 field itinerary. Coordinates select real OSM railways."""
# A via names a platform or a point along the intended branch. The host resolves the rail path.
SITES={
'Zürich':(8.5403,47.3782),'Altstetten':(8.4892,47.3915),'Baden':(8.3071,47.4762),'Brugg':(8.2073,47.4804),
'Frick':(8.0136,47.5077),'Rheinfelden':(7.7924,47.5517),'Basel':(7.5894,47.5474),
'Lenzburg':(8.1707,47.3910),'Aarau':(8.0515,47.3913),'Olten':(7.9077,47.3518),
'Liestal':(7.7309,47.4846),'Sissach':(7.8086,47.4616),'Bern':(7.4386,46.9491),'Rothrist':(7.8892,47.3052),
'Langenthal':(7.7847,47.2163),'Burgdorf':(7.6228,47.0597),'Zofingen':(7.9433,47.2879),'Sursee':(8.0974,47.1715),
'Luzern':(8.3102,47.0502),'Küssnacht':(8.4354,47.0824),'Arth-Goldau':(8.5494,47.0490),
'Hergiswil NW':(8.3102,46.9826),'Stans':(8.3666,46.9584),'Wolfenschiessen':(8.3948,46.9078),
'Grafenort':(8.3724,46.8706),'Engelberg':(8.4025,46.8195),
'Sarnen':(8.2475,46.8946),'Giswil':(8.18632,46.83654),'Brünig-Hasliberg':(8.13865,46.75776),
'Meiringen':(8.18426,46.72734),'Brienz':(8.03894,46.75484),'Interlaken Ost':(7.87026,46.69112),
'Interlaken West':(7.8509,46.6827),'Spiez':(7.6639,46.6866),'Thun':(7.6297,46.7548),
'Münsingen':(7.5573,46.8727),'Thalwil':(8.5653,47.2957),'Zug':(8.5152,47.1735),'Pfäffikon SZ':(8.7774,47.2016),
'Biberbrugg':(8.7252,47.1555),'Rothenthurm':(8.6754,47.1055),'Rapperswil':(8.8170,47.2248),
'Wattwil':(9.0872,47.2993),'Herisau':(9.2730,47.3905),'St Gallen':(9.3692,47.4230),
'Erstfeld':(8.6473,46.8219),'Göschenen':(8.5880,46.6652),'Airolo':(8.6097,46.5286),
'Biasca':(8.9717,46.3507),'Bellinzona':(9.0281,46.1954),'Lugano':(8.9460,46.0055),'Chiasso':(9.0318,45.8321),
'Cadenazzo':(8.9473,46.1528),'Locarno':(8.8014,46.1720),'Landquart':(9.5539,46.9685),
'Klosters':(9.8807,46.8690),'Davos Platz':(9.8204,46.7914),'Filisur':(9.6824,46.6753),
'Chur':(9.5280,46.8534),'Thusis':(9.4404,46.6986),'Como S Giovanni':(9.0723,45.8090),
'Monza':(9.2733,45.5775),'Milano Centrale':(9.2044,45.4862),'Pavia':(9.1448,45.1899),
'Voghera':(9.0032,44.9964),'Tortona':(8.8600,44.8976),'Arquata Scrivia':(8.8897,44.6891),
'Genova PP':(8.9209,44.4162),'Genova Brignole':(8.9477,44.4068),'Savona':(8.4700,44.3096),
'Finale Ligure':(8.3425,44.1681),'Albenga':(8.2200,44.0482),'Imperia':(8.0440,43.8986),
'Sanremo':(7.7883,43.8209),'Ventimiglia':(7.6096,43.7925),'Menton':(7.4933,43.7740),
'Monaco':(7.4164,43.7392),'Nice Ville':(7.2622,43.7047)}
# Sources in priority order. Split at termini where trains reverse.
LINES={
'Bözberg':('CH','Zürich|Altstetten|Baden|Brugg|Frick|Rheinfelden|Basel'),
'Heitersberg':('CH','Zürich|Altstetten|Lenzburg|Aarau|Olten'),
'Hauenstein':('CH','Basel|Liestal|Sissach|Olten'),
'Mittelland fast':('CH','Olten|Rothrist|Bern'),'Mittelland local':('CH','Olten|Langenthal|Burgdorf|Bern'),
'Sursee':('CH','Olten|Zofingen|Sursee|Luzern'),'Rigi':('CH','Luzern|Küssnacht|Arth-Goldau'),
'Zug':('CH','Zürich|Thalwil|Zug|Arth-Goldau'),
'Voralpen west':('CH','Arth-Goldau|Rothenthurm|Biberbrugg|Pfäffikon SZ|Rapperswil'),
'Voralpen east':('CH','Rapperswil|Wattwil|Herisau|St Gallen'),
'Gotthard north':('CH','Arth-Goldau|Erstfeld'),
'Gotthard mountain':('CH','Erstfeld|Göschenen|Airolo|Biasca|Bellinzona'),
'Gotthard base':('CH','Arth-Goldau|Biasca|Bellinzona'),
'Ticino':('CH','Bellinzona|Lugano|Chiasso'),'Locarno':('CH','Bellinzona|Cadenazzo|Locarno'),
'Prättigau':('CH','Landquart|Klosters|Davos Platz'),'Albula':('CH','Chur|Thusis|Filisur'),
'Davos south':('CH','Filisur|Davos Platz'),
'Milano':('CH,IT','Chiasso|Como S Giovanni|Monza|Milano Centrale'),
'Giovi':('IT','Milano Centrale|Pavia|Voghera|Tortona|Arquata Scrivia|Genova PP|Genova Brignole'),
'Ponente':('IT','Genova Brignole|Genova PP|Savona|Finale Ligure|Albenga|Imperia|Sanremo|Ventimiglia'),
'Côte d’Azur':('FR','Ventimiglia|Menton|Monaco|Nice Ville'),
'Engelberg':('CH','Luzern|Hergiswil NW|Stans|Wolfenschiessen|Grafenort|Engelberg'),
'Brünig':('CH','Luzern|Hergiswil NW|Sarnen|Giswil|Brünig-Hasliberg|Meiringen|Brienz|Interlaken Ost'),
'Thunersee':('CH','Interlaken Ost|Interlaken West|Spiez|Thun|Münsingen|Bern|Rothrist|Olten')}
NARROW={'Prättigau','Albula','Davos south','Engelberg','Brünig'}
# Keep each platform approach when the same train leaves by the arrival throat.
TURNBACKS={'Brünig':{'Meiringen'},'Thunersee':{'Bern'}}
SOUTH=('Milano','Giovi','Ponente','Côte d’Azur')

def controls(line):return [(name,SITES[name]) for name in LINES[line][1].split('|')]
