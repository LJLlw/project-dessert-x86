#!/usr/bin/env python3
"""speaker_dsp_levels.py: what a speaker profile (usb/audio/dsp/*.ini) does to steady tones, worked out without a laptop.

    python3 tools/speaker_dsp_levels.py [FILE.ini ...]        (all profiles without FILE)

For each frequency: the change in dB of a quiet tone (-50 dB) and of one at full scale. The filters are the usual biquads, the compressor is the
published ChromeOS CRAS one, which Google's audio service has too: below the threshold nothing, then a knee, then the ratio, and by itself it makes
everything louder by 0.6 of what it takes from full scale. tools/qemu_sound_test.py measures the real thing.
levels(path) -> {Hz: (quiet, loud), 'peak': ...} is for tests."""
import cmath, glob, math, os, sys
HZ = 60, 100, 200, 400, 1000, 2000, 3000, 5000, 10000
RATE = 48000


def filter_db(kind, hz, q, gain, f):
    w = 2 * math.pi * hz / RATE; c, s = math.cos(w), math.sin(w); A = 10 ** (gain / 40)
    if kind == 2:                       # high-pass: q is the resonance in dB
        al = s / 2 * math.sqrt(2) if q == 0 else s / (2 * 10 ** (q / 20))
        b, a = ((1 + c) / 2, -1 - c, (1 + c) / 2), (1 + al, -2 * c, 1 - al)
    elif kind in (4, 5):                # shelves, slope 1
        al = s / 2 * math.sqrt(2); r = 2 * math.sqrt(A) * al; t = 1 if kind == 4 else -1
        b = (A * (A + 1 - t * (A - 1) * c + r), t * 2 * A * (A - 1 - t * (A + 1) * c), A * (A + 1 - t * (A - 1) * c - r))
        a = (A + 1 + t * (A - 1) * c + r, -t * 2 * (A - 1 + t * (A + 1) * c), A + 1 + t * (A - 1) * c - r)
    elif kind == 6:                     # peak
        al = s / (2 * q); b, a = (1 + al * A, -2 * c, 1 - al * A), (1 + al / A, -2 * c, 1 - al / A)
    else: raise ValueError('filter type %s' % kind)
    z = cmath.exp(-2j * math.pi * f / RATE)
    return 20 * math.log10(abs((b[0] + b[1] * z + b[2] * z * z) / (a[0] + a[1] * z + a[2] * z * z)))


class Band:
    def __init__(self, threshold, knee, ratio, post):
        self.t, self.e, self.slope, self.post = 10 ** (threshold / 20), 10 ** ((threshold + knee) / 20), 1 / ratio, post
        lo, hi = 0.1, 10000.0
        for _ in range(40):             # the knee ends with the slope of the ratio
            k = math.sqrt(lo * hi); x = self.e; y = self.knee(x, k), self.knee(x * 1.001, k)
            if math.log(y[1] / y[0]) / math.log(1.001) < self.slope: hi = k
            else: lo = k
        self.k = k
        self.full = self.curve(1.0)

    def knee(self, x, k): return x if x < self.t else self.t + (1 - math.exp(-k * (x - self.t))) / k

    def curve(self, x): return self.knee(x, self.k) if x < self.e else self.knee(self.e, self.k) * (x / self.e) ** self.slope

    def db(self, level):
        x = 10 ** (level / 20)
        return 20 * math.log10(self.curve(x) / x) - 0.6 * 20 * math.log10(self.full) + self.post


def levels(path):
    parts, part = {}, None
    for line in open(path):
        line = line.split(';')[0].strip()
        if line.startswith('['): part = parts[line[1:-1]] = {}
        elif line: k, v = line.split('=', 1); part[k] = v
    val = lambda p: [float(p['input_%d' % i]) for i in range(4, 1 + max(int(k[6:]) for k in p if k.startswith('input_')))]
    eq = val(next(p for p in parts.values() if p['label'] == 'eq2')); drc = val(next(p for p in parts.values() if p['label'] == 'drc'))
    stages = [eq[i:i + 4] for i in range(0, len(eq), 8)]
    bands = [(drc[1 + 8 * b], Band(drc[3 + 8 * b], drc[4 + 8 * b], drc[5 + 8 * b], drc[8 + 8 * b])) for b in range(3)]
    def change(f, level):
        e = sum(filter_db(*s, f) for s in stages); band = [b for start, b in bands if start <= f][-1]
        return e + band.db(level + e)
    out = {f: (change(f, -50), change(f, 0)) for f in HZ}
    # the loud test of qemu_sound_test.py: three tones of 0.3 at once, highest value if all their peaks meet (1 = full scale)
    out['peak'] = sum(0.3 * 10 ** (change(f, 20 * math.log10(0.3)) / 20) for f in (210, 1100, 2900))
    return out


if __name__ == '__main__':
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'usb', 'audio', 'dsp', '*.ini')
    print('%-30s%s' % ('dB: quiet / full scale', ''.join('%12d' % f for f in HZ) + '   3 loud tones'))
    for p in sys.argv[1:] or sorted(glob.glob(here)):
        l = levels(p)
        print('%-30s%s%15.2f' % (os.path.basename(p), ''.join('%12s' % ('%+.1f/%+.1f' % l[f]) for f in HZ), l['peak']))
