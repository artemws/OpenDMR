#!/usr/bin/env python3
"""Firmware update over the programming cable, without the bootloader's upgrade mode (PTT + SK1).

  py tools/debug/fw_update.py [--port COM6] [--baud auto|375000] [src/build/opendmr.bin]

With the program goes its firmware data (opendmr_data.bin beside it, or --data): the codec overlays and the fonts'
accented letters, to raw 0x200000 of the data flash (src/services/fwdata.h), its header sector last.

The running firmware (src/, with services/serial_update.c) gets the debug request 'D' 'U' "UPD!": it turns
the receiver off and stops everything (keys, knob, PTT, power switch: the interrupts are off), then its loader takes
the update program (updater/updater.bin, built from updater.c for the fixed address of that RAM, 0x44400, by
updater/build.sh; kept in git, so no compiler is needed here) and starts it. That program
shows a progress bar and writes the program flash as this tool asks: each 4 KB sector of the firmware area is
compared by CRC-32 and written only when it differs, then read back. At the end the radio restarts into the new
firmware. Where the cable loses or damages requests at the speed chosen (its short handshake went through), the
update goes on slower, down to 115200 (#267).

Only a firmware with that loader is written (its marker in the image), so the next update works the same way.
Not while transmitting (the radio refuses). The bootloader (below 0xC000) is never written: if anything goes wrong,
the upgrade mode and the stock firmware loader still work.
"""
import argparse
import json
import os
import struct
import sys
import time
import zlib

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'backup'))
from dm32_dump import GREEN, RED, Screen  # noqa: E402  the radio's screen: text rendered here
UPDATER = os.path.join(HERE, 'updater', 'updater.bin')
LOADER_MARKER = b'DM32-SERIAL-UPDATE-LOADER-1'  # src/services/serial_update.c
DEFAULT_BIN = os.path.join(HERE, '..', '..', 'src', 'build', 'opendmr.bin')
FLASH_BASE = 0xC000     # the firmware area of the program flash (opendmr.bin starts there)
FLASH_END = 0x100000    # the end of the 1 MB program flash (the stock firmware ended at 0xDE000)
SECTOR = 4096
DATA_FLAG = 0x80000000  # updater.c: an address of the data flash
DATA_BASE = 0x200000    # the firmware data (src/services/fwdata.h)
DATA_END = 0x280000
ERRORS = {1: 'the sector came in damaged', 2: 'address outside the firmware area', 3: 'read back different',
          4: 'the flash stayed busy', 5: 'the request was cut short'}


UART_CLOCK = 84000000 // 16  # the radio's UART: 84 MHz APB, baud = UART_CLOCK / divisor
FAST_DIVISORS = (7, 14, 21)  # 750000, 375000, 250000 baud: the fastest that answers. A CH340 loses a reply byte to
                             # the PC now and then at 375000 and up: a write checks its sector then (write_sector())
SWITCH_SETTLE_S = 0.05  # after a speed change, before talking (the radio waits about 0.4 s for 'H')
PROBE_DIVISORS = (7, 14, 16, 21)  # where a radio left in the update by an older run may be: 750000 ... 250000
BASE_DIVISOR = 46  # 115200 baud on the PC (the radio: UART_CLOCK / 46), where every cable works
SLOWER_DIVISORS = FAST_DIVISORS + (BASE_DIVISOR,)  # the steps down after sectors failed (#267)
DROP_S = 3.5  # quiet before a step down: garbage taken for the start of a request (a 'W' waiting for its 4 KB)
              # is dropped after about 2 s without a byte (BYTE_POLLS); every byte sent meanwhile restarts that
UPDATER_AREA = 0x44400  # updater/updater.ld: the update area, which the firmware's loader gives the program


def divisor_baud(divisor):
    return 115200 if divisor == BASE_DIVISOR else UART_CLOCK // divisor


class LinkError(RuntimeError):
    """A request lost or damaged on the cable (not a refusal of the radio): asked again at a slower speed"""


SPEEDS_FILE = os.path.join(os.path.expanduser('~'), '.opendmr-fw-speeds.json')  # the speed of each port


def remembered_speeds():
    try:
        with open(SPEEDS_FILE, encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def remember_speed(port_name, divisor):
    if port_name:
        speeds = remembered_speeds()
        speeds[port_name] = divisor
        try:
            with open(SPEEDS_FILE, 'w', encoding='utf-8') as f:
                json.dump(speeds, f)
        except OSError:
            pass


class Updater:
    def __init__(self, port):
        self.p = serial.Serial(port, 115200, timeout=1.0)

    def read(self, n, timeout=5.0):
        data = b''
        end = time.time() + timeout
        while len(data) < n and time.time() < end:
            data += self.p.read(n - len(data))
        if len(data) < n:
            raise RuntimeError('the radio did not answer (got %r)' % data)
        return data

    def wait_for(self, marker, timeout):
        data = b''
        end = time.time() + timeout
        while time.time() < end:
            data += self.p.read(max(1, self.p.in_waiting))
            if marker in data:
                return data
        return None

    def after(self, data, marker, n, timeout=3.0):
        """The n bytes after marker in data (a bytearray, read further into it as needed)."""
        end = time.time() + timeout
        while time.time() < end:
            k = data.find(marker)
            if k >= 0 and len(data) >= k + len(marker) + n:
                return bytes(data[k + len(marker):k + len(marker) + n])
            data += self.p.read(max(1, self.p.in_waiting))
        return None

    def start(self):
        """The radio into the update program: through the firmware's loader, or already there (a run cut short)."""
        self.p.reset_input_buffer()
        self.p.write(b'DUUPD!')
        data = bytearray(self.wait_for(b'DU', 3.0) or b'')
        if self.after(data, b'DU', 1, timeout=1.0) == bytes([0]):
            raise RuntimeError('the radio refused: transmitting')
        area = self.after(data, b'UPL1', 8) if data else None
        if area is None:
            data = self.probe()  # in the loader or the update program already?
            if data is None:
                raise RuntimeError('no answer: is the radio on, with this firmware, and the cable in?')
            data = bytearray(data)
            if self.after(data, b'UP', 2) == b'D1':
                return
            area = self.after(data, b'UPL1', 8)
        area, size = struct.unpack('>II', area)
        image = open(UPDATER, 'rb').read()
        if area != UPDATER_AREA or len(image) + SECTOR + 256 > size:
            raise RuntimeError('the firmware gives 0x%X (%d bytes), the update program needs 0x%X (%d bytes)'
                               % (area, size, UPDATER_AREA, len(image) + SECTOR + 256))
        self.p.write(b'L' + struct.pack('>II', area, len(image)) + image + struct.pack('>I', zlib.crc32(image)))
        reply = self.read(1)
        if reply != b'K':
            raise RuntimeError('the loader refused the update program: %r' % (reply + self.p.read(1)))
        self.p.write(b'J' + struct.pack('>I', area))
        if self.read(1) != b'J' or self.wait_for(b'UPD1', 3.0) is None:
            raise RuntimeError('the update program did not start')

    def probe(self):
        """'H' at the usual speed, then at the fast ones (an update cut short leaves the radio there)."""
        bauds = (115200,) + tuple(UART_CLOCK // d for d in PROBE_DIVISORS)
        for baud in bauds:
            self.p.baudrate = baud
            self.p.reset_input_buffer()
            self.p.write(b'H')
            data = self.wait_for(b'UP', 0.7)
            if data is not None:
                data = bytearray(data)
                if self.after(data, b'UP', 2, timeout=0.3) in (b'D1', b'L1'):
                    return data
            if baud != bauds[-1]:
                time.sleep(DROP_S)  # an 'H' at a wrong speed is garbage there, maybe the start of a request: dropped
        self.p.baudrate = 115200
        return None

    def speed_up(self, port_name=None, divisors=None):
        """The fastest speed the cable takes (the update program goes back to the old one if 'H' doesn't come). The
        one that worked on this port last time is tried first, the faster ones that failed there not again.
        divisors: only these (--baud with a number: that one), nothing remembered."""
        given = divisors is not None
        if not given:
            known = remembered_speeds().get(port_name)
            divisors = FAST_DIVISORS if known is None else tuple(d for d in FAST_DIVISORS if d >= known)
        else:
            port_name = None
        for divisor in divisors:
            if self.p.baudrate == divisor_baud(divisor):
                return
            if self.p.baudrate > divisor_baud(divisor) and not given:  # auto: already faster (a run cut short)
                continue
            if self.try_speed(divisor):
                remember_speed(port_name, divisor)
                return

    def try_speed(self, divisor, blind=False):
        """The radio and the PC at that speed: True; False: both back at the old one ('H' and 'Y' did not come).
        blind: the old speed garbles the radio's replies (a step down): its 'S' not waited for, the new speed tried
        anyway ('H' and 'Y' tell whether the radio went there), any reply at the old one taken as the radio there."""
        old = self.p.baudrate
        self.p.reset_input_buffer()
        self.p.write(b'S' + struct.pack('>H', divisor))
        try:
            reply = self.read(1, timeout=0.5 if blind else 3.0)
        except RuntimeError:
            reply = b''
        if reply != b'S' and not blind:
            raise LinkError('bad reply to S')
        time.sleep(0.02)
        self.p.baudrate = divisor_baud(divisor)
        time.sleep(SWITCH_SETTLE_S)
        self.p.reset_input_buffer()
        self.p.write(b'H')
        if self.wait_for(b'UPD1', 0.3) is not None:
            self.p.write(b'Y')  # both ways sound: the radio keeps the speed
            if self.wait_for(b'Y', 0.3) is not None:
                return True
        self.p.baudrate = old  # the radio goes back by itself: after 0.4 s at most (an older update program: 2 s)
        for wait in (0.5, 2.0, 2.0):
            time.sleep(wait)
            self.p.reset_input_buffer()
            self.p.write(b'H')
            if blind:
                time.sleep(0.3)
                if self.p.in_waiting:
                    return False
            elif self.wait_for(b'UPD1', 0.3) is not None:
                return False
        raise LinkError('lost the radio after trying %d baud' % divisor_baud(divisor))

    def slow_down(self, port_name=None):
        """A step down after requests failed at this speed (the short 'H' / 'Y' came through, 4 KB do not): the new
        speed in baud, None when already at 115200 or the radio is lost."""
        for divisor in SLOWER_DIVISORS:
            if divisor_baud(divisor) >= self.p.baudrate:
                continue
            for _ in range(3):
                time.sleep(DROP_S)  # quiet: a request cut short (garbage taken for one) is dropped on the radio's side
                try:
                    if self.try_speed(divisor, blind=True):
                        remember_speed(port_name, divisor)
                        return self.p.baudrate
                except LinkError:  # not heard at either speed: looked for
                    time.sleep(DROP_S)
                    if self.probe() is not None and self.p.baudrate <= divisor_baud(divisor):
                        return self.p.baudrate  # found there or slower (back at the start's 115200)
        return None

    def slower(self, fn, port_name=None):
        """fn() again at slower speeds while the cable loses or damages its requests"""
        while True:
            try:
                return fn()
            except LinkError as e:
                baud = self.slow_down(port_name)
                if baud is None:
                    raise
                print('\n%s: going on at %d baud' % (e, baud))

    def sector_crc(self, address):
        for _ in range(4):  # a reply lost or garbled at a fast speed: asked again
            self.p.reset_input_buffer()
            self.p.write(b'C' + struct.pack('>I', address))
            try:
                reply = self.read(5, timeout=1.0)
            except RuntimeError:
                continue
            if reply[0:1] == b'C':
                return struct.unpack('>I', reply[1:])[0]
            time.sleep(0.05)
        raise LinkError('no answer to C for 0x%X' % address)

    def write_sector(self, address, data):
        want = zlib.crc32(data)
        error = None
        for attempt in range(4):
            self.p.reset_input_buffer()
            self.p.write(b'W' + struct.pack('>I', address) + data + struct.pack('>I', want))
            try:
                reply = self.read(1, timeout=10.0)
            except RuntimeError:
                reply = b''
            if reply == b'K':
                return
            if reply == b'E':
                try:
                    error = self.read(1)[0]
                except RuntimeError:
                    error = 5
                if error not in (1, 5):  # damaged on the way: send it again
                    raise RuntimeError('sector 0x%X: %s' % (address, ERRORS.get(error, error)))
                continue
            # the reply lost or garbled (a CH340 at a fast speed): the sector says whether it was written
            time.sleep(0.05)
            if self.sector_crc(address) == want:
                return
        raise LinkError('sector 0x%X: %s' % (address, ERRORS.get(error, error) if error else 'no answer'))

    def progress(self, done, total):
        """The radio's progress bar; a lost reply does not matter"""
        self.p.write(b'P' + struct.pack('>HH', done, total))
        try:
            self.read(1, timeout=0.5)
        except RuntimeError:
            self.p.reset_input_buffer()

    def restart(self):
        """The watchdog resets the radio about 3 s after 'B' and stays on: turned off here over the cable as soon as
        the firmware answers (a firmware older than the watchdog restart would be reset again and again)."""
        self.p.write(b'B')
        self.read(1)
        self.p.baudrate = 115200
        end = time.time() + 15
        while time.time() < end:
            self.p.reset_input_buffer()
            ok = True
            for address, value in ((0x14010000, 0x5ada7200), (0x14010010, 0), (0x14010008, 0xC0000000),
                                   (0x14010000, 0)):  # WDG_LOCK open, WDG_EN off, the 60 s timeout, locked
                # the command line (docs/cli.md); a firmware before it: the old debug write 'D' 'V'
                line = b'mem set 0x%x 4 0x%x' % (address, value)
                time.sleep(0.05)
                self.p.reset_input_buffer()  # the last reply's rest
                self.p.write(b'Dt' + struct.pack('>H', len(line)) + line)
                if self.wait_for(b'Dt', 0.3) is None:
                    self.p.write(b'DV' + struct.pack('>IBI', address, 4, value))
                    if self.wait_for(b'DV', 0.3) is None:
                        ok = False
                        break
            if ok:
                return
        raise RuntimeError('the radio did not come back: the watchdog may reset it again and again (power it off)')


def bar(done, total, written, width=40):
    filled = (width * done) // total
    sys.stdout.write('\r[%s%s] %3d%%  %d/%d sectors, %d written' % ('#' * filled, '.' * (width - filled),
                                                                  (100 * done) // total, done, total, written))
    sys.stdout.flush()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('bin', nargs='?', default=DEFAULT_BIN, help='opendmr.bin (not the BFUV32 file)')
    ap.add_argument('--data', help='the firmware data (default: opendmr_data.bin beside the program)')
    ap.add_argument('--port', default='COM6')
    ap.add_argument('--all', action='store_true', help='write every sector, the same ones too')
    ap.add_argument('--baud', default='auto',
                    help='auto (default: the fastest the cable takes, remembered per port) or a speed, e.g. 375000')
    args = ap.parse_args()
    if args.baud != 'auto':
        try:
            divisor = (UART_CLOCK + (int(args.baud) // 2)) // int(args.baud)
        except ValueError:
            sys.exit('--baud: auto or a number')
        if not 4 <= divisor <= 46:  # 1.3 Mbaud ... 115200
            sys.exit('--baud %s: the radio takes 115200 to %d' % (args.baud, UART_CLOCK // 4))

    image = open(args.bin, 'rb').read()
    if image[:9] == b'BFUV32-V2':
        image = image[0x100:]  # the upgrade mode's header
    if LOADER_MARKER not in image:
        sys.exit('not our firmware with the cable update loader: not written')
    image += b'\xFF' * (-len(image) % SECTOR)
    if FLASH_BASE + len(image) > FLASH_END:
        sys.exit('too big for the firmware area: %d bytes' % len(image))
    program = [(FLASH_BASE + i, image[i:i + SECTOR]) for i in range(0, len(image), SECTOR)]

    data_path = args.data or os.path.join(os.path.dirname(args.bin),
                                          os.path.basename(args.bin).replace('_BFUV32', '').replace('.bin', '_data.bin'))
    if not os.path.exists(data_path):
        sys.exit('no firmware data %s (--data): the program alone would run without its codecs' % data_path)
    data = open(data_path, 'rb').read()
    if data[:8] != b'ODMRDAT1':
        sys.exit('%s is not firmware data' % data_path)
    data += b'\xFF' * (-len(data) % SECTOR)
    if DATA_BASE + len(data) > DATA_END:
        sys.exit('firmware data too big: %d bytes' % len(data))
    data_sectors = [(DATA_FLAG | (DATA_BASE + i), data[i:i + SECTOR]) for i in range(0, len(data), SECTOR)]
    # the header's sector last: a run cut short leaves no header that matches
    sectors = data_sectors[1:] + program + data_sectors[:1]

    u = Updater(args.port)
    t0 = time.time()
    u.start()
    if args.baud == 'auto':
        u.speed_up(args.port)
    elif divisor != 46:
        u.speed_up(divisors=(divisor,))
        if u.p.baudrate != UART_CLOCK // divisor:
            sys.exit('the cable did not take %s baud: the radio stays in the update at %d, run again (or --baud auto)'
                     % (args.baud, u.p.baudrate))
    print('the radio is in the update at %d baud (%d sectors, %s + %s)' % (u.p.baudrate, len(sectors),
          os.path.basename(args.bin), os.path.basename(data_path)))
    screen = Screen(u.p)
    screen.line('title', 'Firmware update')
    screen.line('chip', 'Do not power off', RED)
    screen.line('percent', '0%')
    written = 0

    def write(address, data):
        if args.all or u.sector_crc(address) != zlib.crc32(data):
            u.write_sector(address, data)
            return True
        return False

    def different():
        # A reply garbled on the way (a CH340 at a fast speed) looks like a sector that differs: such a sector is asked
        # again, and two replies that don't agree are the link's fault (a step down), not the sector's
        found = []
        for a, d in sectors:
            crc = u.sector_crc(a)
            if crc != zlib.crc32(d):
                if u.sector_crc(a) != crc:
                    raise LinkError('the CRC replies for 0x%X differ' % a)
                found.append(a)
        return found

    for n, (address, data) in enumerate(sectors):
        if u.slower(lambda: write(address, data), args.port):
            written += 1
        u.progress(n + 1, len(sectors))
        bar(n + 1, len(sectors), written)
        percent = (n + 1) * 100 // len(sectors)
        if (percent // 5 != n * 100 // len(sectors) // 5) or (n + 1 == len(sectors)):  # each 5 %: 1.7 KB a time
            screen.line('percent', '%d%%' % percent)
    # all written: checked once more before the restart
    bad = u.slower(different, args.port)
    for _ in range(2):  # a sector spoilt on the way (a CH340 at a fast speed): written again
        if not bad:
            break
        for a in bad:
            u.slower(lambda: u.write_sector(a, dict(sectors)[a]), args.port)
        bad = u.slower(different, args.port)
    if bad:
        sys.exit('\nstill different: %s (the radio stays in the update: run again)'
                 % ', '.join(hex(a & ~DATA_FLAG) + (' (data)' if a & DATA_FLAG else '') for a in bad))
    screen.line('title', 'Update done', GREEN)
    screen.line('chip', 'Restarting', GREEN)
    u.restart()
    print('\ndone in %.0f s, %d sectors written; the radio restarts' % (time.time() - t0, written))


if __name__ == '__main__':
    main()
