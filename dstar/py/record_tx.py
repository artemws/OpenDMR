"""Record one radio's D-STAR transmission with the other's discriminator (the receiver in M17 mode: its raw tap,
12000 samples at 19.2 kHz, 0.625 s) into dstar/data/cap/<name>.raw. The receiver on the sender's TX frequency.

  python dstar/py/record_tx.py name --tx COM23 --rx COM22 [--delay 0.3]
"""
import argparse
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', '..', 'tools', 'debug'))
import tx_check  # noqa: E402
from dm32dbg import ELF, Radio, Symbols  # noqa: E402
from radio import Radio as UiRadio  # noqa: E402

N = 12000


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('name')
    ap.add_argument('--tx', default='COM23')
    ap.add_argument('--rx', default='COM22')
    ap.add_argument('--delay', type=float, default=0.2, help='seconds after the recording starts: the PTT')
    a = ap.parse_args()
    tx_check.set_low_power(a.tx, True)
    s = Symbols(ELF)
    ui = UiRadio(a.tx)
    rx = Radio(a.rx)
    # recording first (1.5 s), the PTT --delay later: the start of the transmission in it
    rx.value_write(s.resolve('m17_raw_tap_n'), 4, 0)
    rx.value_write(s.resolve('m17_raw_hold'), 4, N + 1)
    time.sleep(a.delay)
    ui.ptt(True)
    time.sleep(N / 19200 + 0.3)
    ui.ptt(False)
    ui.close()
    n = rx.value_read(s.resolve('m17_raw_tap_n'), 4)
    tap = s.resolve('m17_raw_tap')
    raw = b''
    while len(raw) < 2 * N:
        raw += rx.mem_read(tap + len(raw), min(240, 2 * N - len(raw)))
    out = os.path.join(HERE, '..', 'data', 'cap')
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, a.name + '.raw'), 'wb').write(raw[:2 * min(n, N)])
    print('%s: %d samples' % (a.name, min(n, N)))


if __name__ == '__main__':
    main()
