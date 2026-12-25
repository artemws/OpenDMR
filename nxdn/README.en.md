# NXDN48 RX & Target Notes

English notes covering the NXDN48 conventional UHF repeater fixes in this branch (see [README.md](README.md) for the original Chinese research notes).

## 1. Flat Discriminator Reception (`AFREC_BW_FLAT`)

- Previously, `nxdn_radio.c` used `AFREC_BW_NXDN` (`0x1F`, hardware de-emphasis enabled) paired with `deemph_q4 = 77` in `nxdn_core.c` to invert de-emphasis in software.
- While that worked in clean hotspot / bench tests, on real UHF repeaters the software differentiator (`s + 4.8 * (s - x_prev)`) amplified high-frequency discriminator noise and degraded uncoded `VCH` AMBE voice symbols.
- Switching `nxdn_radio.c` to `AFREC_BW_FLAT` (`0x0F`, matching `dmr_soft.c`, `p25_radio.c`, `m17_radio.c`, and `ysf_radio.c`) and setting `deemph_q4 = 0` in `nxdn_core.c` eliminated the noise amplification and resolved the choppy/unintelligible audio on UHF repeaters.

## 2. Superframe Coasting (`COAST_FRAMES_MAX = 2`)

- During active superframe voice calls (`NXDN_LICH_FUNC(last_lich) == 2`), if up to 2 consecutive frames lose their LICH or CRC in a brief fade, `frame_decode()` coasts using the previous LICH option so `VCH` voice frames continue feeding the AMBE+2 decoder.
- `r->coasted` is reset to `0` only when a frame passes both a traffic LICH check and a real `SACCH` or `FACCH1` CRC, preventing the receiver from latching onto noise if 1-bit LICH parity passes by chance.

## 3. TX Target Fallback (`tx_target.c`)

- When applying an NXDN TX target whose override ID is empty or out of 16-bit range, `tx_target_apply()` now falls back to the channel's configured contact (when valid in `1..65535`) before defaulting to `TG 1`.

## 4. Faster FSW Hunting (2026-12-22, #573)

- Without a signal the NXDN receiver took 35 % (NXDN48) / 38 % (NXDN96) of the CPU, DMR 12 %: 0.7-1.0 ms of
  filtering and 9-11 ms of FSW hunting per 32 ms half. `corr()` ran in full every 1/3 sample (10 cubic interpolations,
  the mean, 64-bit energy).
- Now the signs first (`signs_agree()`): the FSW's 10 symbols at their nearest samples, the mean removed; only when at
  least 8 agree with the FSW (or all the other way) is `corr()` computed. The rest is unchanged.
- PC A/B (`tx.py` clean signal + white noise 3-12 dB, offsets 0 / +500 / -1000 Hz, two noise seeds, 30 cases each for
  NXDN48 and NXDN96): frames, LICH, SACCH and VCH identical except one 3 dB case (3 frames -> 2, chance locks); 9 of 10
  lost frames at 7-9 dB, so 8.
- On the radio: NXDN48 35 % -> 16 %, NXDN96 38 % -> 20 %. Radio to radio (50 mW, 433.5 MHz): NXDN48 64 frames in 5 s,
  all LICH good, 248 VCH; NXDN96 130 frames, 248 VCH.
