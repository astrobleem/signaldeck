#!/usr/bin/env python3
# Non-musical isolated voice-allocation test stimuli. No audio rendition.
# Six independent held note events and one later isolated test note verify
# the event cursor and both physical-channel register banks via inert output.
import struct,sys
from pathlib import Path
def vlq(x):
    out=[x&127];x>>=7
    while x:
        out.append(128|(x&127));x>>=7
    return bytes(reversed(out))
t=bytearray()
def event(dt,*b):
    t.extend(vlq(dt));t.extend(b)
keys=(36,47,61,73,82,95)
for ch,k in enumerate(keys):event(0,0x90+ch,k,100)
for ch,k in enumerate(keys):event(400 if ch==0 else 0,0x80+ch,k,0)
event(20,0x90,46,110)
event(100,0x80,46,0)
event(0,0xff,0x2f,0)
Path(sys.argv[1]).write_bytes(b'MThd'+struct.pack('>IHHH',6,0,1,100)+b'MTrk'+struct.pack('>I',len(t))+t)
