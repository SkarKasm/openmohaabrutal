#!/usr/bin/env python3
"""The kill cam's bone breaks (bone_break1-10.wav): the recordings as they are (SOURCES.txt), whole, in one channel
(both are the same) of 16 bits, as loud as they go. Only the silence before the first sound is left out.

  make_bone_breaks.py <folder of the "Wet Break N.wav">"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def read(path):             # 32 bit float stereo in, mono out
    d = open(path, 'rb').read()
    p, fmt, out = 12, None, []
    while p + 8 <= len(d):
        kind, size = d[p:p + 4], struct.unpack('<I', d[p + 4:p + 8])[0]
        if kind == b'fmt ':
            fmt = struct.unpack('<HHIIHH', d[p + 8:p + 24])
            assert fmt[0] == 3 and fmt[5] == 32, path
        elif kind == b'data':
            n = size // 4
            v = struct.unpack('<%df' % n, d[p + 8:p + 8 + n * 4])
            out = [sum(v[i:i + fmt[1]]) / fmt[1] for i in range(0, n - fmt[1] + 1, fmt[1])]
        p += 8 + size + (size & 1)
    return fmt[2], out


for k in range(1, 11):
    rate, v = read(os.path.join(sys.argv[1], 'Wet Break %d.wav' % k))
    v = v[max(0, next(i for i, x in enumerate(v) if abs(x) > 0.02) - rate // 500):]
    top = max(abs(x) for x in v)
    data = b''.join(struct.pack('<h', int(x / top * 32000)) for x in v)
    with open(os.path.join(HERE, 'bone_break%d.wav' % k), 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 1, rate, rate * 2, 2, 16)
                + b'data' + struct.pack('<I', len(data)) + data)
