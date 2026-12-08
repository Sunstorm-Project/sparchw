#!/usr/bin/env python3
"""Decode diagnostic row tags from a photographed1024x768 coded pattern.
No hardware access. Requires Pillow/numpy. Manual screen corners in FULL image
pixels: TLx TLy TRx TRy BRx BRy BLx BLy. Calibration errors remain possible.
"""
import argparse,json
from pathlib import Path
import numpy as np
from PIL import Image

def rectify(image,corners):
    a=[];b=[]
    for (x,y),(u,v) in zip(((0,0),(1023,0),(1023,767),(0,767)),corners):
        a.extend([[x,y,1,0,0,0,-u*x,-u*y],[0,0,0,x,y,1,-v*x,-v*y]])
        b.extend([u,v])
    h=np.linalg.solve(np.array(a),np.array(b))
    r=np.asarray(image.convert('L').transform((1024,768),Image.Transform.PERSPECTIVE,h,Image.Resampling.BILINEAR))
    return r

def decode(image,corners):
    r=rectify(image,corners)
    lo,hi=np.percentile(r,(10,90));span=float(hi-lo)
    if span<40:raise ValueError('Insufficient contrast; refuse decoding')
    low=lo+span*.25;high=hi-span*.25
    rows=[]
    for y in range(4,764):
        values=r[y,4+np.arange(32)*8]
        if np.any((values>low)&(values<high)):continue
        bits=values>=high
        if not np.all(bits[:16]!=bits[16:]):continue
        framing=list(bits[[0,1,14,15]])
        inverted=framing==[False,True,False,True]
        if inverted:bits=~bits
        elif framing!=[True,False,True,False]:continue
        source=0
        for bit in bits[2:12]:source=(source<<1)|int(bit)
        parity=source.bit_count()%2
        if int(bits[12])!=parity or int(bits[13])==parity:continue
        rows.append(dict(display_row=y,source_row=source,delta=source-y,contrast_inverted=bool(inverted)))
    return dict(status='PHOTO TAG DECODE; manual calibration uncertainty remains',
                accepted_rows=len(rows),attempted_rows=760,
                nonidentity_rows=sum(x['delta']!=0 for x in rows),rows=rows)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('photo',type=Path);p.add_argument('output',type=Path)
    p.add_argument('corners',type=float,nargs=8)
    args=p.parse_args();points=list(zip(args.corners[::2],args.corners[1::2]))
    r=decode(Image.open(args.photo),points);args.output.write_text(json.dumps(r,indent=2)+'\n')
    print(json.dumps({k:v for k,v in r.items() if k!='rows'},indent=2))
