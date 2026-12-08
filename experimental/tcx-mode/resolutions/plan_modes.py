#!/usr/bin/env python3
"""Offline TCX timing/clock candidates. Never opens a device.
No modeline is a validated TCX mode. Doublescan has no established TCX encoding.
Clock calibration assumes the original preset's ROM slot10 is active; it is
not a measured crystal/divider and must not authorize physical programming.
"""
import argparse
import json
from pathlib import Path

# name, dotMHz, horizontal(active,start,end,total), vertical(...), repeat, H/V
# Independent modeline reference: FabGL fabglconf.h (source URL in README).
MODES = [
 ('320x200',12.5875,(320,328,376,400),(200,206,207,224),2,'-/-'),
 ('320x240',12.6,(320,328,376,400),(240,245,246,262),2,'-/-'),
 ('400x300',20.,(400,420,484,528),(300,300,302,314),2,'-/-'),
 ('512x384',32.5,(512,524,592,672),(384,385,388,403),2,'-/-'),
 ('640x350',25.175,(640,656,752,800),(350,387,389,449),1,'-/-'),
 ('640x400',25.175,(640,656,752,800),(400,412,414,449),1,'-/-'),
 ('640x480@60',25.175,(640,656,752,800),(480,490,492,525),1,'-/-'),
 ('640x480@73',31.5,(640,664,704,832),(480,489,491,520),1,'-/-'),
 ('640x480@75',31.5,(640,656,720,840),(480,481,484,500),1,'-/-'),
 ('800x600@60',40.,(800,840,968,1056),(600,601,605,628),1,'+/+'),
]

def timing(width,height,hfp,hsync,hbp,vfp,vsync,vbp):
    if min(width,height,hfp,hsync,hbp,vfp,vsync,vbp)<1:
        raise ValueError('positive dimensions and porches required')
    if any(x%4 for x in (width,hfp,hsync,hbp)):
        raise ValueError('horizontal fields must be divisible by four')
    hss=hfp//4-1;hse=hss+hsync//4;hds=hse+hbp//4;hde=hds+width//4
    hsedvs=hde-(hsync-hfp)//4
    vss=vfp-1;vse=vss+vsync;vds=vse+vbp;vde=vds+height
    out=[hss,hse,hds,hsedvs,hde,vss,vse,vds,vde]
    if any(not 0<=x<=(0x1ff if i<5 else 0x7ff) for i,x in enumerate(out)):
        raise ValueError('TCX field overflow')
    return out

def plan(audit,baseline_period_us):
    if not 14000<baseline_period_us<16000:
        raise ValueError('unexpected baseline calibration')
    pixel_mhz=1528*937/baseline_period_us
    # Conditional effective reference rate, derived from slot10 N=65,D=1.
    unit=pixel_mhz/322
    clocks=[]
    for row in audit['clock_table']:
        if row['ext'] or row['location']>15:continue
        div={1:4,2:2,3:1}[row['d_select']]
        clocks.append(dict(slot=row['location'],mhz=unit*(row['n_prog']+257)/div))
    result=[]
    for name,mhz,h,v,repeat,polarity in MODES:
        w,hs,he,ht=h;hh,vs,ve,vt=v
        hfp,hsync,hbp=hs-w,he-hs,ht-he
        vfp,vsync,vbp=vs-hh,ve-vs,vt-ve
        blockers=['No physical low-clock validation','Native pixel layout/monitor image unverified']
        words=None
        if repeat!=1:blockers.append('TCX scanline-repeat capability/encoding not established')
        try:words=timing(w,hh,hfp,hsync,hbp,vfp,vsync,vbp)
        except ValueError as exc:blockers.append(str(exc))
        # Enumerate all 8-bit feedback settings and all postdividers. This is
        # arithmetic, NOT a claim every candidate meets VCO/board limits.
        # Dselect0 behaves as /8 on physical SS4 low-divider test; generic
        # ICS2572M sheet says /9. Board observation governs this planner.
        pll=min((dict(n_prog=n,d_select=d,postdivider=div,
                      mhz=unit*(n+257)/div,vco_mhz=unit*(n+257))
                 for n in range(256) for d,div in ((0,8),(1,4),(2,2),(3,1))),
                key=lambda q:abs(q['mhz']-mhz))
        pll['error_percent']=100*(pll['mhz']/mhz-1)
        pll['board_and_vco_limits_verified']=False
        best=min(clocks,key=lambda c:abs(c['mhz']-mhz))
        best=dict(best,error_percent=100*(best['mhz']/mhz-1))
        hkhz=mhz*1000/ht;hz=mhz*1e6/(ht*vt*repeat)
        in_range=31<=hkhz<=81 and 56<=hz<=75
        if not in_range:blockers.append('Outside L9ZF published scan range')
        result.append(dict(name=name,width=w,height=hh,dot_mhz=mhz,
            h_total=ht,v_logical_total=vt,scanline_repeat=repeat,
            h_khz=hkhz,v_hz=hz,sync_polarity=polarity,
            tcx_logical_timing=words,nearest_rom_clock=best,
            proposed_pll_arithmetic=pll,l9zf_range_check=in_range,
            l9zf_preset_listed=name in ('640x480@73','640x480@75','800x600@60'),
            allow_apply=False,blockers=blockers))
    return dict(status='OFFLINE CANDIDATES ONLY',baseline_pixel_mhz=pixel_mhz,
        conditional_effective_reference_mhz=unit,rom_clocks=clocks,modes=result)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('audit_json',type=Path)
    parser.add_argument('output_json',type=Path)
    parser.add_argument('--baseline-period-us',type=float,default=15150.364)
    args=parser.parse_args()
    output=plan(json.loads(args.audit_json.read_text()),args.baseline_period_us)
    args.output_json.write_text(json.dumps(output,indent=2)+'\n')
    for m in output['modes']:
        print('%-14s %7.4fMHz %6.3fkHz %6.3fHz repeat%d ROMslot%d error%+.2f%% %s'%(
            m['name'],m['dot_mhz'],m['h_khz'],m['v_hz'],m['scanline_repeat'],
            m['nearest_rom_clock']['slot'],m['nearest_rom_clock']['error_percent'],
            'BLOCKED' if m['blockers'] else 'UNVERIFIED'))
