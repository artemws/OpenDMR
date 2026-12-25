#!/usr/bin/env python3
"""Puts the CRC in the header of the firmware data (src/services/fwdata.c), as the build's last step:

  python tools/image/fwdata_seal.py build/opendmr_data.bin.tmp build/opendmr_data.bin

The image is objcopy's of the firmware data sections (src/Makefile FWDATA_SECTIONS), from raw 0x200000 of the data
flash. Header, little endian: "ODMRDAT1", u32 build, u32 end (raw address), u32 CRC-32 of the bytes after the 64 byte
header up to end, the rest zero.
"""
import struct
import sys
import zlib

BASE = 0x200000
END = 0x280000
HEADER = 64
MAGIC = b'ODMRDAT1'


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    image = bytearray(open(sys.argv[1], 'rb').read())
    if image[:8] != MAGIC:
        raise SystemExit('fwdata_seal: %s does not start with the header' % sys.argv[1])
    build, end = struct.unpack_from('<II', image, 8)
    length = end - BASE
    if not HEADER <= length <= END - BASE or length > len(image):
        raise SystemExit('fwdata_seal: end 0x%X outside the image (%d bytes)' % (end, len(image)))
    del image[length:]
    struct.pack_into('<I', image, 16, zlib.crc32(bytes(image[HEADER:])))
    open(sys.argv[2], 'wb').write(image)
    print('  firmware data: %d bytes, build %08X, to 0x%X - 0x%X' % (length, build, BASE, end))


if __name__ == '__main__':
    main()
