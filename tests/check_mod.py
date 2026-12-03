"""Build a generated score with four independent samples and validate the mixer."""
import math
import pathlib
import struct
import subprocess
import sys
import tempfile

player = str(pathlib.Path(sys.argv[1]).resolve())
header = bytearray(1084)
header[950] = 1
header[1080:] = b"M.K."
pattern = bytearray(1024)
data = bytearray()
for i, frequency in enumerate((1, 2, 3, 5)):
    base = 20 + 30*i
    struct.pack_into(">HBBHH", header, base+22, 10048, 0, 40, 0, 10048)
    cycle = bytes(int(100*math.sin(frequency*2*math.pi*k/128)) & 255
                  for k in range(128))
    data.extend(cycle*157)
    period = (428, 339, 285, 214)[i]
    pattern[4*i:4*i+4] = bytes((period >> 8, period & 255, (i+1) << 4, 0))
pattern[32*16+2:32*16+4] = b"\x0b\x01"
score = bytes(header+pattern+data)

with tempfile.TemporaryDirectory() as tmp:
    file = pathlib.Path(tmp)/"score.mod"

    def check(contents, wanted):
        file.write_bytes(contents)
        result = subprocess.run([player, "--check", str(file)],
                                capture_output=True, check=False)
        assert (result.returncode == 0) == wanted, result.stderr

    check(score[:-1], False)
    damaged = bytearray(score)
    damaged[1084] = 0xf0
    check(damaged, False)
    damaged = bytearray(score)
    damaged[1080:1084] = b"8CHN"
    check(damaged, False)
    check(score, True)
    all_channels = subprocess.check_output([player, "--sb", str(file)])
    assert 43_000 < len(all_channels) < 49_000
    assert len(all_channels) % 4096 == 0
    assert min(all_channels) < 110 and max(all_channels) > 146
    for voice in range(4):
        mute = bytearray(score)
        mute[20+30*voice+25] = 0
        check(mute, True)
        single_muted = subprocess.check_output([player, "--sb", str(file)])
        assert len(single_muted) == len(all_channels)
        assert sum(a != b for a, b in zip(single_muted, all_channels)) > 20_000

print("Four-voice live mixer and large sample offsets passed.")
