"""Record the hotspot's D-Star transmission with our receiver's discriminator (the M17 raw tap: 12000 samples at
19.2 kHz, 0.625 s) into dstar/data/cap/<name>.raw. The receiver on the hotspot's TX frequency in M17 mode; the file is
played in a loop with gaps and the recording starts in the gap after the first play, so the next play's bit sync and
header are in it.

  python dstar/py/capture.py <frame file on the hotspot> <name> [--rx COM22] [--level 128] [--freq 439000000]

PISTAR_HOST / PISTAR_PASS from the environment (nxdn/py/pi.py). The transmitter is stopped after.
"""
import argparse
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'tools', 'debug'))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'nxdn', 'py'))
import pi  # noqa: E402
from dm32dbg import ELF, Radio, Symbols  # noqa: E402
from radio import Radio as UiRadio  # noqa: E402

N = 12000


def hotspot(c, cmd):
    return pi.run(c, "echo '%s' | sudo -S %s 2>&1 | grep -v password" % (os.environ['PISTAR_PASS'], cmd))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('file')
    ap.add_argument('name')
    ap.add_argument('--rx', default='COM22')
    ap.add_argument('--level', type=int, default=128)
    ap.add_argument('--freq', type=int, default=439000000)
    ap.add_argument('--dbm', type=int, default=-90, help='the signal: above this level')
    ap.add_argument('--gap', type=float, default=1.0, help='seconds off air between plays')
    ap.add_argument('--at', type=float, default=None,
                    help='instead: record this many seconds after the signal came up (one play, no gap)')
    a = ap.parse_args()

    s = Symbols(ELF)
    c = pi.connect()
    # played in a loop with a gap of --gap s: recording from the end of the first play + gap - 0.5 s catches the next
    # play's bit sync and header
    env = 'P25TX_ARGS=/usr/local/p25tx/files/%s --rx 434000000 --tx %d --loop --gap %g --max 20 --level %d' % (
        a.file, a.freq, a.gap, a.level)
    hotspot(c, "sh -c 'mkdir -p /run/p25tx && echo \"%s\" > /run/p25tx/env && systemctl start p25tx'" % env)
    try:
        ui = UiRadio(a.rx)
        end = time.time() + 15
        on = False
        while time.time() < end:
            st = ui.state()
            level = int(st.get('dbm', '-200'))
            if not on and level > a.dbm:
                on = True
                print('signal %d dBm' % level)
                if a.at is not None:
                    break
            elif on and level < a.dbm - 10:
                break
        else:
            raise SystemExit('no signal above %d dBm, then below' % a.dbm)
        ui.close()
        time.sleep(a.at if a.at is not None else max(0.0, a.gap - 0.5))
        rx = Radio(a.rx)
        rx.value_write(s.resolve('m17_raw_tap_n'), 4, 0)
        rx.value_write(s.resolve('m17_raw_hold'), 4, N + 1)
        print('end of the first play: recording')
        time.sleep(N / 19200 + 0.3)
    finally:
        hotspot(c, '/usr/local/p25tx/p25tx-ctl stop')
    n = rx.value_read(s.resolve('m17_raw_tap_n'), 4)
    tap = s.resolve('m17_raw_tap')
    raw = b''
    while len(raw) < 2 * N:
        raw += rx.mem_read(tap + len(raw), min(240, 2 * N - len(raw)))
    out = os.path.join(HERE, '..', 'data', 'cap')
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, a.name + '.raw'), 'wb').write(raw[:2 * min(n, N)])
    print('%s: %d samples' % (a.name, min(n, N)))
    print(pi.run(c, 'journalctl -u p25tx -n 12 --no-pager -o cat'))


if __name__ == '__main__':
    main()
