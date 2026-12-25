# OpenDMR bring-up (Baofeng DM-32UV, SoC HR_C7000 / CK803S), Baofeng bootloader layout (app at 0x0300C000).
#
#   make     -> build/opendmr.bin, written over the cable by the running firmware:
#               python ../tools/debug/fw_update.py
#               (or build/opendmr_BFUV32.bin in the stock update mode, PTT+SK1, with the stock
#               firmware loader)
#   make clean
#
# The toolchain (not in the repository, README "Building": tools/toolchain/build.sh, on Windows toolchain/csky-gnu-win64/bin),
# on the PATH or with CROSS=.

CROSS   ?= csky-elfabiv2-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
READELF := $(CROSS)readelf
NM      := $(CROSS)nm
SIZE    := $(CROSS)size

BUILD   := build
TARGET  := $(BUILD)/opendmr

CPU     := -mcpu=ck803s
# Our AMBE+2 vocoder lives in the research tree (vocoder/c/ambe) and is built from there
VOCODER := ../vocoder/c/ambe
# P25 (p25-core, the p25/ submodule): its air interface and IMBE frame layer, built from there
P25CORE := ../p25/c
P25_SRCS := $(P25CORE)/p25/p25_fec.c $(P25CORE)/p25/p25_frame.c $(P25CORE)/p25/p25_tsbk.c $(P25CORE)/p25/p25_trunking.c \
            $(P25CORE)/imbe/imbe_frame.c \
            $(P25CORE)/imbe/imbe_parms.c $(P25CORE)/imbe/imbe_dec.c $(P25CORE)/imbe/imbe_tables.c             $(P25CORE)/imbe/imbe_enc.c $(P25CORE)/imbe/imbe_ana.c $(P25CORE)/imbe/imbe_ana_tables.c
INCDIRS := $(VOCODER) $(P25CORE)/p25 $(P25CORE)/imbe config hal drivers dmr graphics graphics/fonts ui ui/text ui/widgets services app freertos/include freertos/portable/CK803
CFLAGS  := $(CPU) $(addprefix -I,$(INCDIRS)) -O2 -Wall -ffunction-sections -fdata-sections -MMD -MP
# Debug: every received AMBE frame to the data flash (services/rx_capture.h, read with tools/debug/rx_capture.py):
# make clean && make RX_CAPTURE=1. Off by default (9 KB of RAM, writes below the window)
ifeq ($(RX_CAPTURE),1)
CFLAGS  += -DRX_CAPTURE
endif
ASFLAGS := $(CPU) $(addprefix -I,$(INCDIRS)) -MMD -MP
# make clean && make DELAY_LOG=1: only the delay log (p25_radio.c p25_ev, 64 events; tools/debug/voice_delay.py), for
# when the whole DEBUG build doesn't fit the RAM
ifeq ($(DELAY_LOG),1)
CFLAGS  += -DOPENDMR_DELAY_LOG
endif
# make clean && make DEBUG=mic (or DEBUG=mic,p25): the logs and test functions of tools/debug, by group, as the RAM
# allows (all of them do not fit: not mic,p25,modem, nor mic,modem with RX_CAPTURE). DEBUG=1 stops and lists them:
#   mic     the mic levels (miclevel.py)
#   p25     the P25 tap and the delay log (p25_monitor.py, voice_delay.py, p25_txcheck.py: the receiver)
#   modem   P25 capture, transmit log and test, NXDN AF capture (p25_phy.py, p25_txlog.py)
#   vocoder the vocoder benches and the Codec2 profiles (imbe_bench.py, vocoder/py/radio_link.py)
#   dmr     the DMR transmit trace (dm32dbg.py mr dmrWakeTrace)
# Off by default: their rings are 1 entry long and the test functions left out. A debug build has no 16 KB language
# slot (services/language.c): English, and with DEBUG_LANG=zh one language built into the flash, from $(LANGUAGES)
# (github.com/va3bpf/opendmr-languages cloned beside this repository) or DEBUG_LANG=path/xx.json.
# make check-configs builds the usual configurations (CONFIGS) and prints the RAM each leaves.
LANGUAGES ?= ../../opendmr-languages/languages
# python3, else python (Windows: python3 may be only the Store's stub)
PYTHON    ?= $(shell python3 -c "print('python3')" 2>/dev/null || echo python)
comma := ,
DEBUG_GROUPS := mic p25 modem vocoder dmr
DEBUG_CFLAGS_mic     := -DOPENDMR_DEBUG_MIC
DEBUG_CFLAGS_p25     := -DOPENDMR_DEBUG_P25
DEBUG_CFLAGS_modem   := -DOPENDMR_DEBUG_MODEM
DEBUG_CFLAGS_vocoder := -DC2DEC_PROFILE -DAMBE_PROFILE
DEBUG_CFLAGS_dmr     := -DOPENDMR_DEBUG_DMR
DEBUG_KEEP_modem     := p25_phy_capture p25_phy_stop p25_phy_tx_test nxdn_af_capture
DEBUG_KEEP_vocoder   := vocoder_bench imbe_enc_test
ifeq ($(strip $(DEBUG)),0)
DEBUG_LIST :=
else
DEBUG_LIST := $(sort $(subst $(comma), ,$(DEBUG)))
endif
ifneq ($(DEBUG_LIST),)
ifneq ($(filter-out $(DEBUG_GROUPS),$(DEBUG_LIST)),)
$(error DEBUG=$(DEBUG): name the debug groups, as DEBUG=mic or DEBUG=mic$(comma)p25, from: $(DEBUG_GROUPS) (src/Makefile))
endif
CFLAGS  += -DOPENDMR_DEBUG $(foreach g,$(DEBUG_LIST),$(DEBUG_CFLAGS_$(g)))
DEBUG_KEEP := $(foreach g,$(DEBUG_LIST),$(addprefix -Wl$(comma)--undefined=,$(DEBUG_KEEP_$(g))))
DEBUG_LANG_JSON := $(if $(DEBUG_LANG),$(if $(filter %.json,$(DEBUG_LANG)),$(DEBUG_LANG),$(LANGUAGES)/$(DEBUG_LANG).json))
ifneq ($(DEBUG_LANG_JSON),)
ifeq ($(wildcard $(DEBUG_LANG_JSON)),)
$(error no $(DEBUG_LANG_JSON): clone github.com/va3bpf/opendmr-languages beside this repository, or give \
        LANGUAGES=its languages folder or DEBUG_LANG=path/xx.json)
endif
endif
else ifneq ($(DEBUG_LANG),)
$(error DEBUG_LANG is for a debug build: make DEBUG=mic DEBUG_LANG=$(DEBUG_LANG))
endif
# ckcpu.ld runs code from RAM: the linker puts .text_in_ram and .m17_overlay in LOAD segments shared with variables,
# which marks them RWX. The radio is sent the flat .bin, so the mark is unused (as in tools/debug/updater/build.sh)
LDFLAGS := $(CPU) -nostartfiles -Wl,--gc-sections -Wl,--undefined=serial_update_marker $(DEBUG_KEEP) \
           -Wl,-Map,$(TARGET).map -T ckcpu.ld -Wl,--no-warn-rwx-segments
# snprintf() and the like linked to newlib's integer-only ones (sniprintf()...), 24 KB smaller: no dtoa, stdio, abort().
# Aliased at the link, not renamed in the source, so gcc still checks the formats' buffer sizes. A %f would print 'f'
# and shift the later arguments: check-formats refuses one
LDFLAGS += -Wl,-u,sniprintf,-u,vsniprintf,-u,siprintf \
           -Wl,--defsym=snprintf=sniprintf,--defsym=vsnprintf=vsniprintf,--defsym=sprintf=siprintf
LIBS    := -lm -lc -lgcc

# Layers, see docs/architecture.md
SRCDIRS := startup freertos freertos/portable/CK803 hal drivers dmr graphics graphics/fonts graphics/themes ui ui/text ui/widgets services app
C_SRCS  := $(foreach d,$(SRCDIRS),$(wildcard $(d)/*.c))
S_SRCS  := $(foreach d,$(SRCDIRS),$(wildcard $(d)/*.S))
OBJS    := $(addprefix $(BUILD)/,$(C_SRCS:.c=.o) $(S_SRCS:.S=.o))            $(patsubst $(VOCODER)/%.c,$(BUILD)/vocoder/%.o,$(wildcard $(VOCODER)/*.c)) \
           $(patsubst $(P25CORE)/%.c,$(BUILD)/p25/%.o,$(P25_SRCS))

all: $(TARGET)_BFUV32.bin $(TARGET)_data.bin $(TARGET).elf.asm check-cpu
	$(SIZE) $(TARGET).elf

# The image must be CK803S code, and the check looks at the ELF because -mcpu alone is not enough: a toolchain without
# the gcc driver (hand-built cc1 + as + ld wrappers) loses -mcpu and the multilib, links the ck810 libc/libgcc, whose
# mulu / mulua / mfhi / mflo / mthi / mtlo the CK803S cannot run, and the radio resets in a loop at boot. A warning
# with ALLOW_WRONG_CPU=1 (a deliberate other target), an error otherwise, before the image can be flashed.
check-cpu: $(TARGET).elf
	@cpu=$$($(READELF) -A $< | sed -n 's/.*Tag_CSKY_CPU_NAME:[[:space:]]*"\([^"]*\)".*/\1/p'); \
	if [ "$$cpu" = "ck803s" ]; then \
	  echo "  CPU: $$cpu, multilib $$($(CC) $(CPU) -print-multi-directory)"; \
	elif [ "$(ALLOW_WRONG_CPU)" = "1" ]; then \
	  echo "  WARNING: $< is $$cpu code, not ck803s (ALLOW_WRONG_CPU=1): the CK803S may not run it"; \
	else \
	  echo "  ERROR: $< is $$cpu code, not ck803s: the CK803S cannot run it."; \
	  echo "  The toolchain lost $(CPU) or links another multilib (README, \"Building\": the"; \
	  echo "  csky-elfabiv2-gcc driver of tools/toolchain/build.sh is needed)."; \
	  echo "  ALLOW_WRONG_CPU=1 builds it anyway, as a warning."; \
	  exit 1; \
	fi

# A float conversion in a string literal of the compiled sources: the printf family is integer-only (LDFLAGS).
# The line is read from its start, through whole char and string literals, so a % between strings is not taken
check-formats: export FLOAT_FORMAT := ^([^"']|'([^'\\]|\\.)*'|"([^"\\]|\\.)*")*"([^"\\%]|\\.|%%|%[^"%])*%[-+ \#0-9.*$$]*(hh|h|ll|l|L|j|z|t)?[fFeEgGaA]
check-formats:
	@if grep -nE "$$FLOAT_FORMAT" $(foreach d,$(SRCDIRS) $(VOCODER) $(P25CORE)/p25 $(P25CORE)/imbe,$(wildcard $(d)/*.c $(d)/*.h)); then \
	  echo "  ERROR: a float conversion above: the firmware's printf has none (LDFLAGS, sniprintf)"; exit 1; fi
$(TARGET).bin: check-formats
.PHONY: check-formats

$(BUILD)/services/timezone_data.o: services/timezone-data/tzdb.bin

$(TARGET).elf: $(OBJS) ckcpu.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LIBS)

# The firmware data (services/fwdata.h): the sections in the data flash, not in the program flash
FWDATA_SECTIONS := .fwdata_header .vocoder_overlay .p25_overlay .m17_overlay .fwdata_glyphs

# Nothing to flash is made before the check passes
$(TARGET).bin: $(TARGET).elf check-cpu
	$(OBJCOPY) -O binary $(addprefix -R ,$(FWDATA_SECTIONS)) $< $@

# The firmware data, to raw 0x200000 of the data flash, with its CRC put in the header
$(TARGET)_data.bin: $(TARGET).elf check-cpu ../tools/image/fwdata_seal.py
	$(OBJCOPY) -O binary $(addprefix -j ,$(FWDATA_SECTIONS)) $< $@.tmp
	$(PYTHON) ../tools/image/fwdata_seal.py $@.tmp $@
	rm -f $@.tmp

# 256-byte header as the OpenDM32 releases: "BFUV32-V2", 0xFF padding, "END" at 0xFD (the loader skips it)
$(TARGET)_BFUV32.bin: $(TARGET).bin
	(printf 'BFUV32-V2'; head -c 244 /dev/zero | tr '\000' '\377'; printf 'END'; cat $<) > $@

$(TARGET).elf.asm: $(TARGET).elf
	$(OBJDUMP) -d $< > $@

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/vocoder/%.o: $(VOCODER)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) '-DAMBE_RAM_DATA=__attribute__((section(".vocoder_rodata")))' -c -o $@ $<

# the IMBE tables of the hot loops into the P25 overlay (ckcpu.ld .p25_overlay)
$(BUILD)/p25/%.o: $(P25CORE)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) '-DIMBE_RAM_DATA=__attribute__((section(".p25_rodata")))' -c -o $@ $<

# The screens, menus and UI framework for size: they run per frame, key press, cable command or event posted by another
# task (ui_post()), never per sample; the receivers, vocoders, drivers and drawing primitives keep -O2. Real-time code
# (radio, audio, DMR, interrupts) must not be put in app/ or ui/: it would be built -Os, slower
$(BUILD)/app/%.o $(BUILD)/ui/%.o: CFLAGS += -Os

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c -o $@ $<

# The firmware information shows the git version and the build time: built every time. cable_link.c embeds the same
# version for the radio info the CPS reads, so it is built every time too (the flag changes with git, which make does
# not see)
GITVERSION := $(shell git rev-parse --short HEAD 2>/dev/null)
# The number that pairs the program with its firmware data (services/fwdata.c): a new one each build, as the overlays'
# code calls into the program at the addresses of this link
FWDATA_BUILD := $(shell $(PYTHON) -c "import os; print(os.urandom(4).hex())")
ifeq ($(FWDATA_BUILD),)
$(error no FWDATA_BUILD: $(PYTHON) did not run, give PYTHON=)
endif
$(BUILD)/services/fwdata.o: CFLAGS += -DFWDATA_BUILD=0x$(FWDATA_BUILD)u
$(BUILD)/services/fwdata.o: FORCE
$(BUILD)/app/firmware_info.o $(BUILD)/app/cli.o $(BUILD)/services/cable_link.o $(BUILD)/services/debug_log.o: CFLAGS += $(if $(GITVERSION),-DGITVERSION=$(GITVERSION))
$(BUILD)/app/firmware_info.o $(BUILD)/app/cli.o $(BUILD)/services/cable_link.o $(BUILD)/services/debug_log.o: FORCE

ifneq ($(DEBUG_LANG_JSON),)
$(BUILD)/services/language.o: CFLAGS += -DDEBUG_LANG -I$(BUILD)
$(BUILD)/services/language.o: $(BUILD)/debug_lang.h
# Run every build (another DEBUG_LANG or en.json changed): the header is rewritten only when its content changes
$(BUILD)/debug_lang.h: $(DEBUG_LANG_JSON) ../tools/text/slot_header.py ../tools/text/langfile.py FORCE
	@mkdir -p $(dir $@)
	$(PYTHON) ../tools/text/slot_header.py $< $@
endif

# Every configuration still links (each in its own directory under build/check): RAM is tight
# and the debug ones are not built otherwise. RAM free: g_top_irqstack to __update_area_start 0x44400 (ckcpu.ld)
CONFIGS := default RX_CAPTURE=1 DELAY_LOG=1 DEBUG=mic DEBUG=p25 DEBUG=modem DEBUG=vocoder DEBUG=dmr \
           DEBUG=mic,p25 DEBUG=mic,modem DEBUG=p25,modem
check-configs:
	@rm -rf build/check; mkdir -p build/check; for c in $(CONFIGS); do \
	  d=build/check/$$(echo $$c | tr ' =,' '-_+'); \
	  if $(MAKE) --no-print-directory BUILD=$$d DEBUG= DEBUG_LANG= RX_CAPTURE= DELAY_LOG= \
	     $$( [ "$$c" = default ] || echo $$c ) $$d/opendmr.elf >$$d.log 2>&1; \
	  then echo "  $$c: ok, $$(( 0x44400 - 0x$$($(CROSS)nm $$d/opendmr.elf | sed -n 's/ N g_top_irqstack$$//p') )) bytes of RAM free"; \
	  else echo "  $$c: FAILED, $$d.log:"; grep -m2 -E "error|overflow|does not fit|runs into" $$d.log; fail=1; fi; \
	done; [ -z "$$fail" ] && rm -rf build/check

# No heap: hal/newlib.c's allocator always fails, so an object that calls it, or a newlib function that allocates
# inside (the float conversions, streams, the *asprintf family), gets NULL on the radio
HEAP_CALLS := malloc|calloc|realloc|free|memalign|aligned_alloc|strdup|strndup|_strdup_r|_sbrk|_sbrk_r|_malloc_r
HEAP_CALLS := $(HEAP_CALLS)|_calloc_r|_realloc_r|_free_r|strtod|strtof|strtold|atof|asprintf|vasprintf|fopen|fdopen
HEAP_CALLS := $(HEAP_CALLS)|setvbuf|tmpfile
check-alloc: $(OBJS)
	@if $(NM) -A -u $(OBJS) | grep -E ' U ($(HEAP_CALLS))$$'; then \
	  echo "  ERROR: a heap call above: the firmware has no heap (hal/newlib.c), use a static buffer"; exit 1; fi

$(TARGET).bin: check-alloc
.PHONY: check-alloc

clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d)

.PHONY: all clean check-cpu check-configs FORCE
FORCE:
