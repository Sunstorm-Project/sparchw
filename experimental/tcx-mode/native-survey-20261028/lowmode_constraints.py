#!/usr/bin/env python3
"""Offline signal constraints; no device access. Absence of repeat unproven."""
import json,math
from pathlib import Path
unit=0.29348371386771316
pixel=unit*343/8
rows=[]
for height,total in ((200,224),(240,262)):
 minimum_total=math.ceil(31000/75)
 rows.append(dict(width=320,height=height,pixel_mhz=pixel,h_total=400,
                  compact_v_total=total,h_khz=pixel*1000/400,
                  without_repeat_hz=pixel*1e6/(400*total),
                  with_2x_repeat_hz=pixel*1e6/(400*total*2),
                  minimum_total_at_31khz_75hz=minimum_total,
                  minimum_blank_lines_without_repeat=minimum_total-height,
                  repeat_control_established=False))
assert all(r['without_repeat_hz']>75 for r in rows)
assert all(56<r['with_2x_repeat_hz']<75 for r in rows)
assert rows[0]['minimum_blank_lines_without_repeat']==214
assert rows[1]['minimum_blank_lines_without_repeat']==174
out=dict(status='Arithmetic only. Does not prove TCX lacks scanline repeat.',modes=rows)
print(json.dumps(out,indent=2))
