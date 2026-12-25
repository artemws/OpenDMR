/*
 * Copyright (C) 2026 Junqiang Shi, VA3BPF / BG8AM
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
 * following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following
 *    disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
 *    following disclaimer in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote
 *    products derived from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden without the written
 *    permission of the copyright holder. This includes, without limitation, incorporation in a commercial product or
 *    incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDER AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
 * INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// OpenDMR, service: the firmware data, the part of the firmware kept in the data flash because the 1 MB program flash
// is full: the codec overlays (ckcpu.ld OVERLAY, loaded by dmr/vocoder.c) and the bitmaps of the built-in fonts'
// accented letters (Latin-1 and Latin Extended-A, graphics/font.c). The build makes it beside the program as
// opendmr_data.bin; the update program writes both (tools/debug/fw_update.py, the CPS Flasher).
//
// Raw 25Q128 addresses 0x200000 - 0x280000: the stock firmware's fonts and voice prompts, which this firmware never
// reads (docs/installation section 7: a return to the stock firmware writes the data backup back).
//
// It starts with a header: "ODMRDAT1", the build it belongs to (a number the build picks, also in the program), its
// end, the CRC-32 of the rest. Checked once at start: a radio given only the program (the upgrade mode, PTT + SK1),
// or another build's data, runs without it: no accented letters ('?'), no codec (dmr/vocoder.c), no transmit in the
// digital modes (radio_tx.c).

#ifndef DM32_FWDATA_H
#define DM32_FWDATA_H

#include <stdbool.h>
#include <stdint.h>

#define FWDATA_ADDRESS 0x200000u
#define FWDATA_END     0x280000u

void fwdata_check(void); // at start, after the flash driver
bool fwdata_ok(void);    // the data of this build is there, whole

// Bytes of the firmware data at a raw address (a font's or an overlay's, from the linker); false: not there
bool fwdata_read(uint32_t address, void *data, uint32_t length);

#endif /* DM32_FWDATA_H */
