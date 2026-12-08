#!/usr/bin/env python3
"""Offline cross-check against independently decoded actual ROM write logs."""
import json
import sys
from pathlib import Path
from plan_modes import plan, timing

def verify(audit):
    assert len(audit['modes'])==19
    for mode in audit['modes']:
        a=mode['args']
        want=[w['value'] for off in (0xa0,0xa4,0xa8,0xac,0xb0,0xc0,0xc4,0xc8,0xcc)
              for w in mode['writes'] if w['address']==0x700000+off]
        assert timing(a['width'],a['height'],a['hfp'],a['hsync'],a['hbp'],
                      a['vfp'],a['vsync'],a['vbp'])==want,mode['name']
    result=plan(audit,15150.364)
    modes={m['name']:m for m in result['modes']}
    for m in modes.values():
        assert not m['allow_apply']
        if m['scanline_repeat']!=1:
            assert any('repeat' in b for b in m['blockers'])
    assert modes['800x600@60']['tcx_logical_timing']==[9,41,63,241,263,0,4,27,627]
    assert modes['800x600@60']['nearest_rom_clock']['slot']==2
    assert abs(modes['800x600@60']['nearest_rom_clock']['error_percent'])<0.2
    assert not modes['640x480@60']['l9zf_preset_listed']
    assert modes['640x480@73']['l9zf_preset_listed']
    assert any('positive' in b for b in modes['400x300']['blockers'])
    try:timing(641,480,16,96,48,10,2,33)
    except ValueError:pass
    else:raise AssertionError('unaligned width accepted')
    print('PASS: 19 independent ROM timing sequences; new mode constraints, doublescan guards, clock selection arithmetic.')

if __name__=='__main__':verify(json.loads(Path(sys.argv[1]).read_text()))
