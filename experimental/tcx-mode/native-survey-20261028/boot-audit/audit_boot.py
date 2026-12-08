#!/usr/bin/env python3
"""Offline boot/runtime setup comparison using byte-verified ROM decoder.
Usage: audit_boot.py /path/audit_tcx.py /path/ss4.bin output.json
Palette-fill helpers are explicitly skipped; controller and DAC control writes
are interpreted, never executed against hardware. Do not replay this trace.
"""
import importlib.util,json,sys
from pathlib import Path
spec=importlib.util.spec_from_file_location('rom_decoder',sys.argv[1])
module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
a=module.Audit(Path(sys.argv[2]).read_bytes());a.run(0x9b3,[])
a.values[0x817]=0x100000;a.mem[0x300040]=0x300b129b
# Skip only color palette bodies, not DAC control programming.
a.hooks[0x94b]=lambda:None;a.hooks[0x94c]=lambda:None
traces=[]
for token in (0x8e0,0x8e1,0x967,0x968):
 a.writes=[];a.reads=[];a.calls=[];a.run(token,[])
 traces.append(dict(token=hex(token),writes=a.writes.copy(),reads=a.reads.copy(),delays=a.calls.copy()))
assert len(traces[0]['writes'])==17
assert traces[-1]['writes'][5]['address']==0x240008
assert traces[-1]['writes'][5]['value']==0x7f000000
out=dict(status='OFFLINE ONLY; never replay initialization',rom_sha256=module.EXPECTED,
 skipped_palette_helpers=['0x94b','0x94c'],vram_bytes=0x100000,
 initial_strapping=0x300b129b,traces=traces,
 conclusion='No separate geometry-dependent stride register found. Reset/default paths also write config/sense/misc/linecount/strapping and DAC controls; runtime set-resolution omits full initialization. Does not prove initialization must be repeated.')
Path(sys.argv[3]).write_text(json.dumps(out,indent=2)+'\n')
print('OFFLINE audit passed: four init routines, palette helpers skipped explicitly; no hardware access.')
