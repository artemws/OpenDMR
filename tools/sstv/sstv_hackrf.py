"""An SSTV image sent as FM by a HackRF (tests of the radio's receiver, #662).

  sstv_hackrf.py MODE IMAGE MHZ [--dev HZ] [--gain X] [--fix HZ] [--keep FILE]

The audio from sstv_gen.py (1 s of carrier before and after), FM with peak deviation --dev, the HackRF's centre 100 kHz
below (its LO leak away from the carrier), --fix Hz added for its crystal. hackrf_transfer runs with -a 0 and -x
--gain; it ends by itself (-n), never with -R."""
import argparse
import os
import subprocess
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sstv_gen  # noqa: E402

HACKRF = os.environ.get('HACKRF_TRANSFER', r'E:\exam\PothosSDR\bin\hackrf_transfer.exe')
FS = 2_000_000
RATE = 48000
SHIFT = 100_000


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('mode', choices=list(sstv_gen.MODES))
    ap.add_argument('image')
    ap.add_argument('mhz', type=float)
    ap.add_argument('--dev', type=float, default=2500.0)
    ap.add_argument('--gain', type=int, default=30)
    ap.add_argument('--fix', type=float, default=0.0)
    ap.add_argument('--keep', help='the IQ file (default: next to this script, removed after)')
    a = ap.parse_args()
    if a.image == 'bars':
        img = sstv_gen.test_image()
    else:
        from PIL import Image
        img = np.asarray(Image.open(a.image).convert('RGB'))
    _, f = sstv_gen.render(sstv_gen.tones(a.mode, img), RATE)
    audio_hz = np.concatenate([np.zeros(RATE), f, np.zeros(RATE)])  # the tone's frequency each sample; 0: carrier
    audio = np.zeros(len(audio_hz))
    on = audio_hz > 0
    audio[on] = np.sin(2 * np.pi * np.cumsum(audio_hz) / RATE)[on]
    out = a.keep or os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sstv_hackrf.iq')
    phase = 0.0
    n_out = 0
    with open(out, 'wb') as fh:
        block = RATE  # a second at a time
        for at in range(0, len(audio), block):
            seg = audio[at:at + block + 1]
            m = int(round((len(seg) - 1) * FS / RATE)) if at + block < len(audio) else int(len(seg) * FS / RATE)
            t = np.arange(m) * RATE / FS
            fi = a.dev * np.interp(t, np.arange(len(seg)), seg) + SHIFT + a.fix
            ph = phase + 2 * np.pi * np.cumsum(fi) / FS
            phase = ph[-1] % (2 * np.pi)
            z = np.exp(1j * ph) * 100.0
            iq = np.empty(2 * m, dtype=np.int8)
            iq[0::2] = np.round(z.real).astype(np.int8)
            iq[1::2] = np.round(z.imag).astype(np.int8)
            iq.tofile(fh)
            n_out += m
    hz = int(round(a.mhz * 1e6))
    print('%s: %.1f s of FM at %.4f MHz, deviation %.0f Hz' % (a.mode, n_out / FS, a.mhz, a.dev), flush=True)
    p = subprocess.run([HACKRF, '-t', out, '-f', str(hz - SHIFT), '-s', str(FS), '-n', str(n_out), '-a', '0',
                        '-x', str(a.gain)], capture_output=True, text=True)
    print('hackrf:', (p.stdout + p.stderr).strip().splitlines()[-1:])
    if not a.keep:
        os.remove(out)


if __name__ == '__main__':
    main()
