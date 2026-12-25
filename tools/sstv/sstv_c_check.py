"""The firmware's SSTV decoder (src/services/sstv_demod.c, built for the PC from tools/sstv/c) on signals from
sstv_gen.py: each mode clean, then through an FM link at falling carrier to noise, with the tone off and the sender's
clock off. Prints each image's mode, rows and the error against the sent image (mean absolute, 0..255); the images
go to --out as PNG.

  python tools/sstv/sstv_c_check.py [--gcc C:/msys64/ucrt64/bin/gcc.exe] [--out DIR] [--modes robot36,pd120]
"""
import argparse
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..', '..')
sys.path.insert(0, HERE)
import sstv_gen  # noqa: E402

RATE = 8000


def build(gcc, out):
    src = os.path.join(ROOT, 'src', 'services')
    env = dict(os.environ, PATH=os.path.dirname(gcc) + os.pathsep + os.environ['PATH'])
    subprocess.check_call([gcc, '-O2', '-Wall', '-Wextra', '-I', src, '-o', out,
                           os.path.join(HERE, 'c', 'sstv_demod_pc.c'), os.path.join(src, 'sstv_demod.c'),
                           os.path.join(src, 'sstv_modes.c')], env=env)


def build_tx(gcc, out):
    src = os.path.join(ROOT, 'src', 'services')
    env = dict(os.environ, PATH=os.path.dirname(gcc) + os.pathsep + os.environ['PATH'])
    subprocess.check_call([gcc, '-O2', '-Wall', '-Wextra', '-I', src, '-o', out,
                           os.path.join(HERE, 'c', 'sstv_txgen_pc.c'), os.path.join(src, 'sstv_txgen.c'),
                           os.path.join(src, 'sstv_modes.c')], env=env)


def txgen(exe, mode, img, prefix):
    """the firmware's transmitter's audio of the image (float, about +-0.5)"""
    rec = prefix + '.rec'
    with open(rec, 'wb') as f:
        f.write(sstv_gen.records(mode, img))
    raw = prefix + '.tx.raw'
    r = subprocess.run([exe, str(list(sstv_gen.MODES).index(mode)), rec, raw], capture_output=True, check=True,
                       text=True)
    return np.fromfile(raw, '<i2').astype(float) / 32768, r.stderr.strip()


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    parts = data.split(b'\n', 3)
    w, h = map(int, parts[1].split())
    return np.frombuffer(parts[3], np.uint8)[:w * h * 3].reshape(h, w, 3)


def run(exe, x, prefix):
    x = np.clip(np.asarray(x) * 12000, -32768, 32767).astype('<i2')
    raw = prefix + '.raw'
    with open(raw, 'wb') as f:
        f.write(x.tobytes())
    r = subprocess.run([exe, raw, prefix], capture_output=True, check=True, text=True)
    out = []
    for i, line in enumerate(r.stdout.split('\n')):
        if line.strip():
            name, got, complete, q, off = line.split()
            out.append((name, int(got), int(complete), int(q), int(off), read_ppm('%s%d.ppm' % (prefix, i))))
    return out, r.stderr.strip()


def reference(mode, img):
    """the sent image at the mode's own size, as the decoder should give it back (Robot 36 / PD: the colour of two
    lines shared, as sent)"""
    return sstv_gen.image_for(mode, img).astype(float)


def save_png(path, img):
    try:
        from PIL import Image
        Image.fromarray(img.astype(np.uint8)).save(path)
    except ImportError:
        pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--gcc', default='C:/msys64/ucrt64/bin/gcc.exe')
    ap.add_argument('--out', default=os.path.join(tempfile.gettempdir(), 'sstv_check'))
    ap.add_argument('--modes', default=','.join(sstv_gen.MODES))
    ap.add_argument('--cases', default='clean,cnr20,cnr12,cnr9,off200,clock300')
    ap.add_argument('--loop', action='store_true', help="the firmware's transmitter's audio instead of sstv_gen's")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    exe = os.path.join(a.out, 'sstv_demod_pc.exe')
    build(a.gcc, exe)
    tx_exe = os.path.join(a.out, 'sstv_txgen_pc.exe')
    if a.loop:
        build_tx(a.gcc, tx_exe)
    rng = np.random.default_rng(1)
    img = sstv_gen.test_image()
    cases = {
        'clean': dict(),
        'cnr20': dict(cnr=20),
        'cnr12': dict(cnr=12),
        'cnr9': dict(cnr=9),
        'off200': dict(cnr=20, offset=200),
        'clock300': dict(cnr=20, ppm=300),
    }
    bad = 0
    for mode in a.modes.split(','):
        t = sstv_gen.tones(mode, img)
        for cname in a.cases.split(','):
            c = cases[cname]
            if a.loop:
                x, txlog = txgen(tx_exe, mode, img, os.path.join(a.out, mode))
                x = x * 2
                gen_len = len(sstv_gen.render(t, RATE)[0])
                if abs(len(x) - gen_len) > 2:
                    print('%s: the transmitter gives %d samples, sstv_gen %d (%s)' % (mode, len(x), gen_len, txlog))
            else:
                x, _ = sstv_gen.render(t, RATE, c.get('ppm', 0), c.get('offset', 0))
            x = np.concatenate([np.zeros(RATE), x * 0.8, np.zeros(RATE)])
            if 'cnr' in c:
                x = sstv_gen.fm_channel(x, RATE, c['cnr'], rng)
            else:
                x = x * 0.5
            prefix = os.path.join(a.out, '%s_%s_' % (mode, cname))
            res, log = run(exe, x, prefix)
            if len(res) != 1:
                print('%-8s %-9s %d images: FAILED %s' % (mode, cname, len(res), log))
                bad += 1
                continue
            name, got, complete, q, off, got_img = res[0]
            ref = reference(mode, img)
            frames = sstv_gen.MODES[mode][3] // (2 if sstv_gen.MODES[mode][1] == 'pd' else 1)
            err = np.abs(got_img.astype(float) - ref).mean()
            save_png(prefix + 'img.png', np.concatenate([ref, got_img.astype(float)], axis=1))
            ok = complete and got == frames and err < (12 if cname in ('clean', 'cnr20', 'off200', 'clock300') else 30)
            bad += not ok
            print('%-8s %-9s %-7s frames %3d/%3d complete %d sync %3d%% offset %+4d Hz  error %5.1f  %s' % (
                mode, cname, name, got, frames, complete, q, off, err, 'ok' if ok else 'FAILED'))
    print('struct:', log)
    print('all ok' if bad == 0 else '%d FAILED' % bad)


if __name__ == '__main__':
    main()
