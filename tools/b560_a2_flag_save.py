#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b560_a2_flag_save.py -- a PRIVATE test copy of a Gen-3 save with one box record edited so the legality sweep has a hit.

    python3 tools/b560_a2_flag_save.py IN.sav OUT.sav

Box 1 slot 1 (first occupied slot after 0): the species field of its encrypted Growth block becomes 94 (Gengar), the
substructure checksum and the section checksum are redone, in both save slots. Used only by tools/b560_a2_shots.py for
the sweep frames (a flagged cell in a real box); never written to the card or published. The corpus .sav is only read."""
import struct,sys
src,dst=sys.argv[1],sys.argv[2]
d=bytearray(open(src,'rb').read())
ORDER=[(a,b,c,d_) for a in range(4) for b in range(4) for c in range(4) for d_ in range(4) if len({a,b,c,d_})==4]
secs=[i for i in range(len(d)//4096) if struct.unpack_from('<H',d,i*4096+0xFF4)[0]==5]
print('sections id5 at',secs)
for si in secs:
    base=si*4096
    for slot in range(1,30):
        off=base+4+slot*80
        pid,otid=struct.unpack_from('<II',d,off)
        if pid==0 and otid==0: continue
        key=pid^otid
        data=[struct.unpack_from('<I',d,off+32+4*i)[0]^key for i in range(12)]
        order=ORDER[pid%24]       # order[i] = substruct kind at position i
        raw=bytearray(b''.join(struct.pack('<I',w) for w in data))
        pos=order.index(0)        # growth at position pos
        g=raw[pos*12:pos*12+12]
        sp=struct.unpack_from('<H',g,0)[0]
        if sp==0: continue
        print('section',si,'slot',slot,'species',sp,'exp',struct.unpack_from('<I',g,4)[0])
        struct.pack_into('<H',raw,pos*12,94)   # Gengar
        ck=sum(struct.unpack_from('<24H',raw))&0xFFFF
        words=[struct.unpack_from('<I',raw,4*i)[0]^key for i in range(12)]
        for i,w in enumerate(words): struct.pack_into('<I',d,off+32+4*i,w)
        struct.pack_into('<H',d,off+28,ck)
        # section footer checksum
        s=0
        for i in range(0,3968,4): s=(s+struct.unpack_from('<I',d,base+i)[0])&0xFFFFFFFF
        struct.pack_into('<H',d,base+0xFF6,((s>>16)+(s&0xFFFF))&0xFFFF)
        break
open(dst,'wb').write(d)
