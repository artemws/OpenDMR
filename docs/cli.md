# Cable command line

The firmware answers text commands over the programming cable: tests set the radio up, drive it and read its state by
words (no screenshots, no key sequences to reach a value), and debugging reads and writes memory and the chips'
registers. It is meant for scripts, not for people at the radio.

Code: `src/app/cli.c` (protocol, words, tables, help / version / state), `src/app/cli_ui.c` (UI and channel),
`src/app/cli_radio.c` (radio, APRS, messages, data), `src/app/cli_debug.c` (memory, calls, chips, flash).
Host: `tools/debug/radio.py` (tests), `tools/debug/dm32dbg.py` (debugging, addresses by the ELF's symbols).

The CPS's own requests stay binary and are not part of it (`src/services/cable_link.c`): `R` (read), `X` (write),
`C` (commands), `D K` (a sector's CRC), `D S` / `D Y` (speed), `D Z` (packed read), `D L` (receive log),
`D U` (firmware update).

## Protocol

| | Bytes |
|---|---|
| Request | `D` `t`, the line's length (2 bytes, big endian), the line (UTF-8, words separated by spaces) |
| Reply | `D` `t`, the text's length (2 bytes, big endian), the text |

The reply text is one of:

- `ok`
- `error: WORD`: the word that is wrong (an unknown command, a key, a value out of range), or `args` (too few or too
  many words), or a reason word listed with the command below
- `key=value` lines (`state`, `version`, the debug reads)
- bytes as they are: `mem read` only

Requests come at 115200 baud like the CPS's; the radio handles one at a time. `version` gives `proto`: it goes up when
a command changes in a way an older script would misread.

## From a script or the command line

```
py tools/debug/radio.py COM22 state channel
py tools/debug/radio.py COM22 set rx=43350000 tx=43350000 mode=P25 nac=293
py tools/debug/radio.py COM23 ptt on
```

The command line sends the words as they are and prints the reply (exit status 1 on an error). In Python:

```python
from radio import Radio
r = Radio('COM22')
r.command('set mode=DMR cc=1')        # 'ok', else RuntimeError with the radio's error
r.state('channel')['on_mode']         # 'DMR cc=1'
r.request('version')                  # the reply text as it came
r.key('star', mod='sk1'); r.ptt(True); r.ptt(False)
r.mode('vfo')                         # the home screen in VFO mode ('channel'), by the red key
```

## Commands

| Command | Reply | Does |
|---|---|---|
| `version` | `proto=` `git=` `build=` | The protocol and the firmware build |
| `help [GROUP]` | names | The command names (no usage text in the firmware: this page is the usage) |
| `state [GROUP]` | key=value | All groups, or one: `ui`, `channel`, `dual`, `radio`, `aprs`, `sms`, `ysf`, `sstv`, `reset`, `counters` |
| `set [vfo=A\|B] KEY=VALUE ...` | ok | The VFO or channel shown, or (`vfo=`) that VFO whatever is shown; see below |
| `dual on\|off` | ok | The dual watch on or off, as the editing screen's Dual watch tile does it (on: shown over the home screen) |
| `key NAME[+NAME] [press\|release\|long]` | ok | A key. NAME: `green red up down left right star hash 0`-`9 sk1 sk2 ptt`; `sk1+star` is star with SK1 held; no kind: pressed and released |
| `knob STEPS` | ok | The knob turned, + clockwise (-100 .. 100) |
| `ptt on\|off` | ok | The PTT pressed or released: the press or release event straight into the UI queue |
| `ptt press\|release` | ok | The PTT held down or let go as the button itself (without the PTT line's debounce, and also while the cable link is busy): the input task scans it with the keys (within 10 ms), so it gives the long press, the repeats while held, the VOX and the idle timers as the button does. `ptt off`, or the button pressed or let go, ends a `press` too. A script that dies leaves the PTT held, as with `ptt on`: the channel's TOT, when it has one, ends the transmission |
| `power off` | ok / `refused` | Saved as at power off (the input task saves the settings and what the screens keep), then dark: the knob is on, so the power stays on until it is turned off. Send only `reboot` after it (from 2 s on, the stall monitor also answers the cable, from its interrupt). A firmware where Auto Power Off doesn't stay off does the same here: the watchdog resets the radio about 8 s later (the start screen at about 10 s). `refused` while transmitting; a transmission that starts before the radio goes dark is ended as it goes dark |
| `sleep` | ok | The auto sleep now (the input task at its next check, within a second): screen, receiver, GPS and FM radio off. A key or the knob wakes the radio, and so does `key` / `knob` / `ptt` from the cable (that event does nothing else) |
| `redraw` | ok | The screen drawn again (`tools/debug/fshot.py` uses it per strip) |
| `notice LINE1 [LINE2] [KIND] [SECONDS]` | ok | A notice bubble: text ids (`src/ui/text/text.h` order), KIND `info tx ok error mail lock`, 3 s by default |
| `aprs beacon [FREQ [frame [FLAGS]]]` | ok / `refused` | A test APRS beacon (400 bits of HDLC flags; `frame`: a whole APRS frame from the radio's name, for the receiver's tests, after FLAGS flags, 1 to 64, default 32) on the channel, or on FREQ (10 Hz) |
| `aprs rx on\|off` | ok | The APRS receiver on any FM channel (`on`), or only where the channel's APRS configuration beacons on it (`off`); in RAM |
| `aprs position` | ok / `refused` | An APRS-over-DMR position report on the channel now |
| `aprs gateway ID` | ok | The APRS-over-DMR gateway's DMR ID (**written to flash**) |
| `aprs via afsk\|dmr\|both` | ok | Where positions go (**written to flash**) |
| `sms format N` | ok | The DMR text messages' format, `dmr_sms.h` (**written to flash**) |
| `sms send ID group\|private TEXT...` | ok / `refused` | A text message on the channel now |
| `sms call CALL TEXT...` | ok / `refused` | A text message to a callsign: M17 (`-` for all), APRS on an FM channel with APRS |
| `data MS [fail]` | ok / `refused` | A test data burst through the radio task (no DMR engine, no RF): "sent" for MS, or failing |
| `sstv rx on\|off` | ok | The SSTV receiver on any FM channel (the APRS receiver's recording), each image into the flash's received slot; in RAM |
| `sstv send rx\|tx` | ok / `refused` | The image of the received slot or of the slot to send, sent on the FM channel now (keys up, plain FM with the channel's CTCSS / DCS); `refused`: sending already. How it went: `state sstv` |
| `sstv stop` | ok | The sending ended (the transmitter off) |
| `sstv uplink FREQ` | ok | While transmitting FM: the carrier moved to FREQ (10 Hz, within 50 kHz of the channel's) without ending the transmission, as the SSTV page does it for a satellite's uplink Doppler (the carrier drops some 0.35 ms); ignored otherwise |
| `ssb tone HZ1 HZ2 usb\|lsb PEAK` | ok / `refused` | Test: an FM transmission (`ptt on`) goes on as SSB of one tone (HZ2 0) or two, the envelope's peak PEAK % (1 - 100) of the PA curve's top (`src/services/ssb_tx.c`); refused: not transmitting, already on |
| `ssb env LO HI HZ` | ok / `refused` | Test of the PA path, while transmitting FM: the frequency fixed, the PA drive a square wave between LO and HI (0 - 4095) at HZ |
| `ssb wave usb\|lsb PEAK` | ok / `refused` | Test, while transmitting FM: two synthetic vowels (125 and 173.9 Hz) through the mic's path (FIR, AGC) as SSB, the envelope's peak PEAK % |
| `ssb fm HZ AMP DRIVE` | ok / `refused` | Test of the FM path, while transmitting FM: the TX RAM a sine of AMP units at HZ plus 1000 and 1250 Hz at AMP / 4 (references), the PA drive fixed at DRIVE |
| `ssb off` | ok | Back to FM (releasing the PTT does it too) |
| `spectrum FIRST STEP COUNT SETTLE` / `spectrum read` / `spectrum off` | ok / `refused`; `passes`, `signal` | Test of the spectrum's sweep (`src/services/radio_sweep.c`), on the analog channel there is: the receiver steps over COUNT (2 - 160) frequencies from FIRST, STEP apart (10 Hz), SETTLE ms on each (1 - 200; the RSSI screen's spectrum: 10), over and over. `read`: the passes done and a hex byte per point (the raw signal, as `state radio` `signal`); `off`: back on the channel's frequency |

Errors besides `WORD`, `args` and `hex` (not an even number of hex digits): `busy` (the UI queue full), `refused` (the radio task did not take it: busy, or not
a channel of that mode), `screen` (`set`: the channel or VFO screen is not shown), `channel` (`set`: no channel).

Commands that write to flash change the radio for good: read the value first (`state aprs`, `state sms`) and set it
back after the test.

### Debugging

Addresses and functions come from the ELF of the firmware **on the radio** (`dm32dbg.py --elf`, names resolved by
`nm`): those of another build read or write the wrong place, or call into the middle of a function (the radio hangs).
Numbers: decimal or `0x` hex; WIDTH 1, 2 or 4 (the access, 8 / 16 / 32 bits).

| Command | Reply | Does |
|---|---|---|
| `mem read ADDR LEN` | the bytes | LEN bytes of memory as they are (up to about 1.5 KB a reply) |
| `mem write ADDR HEX` | ok | Bytes into memory (`0102ff`) |
| `mem get ADDR WIDTH` | `value=0x..` | One value read with that access |
| `mem set ADDR WIDTH VALUE` | `value=0x..` | One value written, read back |
| `mem bits ADDR WIDTH MASK VALUE` | `old=` `new=` | The mask's bits set to VALUE's, the others kept |
| `call ADDR [R0 [R1 [R2 [R3]]]]` | `r0=0x..` | A function called in the cable task, its result |
| `reboot` | none | The radio restarts as at power on |
| `fd read FIRST [COUNT]` | `XX=YYYY` lines | FD6818 registers read from the chip (hex) |
| `fm read REG` | `value=0x..` / `i2c` | An RDA5807M (FM broadcast) register |
| `fm write REG VALUE` | ok / `i2c` | An RDA5807M register written |
| `flash write ADDR HEX` | ok / `flash` | Bytes into the data flash window (the sector read, changed, written) |

`dm32dbg.py` keeps its subcommands (`mr mw mwb bits call fdr fda reboot`) and its `Radio` methods (`mem_read`,
`value_write`, `call` ...), now on these commands; the scripts using them (nxdn/, ysf/, dstar/, p25_soft/ captures,
`fkey.py`, `fshot.py`) did not change.

### set

```
set rx=43350000 tx=43350000 mode=P25 nac=293
set mode=DMR cc=1 ts=2
set mode=FM rx_tone=88.5 tx_tone=D023N power=1 sql=5 bw=12.5
```

| Key | Values |
|---|---|
| `rx`, `tx` | 10 Hz units (43350000 = 433.500 MHz), in the radio's bands |
| `mode` | `FM DMR AM USB LSB P25 NXDN M17 YSF D-STAR TETRA` |
| `ts` | 1, 2 |
| `power` | 0 .. 10: the power levels, 0 the master's (the settings' power) |
| `sql` | 0 .. 21 |
| `bw` | `12.5`, `25` |
| `rx_tone`, `tx_tone` | `none`, CTCSS `88.5`, DCS `D023N` / `D023I` |
| `cc` | DMR colour code 0 .. 15 |
| `nac` | P25 NAC, hex, 0 .. FFF |
| `ran` | NXDN RAN 0 .. 63 |
| `rate` | NXDN only: `48` (NXDN48), `96` (NXDN96) |
| `can` | M17 CAN 0 .. 15 |
| `dgid` | YSF DG-ID 0 .. 99 |

- Only the keys given change. All are checked first: one wrong word and nothing is set (`error: nac=FFFF`).
- The mode's own value (`cc nac ran can dgid`) must belong to the mode the channel will have (`set mode=P25 cc=1`
  is `error: cc`).
- VFO screen: the VFO shown, as the keys change it: in RAM, saved at power off.
- Channel screen: the channel shown, in RAM only: back to the codeplug's when the channel is loaded again (another
  channel, the VFO and back, power off). The codeplug is never written.
- `vfo=A` / `vfo=B`: that VFO, whatever screen is on top (the dual watch too: its paths are loaded again). Without
  it, any screen other than the channel or VFO screen gives `error: screen`: go home first (`key red long`).
- The radio is tuned to it before the reply (`ok` about 50 ms after the screen took it).

### state

| Group | Keys |
|---|---|
| `ui` | `screen` (vfo, channel, list, channel_grid (the editing screen: `row` the tile, `value` its value), channel_value, ... other), a list's `title sel count row value`, `home` (vfo / channel) |
| `dual` | `dual` (on / off), `dual_path1` `dual_path2` (A, B: the VFOs; else the channel's number), `dual_selected`, `dual_current` and `dual_tx` (1 / 2: the selected path, the one on the radio now, the one the PTT would transmit on), `dual_state` (watching, checking, receiving, hang) |
| `channel` | VFO: `vfo rx tx mode scan`; channel: `channel name rx tx mode zone scan` (as stored); `use` (mode ts sql power bw tg in use); `on_rx on_tx on_name on_mode`: the channel the radio is on, key and `set` changes included, with its mode's value (`DMR cc=1`, `P25 NAC 293`, `NXDN ran=1 rate=48`, `M17 can=0`, `YSF dgid=0`, `FM rx_tone=none tx_tone=none`) |
| `radio` | `receiving transmitting radio dbm signal noise lockouts rf_lock rf_chip rf_name rf_on_air` |
| `aprs` | `aprs_via aprs_gateway aprs_flags aprs_lat aprs_lon` |
| `sms` | `sms_format`, `sms_mode` (channel's mode for messages, -1 none), `sms_state` (0 sending .. 3 failed), `sms_inbox`, `sms_outbox`, `sms_unread` |
| `sms` | `sms_format` |
| `ep` | DMR Enhanced Privacy receiver (docs/dmr-ep.md): `ep_keys_in_codeplug ep_key0..7` (algorithm, id: never the key) `ep_call_*` (the call now: encrypted, key found, algorithm, key id, MI) `ep_rx_ints ep_rx_voice ep_rx_emb_pi_bit` (bursts the chip reported before any filter: all, voice, with bit 17 set) `ep_lc_last` (FLCO, FID, service options of the last LC) `ep_pi_*` (PI headers seen, of an algorithm we do, without a key, the last one's 10 bytes) `ep_field` (burst F's algorithm and key id read / not read) `ep_iv` (the voice's IV, whole superframes: read / not read / equal to the MI we step to / MI set again by it) `ep_late_entries` (calls joined from the voice alone) `ep_ready_calls` (encrypted calls we got a cipher for) `ep_keys_read` (reads of the codeplug's key block: ok / failed) `ep_tx` (transmissions: encrypted, in the clear without a key slot on the channel, in the clear with a slot that has no key; the last slot) `ep_soft` (the software receiver's counters: audio halves missed, the longest busy / decode time in us, syncs, voice lost, EMBs) `ep_bursts_decrypted ep_bursts_muted ep_data_by_type` (data bursts by type: good/bad CRC) |
| `ysf` | `ysf_active ysf_src ysf_dst ysf_dgid ysf_has_location ysf_lat ysf_lon`: the last YSF call (the fields stay after it ends), its position from the DT fields |
| `sstv` | `sstv_rx`: wanted (1 / 0), state (0 off, 1 listening, 2 receiving), mode (`sstv_modes.h` order), frames decoded/stored/of all, sync %, offset Hz, images begun, frames dropped; `sstv_tx`: state (0 idle, 1 keying, 2 sending), last result (0 done, 1 cancelled, 2 no image, 3 refused), mode, frames sent/of all, frames late, sendings begun; `sstv_slot_rx` `sstv_slot_tx`: valid, mode (-1 none), frames written/of all, end mark (0 complete, 15 ended early, 255 open) |
| `reset` | `reset`: why the radio started: `power_on` (nothing kept in RAM through it), `software` (`reboot`, the CPS's restart), `stall` or `exception` (the watchdog after one), `other` (RAM kept, no mark and no record: a quick power off and on, say). The first start after an update that changes the size of `.bss` reads `power_on` (the kept RAM moves); `reset_record`: for a stall what (1 tick, 2 main task) pc tick task ms, for an exception 0x100 + its number, pc psr lr ms (hex, 0 after the others); `watchdog_resets` since the power on; `uptime_ms` |
| `counters` | Counted since the start where something is lost, 0 when all went well: `ui_drops` (posts the full UI queue refused; only refused key events are lost: a data change waits for the next one, knob steps are posted again), `flash_timeouts` (a flash erase or program still busy at its time limit), `cable_overruns` `gps_overruns` (times the cable's or the GPS's UART lost bytes, its receive FIFO full: events, not bytes, and a lower bound) |

Values are read from the cable task: one may be an event old.

## Two radios: the usual test

1. `state ui`, `state channel` on both: note what to restore.
2. `set` both: the same `rx tx mode` and the mode's value (`nac`, `cc` ...); a radio in dual watch: `set vfo=A|B`.
3. `state channel` on both: compare `on_rx on_tx on_mode`; stop if they differ, nothing transmitted.
4. `ptt on`, read the receiver's `state radio` / what the test needs, `ptt off`. Repeat for each case.
5. After **all** the cases: `set` both back to what step 1 read (and any flash value back).

Flashing a radio restarts it: VFO changes made by keys or `set` that were not saved (power off) are gone.

## Adding a command

1. A function `static void run_x(cli_args_t *args, cli_out_t *out)` in the file of its part (`cli_ui.c`,
   `cli_radio.c`, `cli_debug.c`, or a new `cli_*.c` whose table is added to `COMMANDS` / `STATES` in `cli.c`).
2. A row `{"group verb", "", run_x}` in that table (the usage string stays empty while flash is short; the usage is a
   comment above the row and a line in this page).
3. Words: `args->word[i]`, `cli_value(args, "key")`, `cli_number(out, word, min, max, &n)` (signed),
   `cli_unsigned(...)` (addresses), `cli_hex(out, word, &data, &n)` (bytes, decoded in place). Reply: `cli_ok`,
   `cli_error(out, "%s", word)`, `cli_put(out, "key", "%u", v)`, `cli_raw(out, data, n)`.
4. Anything that changes the UI goes to the UI task (`ui_post()`), as `set` and `key` do: the command runs in the
   cable task.
5. This page: the command's row, its replies.
6. `proto` (`CLI_PROTOCOL`) goes up when an existing command's words or reply change.
