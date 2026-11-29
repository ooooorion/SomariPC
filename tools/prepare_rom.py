#!/usr/bin/env python3
"""Copy a Somari-family cartridge image with a header this port can build from.

Hummer Team released Somari and its re-skins on 卡聖 (Kasheng) MMC3-clone
boards. Dumps of those boards sometimes carry clone-board mapper numbers
(121 for the A9711 board, 187 for the A98402 board) instead of the MMC3 the
payload programs. This tool writes a copy of the image whose iNES header names
the MMC3 it actually is, and leaves the owner's file untouched.

Usage:
    python tools/prepare_rom.py <source.nes> <destination.nes>

The 512 KiB images in this family are 256 KiB PRG + 256 KiB CHR, so the clone
boards' extra CHR address line and their protection registers are never read;
the game code programs the MMC3 banks it sits on.
"""
import sys
import zlib
from pathlib import Path

MAGIC = b"NES\x1a"
HEADER_SIZE = 16


def mapper_of(header: bytes) -> int:
    return (header[7] & 0xF0) | (header[6] >> 4)


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    src, dst = Path(sys.argv[1]), Path(sys.argv[2])
    data = bytearray(src.read_bytes())
    if data[:4] != MAGIC or len(data) < HEADER_SIZE + 0x4000:
        print(f"{src}: not an iNES image", file=sys.stderr)
        return 1

    mapper = mapper_of(data)
    if mapper == 4:
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(data)
        print(f"{src.name}: already mapper 4 (MMC3); copied to {dst}")
        return 0
    if mapper not in (121, 187):
        print(f"{src.name}: mapper {mapper} is not a Somari-family board", file=sys.stderr)
        return 1

    prg_units, chr_units = data[4], data[5]
    data[6] = (data[6] & 0x03) | 0x40          # MMC3, keep mirroring and battery bits
    data[7] &= 0x0F                            # mapper high nibble 0; drop NES 2.0 flags
    data[8:16] = bytes(8)                      # NES 2.0 tail is meaningless for an iNES header

    payload = bytes(data[HEADER_SIZE:])
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(bytes(data))
    print(
        f"{src.name}: mapper {mapper} clone board -> MMC3 copy at {dst} "
        f"({prg_units * 16} KiB PRG, {chr_units * 8} KiB CHR, "
        f"payload CRC32 {zlib.crc32(payload):08X})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
