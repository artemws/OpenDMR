#!/bin/sh
# The firmware's D-STAR receiver code on the PC: dstar/c/dstar_test.exe (gcc from the repo's winlibs if present)
cd "$(dirname "$0")/../.." || exit 1
[ -d toolchain/winlibs/mingw64/bin ] && PATH="$PWD/toolchain/winlibs/mingw64/bin:$PATH"
gcc -O2 -Wall -Wextra -o dstar/c/dstar_test.exe -Isrc/services -Ivocoder/c/ambe dstar/c/dstar_test.c \
    src/services/dstar_demod.c src/services/fsk4.c src/services/dstar_core.c src/services/crc.c \
    vocoder/c/ambe/ambe_frame.c vocoder/c/ambe/ambe_parms.c vocoder/c/ambe/ambe_dec.c vocoder/c/ambe/ambe_enc.c \
    vocoder/c/ambe/ambe_tables.c -lm && echo "built dstar/c/dstar_test.exe"
