"""Host check for the one-shot Arena EX VGM and an optional ELKS port trace.

    python3 src/check.py arenaex.vgm [trace.txt]

A trace is decimal microseconds, port and byte per line. It includes the
eight final player mute writes. No hardware or audio output is used.
"""
from collections import Counter
from pathlib import Path
from hashlib import sha256
from struct import unpack_from
import sys


def inspect(song):
    data = song.read_bytes()
    if song.suffix.lower() == '.img':
        # Minix v1, 1 KiB blocks and 14-character names on this image.
        assert sha256(data).hexdigest() == 'b06284ab6f4a3be99d0e7c353bc6dee8e11bc89d05a1363aeea8c906703dc283'
        base = unpack_from('<I', data, 454)[0]*512
        imap, zmap = unpack_from('<HH', data, base+1028)
        assert unpack_from('<H',data,base+1040)[0] == 0x137f
        table = base + (2 + imap + zmap)*1024
        def read_node(ino):
            node = unpack_from('<HHIIBB9H', data, table+(ino-1)*32)
            size = node[2]
            blocks = list(node[6:13])
            if size > 7168:
                blocks.extend(unpack_from('<512H',data,base+node[13]*1024))
            return b''.join(data[base+z*1024:base+(z+1)*1024]
                            for z in blocks[:(size+1023)//1024])[:size]
        ino = 1
        for name in (b'lib', b'signaldeck', b'arenaex.vgm'):
            folder = read_node(ino)
            entries = [unpack_from('<H14s',folder,j) for j in range(0,len(folder),16)]
            ino = next(v for v,n in entries if n.rstrip(b'\0') == name and v)
        data = read_node(ino)
    def u32(i):
        return unpack_from('<I', data, i)[0]
    assert data[:4] == b'Vgm ' and u32(4) + 4 == len(data) <= 524288
    assert u32(8) == 0x151 and u32(12) == 3579545 | 0x40000000
    assert u32(0x18) == 15856596 and u32(0x34) == 12
    assert data[40:44] == bytes([6, 0, 15, 0])
    assert not any(data[16:24]+data[28:40]+data[44:52]+data[56:64])
    at, ticks, waits = 64, 0, 0
    ports = {0x50: 0xc0, 0x30: 0x2c0}
    out, latch, volume, held = [], {}, {}, Counter()
    while at < len(data):
        cmd = data[at]
        at += 1
        if cmd == 0x66:
            break
        if cmd == 0x61:
            length = unpack_from('<H', data, at)[0]
            assert length
            ticks += length
            for key, level in volume.items():
                if level < 15:
                    held[key] += length
            waits += 1
            at += 2
            continue
        assert cmd in ports, (at - 1, hex(cmd))
        p, v = ports[cmd], data[at]
        at += 1
        if v & 0x80:
            latch[p] = (v >> 4) & 7
            if latch[p] & 1:
                volume[p, latch[p] // 2] = v & 15
        else:
            assert latch.get(p) in (0, 2, 4) and v <= 63
        out.append(((ticks*1000000+44099)//44100, p, v))
    assert cmd == 0x66 and at == len(data) and ticks == u32(0x18)
    assert len(held) == 8 and set(volume.values()) == {15}
    count = Counter(p for t,p,v in out)
    assert count == {0xc0:52249, 0x2c0:68510} and waits == 26325
    assert sha256(data).hexdigest() == '68d395581e42478b15e8828d934469171906c365ae7761dde8d4e14880e9bea3'
    print(len(data), 'bytes,', ticks, 'samples,', ticks/44100, 's,', waits, 'waits')
    for p in ports.values():
        seconds = [round(held[p, ch]/44100, 3) for ch in range(4)]
        print('%03Xh' % p, count[p], 'writes, tone 1/2/3 and noise active seconds', seconds)
    for ch in range(4):
        for p in ports.values():
            out.append((359560000, p, 0x9f + 32*ch))
    return out


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Run without -O to enable validation.')
    score = inspect(Path(sys.argv[1]))
    if len(sys.argv) > 2:
        trace = [tuple(map(int, line.split())) for line in Path(sys.argv[2]).read_text().splitlines()]
        assert len(trace) == len(score)
        for i, (a, b) in enumerate(zip(score, trace)):
            assert a[1:] == b[1:], (i, a, b)
            assert not i or trace[i - 1][0] <= b[0]
        print('All', len(trace), 'port/byte pairs matched, including cleanup.')
        print('Peak absolute clock deviation (microseconds)', max(abs(a[0]-b[0]) for a,b in zip(score,trace)))
    print('PASS')
