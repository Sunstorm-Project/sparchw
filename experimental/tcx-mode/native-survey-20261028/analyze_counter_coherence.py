#!/usr/bin/env python3
"""Analyze bounded readonly counter CSV without discarding backward events."""
import csv,hashlib,json,statistics,sys
from pathlib import Path
p=Path(sys.argv[1]);rows=list(csv.DictReader(p.open()))
assert rows and len(rows)<=12000
r=[dict(before_us=float(x['before_us']),after_us=float(x['after_us']),line=int(x['line'])) for x in rows]
assert all(x['after_us']>=x['before_us'] for x in r)
assert all(b['before_us']>=a['before_us'] for a,b in zip(r,r[1:]))
e=[]
for a,b in zip(r,r[1:]):
 if b['line']<a['line'] and not(a['line']>872 and b['line']<64):
  e.append(dict(last_line=a['line'],line=b['line'],
   before_delta_us=b['before_us']-a['before_us'],
   between_calls_us=b['before_us']-a['after_us'],
   read_duration_us=b['after_us']-b['before_us']))
s=dict(samples=len(r),elapsed_us=r[-1]['after_us']-r[0]['before_us'],
 read_duration_median_us=statistics.median(x['after_us']-x['before_us'] for x in r),
 read_duration_max_us=max(x['after_us']-x['before_us'] for x in r),
 non_boundary_backward_events=e,invalid_lines=sum(not 0<=x['line']<=936 for x in r),
 raw_csv_sha256=hashlib.sha256(p.read_bytes()).hexdigest())
print(json.dumps(s,indent=2))
