#!/usr/bin/env python3
"""Check fixed presentation metadata against original Altium records."""
from pathlib import Path
import re, struct, sys
ROOT=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(ROOT/'visual_lab/import'))
sys.path.insert(0,str(ROOT/'visual_lab/schematic'))
from build_assets import Board, UNIT, pstring, mm
from export_schematics import read
src=ROOT.parent/'altium_files/caedmon-binary-dac'
b=Board(src/'binary_dac.PcbDoc','DAC')
pads={}
for subs in b.source_records('Pads6',2,6):
    raw=subs[4]; comp=struct.unpack_from('<H',raw,7)[0]; net=struct.unpack_from('<H',raw,3)[0]
    name=b.nets[net].get('NAME','') if net<len(b.nets) else 'NC'
    x,y=struct.unpack_from('<ii',raw,13)
    pads[comp,pstring(subs[0])]=(name,b.point(x*UNIT,y*UNIT))
code=(ROOT/'visual_lab/tree3d/vga_signal.c').read_text()
leds=re.findall(r'LED\((\d+),(\d+),(\d+),(\d+),(\d+),([\d.]+)f,([\d.]+)f\)',code)
assert len(leds)==18
for c,bit,gpio,pin,component,x,y in leds:
    channel='RGB'[int(c)]; expected=f'{channel}{bit}'; component=int(component)
    assert pads[61,pin][0]==expected,(pin,expected,pads[61,pin])
    assert pads[component,'2'][0]=='L'+expected
    assert pads[component,'1'][0]=='GND'
    comp=b.components[component]; actual=b.point(mm(comp['X']),mm(comp['Y']))
    assert abs(float(x)-actual[0])<.001 and abs(float(y)-actual[1])<.001
    assert 'APT1608' in comp['PATTERN']
for pin in range(1,41):
    actual=pads[61,str(pin)][1]
    assert abs(actual[0]-(10.414+(pin-1)%2*2.54))<.001
    assert abs(actual[1]-(52.324-(pin-1)//2*2.54))<.001
r=read(src/'binary_dac.SchDoc')
values={}
for i,part in enumerate(r):
    if part.get('RECORD')!='1':continue
    params={p.get('NAME'):p.get('TEXT') for p in r if p.get('OWNERINDEX')==str(i) and p.get('RECORD') in ('34','41')}
    values[params.get('Designator')]=params.get('Comment')
resistors=['549 Ohm','1.1K Ohm','2.2K Ohm','4.42K Ohm','8.76K Ohm','17.6K Ohm']
for channel in 'RGB':
    for bit in range(6):
        assert values[f'{channel}{bit}']==resistors[bit]
        assert values[f'R_{channel}{bit}']=='4.7K Ohm'
assert pads[61,'3'][0]=='VSYNC' and pads[61,'5'][0]=='HSYNC'
print('Native Altium: all40 header pads,18 LED nets/positions/packages,18 DAC weights and18 LED resistors PASS')
