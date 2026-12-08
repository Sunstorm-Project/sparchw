#!/usr/bin/env python3
"""Synthetic tag-locator check; pass host-built pattern shared library path."""
import ctypes,sys
import numpy as np
from scan_coded_tags import scan
lib=ctypes.CDLL(sys.argv[1]);f=lib.tcx_address_pattern
f.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_uint,ctypes.c_uint,ctypes.c_uint]
a=np.zeros((768,1024),dtype=np.uint8);assert f(a.ctypes.data,a.size,1024,768,1024)==0
for dx,dy in ((0,0),(512,64)):
 b=np.roll(np.roll(a,dy,axis=0),dx,axis=1);found=scan(b)
 assert len(set(x['display_row'] for x in found))>700
 assert all(x['source_row']==(x['display_row']-dy)%768 for x in found)
 print('PASS: synthetic x-shift=%d,y-shift=%d; recovered%d tags with correct source rows.'%(dx,dy,len(found)))
y,x=np.mgrid[:768,:1024];checker=(((x//32+y//32)&1)*255).astype(np.uint8)
assert not scan(checker)
print('PASS: ordinary checkerboard produces no accepted row tags. No hardware accessed.')
