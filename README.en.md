# OpenDMR — open firmware for the Baofeng DM-32UV

[中文](README.md) · **[Installation guide](docs/installation.en.md)** · **[User manual](docs/manual.en.md)** · [Support OpenDMR](#support-opendmr)

Open firmware for the **Baofeng DM-32 / DM-32UV** (SoC **HR_C7000** = CK803S CPU + DMR modem + audio codec).
The source is open: free to use, change and share for non-commercial purposes; commercial use needs the author's
permission (see "Licences").

- Rewritten on FreeRTOS. The features come from RA4FHE's (Alexey's) OpenDM32 (the DM-32 port of OpenGD77, on
  uC/OS-III);
- A new user interface: true colour cards at the native 240×320, six themes; English / Chinese / Spanish / Turkish;
- DMR uses our own AMBE+2 compatible vocoder (the `vocoder/` submodule), P25 our own IMBE vocoder and air interface
  (the `p25/` submodule): **no stock firmware code at all**.

Features: DMR / FM / **P25** (Phase 1 simplex group calls) / **NXDN** (NXDN48 simplex group and individual calls) / **M17** / **YSF** (System Fusion DN simplex) / **D-STAR**
receive and transmit, channels and VFO, scan, dual watch, contacts, last heard, FM broadcast
radio, GPS, APRS beacons, amateur satellite passes, SSTV pictures
(receive and send, 14 modes, also from a satellite pass), DMR hotspot (MMDVM), VOX, user-defined keys, ... See the
[user manual](docs/manual.en.md).

<p align="center">
  <img src="docs/manual/en/channel-idle.png" width="240" alt="Channel">
  <img src="docs/manual/en/vfo-idle.png" width="240" alt="VFO">
  <img src="docs/manual/en/main-menu.png" width="240" alt="Main menu">
</p>
<p align="center">
  <img src="docs/manual/en/dual-watch.png" width="240" alt="Dual watch">
  <img src="docs/manual/en/gps.png" width="240" alt="GPS">
  <img src="docs/manual/en/sstv.png" width="240" alt="SSTV">
</p>

> ⚠️ **Flashing can brick the radio; you do it at your own risk. Before flashing anything, back up both SPI flash
> chips** (section 2 of the [installation guide](docs/installation.en.md)). The backup holds **this radio's own
> transmit and receive calibration**, which can't be recovered from another radio.

---

## Installing

Users: download the package from [Releases](../../releases) and follow the
[installation guide](docs/installation.en.md) (backup → firmware and Chinese font → codeplug with the OpenGD77 CPS).

## Layout

| Path | Contents |
|---|---|
| `src/` | The firmware source (`make`, see below) |
| `vocoder/` | Submodule, repository [va3bpf/dmr-vocoder](https://github.com/va3bpf/dmr-vocoder): our DMR vocoder (AMBE+2 compatible): algorithm, Python verification, fixed-point C (`c/ambe/`, used by the firmware), tests, documents |
| `p25/` | Submodule, repository [va3bpf/p25-core](https://github.com/va3bpf/p25-core): the P25 Phase 1 IMBE vocoder and air interface (frames, error correction), C code and tests on the PC; the radio side is in [docs/p25.md](docs/p25.md) (Chinese) |
| `ysf/` | YSF (System Fusion) research and test tools: [README.md](ysf/README.md) (Chinese) the work and its results, [facts.md](ysf/facts.md) the air interface from Yaesu's public specification, `py/` model, demodulation, radio and hotspot tests, `c/` the firmware's YSF code built on the PC |
| `dstar/` | D-STAR research and test tools: [README.md](dstar/README.md) (Chinese) the work and its results, [facts.md](dstar/facts.md) the air interface from JARL's public standard, `py/` model, demodulation, hotspot tests, `c/` the firmware's D-STAR code built on the PC |
| `nxdn/` | NXDN48 research and test tools (our own, from the public NXDN TS 1-A): [README.md](nxdn/README.md) (Chinese) the work and its results, `py/` scripts for demodulation, frames, transmit and hotspot tests, `c/` the firmware's NXDN code built on the PC to compare |
| `docs/` | [Installation guide](docs/installation.en.md), [user manual](docs/manual.en.md) (screenshots in `docs/manual/`); developer documents: [architecture.md](docs/architecture.md) (architecture, Chinese), [ui-design.en.md](docs/ui-design.en.md) (user interface), [coding-style.md](docs/coding-style.md), [fd6818-registers.md](docs/fd6818-registers.md) (RF chip registers), [i18n.en.md](docs/i18n.en.md) (languages: the design, read it to add one) |
| `tools/backup/` | `dm32_dump.py`: backup / write tool through the chip's bootloader (and `dumper/`, which it uploads to the radio) |
| `tools/debug/` | Cable update `fw_update.py` (and `updater/`), debug commands `dm32dbg.py`, screenshots `fshot.py`, simulated keys `fkey.py`, mic level `miclevel.py`, ... |
| `tools/fonts/` | Font conversion (`mkfont.py`), the font files (`mkfont_pack.py` → `build/cjk.bin`, written by the CPS; published in [opendmr-languages](https://github.com/va3bpf/opendmr-languages) with the languages) |
| `tools/text/` | The generator of the interface text tables and the original language files (from OpenGD77) |
| `tools/satellite/` | Writes the satellite keps (`write_keps.py`) |
| `tools/sstv/` | SSTV test tools: test picture signals (`sstv_gen.py`), sent with a HackRF (`sstv_hackrf.py`), the radio's pictures over the cable (`sstv_slot.py`), the decoder checked on the computer (`sstv_c_check.py`) |
| `tools/ids/` | The DMR ID database with places (`id_db.py`: build it from RadioID's list, write it over the cable; the countries built into the firmware) |
| `tools/release/` | The release script `make_release.py` |

---

## Building

1. Get the source (the vocoder and P25 are submodules):

   ```powershell
   git clone --recursive https://github.com/va3bpf/OpenDMR.git
   ```

   The default branch is `develop`, where development goes on; for the source of the releases add `-b main` (or
   `-b v<version>`). In a clone made without `--recursive`: `git submodule update --init` in the root.

2. The toolchain (not in the repository): **GNU GCC 13.3.0 + binutils 2.42 + newlib 4.2.0 (csky-elfabiv2)**, built
   from the GNU sources by [tools/toolchain/build.sh](tools/toolchain/build.sh) (the source archives are checked
   against their SHA-256).

   - Windows: download `csky-gnu-win64.zip` from
     [Releases](https://github.com/va3bpf/OpenDMR/releases/tag/toolchain-gcc-13.3.0) (or build it on Linux / WSL with
     [tools/toolchain/build-windows.sh](tools/toolchain/build-windows.sh)) and unpack it in the repository root, so
     that there is `toolchain/csky-gnu-win64/bin`. make comes from MSYS2 (<https://www.msys2.org>): `pacman -S make`
     in an MSYS2 shell.
   - Linux / WSL (x86_64, glibc 2.34 or newer, e.g. Ubuntu 22.04): download `csky-gnu-linux-x86_64.tar.xz` from the
     same release, `tar xf csky-gnu-linux-x86_64.tar.xz -C ~ && mv ~/csky-gnu-linux-x86_64 ~/csky-gnu`. Or build it:
     `sudo apt install build-essential texinfo bison flex libgmp-dev libmpfr-dev libmpc-dev wget xz-utils`, then
     `tools/toolchain/build.sh` (about 45 minutes with 8 cores), installed in `~/csky-gnu`.

   Both give the same firmware, byte for byte. `make` checks that the image is CK803S code and stops with an error
   otherwise (`make check-cpu`): a toolchain without the `csky-elfabiv2-gcc` driver loses `-mcpu` and the multilib,
   links the ck810 libc and the radio does not boot. `ALLOW_WRONG_CPU=1` turns the check into a warning, for a
   deliberate other target.

3. Put the toolchain and make on the PATH and run `make` in `src/`:

   ```powershell
   $env:PATH = "$PWD\toolchain\csky-gnu-win64\bin;C:\msys64\usr\bin;$env:PATH"
   cd src; make
   ```

   Linux / WSL: `cd src && make CROSS=~/csky-gnu/bin/csky-elfabiv2-`.

The output is `src/build/opendmr.bin` (and `.elf`, `.map`, and `opendmr_BFUV32.bin` with the header of the stock
update mode). The vocoder is built straight from `vocoder/c/ambe/` by `src/Makefile`. The Chinese font file:
`py tools/fonts/mkfont_pack.py` → `tools/fonts/build/cjk.bin`; languages and fonts are written by the CPS
(or `tools/lang/lang_tool.py`), see [docs/i18n.en.md](docs/i18n.en.md).

## Testing

The tests in `tests/` build the C test programs with the PC's gcc and run them; no radio is needed and nothing is
written in the repository.

1. Once: `py -3 -m pip install pytest numpy`, and a gcc for the PC: MSYS2 (<https://www.msys2.org>), then in its UCRT64
   shell `pacman -S mingw-w64-ucrt-x86_64-gcc` (`C:\msys64\ucrt64\bin\gcc.exe` is found by itself; `$env:GCC` to use
   another gcc). Ubuntu: `sudo apt install gcc python3-pytest python3-numpy`; macOS: `xcode-select --install`.

2. In the repository root:

   ```powershell
   py -3 -m pytest                    # every test (Linux, macOS: python3 -m pytest)
   py -3 -m pytest -k sms             # only the ones whose name has "sms"
   py -3 -m pytest tests\firmware     # only one folder
   ```

A test that cannot run here (no gcc, no numpy, the `p25` submodule not checked out) is skipped, and the summary at
the end says what is missing and how to install it. With `$env:OPENDMR_REQUIRE = "all"` (or a list such as
`gcc,numpy`) these are failures instead, for a CI run that must not pass by skipping. The scripts such as
`tools\radio_fsm\run.py` still work on their own.

## Flashing (development)

Replace `COM6` in the commands with your programming cable's port: plug the cable in and look under Device Manager →
Ports (COM & LPT).

- First install, or a radio that doesn't start: `dm32_dump.py --write`; see section 3 of the
  [installation guide](docs/installation.en.md). **Each command** goes: radio off → run the command → switch the radio
  on within 30 s (no keys) → when it is done, switch off again before the next command:

  ```powershell
  py -u tools\backup\dm32_dump.py COM6 program src\build\opendmr.bin --write --start 0xC000
  ```

- Otherwise, with OpenDMR running and the cable in: `py tools\debug\fw_update.py src\build\opendmr.bin --port COM6`.
  Only the changed sectors are written (about 35 s), the radio restarts at the end.

## Branches and releases

- **`develop`**: the development branch, where changes are merged (send pull requests to `develop`, after reading
  [CONTRIBUTING.md](CONTRIBUTING.md): built with this toolchain and tested on a radio);
- **`main`**: releases only. `develop` is merged into it once tested, and each release is tagged `v<version>` on
  `main`.

```powershell
git switch main; git merge develop; git push      # before a release: develop into main
py tools\release\make_release.py              # builds, packs dist\OpenDMR-<version>.zip and SHA256SUMS.txt
py tools\release\make_release.py --publish    # also the GitHub release (tag v<version>; gh auth login, HEAD pushed)
```

The package holds what the table in section 1 of the [installation guide](docs/installation.en.md) lists. The script
refuses a working tree with uncommitted changes (the firmware shows the commit it was built from); `--publish` works
only on `main`, once `main` is pushed.

---

## Related projects

| Project | What for |
|---|---|
| [OpenGD77](https://www.opengd77.com/) | Where this firmware comes from (DMR engine, hotspot, interface texts); its CPS writes the codeplug |
| OpenDM32 (RA4FHE), [forum thread](http://infotex58.ru/forum/index.php?topic=1168.0) | The DM-32 port of OpenGD77, the reference for the features |
| [rogerclarkmelbourne/DM32](https://github.com/rogerclarkmelbourne/DM32) | DM-32 flash backup / write scripts (the bootloader handshake) |
| [M7OCM/DM-32UV](https://github.com/M7OCM/DM-32UV) | Stock CPS and stock firmware archive (to go back to the stock firmware) |
| [infamy/DM32-Protocol-Spec](https://github.com/infamy/DM32-Protocol-Spec) | The DM-32 programming protocol |
| [gzalo/RadioFoundry](https://github.com/gzalo/RadioFoundry) | Another open DMR firmware with DM-32UV support |

## Licences

Each file's header decides; the full text is in [LICENSE](LICENSE):

| Part | Licence |
|---|---|
| Our own files (header with only `Copyright (C) 2026 Junqiang Shi, VA3BPF / BG8AM`: most of `src/`, including the rewritten files marked `After OpenDM32 ...`), `tools/` | BSD-style licence, clause 4: **commercial use only with Junqiang Shi's (VA3BPF's) written permission** |
| Code taken from OpenGD77 (`src/dmr/hr_c7000.*`, `src/dmr/codec.*`, `src/dmr/dmr*.c/h`, `src/services/hotspot.c`, `src/hal/util.h`; the original authors kept in the headers) | OpenGD77's BSD-style licence, **clause 4: no commercial use** |
| Files partly taken from OpenDM32 (`src/graphics/font_cjk.c`, `src/services/fm_broadcast.c`, `src/services/debug.c`; copyright OpenDM32 contributors + Junqiang Shi) | The same, **no commercial use** |
| `src/startup/crt0.S` | C-SKY's startup file, no licence statement |
| `src/graphics/fonts/roboto*.c`, `src/ui/text/text*` | Generated data (fonts below; the text tables come from OpenGD77's language files) |
| `src/freertos/` | FreeRTOS, MIT |
| `vocoder/` | Our own; the decoder is ported from mbelib (ISC). AMBE+2 is DVSI's patented technology: search the patents before any commercial use |
| `p25/` | Our own; the IMBE parameter decoding and tables ported from mbelib, the positions in the frames from DSD (ISC). IMBE is DVSI's technology too: the same |
| `ysf/`, `src/services/ysf_*` | Our own, from Yaesu's public "Amateur Radio Digital Standards"; of MMDVMHost and other open implementations only their facts (numbers, tables) were read, no code. YSF voice is AMBE+2: as `vocoder/` |
| `dstar/`, `src/services/dstar_*` | Our own, from JARL's public D-STAR standard STD 7.0; DSD's header code is GPL and was not used; of MMDVM only the serial protocol's facts. D-STAR voice is AMBE 3600x2400 (DVSI's technology, as `vocoder/`), its codebooks from mbelib (ISC) |
| `nxdn/`, `src/services/nxdn_*` | Our own, from the public NXDN TS 1-A specification only, no one else's code. NXDN voice is AMBE+2: as `vocoder/` |
| Fonts `tools/fonts/ttf/` | Roboto Condensed, Noto Sans SC, Saira and Atkinson Hyperlegible, all SIL Open Font License 1.1 (licence texts in the same folder) |

So the firmware as a whole **can't be used commercially** for now: that would at least need a new DMR engine and
hotspot, and the AMBE+2 patents checked.

## Support OpenDMR

OpenDMR is free and made in spare time; developing and testing it takes a lot of time and AI tool fees. If it is useful
to you, a donation helps keep it maintained and growing.

<a href="https://ko-fi.com/opendmr"><img src="https://ko-fi.com/img/githubbutton_sm.svg" alt="Support OpenDMR on Ko-fi"></a>

- **Ko-fi** (cards and more): <https://ko-fi.com/opendmr>
- **PayPal** (PayPal balance, no card needed): <https://paypal.me/va3bpf>
- **WeChat** (appreciation code below)

<p align="center">
  <img src="docs/donate/wechat.jpg" width="240" alt="WeChat appreciation code">
</p>

## Thanks

RA4FHE (Alexey), the OpenDM32 author, said on the forum that the code may be freely distributed and modified.
Thanks to Roger Clark VK3KYY, Kai Ludwig DG4KLU and the other OpenGD77 authors, to andynvkz (OpenUV008, flash
tools), and to everyone in the DM-32 forum thread.
