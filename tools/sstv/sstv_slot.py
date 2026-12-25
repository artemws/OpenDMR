"""The radio's SSTV slots over the cable (src/services/sstv_store.h, #662): an image into the slot to send, a slot's
image out as a PNG.

  sstv_slot.py put PORT MODE IMAGE      the image (PNG/JPG, or "bars") into the slot to send, as MODE's records
  sstv_slot.py get PORT rx|tx OUT.png   a slot's image at the mode's size (frames not there: black)
  sstv_slot.py info PORT                both slots' headers

The slot written with the CPS's 'X' sector writes at 115200 (a Robot 36 image: about 30 s), read with 'R' 1."""
import argparse
import os
import struct
import sys
import time
import zlib

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sstv_gen  # noqa: E402

SECTOR = 0x1000
CHUNK_WRITE = 1024
CHUNK_READ = 1024
SLOTS = {'rx': 0x300000, 'tx': 0x400000}
MARKS, END_MARK, DATA = 256, 1024, 4096
NAMES = list(sstv_gen.MODES)  # the firmware's order (sstv_modes.h)


class Link:
    def __init__(self, port):
        import serial
        self.p = serial.Serial(port, 115200, timeout=0.5)
        time.sleep(0.2)

    def request(self, data, n):
        self.p.reset_input_buffer()
        self.p.write(data)
        return self.p.read(n)

    def sector_crc(self, address):
        for _ in range(3):
            got = self.request(b'DK' + struct.pack('>I', address), 6)
            if got[:2] == b'DK' and len(got) == 6:
                return struct.unpack('>I', got[2:])[0]
            time.sleep(0.1)
        return None

    def read(self, address, length):
        out = b''
        while len(out) < length:
            n = min(CHUNK_READ, length - len(out))
            for _ in range(3):
                got = self.request(b'R\x01' + struct.pack('>IH', address + len(out), n), 3 + n)
                if len(got) == 3 + n and got[0:1] == b'R':
                    out += got[3:]
                    break
                time.sleep(0.3)
            else:
                sys.exit('read 0x%06X failed' % (address + len(out)))
        return out

    def put_sector(self, address, sector):
        want = zlib.crc32(sector)
        for _ in range(4):
            if (self.request(b'X\x01' + struct.pack('>I', address // SECTOR)[1:], 2) == b'X\x01' and
                    all(self.request(b'X\x02' + struct.pack('>IH', address + at, CHUNK_WRITE) +
                                     sector[at:at + CHUNK_WRITE], 2) == b'X\x02'
                        for at in range(0, SECTOR, CHUNK_WRITE)) and
                    self.request(b'X\x03', 2) == b'X\x03' and self.sector_crc(address) == want):
                return
            time.sleep(0.3)
        sys.exit('sector 0x%06X could not be written' % address)

    def close(self):
        self.p.write(b'C\x05')  # the CPS's close: the radio's CPS screen goes
        self.p.read(1)


def slot_bytes(mode, img):
    vis, _, cols, lines, _ = sstv_gen.MODES[mode]
    rec = sstv_gen.records(mode, img)
    frames = lines // 2 if sstv_gen.MODES[mode][1] == 'pd' else lines
    record = len(rec) // frames
    head = b'SSTV' + bytes([1, vis, 0, 0]) + struct.pack('<HHHHIIh', cols, lines, frames, record,
                                                        int(time.time()), 0, 0)
    out = bytearray(b'\xff' * (DATA + len(rec)))
    out[:len(head)] = head
    out[MARKS:MARKS + frames] = b'\x00' * frames
    out[END_MARK] = 0
    out[DATA:] = rec
    out += b'\xff' * (-len(out) % SECTOR)
    return bytes(out)


def header(link, slot):
    h = link.read(SLOTS[slot], 64)
    if h[:4] != b'SSTV' or h[4] != 1:
        return None
    cols, lines, frames, record, t, freq, offset = struct.unpack_from('<HHHHIIh', h, 8)
    mode = next((m for m in NAMES if sstv_gen.MODES[m][0] == h[5]), None)
    marks = link.read(SLOTS[slot] + MARKS, frames)
    end = link.read(SLOTS[slot] + END_MARK, 1)[0]
    return dict(mode=mode, cols=cols, lines=lines, frames=frames, record=record, time=t, freq=freq * 10,
                offset=offset, written=sum(1 for b in marks if b == 0), marks=marks, end=end)


def to_rgb(mode, recs, have):
    """the records back to RGB at the mode's size (sstv_modes.c sstv_line_rgb() at full width)"""
    _, fam, cols, lines, _ = sstv_gen.MODES[mode]
    rgb = np.zeros((lines, cols, 3))
    up = lambda v: np.repeat(v, 2)

    def ycc_rgb(y, cr, cb):
        y, cr, cb = (y - 16) * 255 / 219, (cr - 128) * 255 / 224, (cb - 128) * 255 / 224
        return np.stack([y + 1.402 * cr, y - 0.344136 * cb - 0.714136 * cr, y + 1.772 * cb], -1)

    for f, r in enumerate(recs):
        if not have[f]:
            continue
        r = np.frombuffer(r, np.uint8).astype(float)
        if fam == 'robot36':
            pair = f ^ 1
            c = up(r[cols:])
            o = up(np.frombuffer(recs[pair], np.uint8).astype(float)[cols:]) if pair < len(recs) and have[pair] \
                else np.full(cols, 128.0)
            cr, cb = (c, o) if f % 2 == 0 else (o, c)
            rgb[f] = ycc_rgb(r[:cols], cr, cb)
        elif fam == 'robot72':
            h = cols // 2
            rgb[f] = ycc_rgb(r[:cols], up(r[cols:cols + h]), up(r[cols + h:]))
        elif fam == 'pd':
            y0, cr, cb, y1 = r[:cols], r[cols:2 * cols], r[2 * cols:3 * cols], r[3 * cols:]
            rgb[2 * f] = ycc_rgb(y0, cr, cb)
            rgb[2 * f + 1] = ycc_rgb(y1, cr, cb)
        else:
            g, b, rr = r[:cols], r[cols:2 * cols], r[2 * cols:]
            rgb[f] = np.stack([rr, g, b], -1)
    return np.clip(np.round(rgb), 0, 255).astype(np.uint8)


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('put')
    p.add_argument('port')
    p.add_argument('mode', choices=NAMES)
    p.add_argument('image')
    p = sub.add_parser('get')
    p.add_argument('port')
    p.add_argument('slot', choices=SLOTS)
    p.add_argument('out')
    p = sub.add_parser('info')
    p.add_argument('port')
    a = ap.parse_args()
    link = Link(a.port)
    t0 = time.time()
    if a.cmd == 'put':
        if a.image == 'bars':
            img = sstv_gen.test_image()
        else:
            from PIL import Image
            img = np.asarray(Image.open(a.image).convert('RGB'))
        data = slot_bytes(a.mode, img)
        base = SLOTS['tx']
        link.put_sector(base, b'\xff' * SECTOR)  # no image while it is written
        for at in range(SECTOR, len(data), SECTOR):
            link.put_sector(base + at, data[at:at + SECTOR])
            print('\r%3d%%' % (100 * at // len(data)), end='', flush=True)
        link.put_sector(base, data[:SECTOR])
        print('\r%d KB in %.0f s' % (len(data) // 1024, time.time() - t0))
    elif a.cmd == 'info':
        for s in SLOTS:
            h = header(link, s)
            if h:
                h.pop('marks')
            print(s, h)
    else:
        h = header(link, a.slot)
        if not h or not h['mode']:
            sys.exit('no image in the slot')
        data = link.read(SLOTS[a.slot] + DATA, h['frames'] * h['record'])
        recs = [data[k * h['record']:(k + 1) * h['record']] for k in range(h['frames'])]
        have = [b == 0 for b in h['marks']]
        from PIL import Image
        Image.fromarray(to_rgb(h['mode'], recs, have)).save(a.out)
        print('%s %d/%d frames, end 0x%02X, offset %d Hz, %.0f s' % (h['mode'], h['written'], h['frames'], h['end'],
                                                                   h['offset'], time.time() - t0))
    link.close()


if __name__ == '__main__':
    main()
