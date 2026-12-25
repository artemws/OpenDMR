"""SSTV signals from an image, as the mode specifications have them (JL Barber, "Proposal for SSTV Mode
Specifications", Dayton 2000; M. Bruchanov, "Image Communication on Short Waves", ch. 4 and 5): the VIS header,
then each mode's lines. Written from the specifications, for testing the firmware's decoder (src/services/sstv_demod.c)
on the PC (sstv_c_check.py) and on the air (sstv_hackrf.py).

  python tools/sstv/sstv_gen.py MODE IMAGE OUT.wav [--rate 8000]
  MODE: robot36 robot72 pd50 pd90 pd120 pd160 pd180 pd240 pd290 m1 m2 s1 s2 sdx
"""
import argparse
import wave

import numpy as np

BLACK, WHITE, SYNC = 1500.0, 2300.0, 1200.0

# name: (VIS, family, columns, lines, timing ms)
#  robot: sync, porch, Y, separator, porch 2, chroma  (robot36: one chroma a line, R-Y even lines, B-Y odd)
#  pd:    sync, porch, component (Y1, R-Y, B-Y, Y2 a sync: two lines)
#  martin: sync, gap, component (G, B, R; a gap before each and after the last)
#  scottie: sync, gap, component (gap G gap B sync gap R)
MODES = {
    'robot36': (8, 'robot36', 320, 240, (9.0, 3.0, 88.0, 4.5, 1.5, 44.0)),
    'robot72': (12, 'robot72', 320, 240, (9.0, 3.0, 138.0, 4.5, 1.5, 69.0)),
    'pd50': (93, 'pd', 320, 256, (20.0, 2.08, 91.52)),
    'pd90': (99, 'pd', 320, 256, (20.0, 2.08, 170.24)),
    'pd120': (95, 'pd', 640, 496, (20.0, 2.08, 121.6)),
    'pd160': (98, 'pd', 512, 400, (20.0, 2.08, 195.584)),
    'pd180': (96, 'pd', 640, 496, (20.0, 2.08, 183.04)),
    'pd240': (97, 'pd', 640, 496, (20.0, 2.08, 244.48)),
    'pd290': (94, 'pd', 800, 616, (20.0, 2.08, 228.8)),
    'm1': (44, 'martin', 320, 256, (4.862, 0.572, 146.432)),
    'm2': (40, 'martin', 160, 256, (4.862, 0.572, 73.216)),
    's1': (60, 'scottie', 320, 256, (9.0, 1.5, 138.24)),
    's2': (56, 'scottie', 160, 256, (9.0, 1.5, 88.064)),
    'sdx': (76, 'scottie', 320, 256, (9.0, 1.5, 345.6)),
}


def level(v):
    """0..255 to the tone"""
    return BLACK + (WHITE - BLACK) * np.asarray(v, float) / 255.0


def ycc(rgb):
    """RGB (0..255) to Y, R-Y, B-Y as the Robot and PD modes send them (ITU-R BT.601, Y 16..235, C 16..240)"""
    r, g, b = [rgb[..., i].astype(float) for i in range(3)]
    y = 16 + (65.738 * r + 129.057 * g + 25.064 * b) / 256
    cr = 128 + (112.439 * r - 94.154 * g - 18.285 * b) / 256
    cb = 128 + (-37.945 * r - 74.494 * g + 112.439 * b) / 256
    return np.clip(y, 0, 255), np.clip(cr, 0, 255), np.clip(cb, 0, 255)


class Tones:
    """(Hz, ms) pieces; a scan as its pixel values spread over the time"""

    def __init__(self):
        self.parts = []

    def tone(self, hz, ms):
        self.parts.append((np.array([hz], float), ms))

    def scan(self, values, ms):
        self.parts.append((level(values), ms))


def vis(t, code):
    t.tone(1900, 300)
    t.tone(1200, 10)
    t.tone(1900, 300)
    t.tone(1200, 30)
    bits = [(code >> i) & 1 for i in range(7)]
    for b in bits + [sum(bits) & 1]:  # even parity
        t.tone(1100 if b else 1300, 30)
    t.tone(1200, 30)


def image_for(mode, img):
    """img: HxWx3 uint8, resized (nearest) to the mode's size"""
    cols, lines = MODES[mode][2], MODES[mode][3]
    h, w = img.shape[:2]
    yi = (np.arange(lines) * h // lines)
    xi = (np.arange(cols) * w // cols)
    return img[yi][:, xi]


def tones(mode, img):
    code, fam, cols, lines, tm = MODES[mode]
    img = image_for(mode, img)
    t = Tones()
    vis(t, code)
    if fam in ('robot36', 'robot72', 'pd'):
        y, cr, cb = ycc(img)
    if fam == 'robot36':
        sync, porch, ty, sep, porch2, tc = tm
        for n in range(lines):
            t.tone(SYNC, sync)
            t.tone(BLACK, porch)
            t.scan(y[n], ty)
            even = (n % 2) == 0
            pair = n - (n % 2)  # the chroma of the two lines averaged, sent at half the width
            c = (cr if even else cb)[pair:pair + 2].mean(axis=0)
            t.tone(BLACK if even else WHITE, sep)
            t.tone(1900, porch2)
            t.scan(c.reshape(-1, 2).mean(axis=1), tc)
    elif fam == 'robot72':
        sync, porch, ty, sep, porch2, tc = tm
        for n in range(lines):
            t.tone(SYNC, sync)
            t.tone(BLACK, porch)
            t.scan(y[n], ty)
            t.tone(BLACK, sep)
            t.tone(1900, porch2)
            t.scan(cr[n].reshape(-1, 2).mean(axis=1), tc)
            t.tone(WHITE, sep)
            t.tone(1900, porch2)
            t.scan(cb[n].reshape(-1, 2).mean(axis=1), tc)
    elif fam == 'pd':
        sync, porch, tcmp = tm
        for n in range(0, lines, 2):
            t.tone(SYNC, sync)
            t.tone(BLACK, porch)
            t.scan(y[n], tcmp)
            t.scan(cr[n:n + 2].mean(axis=0), tcmp)
            t.scan(cb[n:n + 2].mean(axis=0), tcmp)
            t.scan(y[n + 1], tcmp)
    elif fam == 'martin':
        sync, gap, tcmp = tm
        for n in range(lines):
            t.tone(SYNC, sync)
            for ch in (1, 2, 0):
                t.tone(BLACK, gap)
                t.scan(img[n, :, ch], tcmp)
            t.tone(BLACK, gap)
    elif fam == 'scottie':
        sync, gap, tcmp = tm
        t.tone(SYNC, sync)  # the "starting sync" most programs send before the first line
        for n in range(lines):
            t.tone(BLACK, gap)
            t.scan(img[n, :, 1], tcmp)
            t.tone(BLACK, gap)
            t.scan(img[n, :, 2], tcmp)
            t.tone(SYNC, sync)
            t.tone(BLACK, gap)
            t.scan(img[n, :, 0], tcmp)
    return t


def render(t, rate, clock_ppm=0.0, offset_hz=0.0):
    """Phase continuous audio; clock_ppm: the sender's clock fast by that much (its lines shorter)"""
    scale = 1.0 / (1.0 + clock_ppm * 1e-6)
    freq = []
    at = 0.0
    done = 0
    for hz, ms in t.parts:
        at += ms * 1e-3 * scale * rate
        n = int(round(at)) - done
        if n <= 0:
            continue
        if len(hz) == 1:
            freq.append(np.full(n, hz[0]))
        else:
            freq.append(hz[np.minimum((np.arange(n) * len(hz)) // n, len(hz) - 1)])
        done += n
    f = np.concatenate(freq) + offset_hz
    return np.sin(2 * np.pi * np.cumsum(f) / rate), f


def fm_channel(audio, rate, cnr_db, rng, dev=3000.0, fs=48000):
    """The audio through an FM link: modulated (peak deviation dev), complex noise at cnr_db in 12.5 kHz, a flat
    discriminator, back to rate. Below ~10 dB the discriminator's clicks come, as on a weak satellite"""
    up = fs // rate
    a = np.repeat(audio, up)
    a = np.convolve(a, np.ones(up) / up, mode='same')
    ph = 2 * np.pi * dev * np.cumsum(a) / fs
    z = np.exp(1j * ph)
    sigma = np.sqrt((fs / 12500.0) / (10 ** (cnr_db / 10)) / 2)
    z = z + sigma * (rng.normal(size=len(z)) + 1j * rng.normal(size=len(z)))
    taps = np.sinc(np.arange(-32, 33) * 2 * 6250 / fs) * np.hamming(65)
    z = np.convolve(z, taps / taps.sum(), mode='same')
    d = np.angle(z[1:] * np.conj(z[:-1])) * fs / (2 * np.pi * dev)
    d = np.concatenate([[0.0], d])
    lp = np.sinc(np.arange(-48, 49) * 2 * 3400 / fs) * np.hamming(97)
    d = np.convolve(d, lp / lp.sum(), mode='same')
    return d[::up]


def test_image(w=320, h=240):
    """Colour bars over a grey ramp, a grid and a circle: hue, levels and sharpness at a glance"""
    img = np.zeros((h, w, 3), np.uint8)
    bars = [(255, 255, 255), (255, 255, 0), (0, 255, 255), (0, 255, 0), (255, 0, 255), (255, 0, 0), (0, 0, 255),
            (0, 0, 0)]
    for i, c in enumerate(bars):
        img[:h // 2, i * w // 8:(i + 1) * w // 8] = c
    ramp = (np.arange(w) * 255 // (w - 1)).astype(np.uint8)
    img[h // 2:3 * h // 4] = ramp[None, :, None]
    yy, xx = np.mgrid[3 * h // 4:h, 0:w]
    img[3 * h // 4:] = 40
    grid = ((xx % 16) == 0) | ((yy % 16) == 0)
    img[3 * h // 4:][grid] = 230
    cy, cx, r = h * 7 // 8, w // 2, h // 10
    ring = np.abs(np.hypot(yy - cy, xx - cx) - r) < 2
    img[3 * h // 4:][ring] = (255, 80, 0)
    return img


def save_wav(path, x, rate):
    x = np.clip(np.asarray(x) * 20000, -32768, 32767).astype('<i2')
    with wave.open(path, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(x.tobytes())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('mode', choices=sorted(MODES))
    ap.add_argument('image', help='a PNG/JPG, or "bars" for the test image')
    ap.add_argument('out')
    ap.add_argument('--rate', type=int, default=8000)
    a = ap.parse_args()
    if a.image == 'bars':
        img = test_image()
    else:
        from PIL import Image
        img = np.asarray(Image.open(a.image).convert('RGB'))
    x, _ = render(tones(a.mode, img), a.rate)
    save_wav(a.out, np.concatenate([np.zeros(a.rate // 2), x, np.zeros(a.rate // 2)]), a.rate)


if __name__ == '__main__':
    main()


def records(mode, img):
    """the image as the radio keeps it (src/services/sstv_modes.h): each frame's scans at the mode's width, in the
    order sent, one byte a pixel (0 black .. 255 white); returns bytes, frames x record"""
    _, fam, cols, lines, _ = MODES[mode]
    img = image_for(mode, img)
    out = []
    if fam in ('robot36', 'robot72', 'pd'):
        y, cr, cb = ycc(img)
    half = lambda v: v.reshape(-1, 2).mean(axis=1)
    if fam == 'robot36':
        for n in range(lines):
            pair = n - (n % 2)
            c = (cr if n % 2 == 0 else cb)[pair:pair + 2].mean(axis=0)
            out += [y[n], half(c)]
    elif fam == 'robot72':
        for n in range(lines):
            out += [y[n], half(cr[n]), half(cb[n])]
    elif fam == 'pd':
        for n in range(0, lines, 2):
            out += [y[n], cr[n:n + 2].mean(axis=0), cb[n:n + 2].mean(axis=0), y[n + 1]]
    else:
        for n in range(lines):
            out += [img[n, :, 1], img[n, :, 2], img[n, :, 0]]
    return np.concatenate([np.round(np.clip(v, 0, 255)) for v in out]).astype(np.uint8).tobytes()
