#!/usr/bin/env python3
"""Locate coded row tags even when shifted across a photographed screen.
Usage: scan_coded_tags.py photo metadata.json output.json
Metadata supplies full_image_corners in TL,TR,BR,BL order. Camera calibration
and fixed eight-pixel cell geometry remain assumptions, not hardware proof.
"""
import json,sys
from pathlib import Path
import numpy as np
from PIL import Image
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'patterns'))
from decode_photo_rows import rectify

def scan(r):
    low,high=60,190
    found=[]
    for y in range(4,764):
     xs=np.arange(0,897);pos=xs[:,None]+4+np.arange(16)*8
     vals=r[y,pos];known=(vals<=low)|(vals>=high);raw=vals>=high
     frame=raw[:,[0,1,14,15]]
     normal=np.all(frame==[1,0,1,0],axis=1);inverse=np.all(frame==[0,1,0,1],axis=1)
     canon=raw^inverse[:,None]
     numbers=(canon[:,2:12]*(1<<np.arange(9,-1,-1))).sum(axis=1)
     par=np.array([int(n).bit_count()%2 for n in numbers])
     valid=known.all(axis=1)&(normal|inverse)&(canon[:,12]==par)&(canon[:,13]!=par)&(numbers<768)
     candidates=[]
     for index in np.where(valid)[0]:
      x=int(xs[index]);best=0
      for direction in (-128,128):
       # Allow a few pixels of calibration/sampling uncertainty across128px.
       for correction in range(-3,4):
        paired=pos[index]+direction+correction;inside=(paired>=0)&(paired<1024)
        n=int(inside.sum())
        if n<16:continue
        observed=r[y,paired[inside]]
        if np.any((observed>low)&(observed<high)):continue
        if np.all((observed>=high)!=raw[index][inside]):best=max(best,n)
      if best:candidates.append(dict(x=x,source_row=int(numbers[index]),inverted=bool(inverse[index]),paired_cells=best))
     # Collapse neighboring pixels that describe the same sampled barcode.
     groups=[]
     for c in candidates:
      if groups and c['x']<=groups[-1][-1]['x']+1 and c['source_row']==groups[-1][-1]['source_row']:groups[-1].append(c)
      else:groups.append([c])
     for g in groups:
      c=g[len(g)//2];found.append(dict(display_row=y,**c))
    if not found:return []
    # Framing can alias at a wrong bit boundary on isolated rows. Select the
    # most consistently observed inverse-pair column locations across rows,
    # without consulting expected row numbers. Reject isolated aliases.
    counts={}
    for v in found:counts.setdefault(v['x']//8,set()).add(v['display_row'])
    start=max(range(0,112-16),key=lambda b:len(counts.get(b,set())&counts.get(b+16,set())))
    if len(counts.get(start,set())&counts.get(start+16,set()))<8:return []
    return [v for v in found if any(b*8-8<=v['x']<b*8+16 for b in (start,start+16))]

if __name__=='__main__':
    image=Image.open(sys.argv[1]);metadata=json.loads(Path(sys.argv[2]).read_text())
    r=rectify(image,metadata['full_image_corners']);found=scan(r)
    out=dict(status='EXPLORATORY PHOTO TAG LOCATIONS; manual homography and cell pitch assumed',
             unique_display_rows=len(set(v['display_row'] for v in found)),accepted=found)
    Path(sys.argv[3]).write_text(json.dumps(out,indent=2)+'\n')
    print('Accepted tags:',len(found),'distinct display rows:',out['unique_display_rows'])
