#!/usr/bin/env python3
"""Synthetic image/decoder check using host-built address_pattern shared library.
Usage: python3 test_decode_photo.py /tmp/libtcx_pattern.dylib
"""
import ctypes,sys
import numpy as np
from PIL import Image
from decode_photo_rows import decode
lib=ctypes.CDLL(sys.argv[1]);f=lib.tcx_address_pattern
f.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_uint,ctypes.c_uint,ctypes.c_uint]
a=np.zeros((768,1024),dtype=np.uint8)
assert f(a.ctypes.data,a.size,1024,768,1024)==0
corners=[(0,0),(1023,0),(1023,767),(0,767)]
r=decode(Image.fromarray(a),corners)
assert r['accepted_rows']==760 and r['nonidentity_rows']==0
b=np.roll(a,64,axis=0);r=decode(Image.fromarray(b),corners)
assert r['accepted_rows']>740 and r['nonidentity_rows']==r['accepted_rows']
print('PASS:760identity rows decode; known64-row source shift detected. Synthetic only; no hardware accessed.')

# Photograph-style transform with known corners, resampling and mild noise.
m=[];v=[];camera_corners=[(154,120),(1880,200),(1850,1480),(110,1400)]
for (x,y),(u,w) in zip(camera_corners,corners):
 m.extend([[x,y,1,0,0,0,-u*x,-u*y],[0,0,0,x,y,1,-w*x,-w*y]])
 v.extend([u,w])
h=np.linalg.solve(np.array(m),np.array(v));rng=np.random.default_rng(123)
for shift,invert in ((0,False),(64,False),(0,True)):
 pixels=np.roll(a,shift,axis=0)
 if invert:pixels=255-pixels
 camera=Image.fromarray(pixels).transform((2048,1600),Image.Transform.PERSPECTIVE,h,Image.Resampling.BILINEAR)
 noisy=np.clip(np.asarray(camera).astype(np.int16)+rng.integers(-6,7,(1600,2048)),0,255).astype(np.uint8)
 r=decode(Image.fromarray(noisy),camera_corners)
 assert r['accepted_rows']>200
 deltas=[row['delta'] for row in r['rows']]
 # Interpolation may erase rows; accepted tags must still identify source.
 assert np.mean([abs(z+shift)<=1 or (shift and abs(z-(768-shift))<=1) for z in deltas])>.99
 assert all(row['contrast_inverted']==invert for row in r['rows'])
 print('Camera simulation shift=%d inverted=%s: accepted=%d; >99percent source IDs correct.'%(shift,invert,r['accepted_rows']))
