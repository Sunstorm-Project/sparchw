#!/usr/bin/env python3
"""Offline hypothesis fit. Approximate manually selected screen corners.
Scores are diagnostic, not proof of physical addresses or a calibration.
Usage: fit_photo_stride.py IMG_2674.jpeg output.json
Corners are specific to IMG_2674, normalized from1824x1368 preview.
Reads user's photo; never edits original or accesses graphics hardware.
"""
import json,sys
from pathlib import Path
import numpy as np
from PIL import Image
photo=Path(sys.argv[1])
im=Image.open(photo).convert('L');print('photo_size',im.size)
# Destination-to-photo homography from visible checkerboard rectangle corners.
src=[(238,188),(1326,223),(1274,1054),(256,1032)];dst=[(0,0),(1023,0),(1023,767),(0,767)]
src=[(u*im.width/1824,v*im.height/1368) for u,v in src]
a=[];b=[]
for (x,y),(u,v) in zip(dst,src):
 a.extend([[x,y,1,0,0,0,-u*x,-u*y],[0,0,0,x,y,1,-v*x,-v*y]]);b.extend([u,v])
h=np.linalg.solve(np.array(a),np.array(b))
r=np.asarray(im.transform((1024,768),Image.Transform.PERSPECTIVE,h,Image.Resampling.BILINEAR))
# Sample cell interiors to reduce photo moire and checker edge uncertainty.
y,x=np.mgrid[8:760:7,8:1016:7];mask=((x%32>5)&(x%32<27)&(y%32>5)&(y%32<27))
x=x[mask].astype(np.int64);y=y[mask].astype(np.int64);obs=(r[y,x]>110)
results=[]
# Checker interior for stride1024 storage: byte bit5 XOR bit15.
# Unknown phase permits both contrast polarities and a source origin offset.
for pitch in (800,832,1008,1016,1020,1024,1028,1032,1056,1152,1280):
 best=(0,0,False)
 for coarse in range(0,65536,128):
  for phase in range(0,64,8):
   origin=coarse+phase
   addr=y*pitch+x+origin
   pred=(((addr>>5)^(addr>>15))&1).astype(bool)
   score=float(np.mean(pred==obs));inv=score<0.5;score=max(score,1-score)
   if score>best[0]:best=(score,origin,inv)
 results.append(dict(pitch=pitch,agreement=best[0],origin=best[1],inverted=best[2]))
results.sort(key=lambda z:z['agreement'],reverse=True)
out=dict(status='APPROXIMATE PHOTO MODEL FIT ONLY',samples=len(obs),photo_sha256=__import__('hashlib').sha256(photo.read_bytes()).hexdigest(),
 reference_preview_size=[1824,1368],reference_corners=[[238,188],[1326,223],[1274,1054],[256,1032]],
 caution='Checker periodicity and camera/crop ambiguity prevent identifying physical pitch or source origin from these scores.',
 assumptions=['Manually chosen corners; residual perspective/crop/calibration uncertainty','Photometric threshold110, samples from presumed cell interiors','Uniform linear pitch model with checker bit5 XOR bit15; border and blank-tail behavior omitted'],
 best=results[:10],selected=[next(z for z in results if z['pitch']==p) for p in (800,832,1024,1056,1152,1280)])
Path(sys.argv[2]).write_text(json.dumps(out,indent=2)+'\n')
print(json.dumps(out,indent=2))
