# DMR Enhanced Privacy (ARC4-40): status and integration plan

## Done: `src/services/dmr_ep.[ch]` (+ `tests/firmware/test_dmr_ep.py`)

No OS, no hardware, builds on the PC. Two flavours, selected by the PI header (see the header comment of `dmr_ep.h`):

| | Motorola / DMRA | Hytera Enhanced |
|---|---|---|
| PI header | MFID 0x10, ALG 0x21, 32-bit MI, destination in bytes 7..9 | MFID 0x68, ALG 0x02, 40-bit MI, checksum byte |
| keystream | RC4(key5 + MI4), drop 256, 7 bytes a frame | RC4(key5) ^ key ^ MI, no drop, 49 bits a frame, nothing skipped |
| MI step per superframe | LFSR x^32+x^4+x^2+1, 32 shifts | 5 bytes, each rotated with its own tap |
| IV in voice | next superframe's MI, last 4 bits of each of the 18 frames, CRC-4, 3 Golay words (a nibble a burst) | not seen |
| burst F field | ALG low 3 bits + key id, Hamming(15,11,3) | not known |

Checked: RC4 against classic and RFC 6229 vectors; keystreams and MI steps against the behaviour of an independent
decoder (DSD-FME); IV words, parity form, nibble layout and burst F field against RadioFoundry's encoders (MIT, measured
on air for AES-256 on this very chip: 20,000 random MIs, all 2,048 burst F fields, no difference); the whole chain
(XOR on the 49 bits, IV embed, FEC, decode, IV extract, XOR) through the real `ambe_encode_frame()` /
`ambe_decode_frame()` of `vocoder/c/ambe` (720 frames, no error).
**Not checked: against a Motorola or a Hytera radio, and the ARC4 flavour specifically** (RadioFoundry measured AES-256,
BP only otherwise; its README lists ARC4 as planned). The IV / burst F / PI header facts are the DMRA mechanism shared by
the algorithms, assumed to hold for ARC4.

## What RadioFoundry's measurements settle (docs/spec/dmr-voice.md 5, modem-hrc7000.md; MIT)

1. **The EMB PI bit is not privacy.** `RX_TYPE_INFO` b17 is the pre-emption / power control indicator (ETSI's "PI" in the
   EMB): encrypted AES calls had it 0 on every burst, and a repeater sets it on burst F of a *clear* call, where the embedded
   field then carries reverse channel bits, not an LC. So the engine's checks of b17 (`hr_c7000.c`, the embedded LC
   interrupt and the RX handlers) were never in the way of encrypted calls and **stay as they are**. Privacy is told by
   the voice LC (FID 0x10, service options 0x40) and the PI header only.
2. **PI header** = data type 0, between the voice LC header and burst A, one per over. The chip does its CRC with
   `PI_CRC_MASK` 0x6969 (OpenDMR already writes it, `hr_c7000.c` ~2987). TX: the 10 bytes in TX RAM 0x00..0x09, then
   `LAYER2_SEND_TYPE` data type 0 as for the LC header. RX: `RX_TYPE_INFO` data_type 0, the 10 bytes in RX RAM.
3. **Burst numbering** is `RX_TYPE_INFO` bits 14:12, 1..6 = A..F (what `rxDataType2 & 7` already is).
4. **Burst F field** (needed: a receiver of another make played the first superframe and then noise without it): the
   4 bytes of `dmr_ep_burst_f_field()` (bit 31 first) to TX RAM 0x29..0x2C and `VOICE_EMB_CTRL` = 0 (it is 2, the chip's
   own filler, at `hr_c7000.c` ~3028) before the transmission starts.
5. **RX error handling**: re-encoding a decrypted frame cleanly hides the channel's bit errors from the vocoder (every
   frame reads as good, a bad one plays as wrong voice instead of being concealed). RadioFoundry keeps the errors
   (`dmrPrivacyRxOpen` / `RxClose`); mind that C1 is masked with a PN sequence of C0's data. Our chain test uses the clean form.
6. The first superframe of an over uses the PI header's MI as it is; the next one uses the LFSR step (AES: IV words).

## Done, built nowhere yet: the receiver (`src/dmr/dmr_ep_glue.[ch]`, hooks in `hr_c7000.c`, `vocoder.[ch]`)

Patch: `dmr_ep_rx.patch`. The glue's logic is tested on the PC (`tests/firmware/dmr_ep_glue_test.c`: clear call untouched,
encrypted without key / PI header muted, decryption over several superframes, PI header sent again, burst F lost,
wrong key, an algorithm we do not do, Hytera); `hr_c7000.c` passes a host syntax check. **No firmware was built or
flashed**: the C-SKY toolchain was not at hand.

- `vocoder.c`: `vocoderMapFrameBits()` takes a frame's FEC off, calls a function on its 49 bits, puts the FEC back (the
  vocoder's code lives in the RAM overlay, so only `vocoder.c` calls it).
- `hr_c7000.c`: the voice LC header (data type 1) and the embedded LC go to `dmrEpRxLc()`; the PI header (data type 0)
  goes to `dmrEpRxPiHeader()` (both only with a valid CRC, not while transmitting); `dmrEpRxReset()` where an RX call
  starts; the burst number is kept with the burst (`hrc.rxVoiceSeq`); the foreground decrypts the 27 bytes before
  `codecDecode()` (not the silence the engine inserts itself), and plays silence when the call is encrypted and there
  is no key, no MI, or an algorithm we do not do.
- Keys: the codeplug's custom data block `CUSTOM_DATA_TYPE_DMR_KEYS` (0x4454000B, 132 bytes: version 1, 8 records of
  algorithm, key id, key, name), written by the CPS's Encryption page (opendmr-cps `js/codeplug/ep_keys.js`), read at the
  first use (`dmrEpKeysLoad()`); a DMR channel names the slot it transmits with in `flag3` (`codeplug_channel_ep_slot()`:
  bit 3, the slot in bits 4-6, bit 7 a tag; tag-less bytes of other CPSs mean nothing). The firmware test reads the very
  bytes the CPS's test writes. The keys are stored as they are, not encrypted. `dmrEpKeySet()` stays for tests and a
  debug command.
- Not done: late entry without a PI header (`dmr_ep_iv_extract` over a buffered superframe), the RX error handling of
  point 5 above (errors are hidden from the vocoder).

## Not done: transmit

1. **TX.** Voice LC with FID 0x10 and service options 0x40; a PI header (`dmr_ep_pi_build`) after the LC headers
   (`DMR_STATE_TX_START_1/3/5`); burst F field; `codecEncodeBlock()` needs the frame counter: encrypt, then
   `dmr_ep_iv_embed_frame(next MI, burst, k)` for each frame as it is made.
2. **Other paths.** The hotspot passes frames as they are: leave it alone. `services/dmr_soft.c` (software DMR) calls
   `vocoderDecodeFrame` / `vocoderEncodeFrame` itself: the same hook, if EP is wanted there.

## Verify on the air before trusting any of it

- Receive a Motorola and a Hytera call with a known key and compare with DSD-FME on the same recording (`rx_capture`).
- Transmit and have both radios, then DSD-FME, decode it. Watch: key before MI in the RC4 key (DSD-FME's order), the
  next-MI rule for the IV, PI header bytes 7..9 (the destination, RadioFoundry saw `00 00 01` for TG 1) and byte 8
  for Hytera (here 0), Hytera's MI per superframe.

## Reference

RadioFoundry (https://github.com/gzalo/RadioFoundry, MIT) has the call stack with a crypt hook for AES-256 and Basic
Privacy on this chip. Code taken from it must keep its MIT notice; OpenDMR's README says it has no code of others'
firmware, so this file only describes facts.

## Legal

Encryption is forbidden in the amateur service in many countries: check yours. Motorola's EP is covered by US 8,422,679
(the README already warns about the DVSI patents on the vocoder).
