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

/*
 * OpenDMR bring-up, Baofeng bootloader layout: the app at 0x0300C000 (flashed with PTT+SK1 and
 * the stock firmware loader), after OpenDM32 ckcpu.ld.
 * The startup code, the kernel and its port (the startup and freertos dirs) run from RAM, as uC/OS did (ucos_in_ram).
 */
ENTRY(__start)

MEMORY
{
	MEM0 : ORIGIN = 0x0300C000 , LENGTH = 0xF4000   /* flash, app area: to the end of the 1 MB program flash (the stock
	                                                   firmware ended at 0x030DE000, nothing above it) */
	MEM1 : ORIGIN = 0x00010000 , LENGTH = 0x48000   /* RAM */
	/* The firmware data (services/fwdata.h): raw addresses of the data flash (25Q128), never read by the CPU through
	   these addresses; its sections make opendmr_data.bin (the Makefile), not opendmr.bin */
	FWDATA : ORIGIN = 0x00200000 , LENGTH = 0x80000
}

PROVIDE (_estartstack =  0x00057FFC);

SECTIONS
{
    .text : {
		. = ALIGN(0x4) ;
		*crt0.o(.text)
		__stext = . ;
		/* Only the DMR transmitter calls these, itself in the flash: not worth the RAM the rest of FreeRTOS has */
		*/freertos/tasks.o(.text.vTaskPrioritySet .text.uxTaskPriorityGet)
		*(EXCLUDE_FILE(*/startup/* */freertos/* */vocoder/ambe_enc* */p25/imbe/imbe_dec* */p25/imbe/imbe_parms* */p25/imbe/imbe_enc* */p25/imbe/imbe_ana.* */services/c2dec.o */services/c2enc.o) .text)
		*(EXCLUDE_FILE(*/startup/* */freertos/* */vocoder/ambe_enc* */p25/imbe/imbe_dec* */p25/imbe/imbe_parms* */p25/imbe/imbe_enc* */p25/imbe/imbe_ana.* */services/c2dec.o */services/c2enc.o) .text*)
		. = ALIGN(0x10) ;
		__etext = . ;
    } > MEM0

    .data : {
		. = ALIGN(0x4) ;
		__sdata = . ;
		*(.data)
		*(.data*)
		*(.sdata)
		*(.sdata.*)
		. = ALIGN(0x4) ;
		__edata = . ;
	} > MEM1 AT> MEM0

	.rodata_in_ram : {
		. = ALIGN(0x4) ;
		__srodata_in_ram = . ;
		*/freertos/*(.rodata*)
		. = ALIGN(0x4) ;
		__erodata_in_ram = . ;
    } > MEM1 AT> MEM0

    .rodata : {
		. = ALIGN(0x4) ;
		__srodata = . ;
		*(EXCLUDE_FILE(*/services/c2dec.o */services/c2enc.o) .rodata*)
		*(.flashconst*)
		. = ALIGN(0x4) ;
		__erodata = . ;
    } > MEM0

    .text_in_ram : {
		. = ALIGN(0x4) ;
		__text_in_ram_start = . ;
		*crt0.o(.exp_table)
		*/startup/*(.text*)
		*/freertos/*(.text*)
		*(.staticcode*)
		. = ALIGN(0x4) ;
		__text_in_ram_end = . ;
    } > MEM1 AT> MEM0

	.bss : {
		. = ALIGN(0x4) ;
		__bss_start = . ;
		*(EXCLUDE_FILE(*/vocoder/ambe_* */p25/imbe/imbe_dec* */p25/imbe/imbe_parms* */p25/imbe/imbe_enc* */p25/imbe/imbe_ana.* */services/c2dec.o */services/c2enc.o) .sbss)
		*(EXCLUDE_FILE(*/vocoder/ambe_* */p25/imbe/imbe_dec* */p25/imbe/imbe_parms* */p25/imbe/imbe_enc* */p25/imbe/imbe_ana.* */services/c2dec.o */services/c2enc.o) .sbss.*)
		*(.scommon)
		*(EXCLUDE_FILE(*/vocoder/ambe_* */p25/imbe/imbe_dec* */p25/imbe/imbe_parms* */p25/imbe/imbe_enc* */p25/imbe/imbe_ana.* */services/c2dec.o */services/c2enc.o) .bss)
		*(EXCLUDE_FILE(*/vocoder/ambe_* */p25/imbe/imbe_dec* */p25/imbe/imbe_parms* */p25/imbe/imbe_enc* */p25/imbe/imbe_ana.* */services/c2dec.o */services/c2enc.o) .bss.*)
		*(EXCLUDE_FILE(*/vocoder/ambe_* */p25/imbe/imbe_dec* */p25/imbe/imbe_parms* */p25/imbe/imbe_enc* */p25/imbe/imbe_ana.* */services/c2dec.o */services/c2enc.o) COMMON)
		. = ALIGN(0x10) ;
		__end = . ;
	} > MEM1

	/* Not cleared at the start: kept through a watchdog reset (services/systime.c, the reset record) */
	.noinit (NOLOAD) : {
		. = ALIGN(0x4) ;
		*(.noinit*)
	} > MEM1

	.heapstack : {
		. = ALIGN(0x4);
		__sirqstack = .;
		KEEP(*(.irqstack.sec))
		__eirqstack = .;
		g_top_irqstack = .;
	} > MEM1

	/* Our DMR vocoder (vocoder/c/ambe) runs from RAM: its encoder code, the tables of the hot loops and its
	   variables (not in the flash: cleared by the load, so a load starts it afresh; the other tables stay in the
	   flash), loaded by dmr/vocoder.c vocoder_load(). The stock codec is not supported.
	   The update area: the RAM services/serial_update.c gives the update program (tools/debug/updater, linked at
	   0x44400; fw_update.py checks the address and the size). Kept where and as large as it always was, so any
	   version updates any other; the vocoder is in it, unused while the update runs.
	   The P25 receiver's IMBE decoder (p25/c/imbe: its code, the tables of the hot loops, its state and the received
	   audio) shares that RAM, and so does M17's Codec 2 decoder and encoder (services/c2dec.c, c2enc.c, their state): one overlay at a
	   time is loaded (dmr/vocoder.c overlay_use()), DMR, P25 or M17. */
	__update_area_start = 0x00044400 ;
	__update_area_end = 0x00056F24 ;
	/* The overlays are kept in the firmware data, after its header (services/fwdata.c), and read from the data flash
	   by the load */
	.fwdata_header : {
		KEEP(*(.fwdata_header))
	} > FWDATA
	OVERLAY 0x00044400 : AT(LOADADDR(.fwdata_header) + SIZEOF(.fwdata_header)) {
		.vocoder_overlay {
			__vocoder_ram_start = . ;
			*/vocoder/ambe_enc*(.text*)
			*(.vocoder_rodata*) /* the tables of the hot loops (vocoder/c/ambe/ambe_tables.h AMBE_RAM_DATA) */
			. = ALIGN(0x4) ;
			__vocoder_load_end = . ;
		}
		.p25_overlay {
			__p25_ram_start = . ;
			*/p25/imbe/imbe_dec*(.text*)
			*/p25/imbe/imbe_parms*(.text*)
			*/p25/imbe/imbe_enc*(.text*)   /* the encoder: its quantizer and analysis */
			*/p25/imbe/imbe_ana.*(.text*)
			*(.p25_rodata*) /* the IMBE tables of the hot loops (p25/c/imbe/imbe_tables.h IMBE_RAM_DATA) */
			. = ALIGN(0x4) ;
			__p25_load_end = . ;
		}
		.m17_overlay {
			__m17_ram_start = . ;
			*/services/c2dec.o(.text* .rodata*) /* the Codec 2 decoder, its tables */
			*/services/c2enc.o(.text* .rodata*) /* the encoder (M17 transmit) */
			. = ALIGN(0x4) ;
			__m17_load_end = . ;
		}
	}
	/* Each overlay's variables, after its code and tables: not in the flash image (only zeros), cleared by the load
	   (dmr/vocoder.c), so a load still starts it afresh. */
	.vocoder_bss __vocoder_load_end (NOLOAD) : {
		*/vocoder/ambe_*(.sbss* .bss* COMMON)
		*(.vocoder_bss*)
		. = ALIGN(0x4) ;
		__vocoder_ram_end = . ;
	}
	.p25_bss __p25_load_end (NOLOAD) : {
		*/p25/imbe/imbe_dec*(.sbss* .bss* COMMON)
		*/p25/imbe/imbe_parms*(.sbss* .bss* COMMON)
		*/p25/imbe/imbe_enc*(.sbss* .bss* COMMON)
		*/p25/imbe/imbe_ana.*(.sbss* .bss* COMMON)
		. = ALIGN(0x4) ;
		__p25_codec_bss_end = . ; /* the IMBE codec's own variables end: YSF VW's load clears only these */
		*(.p25_bss*)
		. = ALIGN(0x4) ;
		__p25_ram_end = . ;
	}
	.m17_bss __m17_load_end (NOLOAD) : {
		*/services/c2dec.o(.sbss* .bss* COMMON)
		*/services/c2enc.o(.sbss* .bss* COMMON)
		*(.m17_bss*)
		. = ALIGN(0x4) ;
		__m17_ram_end = . ;
	}
	/* YSF VW (Voice FR, IMBE): the P25 overlay's code with only the codec's variables cleared (OVERLAY_YSF_VW), the
	   YSF receiver's state above kept through the switch; its IMBE decoder / encoder right after the codec's */
	.ysf_vw_bss __p25_codec_bss_end (NOLOAD) : { *(.ysf_vw_bss*) . = ALIGN(0x4) ; __ysf_vw_bss_end = . ; }
	/* The APRS receiver (services/aprs_radio.c, OVERLAY_APRS): no code in the overlay, the whole RAM its state */
	.aprs_rx ADDR(.vocoder_overlay) (NOLOAD) : {
		*(.aprs_bss*)
		. = ALIGN(0x4) ;
		__aprs_ram_end = . ;
	}
	/* The mode identification receiver (services/ident_radio.c, OVERLAY_IDENT): the same, all its demodulators' state */
	.ident_rx ADDR(.vocoder_overlay) (NOLOAD) : {
		*(.ident_bss*)
		. = ALIGN(0x4) ;
		__ident_ram_end = . ;
	}
	/* The TETRA receiver (services/tetra_radio.c, OVERLAY_TETRA): the same, its samples and state */
	.tetra_rx ADDR(.vocoder_overlay) (NOLOAD) : {
		*(.tetra_bss*)
		. = ALIGN(0x4) ;
		__tetra_ram_end = . ;
	}
	/* The SSTV sender (services/sstv_tx.c, OVERLAY_SSTV_TX): the same, the generator and its records */
	.sstv_tx ADDR(.vocoder_overlay) (NOLOAD) : {
		*(.sstv_tx_bss*)
		. = ALIGN(0x4) ;
		__sstv_tx_ram_end = . ;
	}
	/* The software receivers' state that goes with the vocoder (NXDN, DMR, YSF, D-STAR: services/afrx.c runs one at a time): after
	   the vocoder's own RAM, both at the same address, valid while the AMBE overlay is claimed; not loaded (each
	   receiver sets its own up). */
	.nxdn_rx __vocoder_ram_end (NOLOAD) : { *(.nxdn_bss*) }
	.dmrs_rx __vocoder_ram_end (NOLOAD) : { *(.dmrs_bss*) }
	.ysf_rx __vocoder_ram_end (NOLOAD) : { *(.ysf_bss*) }
	.dstar_rx __vocoder_ram_end (NOLOAD) : { *(.dstar_bss*) }
	.ssb_rx __vocoder_ram_end (NOLOAD) : { *(.ssbr_tap_bss*) __ssb_tap_in_end = . ; *(.ssbr_bss*) }
	/* Freq calibration's FFT (services/freq_cal.c) shares ssb_radio_tap_in, the first thing in .ssb_rx: the SSB
	   receiver writes it only while recording, and freq_cal_screen.c runs the estimate between recordings */
	.fcal_rx __vocoder_ram_end (NOLOAD) : { *(.fcal_bss*) }
	ASSERT(ADDR(.fcal_rx) + SIZEOF(.fcal_rx) <= __ssb_tap_in_end, "freq calibration's FFT runs past ssb_radio_tap_in")
	ASSERT(ADDR(.nxdn_rx) + SIZEOF(.nxdn_rx) <= 0x00057000, "the NXDN receiver's RAM runs into the start stack")
	ASSERT(ADDR(.dmrs_rx) + SIZEOF(.dmrs_rx) <= 0x00057000, "the DMR receiver's RAM runs into the start stack")
	ASSERT(ADDR(.ysf_rx) + SIZEOF(.ysf_rx) <= 0x00057000, "the YSF receiver's RAM runs into the start stack")
	ASSERT(__ysf_vw_bss_end <= ADDR(.ysf_rx), "YSF VW's IMBE state runs into the YSF receiver's")
	ASSERT(ADDR(.dstar_rx) + SIZEOF(.dstar_rx) <= 0x00057000, "the D-STAR receiver's RAM runs into the start stack")
	ASSERT(ADDR(.ssb_rx) + SIZEOF(.ssb_rx) <= 0x00057000, "the SSB receiver's RAM runs into the start stack")
	/* The built-in fonts' accented letters (graphics/font.h FONT_GLYPH_EXT): their bitmaps, after the overlays */
	.fwdata_glyphs ALIGN(LOADADDR(.m17_overlay) + SIZEOF(.m17_overlay), 4) : {
		*(.fwdata_glyphs*)
		. = ALIGN(0x4) ;
		__fwdata_end = . ;
	} > FWDATA
	__vocoder_flash_start = LOADADDR(.vocoder_overlay);
	__p25_flash_start = LOADADDR(.p25_overlay);
	__m17_flash_start = LOADADDR(.m17_overlay);
	__text_in_ram_load = LOADADDR(.text_in_ram);

	/* the start stack is at _estartstack, not a section */
	/DISCARD/ : { *(.startstack.sec) *(.fstack.sec) *(.dahua_entry) }

    ASSERT(g_top_irqstack <= __update_area_start, "RAM overflow: bss and the IRQ stack run into the vocoder / update area")
    ASSERT(__vocoder_ram_end <= __update_area_end, "The vocoder does not fit in its RAM")
    ASSERT(__p25_ram_end <= __update_area_end, "The P25 decoder does not fit in its RAM")
    ASSERT(__m17_ram_end <= __update_area_end, "The M17 receiver does not fit in its RAM")
    ASSERT(__aprs_ram_end <= __update_area_end, "The APRS receiver does not fit in its RAM")
    ASSERT(__ident_ram_end <= __update_area_end, "The mode identification receiver does not fit in its RAM")
    ASSERT(__sstv_tx_ram_end <= __update_area_end, "The SSTV sender does not fit in its RAM")
    ASSERT(__tetra_ram_end <= __update_area_end, "The TETRA receiver does not fit in its RAM")
    ASSERT(__update_area_end <= _estartstack - 0x1000, "The update area leaves less than 4 KB for the start stack")
    ASSERT(__vocoder_ram_end <= _estartstack - 0x1000, "Our vocoder leaves less than 4 KB for the start stack")
    ASSERT(LOADADDR(.vocoder_overlay) >= ORIGIN(FWDATA) && __fwdata_end <= ORIGIN(FWDATA) + LENGTH(FWDATA),
           "The overlays and the accented letters must be in the firmware data (services/fwdata.h)")
}
