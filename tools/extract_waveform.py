# SPDX-License-Identifier: Apache-2.0
"""Extract the panel waveform (/waveform/eink_waveform.wbf) from a raw stock super image.

usage: extract_waveform.py <stock_super.img> <out.wbf>

The kernel loads this file from the system root about 4 s into boot. If it is missing it
silently falls back to a 13.3" waveform built into the kernel. A .wbf starts with a CRC-32
and its own length, so it is found by scanning 4 KiB blocks (it is stored contiguously).
"""
import mmap, struct, sys, zlib


def main(src, out):
    found = []
    with open(src, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
        for o in range(0, len(m), 4096):
            crc, size = struct.unpack_from("<II", m, o)
            if 100_000 < size < 1_000_000 and zlib.crc32(b"\0\0\0\0" + m[o + 4:o + size]) == crc:
                found.append((o, m[o:o + size]))
    if len(found) != 1:
        raise SystemExit(f"expected one waveform, found {len(found)}")
    o, data = found[0]
    name = data[0x40:0x60].split(b"|")[0].lstrip(bytes(range(32))).decode("ascii", "replace")
    open(out, "wb").write(data)
    print(f"{name}: {len(data)} bytes at {o:#x} -> {out}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
