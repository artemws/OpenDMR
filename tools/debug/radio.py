#!/usr/bin/env python3
"""The radio's test interface over the programming cable (src/app/cli.c, docs/cli.md): one text
command, its text reply, so a test drives the radio and reads its state by words, without screenshots or the ELF.

    from radio import Radio
    r = Radio('COM22')
    r.command('set rx=43350000 tx=43350000 mode=P25 nac=293')   # 'ok', or RuntimeError('error: nac=...')
    r.state()                      # {'screen': 'vfo', 'rx': '43350000', 'on_mode': 'P25 NAC 293', ...}
    r.state('channel')             # one group: ui, channel, radio, aprs
    r.key('star')                  # a press and release; r.key('star', long=True); r.key('up', mod='sk1')
    r.ptt(True); ...; r.ptt(False)
    r.home()                       # back to the channel or VFO screen
    r.main_menu('Scan lockouts')   # the main menu, then that row (by its name as shown), opened
    r.edit('Lockout')              # the editing screen (menu key held), on that tile
    r.tune(144.1)                  # VFO: the receive frequency typed in, checked
    r.wait(lambda s: s['scan'] == 'on', 3)

From the command line, any command as it is sent (exit status 1 on an error):
    py tools/debug/radio.py COM22 state channel
    py tools/debug/radio.py COM22 set mode=DMR cc=1
    py tools/debug/radio.py COM23 ptt on
"""
import struct
import sys
import time

import serial

HOME_SCREENS = ('vfo', 'channel')


class Radio:
    def __init__(self, port, baud=115200):
        self.port = serial.Serial(port, baud, timeout=0.1)
        time.sleep(0.05)

    def close(self):
        self.port.close()

    # ---- the interface: 'D' 't', two length bytes, the line; the reply the same way
    def request(self, line, wait=2.0):
        """The reply's text, as it came ("ok", "error: WORD" or key=value lines)"""
        data = line.encode('utf-8')
        for _ in range(3):
            self.port.reset_input_buffer()
            self.port.write(b'Dt' + struct.pack('>H', len(data)) + data)
            buf = b''
            end = time.time() + wait
            while time.time() < end:
                buf += self.port.read(max(1, self.port.in_waiting))
                i = buf.find(b'Dt')
                if i >= 0 and len(buf) - i >= 4:
                    n = struct.unpack('>H', buf[i + 2:i + 4])[0]
                    if len(buf) - i >= 4 + n:
                        return buf[i + 4:i + 4 + n].decode('utf-8', 'replace')
            time.sleep(0.05)
        raise RuntimeError('no answer to %r (a firmware without "D t", locked, or busy?)' % line)

    def command(self, line):
        """A command that answers "ok": RuntimeError with the radio's error otherwise"""
        reply = self.request(line).strip()
        if reply != 'ok':
            raise RuntimeError('%s: %s' % (line, reply))
        return reply

    # ---- keys
    def key(self, name, long=False, mod=None, settle=0.15):
        """A press and release ('star', 'up' ...), held long with long=True, SK1 / SK2 held with mod='sk1'"""
        self.command('key %s%s%s' % (mod + '+' if mod else '', name, ' long' if long else ''))
        time.sleep(settle)

    def keys(self, *names, settle=0.12):
        for n in names:
            self.key(n, settle=settle)

    def knob(self, steps, settle=0.15):
        """The knob turned steps (+ clockwise)"""
        self.command('knob %d' % steps)
        time.sleep(settle)

    def ptt(self, on):
        self.command('ptt on' if on else 'ptt off')

    def set(self, **values):
        """The VFO or channel shown: r.set(rx=43350000, mode='P25', nac='293')"""
        return self.command('set ' + ' '.join('%s=%s' % kv for kv in values.items()))

    def notice(self, line1, line2=None, kind='info', seconds=3):
        """A notice bubble: text ids (src/ui/text/text.h order), kind info / tx / ok / error / mail / lock"""
        self.command('notice %d %d %s %d' % (line1, 0xFFFF if line2 is None else line2, kind, seconds))

    def redraw(self):
        self.command('redraw')

    # ---- APRS, text messages, data
    def set_aprs_gateway(self, dmr_id):
        """Store the APRS-over-DMR gateway (24 bit DMR ID) in the firmware's own flash block, without the CPS"""
        self.command('aprs gateway %d' % dmr_id)
        return dmr_id

    def set_aprs_via(self, via):
        """Where APRS positions are sent: 0 / 'afsk', 1 / 'dmr', 2 / 'both'"""
        self.command('aprs via %s' % (('afsk', 'dmr', 'both')[via] if isinstance(via, int) else via))
        return via

    def _accepted(self, line):
        return self.request(line).strip() == 'ok'

    def beacon(self, frequency=0):
        """A test APRS beacon (400 bits of flags) on the channel (0) or on frequency (10 Hz); True: accepted"""
        return self._accepted('aprs beacon %d' % frequency)

    def dmr_position(self):
        """An APRS-over-DMR position report on the channel now; True: accepted"""
        return self._accepted('aprs position')

    def sms_format(self, fmt):
        """The DMR text messages' format: 0 Hytera, 1 Motorola, 2 DMR; True: set"""
        return self._accepted('sms format %d' % fmt)

    def sms(self, dst, text, group=False):
        """A text message on the channel now (DMR: to the radio / talk group dst); True: accepted"""
        return self._accepted('sms send %d %s %s' % (dst, 'group' if group else 'private', text))

    def sms_call(self, call, text):
        """A text message to a callsign (M17: '-' for all; APRS on an FM channel with APRS); True: accepted"""
        return self._accepted('sms call %s %s' % (call, text))

    def data(self, ms, fail=False):
        """A test data burst through the radio task (no DMR engine, no RF): sent for ms, or failing; True: accepted"""
        return self._accepted('data %d%s' % (ms, ' fail' if fail else ''))

    # ---- the state
    def state(self, group=''):
        text = self.request(('state ' + group).strip())
        if text.startswith('error'):
            raise RuntimeError(text.strip())
        return dict(line.split('=', 1) for line in text.splitlines() if '=' in line)

    def wait(self, condition, timeout=3.0, every=0.05):
        """The state once condition(state) holds; RuntimeError (with the last state) after timeout s"""
        end = time.time() + timeout
        while True:
            s = self.state()
            if condition(s):
                return s
            if time.time() > end:
                raise RuntimeError('timed out; state: %s' % s)
            time.sleep(every)

    # ---- getting somewhere

    def home(self):
        """The channel or VFO screen (the back key held: home)"""
        if self.state('ui')['screen'] not in HOME_SCREENS:
            self.key('red', long=True)
        return self.wait(lambda s: s['screen'] in HOME_SCREENS)

    def mode(self, which):
        """The home screen in 'channel' or 'vfo' mode, as the short red key switches it (saved with the settings)"""
        self.home()
        if self.state('ui')['home'] != which:
            self.key('red')
        return self.wait(lambda s: s['home'] == which)

    def row(self, name, timeout=3.0):
        """In the list on top, the selection moved to the row of that name (as shown, its language)"""
        s = self.state('ui')
        for _ in range(int(s.get('count', '0') or 0) + 1):
            if s.get('row') == name:
                return s
            self.key('down', settle=0.05)
            s = self.state('ui')
        raise RuntimeError('no row %r in %s' % (name, s.get('title')))

    def main_menu(self, *rows):
        """The main menu, then each row by name opened in turn: main_menu('Options', 'Display options')"""
        self.home()
        self.key('green')
        s = self.wait(lambda s: s['screen'] == 'list')
        for name in rows:
            title = s.get('title')
            self.row(name)
            self.key('green')
            s = self.wait(lambda s: s.get('title') != title or s['screen'] != 'list')
        return s

    def edit(self, tile=None):
        """The editing screen of the home screen (the menu key held), on that tile if given (its name as shown;
        'RX' / 'TX' the frequency cards). The right key walks the tiles in reading order (down keeps the column)"""
        self.home()
        self.key('green', long=True)
        s = self.wait(lambda s: s['screen'] == 'channel_grid')
        if not tile:
            return s
        for _ in range(int(s.get('count', '0') or 0) + 1):
            if (s.get('row') == tile) or ((tile in ('RX', 'TX')) and s.get('row', '').startswith(tile)):
                return s
            self.key('right')  # a shorter settle loses moves
            s = self.state('ui')
        raise RuntimeError('no tile %r on the editing screen' % tile)

    def tune(self, mhz, attempts=3):
        """VFO: the receive frequency typed in, all its digits, again if it did not take (10 Hz units in the state);
        r.set(rx=..., tx=...) sets it without the keys"""
        units = int(round(mhz * 100000))
        self.home()
        for _ in range(attempts):
            self.keys(*('%08d' % units), settle=0.15)  # 8 digits: the entry ends by itself
            time.sleep(0.2)
            s = self.state()
            if s.get('rx') == str(units):
                return s
            self.home()
        raise RuntimeError('tune %.5f: the VFO is on %s' % (mhz, s.get('rx')))


def main():
    sys.stdout.reconfigure(encoding='utf-8')  # channel names in Chinese
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    reply = Radio(sys.argv[1]).request(' '.join(sys.argv[2:]) or 'state')
    print(reply.rstrip())
    sys.exit(1 if reply.startswith('error') else 0)


if __name__ == '__main__':
    main()
