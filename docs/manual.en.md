# OpenDMR user manual

For the **Baofeng DM-32 / DM-32UV** running the OpenDMR firmware. Español: [manual.es.md](https://github.com/va3bpf/opendmr-languages/blob/main/docs/manual.es.md) · 中文版：[manual.md](manual.md).

Every picture is a real screenshot from the radio (`tools/debug/fshot.py`, 240×320). The location on the GPS and
radio info screens is blurred.

> This manual matches firmware 25340747 (2026-11-07). Installing, upgrading and going back to the stock firmware:
> the [installation guide](installation.en.md).
> **Back up both flash chips before flashing anything**: the backup holds this radio's own calibration.

## Contents

1. [Keys](#1-keys)
2. [The screen](#2-the-screen)
3. [Channel mode](#3-channel-mode)
4. [VFO mode](#4-vfo-mode)
5. [Receiving](#5-receiving)
6. [Transmitting](#6-transmitting)
7. [Scanning](#7-scanning)
8. [Dual watch](#8-dual-watch)
9. [Contacts and who you call](#9-contacts-and-who-you-call)
10. [The main menu](#10-the-main-menu)
11. [Options](#11-options)
12. [Lock, quick keys, key settings](#12-lock-quick-keys-key-settings)
13. [CPS, hotspot, firmware update](#13-cps-hotspot-firmware-update)
14. [Current limits](#14-current-limits)

---

## 1. Keys

| Key | What it does |
|---|---|
| **Menu key** (left, under the screen) | Menu / OK. On the main screens a **short press opens the main menu**, **holding it edits** the channel or VFO (see [3](#editing-hold-the-menu-key)) |
| **Back key** (right, under the screen) | Back / delete a digit. **Long press: home.** On the channel screen a short press goes to the VFO, on the VFO back to the channel |
| ▲ ▼ | Channel (channel mode), frequency (VFO), move in lists |
| ◀ ▶ | Change the value of the selected row in lists; on the main screens the talk group (DMR) or the squelch (FM) |
| Knob | As ▲ ▼ |
| SK1, SK2 (side keys) | Alone they have their own function; held with another key they make combinations (below) |
| PTT | Transmit |
| Digits, *, # | Channel numbers, frequencies, numbers; shortcuts on the main screens |

The hint bar at the bottom follows the keys: on the left what the menu key (≡) does, in the middle the arrows (four
small triangles), on the right the knob (a ring) or the back key, e.g. "≡ Edit · arrows Move · knob Change". Only the
keys that do something there are shown.

### Shortcuts on the main screens (defaults)

All of these can be changed in Options → Key settings (see [12](#12-lock-quick-keys-key-settings)).

| Keys | DMR | FM |
|---|---|---|
| # | Enter a talk group / private call number (YSF: the DG-ID; twice, or # again in it: the room) | Enter DTMF |
| SK2 + # | Contact list | DTMF contact list |
| # long | Reverse repeater (channel mode only) | Same |
| * | Timeslot | Bandwidth 12.5 / 25 kHz |
| * long | Back to the channel's (VFO's) own timeslot | — |
| SK1 + * | Mode: FM → AM → USB → LSB → DMR → P25 → NXDN → M17 → YSF → D-STAR → TETRA | Same |
| ▶ / ◀ | Talk group + / − (through the RX group list) | Squelch + / − |
| SK2 + ▶ / ◀ | Power + / − | Same |
| SK2 + ▶ long | User power | Same |
| SK2 + ▲ / ▼ | Zone + / − (channel mode); which frequency ▲ ▼ and the knob change, RX or TX (VFO) | Same |
| SK2 alone | Call back the talk group just heard | — |
| SK1 alone | FM broadcast radio | Same |
| SK1 + # | Lock the keypad; again while locked: unlock | Same |
| SK2 + back key | Dual watch on; again: off (see [8](#8-dual-watch)) | Same |
| SK1 + ▲ / ▼ | Scan up / down | Same |
| SK1 + 1 | APRS on / off | Same |
| SK1 + 3 | Send an APRS beacon now | Same |

**Monitor** (no keys by default: set them in Key settings). On an FM, AM or SSB channel or VFO it opens the squelch and,
on FM, doesn't check the CTCSS / DCS tone: **Monitor** opens on a press and closes on the next (SK1 alone suits it, in
place of the FM radio); **Monitor (hold)** keeps it open while its keys are held (not on SK1 or SK2 alone: they act only
when released; for example SK1 + ▼ long). While it is open the squelch value shows an amber speaker and "Monitor". It
closes by itself on another channel or frequency, at the PTT, or when a scan starts; in dual watch it keeps the watch
on the selected path. On a digital channel a bubble says "FM, AM, SSB only".

**TG list** (no keys by default: set them in Key settings). On a DMR, P25 or NXDN channel or VFO it lists the
codeplug's TG lists, "None" first, from the one in use; the left key picks one. On a channel it is for now, as the
other key changes below; on a VFO it is kept. A talk group or timeslot picked before gives way to the channel's or
VFO's own contact. In other modes a bubble says "DMR, P25, NXDN only".

**Identify** (VFO only; no keys by default: set them in Key settings, or use the Identify tile of the VFO's editing
screen). Tells which digital mode is on the VFO's receive frequency: DMR, P25, NXDN48, NXDN96, C4FM (YSF), D-STAR or
M17, and what the signal carries: DMR's colour code (and timeslot when the signal tells it: a repeater, or direct mode
TDMA), P25's NAC, NXDN's RAN, the YSF DG-ID, the M17 CAN; "Encrypted" for a DMR or P25 signal that is. All the modes
are looked for on the same recording, no codec is loaded, so a transmission is usually told in 0.3 - 1.5 s. Nothing
digital (no signal, FM, noise) shows "No digital signal" after 3 s; it keeps looking. The left key (Apply) sets the VFO
to the mode found and its colour code / NAC / RAN / DG-ID / CAN; Back leaves the VFO as it was. The radio only
receives while this screen is shown.

**What the keys change on a channel is for now**: squelch, power, timeslot, mode, bandwidth, TG list, and a talk group
or contact picked go back to the channel's own after another channel, the VFO, the channel details or power off; nothing
is written into the codeplug. To change a channel for good, use the channel details (SK2 + menu key). The timeslot is
the channel's: its own contact doesn't change it; a contact picked for now (contacts, # entry, call back, stepping
through the TG list) brings its own timeslot. On a VFO, what the keys change is kept; a contact, TG list or timeslot
changed in its channel details is used from then on, over a talk group picked or a timeslot set with the keys.

Also: SK2 + menu key opens the channel details directly; SK2 + a digit is a quick key (see [12](#12-lock-quick-keys-key-settings)).

---

## 2. The screen

<img src="manual/en/channel-idle.png" alt="Channel screen"> <img src="manual/en/main-menu.png" alt="Main menu">

- **Status bar** (top, on the theme's band): the time and unread messages (an envelope and how many) on the left;
  the scan icon, the keypad lock, the GPS pin (when the GPS is on: dim while it searches, lit with a fix) and the
  battery with its percentage on the right (the percentage left out only when that alone makes room for a screen's own
  status, e.g. the GPS screen's "No fix"). The whole bar turns green while receiving and red while transmitting,
  nothing else moves.
  The signal is on each screen's own S meter.
- **Main area**: frequencies and channels on cards. On the channel screen the zone and position, the channel name
  (large, on a card), the receive and transmit frequencies (cards with a green / red edge on the left, larger when
  there are no recent callers), small tags for the talk group or the tone and squelch, the S meter. With Display
  options → My position on, the radio's own position in degrees, minutes and seconds is shown under the tags on the
  channel and VFO screens in every mode (e.g. `34°36'13"S 58°22'54"W`); without a fix it reads `GPS --` while the GPS
  is on, and `GPS Off` while it is off. When room is short the other rows shrink first, then the recent callers go.
- **Bottom bar** (on the band too): on the main screens the mode (in a box of fixed width), power and bandwidth; DMR
  shows the timeslot and colour code `TS1  CC1`; on lists what the two keys do.
- **Lists** (menus, settings): the title bar shows the name and the position (`1/10`), menu items have coloured icons,
  the selected row is a faint band. On / off settings are switches; a percentage has a small bar before it; the value
  being changed is between ‹ ›. **A change takes effect and is saved at once**: there is no OK / Cancel. 7 rows a page,
  ▲ ▼ wrap around at the ends.

Colours mean something: green = receive, red = transmit, the highlight colour = selected / current, amber = warning
(low battery, scan, timeout near). The colours themselves come from the theme (Display options → Theme); the
screenshots here are in Deep sea.

The battery percentage follows a Li-ion battery's discharge curve (8.4 V 100 %, 7.6 V 40 %, 7.2 V 5 %, 6.8 V 0 %). The low battery warning starts at 7.2 V (it clears at 7.4 V), before the battery runs out: a "LOW BATTERY !!!"
notice and a beep every 2 minutes.

---

## 3. Channel mode

The radio starts in channel mode (in the VFO when it was left there).

<img src="manual/en/channel-idle.png" alt="Channel screen">

| To | Keys |
|---|---|
| Change channel | ▲ ▼ or the knob |
| Go to channel N of the zone | Type the number, then the menu key (back key cancels) |
| Change zone | SK2 + ▲ ▼, or main menu → Zone |
| Talk group / squelch | ▶ ◀ |
| Power | SK2 + ▶ ◀ |
| Timeslot / bandwidth | * |
| Go to the VFO | Back key |
| Main menu | Menu key |
| Edit this channel | Hold the menu key |
| Channel details | SK2 + menu key, or the "Details ›" tile of the editing screen |

### Editing (hold the menu key)

The main screens only show the channel; **hold the menu key** and the same channel (or VFO) can be changed: its name
with an "Edit" tag on the right, a row for the receive frequency and one for the transmit frequency, then its
settings as tiles, 3 a row, 4 rows on the screen and more under them. The ▲ ▼ marks under the tiles say there are
more tiles above / below (blue: more; grey: the end). The VFO's editing screen is the same.

- **The arrows** move between the tiles: ◀ ▶ one after the other (round at the ends), ▲ ▼ up and down a column; ▲ on
  the first row of tiles goes to the transmit frequency, again to the receive frequency.
- **The knob** changes the selected tile, **at once** (to be heard); written into the codeplug when you leave (or at
  power off), no OK / Cancel.
- **The menu key** opens the tile's **value page** (below); on a tile with a **›** it does that action.
- **The back key** goes back, held: home.
- The frequencies: the knob on the receive frequency steps it (the transmit frequency moves with it, the same
  offset, unless the new transmit frequency is outside every band the radio supports: then it stays), on the
  transmit frequency picks the next repeater shift from the current offset, including one set by typing a transmit
  frequency (from simplex when that offset is none of the shifts); the digits (or the menu key) type a frequency,
  set after the 8th digit or with the menu key, ◀ deletes a digit, the back key cancels; a receive frequency typed
  keeps the offset. The transmit card shows the offset on the right (e.g. `-5M`), `MHz` when it is the same.

The tiles: power, mode, squelch, bandwidth, Tone, Tone(TX), timeslot, colour code, contact,
TG list ... (only those of use in the channel's mode), then:

| Tile | What it does |
|---|---|
| Dual | Dual watch on / off (see [8](#8-dual-watch)) |
| TETRA voice | TETRA only: a call's speech played (see [TETRA](#tetra-calls)); off at every power on, never saved |
| Filter | Analogue tone filter: `Tone` hears only signals with the right tone, `None` hears all |
| DMR filt | None / this talk group / this contact / the talk groups of the RX group list; also which calls P25 trunk following takes ([P25 trunk following](#p25-trunk-following)) |
| CC Scan | On: finds the colour code by itself (the colour code filter off) |
| TS Filter | On: only the channel's timeslot is heard |
| Lockout | Off / Temp / Permanent (see [7](#7-scanning)) |
| Direct | Talkaround: on a repeater channel: talk direct on the receive frequency; not there when both frequencies are the same |
| Dist sort | Channels of the zone in order of distance from you (needs your location; not there in All Channels) |
| Add zone › | Pick a zone, then append this channel to it (the zone itself, not All Channels) |
| To VFO › | Copy this channel into the VFO in use, then go to the VFO |
| Write ch › | Overwrite this channel with the VFO in use (asks first: the menu key yes, the back key no) |
| Details › | All the settings of this channel (below) |

**The value page**: the menu key on a tile. The value now in large type, the values before and after it listed under
it; the knob or ◀ ▶ change it (at once, as on the tiles); the menu key (OK) goes back to the tiles, the back key
(Undo) puts back the value it had and goes back.

### Channel details

<img src="manual/en/channel-details.png" alt="Channel details 1"> <img src="manual/en/channel-details-2.png" alt="Channel details 2"> <img src="manual/en/channel-details-3.png" alt="Channel details 3"> <img src="manual/en/channel-details-4.png" alt="Channel details 4">

Name, receive and transmit frequencies, mode, DMR ID, colour code (the NAC on a P25 channel, the RAN on an NXDN channel, the CAN on an M17 channel, the DG-ID on a YSF channel), timeslot, TG list, contact, receive and transmit
CTCSS/DCS, bandwidth, step, transmit timeout, Rx only, Trunking (P25 trunk following: a P25 control channel), Rate (NXDN48 / NXDN96; YSF: DN / VW), zone skip, all skip, VOX, power, squelch, beep, eco,
talker alias transmit on TS1 / TS2, APRS configuration.

- ▲ ▼ choose, ◀ ▶ or the knob change;
- Frequencies and the DMR ID are typed with the digits (8 digits, ◀ deletes one); ◀ ▶ on Rx / Tx set Tx to Rx plus the
  next repeater shift, from the offset Tx has (as the knob on the editing screen's Tx tile);
- Name: letters on the digit keys, ◀ ▶ move, SK2 + ◀ deletes, SK2 + ▶ inserts;
- TG list, contact and APRS configuration are chosen by name;
- **A change takes effect and is saved at once** (written into the codeplug when you leave the page): there is no
  OK / Cancel; the back key leaves.

---

## 4. VFO mode

The back key on the channel screen goes to the VFO, the back key again back to the channel. There are two VFOs (A
and B): **hold the back key** to switch, or choose in the VFO menu.

<img src="manual/en/vfo-idle.png" alt="VFO"> <img src="manual/en/freq-entry.png" alt="Typing a frequency">

| To | Keys |
|---|---|
| Change the frequency chosen | ▲ ▼ or the knob (one step) |
| Choose the receive / the transmit frequency | SK2 + ▲ / SK2 + ▼ |
| Type a frequency | Digits (e.g. `43500000`: it is set after the 8th digit, or with the menu key; the back key deletes one) |
| Swap Rx and Tx while held | SK1 + SK2 |
| Mode: FM → AM → USB → LSB → DMR → P25 → NXDN → M17 → YSF → D-STAR → TETRA | SK1 + * |
| Squelch (FM, AM, SSB) / talk group (DMR, P25, NXDN) | ▶ ◀ |

Changing the receive frequency moves the transmit one along, the offset kept (e.g. −7.6 MHz for a repeater): set the
receive frequency, then the transmit one; from then on the transmit one follows. Changing the transmit frequency
leaves the receive one.

Both frequencies are shown large, each on a card (a green / red edge on the left, `RX` / `TX` top left, `MHz` top
right), the last two digits small.
The one the keys change is white, with a ^ in its colour under each digit its step changes: a 12.5 kHz step marks
the 2nd to 4th decimals, 25 kHz the 2nd and 3rd, 6.25 kHz the 3rd to 5th, 5 and 10 kHz one digit. The top line shows the VFO and the step itself.

**AM, USB and LSB are receive only** (the RF chip can only transmit FM): the bottom bar shows `Rx Only`, and the PTT
shows "Switch to FM or DMR". AM's squelch goes by the noise, as FM's, and its gain follows the signal, so a strong
station doesn't overdrive it; USB's and LSB's by the signal strength (0 %: always open), closing after the signal stayed
under it for 0.5 s, so the pauses in speech don't cut the audio. In USB and LSB the step
(Channel details, Step) has its own choices, 0.1 / 0.5 / 1 / 2.5 / 5 / 6.25 / 9 / 10 kHz, 100 Hz after the mode was switched to
USB or LSB; tune to the suppressed carrier (e.g. 144.300 MHz), then a little either way until the voice sounds
right. The mode is kept with the channel and the VFO; the CPS sees such a channel as analog.

**16 – 137, 180 – 200 and 520 – 628 MHz are receive only**, in any mode; the PTT shows "OUT OF BAND". For aviation
(108 – 137 MHz) set AM (SK1 + \*); the 8.33 kHz step (Channel details, Step) goes over the European 8.33 kHz channels
(25 kHz in three: 118.000, 118.00833, 118.01667 ...) without drifting. The radio's front end is made for the 2 m and 70 cm bands and filters the rest out,
so outside them it is much less sensitive (measured with a signal generator, the radio's own antenna; compared with
145 MHz):

| Frequency | Less sensitive than 145 MHz |
|---|---|
| 120 MHz | about 10 dB |
| 88 – 100 MHz | about 25 dB |
| 70 MHz | about 40 dB |
| 45 – 60 MHz | about 55 – 60 dB: only a very strong, close signal |
| 16 – 40 MHz, over 520 MHz | 60 dB or more: hardly anything |

These bands are open for those who change the radio's filters (and use an antenna for the band).

**P25** (APCO P25 Phase 1 conventional voice: simplex, group calls, clear): the bottom bar shows `P25`; below the frequency
comes the talk group, with the NAC on the right of its line (e.g. `NAC 293`).

- The **NAC** (network access code, 12 bits in hex, 293 by default) works like DMR's colour code: only calls with the
  same NAC are received; `F7E` receives them all. It is set in the channel details (on a P25 channel the colour code
  row becomes the NAC; ◀ ▶ step 1, held 0x10), or typed there with the digit keys: 3 hex digits, **2** pressed again
  within 1 s gives A, B, C and **3** gives D, E, F (as on a phone keypad), the digit taken after 1 s or at the next key.
  A channel set to `F7E` (or `F7F`) shows on the home screen the NAC it has heard (e.g. the trunked system's
  `NAC 2CD`), `NAC All` until a signal comes, again after a change of channel.
- The **talk group** is chosen as in DMR (▶ ◀, typed, contacts); only group calls are sent.
- An encrypted call only shows a lock and is not played. The CPS sees a P25 channel as DMR: **editing that channel in
  the CPS may change its NAC**.
- Known issues and the technical details: [docs/p25.md](p25.md) (in Chinese).

<a id="p25-trunk-following"></a>**P25 trunk following** (Phase 1, receive only): set a P25 channel's
**Trunking** (channel details) on: it is then a control channel and never transmits. Set its frequency to the
system's control channel, its talk group to the one to listen to and its NAC to the system's (`F7E` if unknown). On the control channel the radio reads the band plan and the voice channel
grants; a grant takes it to the voice channel, by the **DMR filt** tile of the editing screen: None any talk group in clear
(encrypted calls are skipped), TGL that talk group or one of the channel's TG list, TG and Ct that talk group. At the
end of the call (a terminator, or about 0.4 s without voice) it goes back to the control channel; with **P25 VC hang**
(Options → Radio options) longer it first stays on the voice channel that long, and a reply there is played. No registration, no affiliation and no
transmitting on the system. Standard messages only (vendor grants such as Motorola's are not followed), no Phase 2
(TDMA). Not while scanning or changing channels. Channels and the VFO both work. With a TG list but no contact (and no
talk group picked), the TG line shows the list's name and TG None, here and in dual watch: the list is followed, and the
channel never transmits (so on every receive-only channel). **\*** during a followed call locks its talk group out of trunk following
(the call ends): short until power off, held for good (up to 32 each, on every P25 system); they are listed in
Scan lockouts. **P25 TG hold** (a key action, no keys by default: set it in Key settings) during a followed call holds
its talk group: only its calls are followed, the other talk groups' grants are ignored, and `HOLD` shows in place of
`CC`. The same key again releases it; it also ends on another channel. While the control channel is heard (control data decoded within the last
second) `CC` shows before the NAC on the talk group line; no `CC`: the frequency or the NAC is wrong, or the signal is
too weak. During a call followed, the status bar shows the voice channel's frequency (e.g. `432.5000`).

**NXDN** (NXDN48, 6.25 kHz, or NXDN96, 12.5 kHz; conventional simplex voice, clear): the bottom bar shows `NXDN` and
`6.25K` (NXDN96: `12.5K`); below the frequency comes the target transmitted to (a group or an individual call), with
the RAN on the right of its line (e.g. `RAN 1`).

- **NXDN48 or NXDN96**: the **Rate** row of the channel details (on an NXDN channel or VFO; N/A in the other modes),
  ◀ NXDN48, ▶ NXDN96. A new NXDN channel is NXDN48. The bandwidth row then shows 6.25 kHz or 12.5 kHz; it doesn't
  change the rate.
- **NXDN96**: conventional voice with EHR (the half-rate AMBE+2, as NXDN48), clear, received and transmitted (9600
  EHR, as Kenwood and Icom NXDN96 radios: each voice frame followed by one with the call in its FACCH1). EFR voice
  (full rate), which some NXDN96 systems use, is neither decoded nor sent.

- The **RAN** (radio access number, 0 - 63, 1 by default) works like DMR's colour code: only calls with the same RAN
  are received; 0 receives them all (and transmits 0). It is set in the channel details (on an NXDN channel the
  colour code row becomes the RAN; ◀ ▶ step 1, held 8).
- The **target** is chosen as in DMR (▶ ◀, typed, contacts): a group gets a group call, a private contact an
  individual call. NXDN IDs have 16 bits: a group or contact over 65535 goes to group 1 instead. Individual calls
  to other radios are not played.
- **Your NXDN ID** is set in General options → NXDN ID (1 - 65535; NXDN IDs are registered apart from DMR IDs); not
  set: your DMR ID (its low 16 bits over 65535).
- Receive: the radio records the discriminator and demodulates and decodes it in software; transmit: our own AMBE+2
  encoder, NXDN48's ±1050 Hz deviation. Tested with an MMDVM hotspot (0 % bit errors). Encrypted calls are not decoded.
- CPS versions after 0.7.1 support NXDN channels (mode, RAN, NXDN ID).

**M17** (4FSK, 12.5 kHz, simplex voice, Codec 2 3200): the bottom bar shows `M17` and `12.5K`; below the frequency
comes the target, `ALL`, with the CAN on the right of its line (e.g. `CAN 0`).

- The **CAN** (channel access number, 0 - 15) is set in the channel details (on an M17 channel the colour code row
  becomes the CAN). It is transmitted with each call; received calls are not filtered by CAN, all are played.
- **Transmit**: always to ALL (broadcast), from the callsign under General in the CPS. A received call shows the
  caller's callsign in large letters, the country under it (from the callsign, as on YSF).
- Receive: demodulated and decoded in software, as NXDN; transmit: our own Codec 2 3200 encoder, checked against the
  reference libcodec2 (nearly the same frames).
- **The voice quality is not yet what we want**: Codec 2 3200 itself sounds duller than the AMBE+2 of DMR and NXDN,
  with less treble.
- CPS 0.10.0 and later support M17 channels (mode, CAN).

**YSF** (Yaesu System Fusion, C4FM 4FSK, 12.5 kHz, simplex voice, DN (AMBE+2) or VW (IMBE)): the bottom bar shows `YSF` and
`12.5K`; below the frequency the transmit target `All` (ALL), the DG-ID on the right of that line (e.g. `DG-ID 0`).

- The **DG-ID** (0 - 99) is set in the channel details (on a YSF channel the colour code row becomes the DG-ID), 0 by
  default. It is transmitted; received calls are not filtered by it, all are played, the call screen shows theirs.
- The call screen shows the caller's country under the callsign, from the callsign by the ITU's call sign series (the
  country that issued it, not where the caller is; nothing for a name that isn't a callsign), without the ID database.
  M17 and D-STAR too.
- **#** on a main screen changes the DG-ID: the current one is shown, type the digits (the first one replaces it) or
  ▲ ▼ +/- 1, the menu key sets it. On a channel it is for now (another channel or power off: the channel's own again),
  on a VFO it is kept.
- **#** twice quickly (within 400 ms) on a main screen, or **#** again in the DG-ID entry, opens the **YSF room
  entry**: `#` is already shown, type the five digits of the hotspot's room, ◀ deletes a digit, and the menu key sends
  the DTMF room command (`#` + 5 digits) to the hotspot over V/D mode 2 (about 4 s), whose gateway switches its
  Wires-X room; the radio's DG-ID does not change. Fewer than five digits are not sent; the back key leaves.
- **Transmit**: V/D mode 2 (DN on Yaesu radios), always to ALL, from the callsign in the CPS's General settings. A call
  received shows the caller's callsign in large letters (joining a call late: the callsign after about half a second).
- **DN or VW**: the **Rate** row of the channel details (on a YSF channel or VFO), ◀ DN, ▶ VW (full rate voice, IMBE:
  better sound, no GPS or data). It chooses what is sent; both are played when received. A new YSF channel is DN.
  Choose VW for a repeater fixed in VW.
- **Receive**: DN (V/D mode 2), V/D mode 1 and VW (full rate voice) are played; a VW call shows `VW` on the call
  screen. Joining a VW call late plays it, without the caller's callsign (VW sends it in the header only).
- **GPS**: a DN / V-D1 call that carries a position shows the distance and direction on the line under the callsign
  (its coordinates when ours is not known; right of the country when there is one), and in Last heard. On transmit, with `YSF` on in the
  APRS options, the APRS beaconing on (SK1 + 1) and an APRS configuration on the channel, a DN call carries our
  position; without a position, without the configuration, or with the option off it is as before. VW carries no GPS.
- Received by software demodulation as P25; transmitted with our own AMBE+2 encoder at YSF's +-2.7 kHz deviation. Tested
  with an MMDVM hotspot (it decodes our transmissions at 0.1 - 0.2 % BER) and with real Yaesu FTM-400D recordings.

**D-STAR** (JARL standard, GMSK 4800 bit/s, 12.5 kHz, simplex voice, AMBE 3600x2400): the bottom bar shows `D-STAR` and `12.5K`; below the frequency `All` (every call received is
played, there is no callsign filter).

- A call received shows the caller's MY1/MY2 in large letters, the country under it (from the callsign, as on YSF),
  their YOUR below (`CQCQCQ` as a group call), RPT1 on the
  right when via a repeater; a 20-character message in the caller's slow data is shown in the channel name's place.
- Joining a call late: played once a second data sync (one every 420 ms) confirms it; the callsigns only if the caller
  resends its header in the slow data.
- **Transmit**: from the radio's callsign (the CPS's General settings). **D-STAR** on the CPS's General page sets the
  repeater's or hotspot's callsign and module (e.g. `VA3BPF`, `B`), MY2, YOUR (empty: CQCQCQ; `       E` is the
  gateway's echo test) and a 20-character message.
- **Via a repeater or hotspot**: a channel marked so (the CPS's "Via repeater / hotspot", or the **RPT** row of the
  channel details on the radio, LEFT / RIGHT) sends RPT1 = the repeater's callsign + module (`VA3BPF B`), RPT2 = its
  callsign + G; otherwise simplex (DIRECT). Which repeater: the one of the D-STAR settings, or one of the CPS's
  **D-STAR repeaters** list chosen for the channel (several local repeaters, each its own callsign and module).
- **YOUR on the radio**: # on a D-STAR channel or VFO lists `CQCQCQ`, the CPS's **D-STAR contacts** (a name and a
  YOUR, e.g. `REF001CL` to link module C of REF001), then the reflector commands **Unlink** (`       U`), **Info**
  (`       I`) and **Echo test** (`       E`). The one picked shows beside `All` and is sent from the next
  transmission on (a short press of the PTT links or unlinks), until another is picked or the radio is switched off;
  then the D-STAR settings' YOUR again.
- Received by software demodulation (GMSK) and our own D-STAR vocoder, transmitted with our own D-STAR encoder; tested
  with an MMDVM hotspot (it receives our transmissions at 0.0 % BER).

**TETRA** (ETSI EN 300 392, pi/4-DQPSK 18000 symbols/s, 25 kHz, **receive only**): set the receive frequency to a
TETRA base station's main carrier (downlink). The bottom bar shows `TETRA` and `25K`; until the cell is found,
"Looking for a TETRA cell..." below the frequencies.

- Once the radio follows the cell and has its synchronization (once a second): the cell's card, its network MCC-MNC
  large (`302-1`), the country of the MCC under it, then the location area (`LA 1234`), how long it has been followed
  and the colour code (`CC 5`).
- Only TETRA downlink is received, and only on the carrier tuned. It cannot transmit: PTT shows "TETRA Rx Only".
- Sensitivity (a cell simulated with a HackRF): at -112 dBm nearly every second decoded; at -117 dBm followed within
  some 6 s, then half the synchronizations decoded; still followed at -119 dBm.

<a id="tetra-calls"></a>**Calls.** The radio also reads the cell's call signalling. A group call whose traffic channel is on
the carrier tuned takes the card's place:
- the talker's number (ISSI) large;
- the group's number (GSSI) or the called number in the chip;
- the call's time;
- its timeslot (`TS 2`).

A call already going is found by its speech alone. On the status bar:
- `ENC`: the call or the cell is encrypted, and its speech is never decoded;
- `MUTE`: the speech is not played (TETRA voice off).

**TETRA voice** (the editing screen's tile, TETRA only) is **off by default and off again at every power on**: it is
never saved. On, the speech of a call that is not encrypted is decoded (ACELP, our own decoder) and played. A call is
played only when:
- the cell offers no air interface encryption;
- neither the call's set-up nor its basic service says it is encrypted.

There is no decryption of any kind. Calls on another carrier are not followed: the radio stays on the carrier tuned.
Speech over the air (HackRF): at -112 dBm 1 % of the frames lost, at -115 dBm 5 %, at -117 dBm about 20 %.

- Listening to calls on networks not meant for the public is an offence in many countries, and even receiving their
  signalling may be. Check the rules where you are before using TETRA mode, and leave TETRA voice off unless you are
  allowed to listen.

### Editing the VFO (hold the menu key)

As the channel's editing screen (see [3](#editing-hold-the-menu-key)); after the VFO's own tiles:

| Tile | What it does |
|---|---|
| Dual, TETRA voice, Filter, DMR filt, CC Scan, TS Filter, Lockout | As on a channel |
| VFO | The knob switches VFO A / B |
| Tone scan › | The knob picks what to scan (all / CTCSS / DCS / iDCS), the menu key starts it: finds the tone the other station uses (any key stops on the tone found); FM only |
| Scan lo › / Scan hi › | The menu key: the receive frequency becomes the lower / upper limit of the VFO scan; the knob left: cleared (None), the scan goes back to the whole band of the receive frequency |
| Tx <-> Rx › | Swap the frequencies |
| Rx -> Tx › / Tx -> Rx › | Copy the receive frequency to transmit / the other way |
| Identify › | Which digital mode is on the receive frequency, and its colour code / NAC / RAN / DG-ID / CAN; Apply puts it into the VFO (see [Identify](#shortcuts-on-the-main-screens-defaults)) |
| New chan › | Save the VFO as a new channel ("New channel N"); also appended to the zone in use, unless All Channels is selected; asks first |
| Details › | All the settings of this VFO (as the channel details) |

---

## 5. Receiving

<img src="manual/en/receive-vfo.png" alt="DMR receive">

- A received signal: the whole status bar green, the S meter value in green; above S9 the excess is shown in small
  red figures (`+xxdB`).
- The S meter's scale: S1 at -121 dBm, 6 dB a unit, S9 at -73 dBm; its bar goes from green to yellow, red over S9. A
  quiet channel outdoors shows S0; indoors, the noise of computers and other electronics can light a unit or two.
- DMR, the caller panel (its lines stay where they are, whatever is known):
  - the channel or VFO name, and on the right the caller's DMR ID;
  - the caller's card: the callsign, large (its DMR ID when not known); the name, the city and state, the country
    (from the DMR ID database, see [13](#13-cps-hotspot-firmware-update); the city and state can be hidden: Display
    options → Caller's place). The country also shows without the database: it comes from the ID's first 3 digits; with a database, an ID that is not in it gets no country (not registered: its digits may be anyone's);
  - the position: when the call carries one (ETSI GPS Info, as sent by other radios), the pin with the distance and
    the direction from your position ("12.3 km NE") on the right of the country's line; without your position, the
    caller's coordinates;
  - at the card's foot, under a hairline, the radio's receive and transmit frequencies (receive in white, transmit in
    red; `--` on a receive-only channel; none when the channel's frequencies are hidden);
  - under the card: the talk group (or whom a private call is for: a group call contact's name with its number after
    it, P25 and NXDN calls too) and the call's time; the S meter; the bottom bar as on the screen under it, DMR's
    timeslot and colour code on its right.
  The caller shows within about 0.7 s. Names come from the contacts, the DMR ID database, or the caller's talker alias.
- Calls go into Last heard. **SK2** calls back the talk group just heard (a private call: the caller).
- On DMR and P25 channels, the channel screen shows the last two callers of Last heard of that same protocol (callsign
  and name, how long ago, and the talk group or `PC` of each call). The caller shows there within about 0.7 s.
  Display options → **Recent callers** turns the block off (it is on by default); FM, AM, USB, LSB and NXDN channels never show it.
- FM: audio when the squelch opens; ▶ ◀ change the squelch, shown on the screen for a moment. 0 % is always open
  (the noise is heard); a receive tone still applies. The squelch changed on a channel is for now (back to the
  channel's own after another channel, the VFO or power off); on a VFO it is kept. A channel without its own squelch
  uses the band's default squelch of Radio options.
- FM, MDC1200: a caller's MDC1200 PTT ID (or another MDC1200 packet) shows as a caller card: its unit ID large (4 hex
  digits; a private contact's name when a contact has that number, the ID then under it), `MDC1200` under it, `EMERG`
  in the status bar for an emergency. The card stays while the carrier is heard and 5 s after (a PTT ID sent at the
  end of a transmission), and the ID goes into Last heard. It is decoded under a closed squelch as well.
- FM, DTMF: the DTMF symbols of a transmission (an ANI, a code typed) show the same way, the symbols large (the last
  20) and `DTMF` under it; when the carrier closes they go into Last heard. A new transmission starts them again.

---

## 6. Transmitting

Hold the **PTT** to transmit, release it to stop. The transmit screen (no screenshot in this manual):

- The status bar turns red, the transmit icon in place of the signal bars (the timeslot and colour code in DMR as
  before);
- Main area: who is called ("Group Call" and the talk group, or the zone and the channel / VFO), the channel and the
  frequency, a large timer (with a transmit timeout: the time left and a bar, amber near the end), an 8 segment mic
  level;
- Repeaters: "Waking repeater" while waking it, "No repeater" when it doesn't answer;
- When the radio can't transmit (out of band, Rx only channel, timeout, no repeater; on M17, YSF and D-STAR, no callsign
  under General in the CPS) the reason stays on the screen until the PTT is released.

While transmitting:

- **FM**: **SK2** sends the 1750 Hz repeater tone; the digits send DTMF;
- With Display options → My position on, the own GPS position is shown under the timer in every mode, to read it out;
- Start / end tones, MDC1200 and the tail elimination are set in Sound options → FM Tx tones;
- **VOX**: Sound options → VOX Thres. (0 = off) and VOX Tail;
- **PTT latch** (Radio options): the transmission goes on after the PTT is released; another press of the PTT (or
  RED) ends it. Only on a channel with a TX timeout (TOT), so it never transmits without end, and the timeout ends it;
  not for VOX.
- With a transmit timeout (TOT), the last 5 seconds beep once a second (Sound options → Timeout beep; not muted by
  No Keys).

---

## 7. Scanning

<img src="manual/en/scan.png" alt="VFO scan">

- **SK1 + ▲** scans up, **SK1 + ▼** down. In channel mode the zone is scanned (channels with Zone Skip are skipped;
  in All Channels those with All Skip); in the VFO between the scan limits (without limits: the whole band). The
  status bar shows the scan icon, and the scan's card takes the transmit frequency's place with what the scan does:
  yellow "Scanning" with its direction, blue "Paused" (paused with ▲ / ▼), green "Paused N s" (a line under it: the time left) or "Signal, holding",
  grey "Stopped on signal"; its second line shows the keys for that moment.
- While scanning: **▲** / **▼** pause it there (blue "Paused"), **▲** / **▼** again go on that way; paused on a signal, **▲** / **▼** go on at once too. The knob goes on to the next one at once, its way. When it has stopped on a signal, **\*** locks that channel /
  frequency out: **short** (a click) until the radio is switched off (nuisance delete, up to 64), **held** (a
  confirmation tone) for good: a channel gets Zone Skip (All Skip in All Channels) in the codeplug, a VFO frequency
  is kept in the radio (up to 32). The scan goes on, and shows how many are locked out. **PTT** stops the scan and
  transmits; **any other key** stops it.
- VFO scan, the menu key: the scan's settings. **Scan from** / **Scan to** (the limits): the knob or ◀ ▶ 1 MHz a
  step (a side key held: the VFO's step); the menu key types the frequency on the keypad as on the VFO (MHz, the
  digits not typed are zeros: `4334` = 433.400 MHz), the left key sets it, a limit past the other one is refused.
  In this list the digits jump to the row of that number.
- After a Stop mode scan stopped on a signal its card stays: **▲** / **▼** or the knob scan again that way; any other
  key takes the card away (the channel or VFO screen as usual).
- **Lockout** on the channel's or VFO's editing screen (hold the menu key; Off / Temp / Permanent, with the
  knob) is the current channel or frequency: Temp locks it out until the radio is switched off (as a short **\***),
  Permanent for good (as a held **\***; also after a Stop mode scan ended on it), Off puts it back in the scans,
  however it was locked out. It works at once.
- Main menu → **Scan lockouts** lists all of them, the kind on the right: Temp (until power off), Saved (a VFO
  frequency), Zone skip / All skip (a channel, from the codeplug: also those set in the CPS or the channel details),
  and the P25 talk groups locked out of trunk following (`P25 TG …`, Temp or Saved).
  The menu key on a row unlocks it, the last row unlocks them all.
- Radio options: Scan delay (how long it stays), Scan dwell (the time on each channel / frequency), Scan mode (Hold /
  Pause / Stop), Scan On Boot, Scan zones, Priority channel.
- **Scan zones**: the zones the scan of **All channels** covers. The row shows All, or how many are chosen; the menu
  key opens the codeplug's zones, the menu key on one switches it On / Off. With some chosen, a scan started in All
  channels visits only the channels of those zones (All Skip still skips); none chosen, it scans every channel as
  before. A scan in any other zone stays its own. The choice is by the zones' places in the codeplug: after moving or
  deleting zones in the CPS, check it again.
- **Priority channel**: Off, or a channel (◀ ▶ or the knob step through the channels in use). A channel scan of a zone
  that has it goes there every 2 s between two other channels, then on where it was going; a signal on it pauses the
  scan as on any channel. It is not looked at while the scan stands on another channel's signal, nor when it is
  skipped. It is a channel number: after moving channels in the CPS, check it again.
- **Scan On Boot** on: at power on, once the channel or VFO screen the radio starts on shows (after the PIN or the
  boot screen), the radio tries to start its scan by itself, as **SK1 + ▲** would (without the error beep when
  there is nothing to scan). No boot scan with dual watch on, or when the radio starts on the FM radio. The setting takes effect
  at the next power on.
- DMR, P25 and NXDN channels take at least 50 ms each; where the signal strength rises over the noise, the scan waits up to
  0.4 s for the DMR sync (P25: a data unit), then up to 2 s for the audio, so it also stops in the middle of a call.

---

## 8. Dual watch

<img src="manual/en/dual-watch.png" alt="Dual watch">

Two paths watched at once, each **any channel or VFO A / B** (both may be the same). The dual watch is the home
screen with one more path watched: the **selected path** is the home screen's channel or VFO, and the keys work as there.

- **Switch it on**: **SK2 + back key** on the channel or VFO screen, or the Dual tile of the channel's or VFO's
  editing screen (hold the menu key): the knob to On, then the back key. The channel / VFO in use becomes
  the selected path, on top; the other path is the other one of the last time (the first time VFO A, or VFO B when
  VFO A is in use).
- **Select**: ▲ / ▼ select the upper / lower path, framed in the highlight colour, with the red transmit tag at its
  header's far right; the home screen goes to it too.
- **Change the selected path** as on the channel / VFO screen: the knob steps the channel or the frequency (on a VFO,
  SK2 + ▲ ▼ choose receive or transmit; the one changed has a green or red ^ under the digits its step changes, as on the VFO screen); the digits enter a channel
  number or a frequency; ◀ ▶ talk group or squelch; SK2 + ◀ ▶ power; \*, # and the SK1 / SK2 combinations as there;
  the back key switches between channel and VFO (held: VFO A ↔ B). To put another channel or VFO in a path, select it
  and change it there.
- Both paths the same: both panels shown, the same, one path watched; a change shows on both.
- A path on an APRS channel decodes the packets while the dual watch stays on it (its signal and the moment after).
- The paths are watched in turn; a path with a signal is kept while the signal lasts and a moment after (for the
  answer).
- A P25 path can be a trunked system's control channel ([P25 trunk following](#p25-trunk-following)): a grant it
  follows keeps the radio on the call; the control channel alone doesn't hold the
  path. There is one receiver: calls can be missed while it is on the other path. Its card shows **CC** while its
  control channel is heard (HOLD while a talk group is held) and the control channel's signal on its S meter's bar,
  as measured the last time the radio was on it, also while the other path is listened to.
- Each path on a card: channel number or VFO, mode and power; the name large; the receive and transmit frequencies
  (receive white, transmit red); DMR the timeslot, colour code and talk group, P25 the talk group (its contact's
  name; during a call the call's), FM the tone and the squelch; the S meter's bar at the bottom.
- A path with a signal: framed in green, its card faintly tinted green, the other faded, its S meter's bar lit. A DMR
  call: the caller's callsign replaces the name (its ID when not known), the ID goes to the header's right and the
  path's name to its left.
- **Transmit**: always on the selected path (the one with the red transmit tag); a signal on the other path doesn't
  change it. To answer on the other path, select it with ▲ / ▼ first, also while it receives.
- Bottom bar: Menu on the left; on the right where the back key goes (VFO or Channel), Close while SK2 is held.
- **Switch it off**: **SK2 + back key** again, or the Dual tile of the selected path's editing screen (hold the menu
  key); starting a scan (SK1 + ▲ ▼) pauses it: it comes back when the scan stops, on the channel
  the scan stopped on (the option stays on). Off: back on the selected path's home screen. Menu key
  (short): the main menu. Kept over power off.

---

## 9. Contacts and who you call

### Entering a talk group / private call (#)

<img src="manual/en/number-entry.png" alt="Number entry">

- **#** on a main screen. **#** cycles TG → PC → All Call → contact; ▲ ▼ add / subtract 1.
- The menu key takes it: a TG, PC or the All Call (16777215, nothing to type) replaces the channel's contact for
  now (on a channel: until another channel, the VFO or power off); a contact also brings its timeslot. Your own DMR ID is set in Settings (User DMR ID), not here.
- In FM # is the DTMF entry: digits, * and # type the code, ◀ deletes, the menu key sends it. Its timing (digits
  a second, the delay before the first one...) is set in the CPS: Radio settings, DTMF; 5 digits a second when the
  codeplug has none. DTMF goes out at a fixed level (both tones together 60 % of the channel's deviation, the two
  tones equal); the Air tone level of FM Tx tones sets the start / end tones only.

### Contact list (SK2 + #)

<img src="manual/en/contact-quicklist.png" alt="Contact quick list">

SK2 + # on a main screen: choose one and press the menu key, it becomes the transmit target at once.

### Main menu → Contacts

<img src="manual/en/contacts-menu.png" alt="Contacts"> <img src="manual/en/contact-list.png" alt="Group call list"> <img src="manual/en/new-contact.png" alt="New contact">

- **DMR contacts**: one call type at a time, **#** changes it (group / private / all call). The menu key opens the
  actions: Select TX, Edit Contact, Delete Contact (deleting asks first; a talk group used by an RX group list can't
  be deleted).
- **FM DTMF contacts**: DTMF numbers for FM.
- **New contact**: name (letters on the digit keys), number, type, timeslot; the menu key saves it.
- **TG lists**: the RX group lists of the codeplug. The menu key opens one: **Add contact** first (a group call
  contact picked goes to the end of the list, up to 64), then its talk groups (the menu key on one removes it, after a
  question). Each change is saved at once. New lists and their names are made in the CPS.

---

## 10. The main menu

**Press the menu key** on a main screen.

<img src="manual/en/main-menu.png" alt="Main menu"> <img src="manual/en/main-menu-2.png" alt="Main menu 2">

### Zone

<img src="manual/en/zones.png" alt="Zones">

Choose the zone; "All Channels" is every channel of the codeplug.

A channel already in the codeplug can be added to a zone from the radio: on its editing screen (hold the menu key)
the "Add zone ›" tile, then pick the zone. Saving a VFO with New chan adds the new channel to the zone in use. Channels are appended at the end;
renaming zones and reordering channels still need the CPS.

### Last heard

<img src="manual/en/last-heard.png" alt="Last heard">

Two lines a call: the caller (callsign and name, or ID), the talk group and timeslot, how long ago on the right.
A caller whose position is known shows it after the timeslot: the distance and direction from your position, or its
coordinates. The position comes from the call's GPS Info, or from an LRRP location report (the data packet MOTOTRBO,
Hytera, AnyTone and TYT radios with GPS send, and OpenDMR's own APRS over DMR) sent to you or to a talk group the
receive filters take. A report only updates the position of a station already in the list (its talk group and place
stay); a station not there yet is added. Receive only: location requests are not answered.
▲ ▼ move (SK2 + ▲ ▼: first / last); menu key: transmit to that talk group from now on (SK2 + menu key: a private
call to the caller); **#** held clears the list.
APRS stations heard (the packets of an APRS channel) are in the list too; Main menu → APRS → **Stations heard**
shows them alone (there **#** held clears nothing). On one, the menu key opens its page: the
distance and direction from you, when it was heard, its position, locator and comment; ▲ ▼ the other stations. There
the menu key (**QR**) shows its position as a QR code (Position QR code, under GPS).

A station whose comment starts with a frequency (APRS frequency reporting, as repeaters and nets send it:
`439.440MHz T107 -500 ...`) gets a **Freq** row: the frequency, the tone and the offset, e.g. `439.440 T107.2 -5M`
(T a tone sent, C CTCSS, D a DCS code, a lower case letter narrow FM; "no offset" when the comment gives none). The menu
key then opens a list: **Position QR** (with a position) and **QSY** with the frequency. QSY sets the VFO in use to
it: FM, the offset (simplex when none is given: the region's usual offset isn't known), a T tone sent only, C / D
both ways, 12.5 kHz for a lower case letter; then the VFO screen shows. Nothing changes without QSY.

### Messages

Main menu → **Messages** (with the number of unread ones): **Inbox**, **Outbox**, **Write message**, **Quick texts**. Each box
keeps 32 messages; when full, the oldest is replaced. A DMR channel sends DMR messages, an M17 channel M17 messages, an FM
channel with an APRS configuration APRS messages (below); other channels can't send ("A DMR, M17 or APRS channel is needed"), nor can a channel the PTT may not transmit on ("Messages Rx Only",
"Messages OUT OF BAND"), which sends no acknowledgement either; all receive.

**Inbox / Outbox**: two lines a message: who (callsign or ID, a talk group as TG) and when (the outbox: its state, Sending /
Sent / Delivered / Not sent), then the start of the text; unread ones have the envelope icon. ▲ ▼ select, the left key reads.

**Reading**: who as the title, the mode, the ID and when under it, the text wrapped, ▲ ▼ scroll. The left key **replies** in
the inbox (to the same radio or talk group) and **sends it again** in the outbox (as it was, on the channel now).

**Deleting**: hold **SK2**: the left soft key turns into **Delete**; press the left key to delete, after a question. Reading,
it deletes that message; in the inbox or outbox list, the selected one, without opening it. The CPS's Messages page deletes
many at once.

**Writing**:

- The top row is **To**: on DMR the ID typed with the digits, **#** switches between a talk group (TG) and a private
  message, ◀ deletes a digit; it starts with the channel's transmit target. On M17 a callsign; empty sends to all. On
  APRS the callsign with its SSID (BG8XYZ-7): capitals first, "-" on **1**, **\*** to 123 for digits; it is needed.
- Below is the text: the digits type letters (several presses), **\*** switches the letter set **abc** → **ABC** →
  **123** (shown in the title): in abc / ABC **0** gives a space first, **1** the symbols; in 123 each key types its
  digit at one press. **#** inserts a quick text. The back key deletes the character before the cursor, and leaves when
  there is none; held, it goes home. ◀ ▶ move the cursor, **SK2 + ◀** deletes too, **SK2 + ▶** inserts a space,
  ◀ / ▶ held go to the start / end. The title counts the characters (140 at most; APRS counts octets, 67 at most, a Chinese character
  is 3). A text not sent stays: **Write
  message** opens with it again.
- ▲ ▼ move between To and the text, the left key sends. The result shows as a notice at the top, and in the outbox.

**Quick texts**: written with the CPS's Messages page (any language). Pick one from the menu to start a new message with
it; while writing, **#** inserts one at the cursor.

**APRS messages** (AFSK 1200, the APRS 1.0.1 message format: Kenwood, APRSdroid ... understand them): on an FM channel
with an APRS configuration whose frequency is empty or the channel's (where the APRS receiver runs), from the radio's
name with the configuration's SSID, along its path, on the channel itself. Each has an id: **Delivered** once the other
station acknowledges it; otherwise it is sent again every 30 s, 5 times at most, then **Sent** (**Not sent** when the
channel was busy each time). A new message may be written meanwhile: the last one's resends stop. A message to this
radio's callsign (with its SSID) goes into the inbox and is acknowledged; the other station's resends are stored once.
Messages to others show only in the APRS banner. | ~ { in the text go out as spaces. Bulletins (BLN) are not taken.

**A new message** shows a notice with a sound: the left key reads it, the right key closes the notice. The status bar shows
the number of unread messages.

**DMR SMS format** (Options → Radio options): **Motorola** (TMS, the default; the other radio acknowledges it and the
outbox shows Delivered), **Hytera** or **DMR** (AnyTone's). Messages in any of them are received.

### RSSI

<img src="manual/en/rssi.png" alt="RSSI">

dBm (large), S meter and frequency. * shows the raw signal and noise readings too.

### Freq detect

Finds a transmitter close by, on any frequency of the VHF and UHF bands, without knowing where to look: the RF chip
counts the frequency of a strong signal directly. Hold the radio near the transmitting one.

- While looking the title shows "Detecting..."; a transmitter found shows its **Freq** (as counted, 10 Hz) in about
  two seconds.
- Then the radio listens on it: a digital mode is identified as on the Identify screen (DMR colour code, P25 NAC, NXDN
  RAN, C4FM DG-ID, M17 CAN); else it is **FM**, heard through the speaker, with its **Tone** (CTCSS, or the DCS code;
  an inverted code shows as the normal code it is on the air: D754I as D116N).
- When the signal stops it looks again; the last one stays on the screen.
- The menu key (**Save**): choose the frequency as counted or rounded to 2.5, 6.25 or 12.5 kHz steps; the VFO in use
  is set to it (frequency, mode, tone or colour code ...) and the VFO screen shows.
- Signals on the air all the time are found (FM, P25, NXDN, C4FM, D-STAR, M17, a DMR repeater). **DMR direct mode is
  not**: it transmits in one timeslot only, half of the time.

### FM radio (SK1)

<img src="manual/en/fm-radio.png" alt="FM radio">

87 – 108 MHz broadcast: the frequency top left with the RDS station name under it, the signal top right (dBm and
green bars), the 88 – 108 dial in the middle, the RDS text under it; stereo in the status bar.

- Knob or ◀ ▶: 100 kHz steps; **#** / **\***: seek up / down; digits: a frequency (`999` = 99.9 MHz, `1071` =
  107.1 MHz);
- Menu key: squelch on / off (muted when there is no station);
- Back key, SK1 or PTT: leave (the receiver off). The frequency and the squelch are kept; turned off on this screen,
  the radio starts on it again.

### GPS

<img src="manual/en/gps.png" alt="GPS">

Sky plot (GPS blue, BeiDou orange, filled when used), signal bars of the satellites, latitude and longitude,
satellites, altitude, speed over ground (km/h) and course (degrees and compass point, e.g. 128° SE; -- below
2 km/h or without one), UTC and local time, and the Maidenhead locator of the fix in the top left corner. **The menu key
opens a list: GPS on / off, and Position QR** (your position as a QR code; "No fix" without one). **◀ / ▶** switch the latitude and longitude between decimal degrees (43.6532°N) and
degrees, minutes, seconds (43°39'12"N); the screen opens in decimal degrees. With a fix the clock is set from the GPS (with no valid time set yet, from the module's time even before a fix);
APRS and the satellite screen can use the GPS location.

#### Position QR code

<img src="manual/en/gps-menu.png" alt="GPS menu"> <img src="manual/en/position-qr.png" alt="Position QR code">

A phone's camera opens the code in a map app: the position of an APRS station (its page in Last heard, menu key) or
yours (the GPS page, menu key → Position QR). It opens with the map of APRS options → **QR map**; **▲ ▼** or the knob
show the others, for this time only:

- **geo: (Android)** (the default): any map app on the phone, offline maps too; an iPhone doesn't open it;
- **Apple Maps**: iPhone (elsewhere a web map);
- **Google Maps**;
- **Amap**: for China; Amap moves the GPS position onto its own map;
- **OpenStreetMap**.

The code is black on white whatever the theme, the map and the coordinates under it.

---

### Satellite

<img src="manual/en/satellite.png" alt="Satellite">

Needs **the time and your location** (Radio info, or the GPS) and **the satellite keps written by the CPS**. Then:
the coming passes of all the satellites; open one for the pass (polar track, azimuth / elevation) and the Doppler
corrected frequencies (the menu key switches voice / APRS / other). The pass screen tunes the radio with the Doppler
correction, and the PTT transmits on the corrected frequency of that moment. On the **APRS** frequencies the PTT sends
an APRS beacon through the satellite's digipeater instead of voice (as OpenGD77): it uses the APRS configuration
**named as the satellite** (one named ISS with the path RS0ISS, SONATE-2 with DP0SNX ...), made on the CPS's APRS page,
and the position of the APRS options (the GPS or the fixed one). No configuration of that name, or no position: an
error tone. Without keps: "List empty — Load keps
with CPS".

- On the pass screen, **▼** switches between the polar plot and the full-width signal meter. Both views show
  the pass time, azimuth, elevation, maximum elevation and Doppler-corrected frequencies. The signal view shows
  dBm and omits the TX frequency for receive-only satellites.
- The upcoming-pass list shows only the passes whose maximum is higher than the filter's threshold; the heading
  shows it. **#** switches the filter off (all passes) and on again. Set the threshold in **Options → General
  options → Sat filter elevation**: the radio saves it, from 0° to 89° with 20° as the default; 0° lists all the
  passes.
- **Digital voice** (SO-131's digital voice days, for example): mark the satellite with a **Digital mode** on the CPS's
  Satellites page (DMR, P25, D-STAR or C4FM). Its pass screen then shows the mode on the voice frequencies (FM at
  first), and **#** switches them between FM and that mode, until the next pass is opened. A digital mode uses
  simplex settings and no CTCSS: DMR colour code 1, TS1, TG 99, direct mode (the satellite repeats FM: no DMR repeater
  to wait for); P25 NAC 293 to TG 1; C4FM DN, DG-ID 0; D-STAR to CQCQCQ, no repeater. Whether a satellite's
  transponder passes a digital signal is up to the satellite: follow its operators' schedule.
- **SSTV**: on the voice frequencies of an FM satellite, **▲** opens the SSTV page over the pass (below). It keeps
  the Doppler correction while it receives, and while it sends.

### SSTV

<img src="manual/en/sstv.png" alt="SSTV receive"> <img src="manual/en/sstv-zoom.png" alt="SSTV zoom">
<img src="manual/en/sstv-menu.png" alt="SSTV menu"> <img src="manual/en/sstv-send.png" alt="SSTV send">

Main menu → **SSTV** (after Satellite): slow-scan TV pictures, received and sent on the channel or VFO of the main
screen, which must be **FM** (else: "Needs an FM channel"). The radio keeps **one received picture** and **one
picture to send** (written by the OpenDMR CPS's SSTV page, see [13](#13-cps-hotspot-firmware-update)), both at full
size, kept when the radio is off.

**Receiving.** The receiver runs only while this page is open. 14 modes are found by their header (VIS code), with no
setting: Robot 36 and 72; PD 50, 90, 120, 160, 180, 240 and 290; Martin 1 and 2; Scottie 1, 2 and DX. The picture is
drawn row by row as it comes in; under it are the mode, the rows, **Sync** (how well the line pulses are found),
**Offset** (how far the tones are off, in Hz: small offsets are followed by themselves) and the signal in dBm. A
finished picture replaces the last one and gives a short beep. Waiting, the page shows the last picture dimmed, with
its time and mode ("Last 12:11 PD120").

**Looking at it.** The pictures are bigger than the screen (PD120 is 640 × 496). The **knob** opens the zoom view
(clockwise at **1:1**, anticlockwise with the whole picture fitted); there the knob goes between the whole picture,
**1:1** and **2:1**, **▲ ▼ ◀ ▶** move it, and a small map in the corner shows where you are. The zoom shows in the status
bar when there is room; the back key returns to the receive view.

**Sending.** **PTT** on the page opens the send view: the picture (the CPS's one, or else the received one), its mode,
how long it takes on the air and the channel. **PTT again sends it.** The send view shows a red line moving down the
picture, the rows, the time left and the power. **Back** or **PTT** stops it. At the end a bubble says "Image sent"
or "Not sent". The picture goes out in the mode it was written or received in: Robot 36 takes 36 s, PD120 about
2 minutes, PD290 almost 5 minutes; keep the transmit timeout longer than that.

**The menu key:**

| Item | |
|---|---|
| View image | The zoom view of the received picture |
| Send received image | The send view with the received picture |
| Send CPS image | The send view with the CPS's picture ("No image" when none was written) |
| Receive | The receiver on / off while the page is open (off: the page only shows the pictures) |
| Beep when received | The beep at the end of a picture |
| Delete image | Deletes the received picture, a whole or a partial one (not while one is coming in or being sent) |

**From a satellite.** On the pass screen of an FM satellite (the voice frequencies), **▲** opens this page on the
satellite's downlink. The receive frequency keeps following the Doppler (in 500 Hz steps), and while sending the
uplink is moved in steps too, without ending the transmission. Back returns to the pass. The ISS sends SSTV (PD120,
145.800 MHz) on some event days: open its pass and wait on this page.

### Radio info

<img src="manual/en/radio-info.png" alt="Radio info">

Battery, time, date, location (Maidenhead locator), battery graph, up time. The menu key on time, date or location
opens its page to type it with the digits (the menu key sets it; on the location page ▲ chooses the latitude,
▼ the longitude, **#** switches it N / S or E / W). The battery graph has a point every 40 s (6.4 – 8.2 V).

### Firmware info

<img src="manual/en/firmware-info.png" alt="Firmware info">

Version (git commit), build time, chip, model, credits.

## 11. Options

Main menu → Options. On every settings list: ▲ ▼ choose, **◀ ▶ (or the knob) change the value**, the menu key opens
a sub list or does an action (it doesn't change a value; "≡ Select" shows where it does something), the back key goes
back. Settings work at once and are saved at power off. **The CPS doesn't read or write
these settings.**

Each row of a list has its number in front: the digits jump to it; a number of two digits is typed within 0.5 s (1
then 2: the 12th row), slower the digit is a number of its own; else ▲ ▼.

<img src="manual/en/options.png" alt="Options">

### General options

<img src="manual/en/general-options.png" alt="General options"> <img src="manual/en/general-options-2.png" alt="General options 2">

| Row | |
|---|---|
| Key long / Key rpt | Long press time; repeat interval of a held key |
| Auto lock | Locks the keypad and the PTT after this long without use (Off / minutes) |
| Auto lock PTT | On (default): the auto lock locks the PTT too; Off: only the keypad, the PTT still transmits. With a Lock PIN the PTT is always locked |
| Lock PIN / Power-on PIN / Change PIN | See [PINs](#pins) |
| Hotspot | Off / MMDVM / BlueDV (see [13](#13-cps-hotspot-firmware-update)) |
| Batt. Cal | Correction of the battery voltage shown (±0.5 V) |
| Eco Level | How much the receiver saves power |
| Safe Pwr-On | Kept for later: no effect in this firmware yet |
| Auto sleep / Sleep: RF is activity | Sleep after this long without use: Off / 30 / 60 / 90 / 120 / 180 min. Asleep, the screen, the receiver, the GPS and the FM radio are off (no calls heard, no APRS beacons); any key or the knob wakes the radio where it was, and that key does nothing else (the PTT doesn't transmit). With the knob on the power can't be cut, so the radio sleeps instead of switching off. Transmitting, scanning, the hotspot and the cable count as use; with the second on, a received signal does too |
| Sat | Kept for later (Manual / Auto): no effect yet |
| GPS | Off / On / NMEA (NMEA sentences out of the programming cable) |
| Keep menu places | On: the menus open where they were left, also after power off (off: only until power off) |
| User DMR ID | Your DMR ID; the menu key opens the number entry |
| NXDN ID | Your NXDN ID (1 - 65535); the menu key opens the number entry, 0 clears it; not set: "(DMR ID)", the DMR ID used |

### Radio options

<img src="manual/en/radio-options.png" alt="Radio options"> <img src="manual/en/radio-options-2.png" alt="Radio options 2"> <img src="manual/en/radio-options-3.png" alt="Radio options 3">

| Row | |
|---|---|
| Band Limits | Off / On (amateur bands) / CPS (as set in the CPS) |
| Filter time | After a DMR talk group is heard, only that one is heard for this long |
| Scan delay, Scan dwell, Scan mode, Scan On Boot, Scan zones, Priority channel | See [7](#7-scanning) |
| Boot screen | Boot screen and boot melody at power on (off by default: straight to the main screen) |
| VHF / 220 / UHF Squelch | Default squelch of the channels of each band (50 % on a new radio; 0 % always open, 10 % opens on a very weak signal, 60 % and above hold strong signals only, 65 to 100 % are the same tightest level) |
| PTT latch | One press of the PTT starts transmitting, another one stops; needs the channel's TOT |
| Allow PC | Off / On / PTT (a private call heard: the PTT calls back) |
| Default Power | Power of a new channel and of a VFO used the first time (each keeps its own after), and of old channels set to "radio" |
| Power To All | The default power into every channel and VFO A / B (asked first) |
| User Power | PA drive of the "user" power level (+W-), 0 - 4100 (steps of 10 with SK2 held) |
| DMR crc | Off: DMR data CRC errors are ignored |
| DMR SMS format | The format DMR messages are sent in, see [Messages](#messages) |
| P25 VC hang | P25 trunk following: how long the radio stays on the voice channel after a call, a reply there played (0.4 s, the default: back to the control channel at once; 1, 2, 3, 5, 10 s) |
| SSB TX | On: USB / LSB channels transmit (a test: the other sideband is not suppressed far enough yet). Off again at every power on |

RAS repeaters need `DMR crc = Off`: their LC CRC is computed with a secret key, so the standard check fails on purpose.
The FEC still runs; only the final CRC check is skipped.

Power levels: 50mW, 500mW, 1W, 2W, 3W, 4W, 5W, 7W, 10W, +W-. 1W / 4W / 10W are the factory calibration of the stock
Low / Middle / High; the others are estimated from them, not measured. Each channel, VFO A and VFO B has its own power:
SK2 + ▶ ◀ changes the one in use; on a VFO it is kept, on a channel it is for now (the channel details change it
for good).

### Display options

<img src="manual/en/display-options.png" alt="Display options"> <img src="manual/en/display-options-2.png" alt="Display options 2">

Brightness (day), Nite bright, Min bright (the backlight when "off"); Mode (Auto / Squelch / Manual / Buttons),
Timeout; Auto night; LEDs; Standby LED (the green LED flashes briefly every 4 s while nothing is
heard; off by default); Timezone (an hour a step, a quarter with SK2 held); Time shown in UTC or local time;
Caller's place (the city and state of a DMR caller on the receive screen; the country shows unless an ID database lacks the caller); Recent callers
(the last two callers under the talk group line on a DMR or P25 channel, on by default); Hide freq (Off / Dual Watch / All:
channels shown with their name and the rest of the panel, without the RX / TX frequencies, in dual watch only or on the
channel screen too; the name takes their room; the VFO still shows its frequency); Show dist (the distance and direction
to the channel's location, set in the CPS, on the channel screen, e.g. `12.3km NE`; needs your own location; off by default); My position (off by default: the
radio's own GPS position in degrees, minutes and seconds, e.g. `34°36'13"S 58°22'54"W`, on the channel and VFO
screens and while transmitting, in every mode; `GPS --` without a fix, `GPS Off` with the GPS off); Style (Colour, or Classic: the
controls as up to 0.11; today the S meter: one bar from green to yellow, or segments in green; red over S9 in both);
Font size (Normal, or Large: the menu lists draw fewer, taller rows in a bigger font, for reading them from farther
away; the information pages keep their size); Theme (the whole look, colours and bands):

| Theme | |
|---|---|
| Auto (the default) | Light theme from sunrise to sunset, dark theme overnight. Uses a GPS fix or the saved location. Without a location, daylight is 07:00–19:00 local time. Without a valid clock, the theme is dark. Auto night uses the same night period for backlight brightness |
| Deep sea | Dark: navy, a sea blue band, cyan for what is selected |
| Sunlight | Light, for outdoors: black text, every layer dark enough for bright light |
| Clear sky | Light: white, a royal blue band, orange for what is selected |
| Graphite | Dark: graphite and orange |
| Night amber | Dark: amber on black, as night vision gear |
| High contrast | Light: black on white, a black band, yellow for what is selected |

In Display options, enable Auto timezone and select Local time to display local time including daylight saving.
The radio uses a GPS fix or the saved location. The built-in database covers 2026–2040. The manual Timezone
setting applies when the location has no match or the date is outside that range.

<img src="manual/themes.png" alt="The six themes">

Outdoors take a light theme and the brightness up: a dark background can't be seen in daylight. New themes are a file
each in the source (`src/graphics/themes/`).

### Sound options

<img src="manual/en/sound-options.png" alt="Sound options"> <img src="manual/en/sound-options-2.png" alt="Sound options 2">

| Row | |
|---|---|
| Timeout beep | On: the last 5 seconds of a transmit timeout (TOT) beep once a second, not muted by No Keys |
| Beep vol | Volume of the key beeps and other beeps |
| DMR beep | DMR transmit start / stop beeps (a talk permit tone set in the CPS replaces the start beep) |
| RX beep | Beeps on receive: None / Carrier (when it ends) / Talker (when a DMR talker ends) / Talker+start (when it starts too) / Both (carrier and talker) / All |
| FM Tx tones | FM transmit tones (below) |
| Digital mic / FM mic | Microphone gain: Digital mic for all the digital modes (DMR, P25, NXDN, YSF, D-STAR, M17; default 16, 1 dB a step; 10 dB quieter than up to 0.12.10, where it was louder than most stations: raise it if you are told you sound too quiet), FM mic for FM |
| VOX Thres. / VOX Tail | VOX: 0 = off, smaller is more sensitive; how long it keeps transmitting after you stop |
| Prompt | Silent (no key beeps, no prompt beeps) / Beep / No Keys (key beeps off, prompts still beep); no voice prompts yet |

Your own tones (CPS, General > Tones): a **boot tone**, a **talk permit tone** (when PTT is pressed in a digital mode,
before the radio transmits) and a **low battery tone**, as Hz/ms notes; empty: the built-in tone (talk permit: none).
| Rx AGC | Automatic gain of digital voice receive: DMR, P25, YSF, D-STAR, M17, NXDN (Off / Very soft / Soft / Medium / Loud / Max: how loud it levels the voice; Loud suits most, Max is at the edge of clipping); FM is not processed |
| APRS denoise | On (default): on a channel that receives APRS, the FM sound (played through the radio's CPU there) has its background hiss and whine reduced; Off: played as received |
| Bass / Treble | The received voice's low (below ~400 Hz) and high (above ~2 kHz) tones, -6 .. +6 dB in 2 dB steps, 0 = off (default), in every mode. On FM, while one is set, the sound goes through the radio's CPU (as on APRS channels: about 10 ms later, its hiss reduced with APRS denoise on) |
| APRS sound | On (default): a channel that receives APRS plays as any FM channel (the packets heard); Off: its speaker stays silent, the packets are still decoded (Last heard, the banner), e.g. an APRS frequency on VFO B in dual watch. The Monitor key still opens it |

<img src="manual/en/fm-tx-tones.png" alt="FM Tx tones">

**FM Tx tones**: Air start / Air end (sent on the air, the other station hears them), Air level; Local start / Local
end (only on your speaker), Local vol; MDC1200 PTT ID (start / end / both); Tail elim (Off / Phase 240° / 55Hz).

### Key settings

See [12](#12-lock-quick-keys-key-settings).

### Language

The menu key or ◀ ▶ on Options → Language switches the language: English (built in) and the languages written to
the radio with the OpenDMR CPS's Languages page (from [opendmr-languages](https://github.com/va3bpf/opendmr-languages), see section 5 of the installation guide). The row is called Language in every language, so it can be found from one you cannot read. When a
language's font is not in the radio, its text shows as "??" and the menu gives its English name.

### Calibration

<img src="manual/en/calibration.png" alt="Calibration">

Read only: the factory calibration table (oscillator tune, receive level, power values at each frequency).
**This firmware never changes the factory calibration.**

The first row says where the calibration comes from:
- An address (e.g. 0x0C0000): the stock calibration sector. The firmware also keeps a copy of it in its own area.
- **Copy**: the stock sector is gone (another firmware or tool wrote over it); the copy kept earlier is used.
- **Default**: neither the stock sector nor a copy exists; a generic default table is used (two radios averaged, the
  lower power of the two). Digital modes transmit and receive, but frequency and power are not this radio's own.

Once the stock sector is back (a backup written back, for example), it is used again from the next start.

### Freq calibration

Corrects this radio's frequency to another station that you take as right (a radio with a GPS-locked or recently
calibrated reference). The correction is in ppm, so it holds on every band, receive and transmit alike; the factory
calibration is not changed.

1. Put the VFO or a channel on the other station's frequency, then open Options -> Freq calibration.
2. Ask the other station to transmit FM with the PTT held (no need to talk; a CTCSS or DCS tone is fine). The radio
   only listens here: it receives USB 1.5 kHz below and measures the carrier twice a second, up to +-1.2 kHz.
3. Station: the frequency measured on. Offset: how far the other station is from ours, in Hz and ppm (the median of
   the last 10 readings); Readings: how many so far; Spread: the largest minus the smallest; Correction: the one in use.
   "No carrier": nothing strong enough yet.
4. With 10 readings, **Save** adds the offset to the correction. The readings start over on the corrected frequency
   and show what is left: within 5 Hz (the radio tunes in 10 Hz steps).

With a correction saved and no new result, the left key **Clears** it (after a question). A strong signal is needed;
with a weak one the readings spread. The correction is kept when the CPS writes a codeplug (it belongs to this radio).

### APRS options

Main menu → **APRS** (after GPS): **Stations heard** (the APRS stations of Last heard only), **Send beacon now** (as
SK1 + 3) and **APRS options**, these settings.

<img src="manual/en/aprs-options.png" alt="APRS options"> <img src="manual/en/aprs-options-2.png" alt="APRS options 2">

- Mode: Off / Manual (SK1 + 3 sends one) / PTT (after each transmission) / Auto (on the interval, with decay) /
  Smart (SmartBeaconing);
- Location: the fixed location of the channel's APRS configuration, or the GPS;
- Interval, Decay, Compress; for Smart: Slow / Fast Rate, Low / Hi Speed, Turn Angle / Slope / Time.
- SK1 + 1 switches APRS on / off at any time. Beacons are sent as AFSK (1200 baud) in FM.
- A bubble in the middle of the screen, over any screen, shows the beacon: a manual one (SK1 + 3, the menu's Send
  now), the PTT mode's and the satellite screen's show "APRS Sending..." and then "APRS Sent", or "Channel busy, not
  sent", "Not sent", "No fix"; Auto and Smart beacons show only "APRS Sent" (a busy channel is tried again and again,
  not shown each time). The bubble closes after a few seconds or at any key (that press only closes it; the PTT
  still transmits).
- The APRS configuration's "Beacon Tx frequency" (in the CPS) is the frequency the beacon is sent on, in every mode but
  PTT (the beacon goes out on the channel after each transmission). A channel opts in by naming a configuration: one
  without it never beacons, and a receive-only channel never beacons either. With no beacon frequency, an FM channel
  beacons on its own frequency; a DMR, P25, NXDN, AM or USB channel never beacons. PTT mode beacons only on FM
  channels. The configuration is chosen in the CPS or on the radio (Channel details, APRS), on a channel of any mode.
  While the beacon goes out the radio tunes FM to that frequency for the frame and
  comes back: the channel you had selected is left as it was, and a call being received holds the beacon for the next
  round.
- "Transmit QSY" (in the APRS configuration, in the CPS): the beacon's comment begins with the channel's voice
  frequency, its Tx tone and offset, e.g. "146.520MHz T100 +000" (Toff: no tone; lower case on a narrow channel),
  which aprs.fi and APRS radios read as the frequency to call you on.
- Send via: **AFSK** (the default: the FM beacon above) / **DMR** / **Both** / **YSF** / **All**. DMR: on a DMR channel the
  position goes to an APRS gateway as an LRRP data report, without retuning, on the channel's own timeslot and colour
  code; it waits for a free channel first (2 s at most), and a PTT pressed while it is sent waits for it, then the
  voice goes out. The radio needs its DMR ID. YSF: on a YSF channel a short position burst without voice (DN, FT=7),
  which an MMDVM/YSFGateway uploads per its APRS settings; a PTT pressed while it goes out cuts it short and the voice
  goes out. Independent of the `YSF` option above (the position in voice calls). Both: AFSK and DMR, as before YSF came. All: AFSK plus the channel's own digital path (DMR LRRP on a DMR channel, the YSF burst on a YSF
  channel); a channel sends only its own digital mode, not DMR and YSF at once. On a DMR channel with a beacon
  frequency the AFSK beacon goes first, then the LRRP report; on a YSF channel the AFSK beacon (when it has a
  frequency) and then the YSF burst.
- Gateway: the DMR ID of the gateway that receives the LRRP reports, 222999 by default (BrandMeister's APRS gateway);
  the menu key opens the number entry.
- QR map: the map a position's QR code opens with (GPS → Position QR code), geo: by default.
- Station popup: how an APRS station heard is shown. Banner (default): a banner at the bottom for 10 s, any key closes it, **the menu key opens the station's page** (compass with distance and bearing, position, locator, comment). Full page: the station's page opens at once over the home screens and dual watch and stays until a key (in a menu or while transmitting it is still the banner; an open station page shows the new station).
- Repeat beacons: After 10 min (default): a station heard again within 10 minutes is only updated in Last heard; Every one: each beacon is shown (e.g. to follow someone's position in a search).
- Station popup and Repeat beacons are kept in the radio, not in the CPS's settings.
- Send via, the gateway and the QR map are kept in the radio, not in the CPS's settings. Sending over DMR is still experimental: a
  gateway decoding the report hasn't been confirmed yet.

---

## 12. Lock, quick keys, key settings

### Keypad lock

- In the main menu, **\*** locks the keypad, **#** locks the PTT (again: unlocks the PTT); the radio goes home.
- On a main screen, **SK1 + #** locks the keypad too; **SK1 + #** again while locked unlocks. Key settings has Lock
  and Unlock as two rows, each can be set to other keys (both SK1 + # by default).
- Locking and unlocking show a bubble (a closed / open padlock); while locked an amber padlock stays on the status
  bar. A key pressed while locked shows "Locked SK1 + # to unlock" again (the main firmware's SK2 + \* can't
  be pressed on the DM-32: a held SK2 hides the keys 1, 4, 7, \*). With only the keypad locked the PTT still transmits.
- General options → Auto lock: locks the keypad and the PTT after a time without use (Auto lock PTT Off: the keypad
  only, unless a Lock PIN is set).
- While the cable is in use (CPS, firmware update) the radio doesn't lock, and the auto lock time starts again after
  it.

### PINs

Both are off by default; General options → **Lock PIN** and **Power-on PIN** turn them on (the first one asks for a
new PIN, 4 - 6 digits, twice), **Change PIN** sets another one (for both).

- **Lock PIN**: a lock (manual or auto) also locks the PTT and shows the lock screen (the time, nothing of the
  channel); any key asks for the PIN (a digit counts as its first one). Reception goes on; the VOX does not
  transmit. The radio also starts locked.
- **Power-on PIN**: the radio asks for the PIN when it starts, with the receiver off; nothing else works until it is
  entered.
- While the radio waits for the PIN or is locked with the lock PIN, the cable answers nothing: no CPS, no firmware
  update, no hotspot. The CPS can't change the PINs, and a firmware update keeps them.
- Five wrong PINs in a row: wait 30 s before the next try.
- **Don't forget the PIN.** A forgotten PIN can only be cleared through the chip's bootloader: switch the radio
  off, run `tools/debug/pin_wipe.py COMx`, switch the radio on (no key) within 30 s. It clears the PIN only (the
  codeplug and the settings stay); switch the radio off and on.
- The PINs keep the radio from being used. They don't keep its flash from being read: the chip's bootloader reads
  the whole flash for anyone with the cable and a tool.

### Quick keys (SK2 + digit)

- On a menu row, or on a contact or zone in their lists, **SK2 + a digit** stores it on that digit (a confirmation
  beep). The menu rows that can be stored: Zone, Contacts, RSSI, FM radio, Firmware info, Options, Last heard,
  Radio info, Satellite, GPS, General / Radio / Display / Sound options, Calibration, APRS options, Channel details;
  on another row it beeps an error.
- On a main screen **SK2 + the digit** opens that menu / goes to that zone / uses that contact.

### Key settings

<img src="manual/en/key-settings.png" alt="Key settings"> <img src="manual/en/key-settings-2.png" alt="Key settings 2"> <img src="manual/en/key-settings-3.png" alt="Key settings 3">

One row an action with its keys (the defaults: [1](#shortcuts-on-the-main-screens-defaults)); a long press shows as
`long` after the keys (`SK2+Right long`).

- The menu key on a row, then the new keys: SK1 / SK2 held with another key, a short or a long press, or SK1 or SK2
  alone (short only: held long alone it beeps an error and keeps the old keys). A long press acts at the Key long
  time, still held. The back key keeps the old keys.
- The menu key, the back key and the PTT can't be used; ▲ ▼ and the digits only with a side key.
- Keys that belonged to another action are taken from it (shown).
- The last row puts the defaults back. Saved when the screen is left.

---

## 13. CPS, hotspot, firmware update

### Writing the codeplug (CPS)

The OpenGD77 CPS (download it from <https://www.opengd77.com/>: see the [installation guide](installation.en.md)), Radio type **DM32/UV008**. While it reads or writes, the radio shows which part
(channels, zones, contacts, ...) and how far. The CPS doesn't read or write the radio's settings.

It writes: channels, zones, contacts, TG lists, DTMF contacts, APRS configurations, satellite keps, the DMR ID
database (for the callers' names).

### DMR ID database with places

OpenDMR also reads a database of its own, with each caller's callsign, name, city, state and country (from
RadioID's list: about 317 000 IDs in 3.5 MB). It is written with the programming cable, from a computer with Python 3
and pyserial:

```
py tools\ids\id_db.py build                  (downloads RadioID's list and packs it: ids.bin)
py tools\ids\id_db.py write COM6             (the radio on, the cable in)
```

`build --countries "Canada,United States"` keeps only those countries (smaller, written faster). `build --nxdn` adds
RadioID's NXDN list (nxdn.csv: about 20 000 IDs, 0.2 MB, all of them), so NXDN callers show with their callsign, name
and place; an NXDN ID is looked up among those only, a DMR or P25 ID among the 7 digit DMR IDs only. The CPS's DMR IDs
page can add the NXDN list too. The first write takes
about 3 minutes (the cable goes up to 750 000 baud; `--baud 250000` or so for a cable that isn't reliable); writing a newer list again only sends the parts that changed.
While it is there it is used instead of the CPS's database; RadioID's list has no surnames.

### SSTV pictures (OpenDMR CPS)

The OpenDMR CPS's **SSTV** page writes the picture to send and reads the two pictures the radio keeps:

- **Image to send**: **Open picture**, choose the **Mode** (the size and the time on the air are shown) and how the
  picture is fitted to the mode's shape: **Fill (edges cut)** or **Whole (black bars)**. **Write to radio** replaces
  the radio's picture to send (Robot 36 takes a few seconds, PD290 about a minute). It is written on its own, not with
  the codeplug.
- **On the radio**: **Read received image** / **Read image to send** show the picture with its mode, time, frequency,
  tone offset and how many lines came in (complete, ended early or not complete); **Save PNG** saves it at its proper
  shape.

The pictures are kept in the flash after the CPS's DMR ID database, which the OpenDMR CPS keeps below them.

### DMR and YSF hotspot (MMDVM)

1. General options → Hotspot: **MMDVM** or **BlueDV**;
2. Plug in the programming cable and run MMDVMHost (or BlueDV) on the computer with the cable's serial port;
3. When the computer starts talking MMDVM, the radio shows the hotspot screen: the calls in and out or the host's IP
   address, the frequency and the power.

Simplex (DMO); the frequency, colour code and power are set by the host. The hotspot ends when MMDVMHost is silent for
20 s; with BlueDV, with the back key. The CPS works while the hotspot runs.

For YSF, select **MMDVM** on the radio and enable **System Fusion** as the only mode in MMDVMHost. Configure the
same RX and TX frequency, use the cable's serial port at 115200 baud, and disable the host's CW ID for the YSF
profile. Enable **System Fusion Network** to connect to a YSF gateway. The radio forwards raw YSF frames in
both directions and shows YSF activity on the hotspot screen. Switch the host back to the DMR profile to use
DMR. BlueDV still uses the DMR hotspot.

### Firmware update

With OpenDMR running and the cable in: `python tools\debug\fw_update.py`. Only the changed sectors are written
(about 35 s), the screen shows the progress, the radio restarts at the end. First install and going back to the stock
firmware: see the README.

---

## 14. Current limits

- No voice prompts (the radio has no voice data).
- The factory calibration is read only: power can't be changed; the frequency can be corrected against another
  station (Freq calibration).
- Safe Pwr-On and Sat (Manual / Auto) have no effect yet.
- P25: simplex group calls in clear only; trunked systems can only be followed and listened to (Phase 1, see P25
  trunk following); known issues in [docs/p25.md](p25.md), section 6.
- NXDN: NXDN48 and NXDN96 simplex in clear (EHR voice; no EFR); no trunking or encryption; a caller shows as the
  name of a private contact with that number, or its callsign from the ID database (with RadioID's NXDN list written,
  see [13](#13-cps-hotspot-firmware-update)), else as its ID.
- M17: simplex voice and text messages only (no other packet data, no encryption), always to ALL; the voice is duller than DMR / NXDN (Codec 2 3200).
- YSF: DN / VW simplex voice only, always to ALL; no Wires-X, pictures or other data. GPS rides in DN / V-D1 calls only (VW has none); the transmit side has not been tested with a Yaesu radio.
- D-STAR: voice and the message (no GPS / D-PRS, fast data); tone frames are not played.
- SSTV: one received picture and one to send are kept; no text or callsign is added to a picture; the receiver
  runs only on its page; FM only. Sending from a satellite has not been tried on the air.
- Not fully tested on the air yet: the hotspot's CW ID, satellite passes, talkaround, distance sort.
