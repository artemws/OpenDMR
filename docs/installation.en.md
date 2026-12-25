# OpenDMR installation guide

Replacing the stock firmware of the **Baofeng DM-32 / DM-32UV** with OpenDMR, updating it later, and going back to
the stock firmware. Español: [installation.es.md](https://github.com/va3bpf/opendmr-languages/blob/main/docs/installation.es.md) · 中文：[installation.md](installation.md). Using the radio afterwards: the
[user manual](manual.en.md).

> ⚠️ **Flashing can brick the radio. You do it at your own risk.**
> **The first step must be the backup**: the data flash holds **this radio's own transmit and receive calibration**,
> which can't be recovered from another radio.
> With a backup everything can be put back, even after a failed write: the chip has a bootloader in ROM, so a damaged
> program flash can always be written again.

## Contents

1. [What you need](#1-what-you-need)
2. [Backup (required)](#2-backup-required)
3. [Writing the firmware](#3-writing-the-firmware)
4. [First start](#4-first-start)
5. [Writing the codeplug](#5-writing-the-codeplug)
6. [Updating](#6-updating)
7. [Going back to the stock firmware](#7-going-back-to-the-stock-firmware)
8. [Troubleshooting](#8-troubleshooting)

---

## 1. What you need

### The release

Download **`OpenDMR-<version>.zip`** from the Releases page and unzip it into a folder (run all the commands below in
that folder). It holds:

| File | What for |
|---|---|
| `opendmr.bin` | The firmware |
| `opendmr_BFUV32.bin` | The same firmware with the header of the stock update mode (special cases only, as in [7](#7-going-back-to-the-stock-firmware)) |
| `opendmr_data.bin` | The firmware data: the vocoders and the accented letters, at 0x200000 of the data flash, written with `opendmr.bin` |
| `tools/backup/dm32_dump.py`, `tools/backup/dumper/dumper.bin` | Backup / write tool (through the chip's bootloader) |
| `tools/fonts/ttf/RobotoCondensed-VF.ttf` | The font that tool uses for the text on the radio's screen |
| `tools/debug/fw_update.py`, `tools/debug/updater/updater.bin` | Updates (while the radio runs OpenDMR) |
| `tools/debug/pin_wipe.py` | Clears a forgotten power-on / lock PIN (radio off, run, switch on within 30 s; codeplug and settings kept) |
| `tools/ids/id_db.py` | Builds and writes the DMR ID database with places (user manual, section 13) |
| `tools/common/cable_speed.py` | The cable speed setting (`--baud`) these tools share |
| `docs/manual.md`, `docs/manual.en.md`, `docs/manual/` | User manual |
| `opendmr-cps.html` | Our codeplug software (OpenDMR CPS): double-click it, in Chrome / Edge; see [5](#5-writing-the-codeplug) |
| `docs/installation.md`, `docs/installation.en.md`, `README.md`, `README.en.md` | This guide, the project's README |
| `licences/` | The OFL licences of the fonts (Roboto Condensed, Noto Sans SC) |
| `VERSION.txt` | Version, git commit, packing time |

One more download, **`SHA256SUMS.txt`**, holds the checksums (check with
`certutil -hashfile OpenDMR-<version>.zip SHA256`).

For the codeplug, use **OpenDMR CPS** (`opendmr-cps.html` in the release, and on the release page on its own) or the
**OpenGD77 CPS** (not in the release: download it from <https://www.opengd77.com/>, a version with DM32/UV008; tested
with E2026.07.13.01). See [5](#5-writing-the-codeplug).

### Computer

- Windows 10 / 11.
- **Python 3** (<https://www.python.org/downloads/>; tick "Add python.exe to PATH" in the installer), then in
  PowerShell:

  ```powershell
  py -m pip install pyserial pillow
  ```

  (pillow is optional: with it the radio's screen shows text as well as the progress.)

### Programming cable

- The CH340 cable that came with the radio works; an FTDI cable (e.g. BTECH PC03) is more reliable.
- Plugged in, Device Manager → Ports (COM & LPT) shows its COM port (the commands below say `COM6`: use yours).
  Install the CH340 driver if Windows has none.
- Push the plug all the way in: the DM-32's socket is tight, and a plug that isn't fully in fails to communicate.

### Battery

Charge it fully first. The whole job (mostly the backup) takes about 40 minutes.

---

## 2. Backup (required)

The DM-32 has two flash chips:

| Chip | Contents | Backup time |
|---|---|---|
| Program flash (25Q08 or 25Q16, 1 – 2 MB) | Bootloader, stock firmware | About 1 minute |
| Data flash (25Q128, 16 MB) | Stock codeplug, fonts, voice, **calibration** | About 13 minutes |

**Read each chip twice**: only two identical reads make a reliable backup.

Every run goes the same way:

1. **Switch the radio off** and plug in the cable;
2. Run the command; it says `switch the radio on now (within 30 s)`;
3. **Switch the radio on within 30 s, without pressing any key.** A black screen or a progress screen, and the LED
   off, are normal;
4. Wait until the command ends (it shows the bytes and the seconds), then **switch the radio off** before the next one.

```powershell
mkdir backup
py -u tools\backup\dm32_dump.py COM6 program backup\program-1.bin
py -u tools\backup\dm32_dump.py COM6 program backup\program-2.bin
py -u tools\backup\dm32_dump.py COM6 data    backup\data-1.bin
py -u tools\backup\dm32_dump.py COM6 data    backup\data-2.bin
```

Compare the two reads:

```powershell
fc.exe /b backup\program-1.bin backup\program-2.bin
fc.exe /b backup\data-1.bin backup\data-2.bin
```

Both must say **"FC: no differences encountered"**. If not, read again until two reads are the same.

Copy the `backup` folder somewhere safe (cloud, USB stick) and **label it with the radio's serial number**: a backup
belongs to its own radio only.

---

## 3. Writing the firmware

As for the backup: radio off, run the command, switch on within 30 s, no key. `--write` writes only the 4 KB sectors
that differ from the file, reads each one back, and compares everything again at the end.

```powershell
py -u tools\backup\dm32_dump.py COM6 program opendmr.bin --write --start 0xC000
```

(The bootloader, below `0xC000`, is never touched.) It should end with `... sectors written, all ... the same as the
file`. Switch the radio off.

Then the firmware data, the same way (radio off, run, switch on within 30 s):

```powershell
py -u tools\backup\dm32_dump.py COM6 data opendmr_data.bin --write --start 0x200000
```

Without the firmware data the radio still starts, but the digital modes have no voice and do not transmit (the screen
shows NO VOICE DATA).

---

## 4. First start

The radio starts on the channel screen. With no settings yet it uses the defaults; the codeplug is empty: the CPS
writes it in the next step.

Worth doing first:

- **Language**: hold the menu key (the left key under the screen) for the main menu → Options → Language, the menu
  key switches English / 中文;
- **Your DMR ID**: Options → General options → User DMR ID (or in the CPS);
- **Time and date**: main menu → Radio info → Time / Date (with a GPS fix the clock is set by itself: see "GPS" in
  the manual).

Keys and screens: the [user manual](manual.en.md).

---

## 5. Writing the codeplug

Either program works; the codeplug is the same, so they can be mixed:

| | OpenDMR CPS (`opendmr-cps.html` in the release) | OpenGD77 CPS |
|---|---|---|
| Install | Nothing: double-click it, in Chrome / Edge | A Windows program |
| Chinese names | Typed in, written as GB2312, shown on the radio | Not tested |
| P25 channels and the NAC, AM / USB / LSB | Edited | P25 shown as DMR, AM etc. as analog: lost when edited |
| The radio's settings (power levels, backlight, mic gain, ...) | Read and written | Not read or written |
| DMR ID database (callers' names) | Not yet | Written |

**OpenDMR CPS**:

1. Open `opendmr-cps.html` in Chrome or Edge;
2. Switch the radio **on normally** (running OpenDMR), plug in the cable, click "Connect" and pick the cable's
   serial port;
3. "Read radio" → edit → "Write radio"; the radio restarts when written. "Save file" first for a backup.

**OpenGD77 CPS**:

1. Download the OpenGD77 CPS from <https://www.opengd77.com/> (a version with DM32/UV008; tested with
   E2026.07.13.01) and install it;
2. Start the OpenGD77 CPS, **Radio type DM32/UV008**;
3. Switch the radio **on normally** (running OpenDMR) and plug in the cable;
4. **Read codeplug** once first, edit the channels, zones, contacts, TG lists, ..., then **Write codeplug**.

While it reads or writes, the radio shows which part and how far: don't unplug the cable.

- The stock CPS and stock codeplug files **can't** be used: make the codeplug again.
- The OpenGD77 CPS also writes the DMR ID database (callers' names) and the satellite keps; it doesn't read or write
  the radio's settings: change them in the radio's menus, or with OpenDMR CPS.

---

### Interface languages

The firmware has English only. The other languages (Chinese, Spanish, ...) and the Chinese font `cjk.bin` are kept
by their translators in [opendmr-languages](https://github.com/va3bpf/opendmr-languages): download it (Code -> Download ZIP) and unzip it. In
the OpenDMR CPS, connect the radio, open the Languages page, Choose folder: its `languages` folder. Tick the
languages wanted; Write to the radio (Chinese with its font about 2 minutes). Then choose it in the radio's Options -> Language. Write Chinese even for an
English interface: Han characters in channel and contact names need its font.

---

## 6. Updating

With OpenDMR running, a new version needs no power cycle and no timing: radio on, cable in, then

```powershell
py tools\debug\fw_update.py opendmr.bin --port COM6
```

Only the changed sectors are written (about 65 s for all of them), the screen shows the progress, the radio restarts
at the end. Settings and codeplug stay. `opendmr_data.bin` (the firmware data) from the same folder is written too.

The cable speed is chosen by itself (the fastest that worked on this port last time). With a cable that isn't
reliable, give one, e.g. `--baud 250000`; `--baud 115200` is the slowest and safest. `id_db.py write` and
`tools/lang/lang_tool.py` take the same `--baud`.

Coming from 0.7.0 or earlier: languages and fonts have a new format, so after the update the interface is in English
and Chinese names cannot be shown: write them once with the CPS (section 5, Interface languages). Do the same when
a later release changes a language; what the radio has the same is not written again.

If `fw_update.py` fails or the radio doesn't start, write `opendmr.bin` again as in section 3 (power off, power on
handshake).

---

## 7. Going back to the stock firmware

Write **this radio's own** backup back (radio off, run, switch on within 30 s):

```powershell
py -u tools\backup\dm32_dump.py COM6 program backup\program-1.bin --write
py -u tools\backup\dm32_dump.py COM6 data    backup\data-1.bin --write
```

`--write` changes only the sectors that differ. With both chips written back, the radio is exactly as it was at the
backup (stock firmware, codeplug, voice, calibration).

To put back only the stock firmware and leave the data flash: hold **PTT + SK1** while switching on (the stock update
mode), then write the stock firmware with the stock CPS's Firmware loader.

What OpenDMR wrote into the data flash (Chinese font, codeplug, settings, the firmware data from 0x200000) stays
there, and part of the data the stock firmware uses has been overwritten (the firmware data took the stock fonts and
voice prompts' place): for a full restore, write the data flash backup back.

The other way round, `opendmr_BFUV32.bin` written in the update mode updates the program only, not the firmware data:
the digital modes then have no voice and do not transmit until `fw_update.py` (section 6) writes it again.

---

## 8. Troubleshooting

**Nothing happens after `switch the radio on now`, or an error**

- Start with the radio **off**, switch it on after the message, no key while it starts.
- When a radio running OpenDMR doesn't switch off with the knob, **take the battery out** and put it back.
- Check the COM port number and that the plug is fully in.
- Try a cable with another chip (the CH340 is fussy about the timing; FTDI cables do better).
- `py -u tools\backup\dm32_dump.py COM6 program --speedtest` shows what speeds the cable manages; if it is unreliable,
  add `--baud 115200` (slower, steadier).

**A write was interrupted**

No harm: run the same command again. Only the sectors that differ are written, the ones already done are left. The
bootloader is in the chip, so a damaged program flash can always be written again.

**Chinese text shows as boxes or nothing**

Chinese and its font are missing or incomplete: write them with the CPS (section 5, Interface languages; the font
`cjk.bin` goes with Chinese). Interface text shown as "??" has the same cause.

**Which version is on the radio**

Main menu → Firmware info: the first line is the version (git commit), then the build time.

**How long to keep the backup**

For good. Its calibration was measured on this radio in the factory: without it the transmit power and the receiver
are no longer accurate.
