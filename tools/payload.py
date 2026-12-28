# SPDX-License-Identifier: Apache-2.0
"""List or extract partitions of a full A/B payload.bin stored inside an OTA zip.

usage: payload.py <zip> list
       payload.py <zip> extract <outdir> <partition>...
"""
import bz2, hashlib, lzma, os, struct, sys, zipfile
from concurrent.futures import ThreadPoolExecutor

REPLACE, REPLACE_BZ, ZERO, DISCARD, REPLACE_XZ = 0, 1, 6, 7, 8


def varint(b, i):
    r = s = 0
    while True:
        c = b[i]; i += 1
        r |= (c & 0x7F) << s
        if c < 0x80:
            return r, i
        s += 7


def fields(b):
    i, out = 0, {}
    while i < len(b):
        tag, i = varint(b, i)
        n, w = tag >> 3, tag & 7
        if w == 0:
            v, i = varint(b, i)
        elif w == 2:
            l, i = varint(b, i); v = b[i:i + l]; i += l
        elif w == 5:
            v = b[i:i + 4]; i += 4
        elif w == 1:
            v = b[i:i + 8]; i += 8
        else:
            raise ValueError(f"wire type {w}")
        out.setdefault(n, []).append(v)
    return out


def one(f, n, d=0):
    return f.get(n, [d])[0]


def main():
    path, cmd = sys.argv[1:3]
    with zipfile.ZipFile(path) as z:
        info = z.getinfo("payload.bin")
        if info.compress_type != zipfile.ZIP_STORED:
            raise SystemExit("payload.bin is compressed inside the zip")
        if cmd == "list":
            for i in z.infolist():
                print(f"{i.file_size:>12} {i.filename}")
            for n in ("META-INF/com/android/metadata", "payload_properties.txt"):
                if n in z.namelist():
                    print(f"--- {n}\n{z.read(n).decode(errors='replace')}")
    f = open(path, "rb")
    f.seek(info.header_offset + 26)
    a, b = struct.unpack("<HH", f.read(4))
    base = info.header_offset + 30 + a + b
    f.seek(base)
    magic, ver, msize, sigsize = struct.unpack(">4sQQI", f.read(24))
    if magic != b"CrAU" or ver != 2:
        raise SystemExit(f"bad payload header {magic} {ver}")
    man = fields(f.read(msize))
    bs = one(man, 3, 4096)
    data = base + 24 + msize + sigsize
    parts = {}
    for p in man[13]:
        pf = fields(p)
        parts[pf[1][0].decode()] = pf
    if cmd == "list":
        for name, pf in parts.items():
            ops = [fields(o) for o in pf.get(8, [])]
            print(f"{name:<18} {one(fields(pf[7][0]), 1):>12}  op types {sorted({one(o, 1) for o in ops})}")
        return
    out = sys.argv[3]
    os.makedirs(out, exist_ok=True)

    def decode(o):
        t = one(o, 1)
        if t in (ZERO, DISCARD):
            return b""
        with open(path, "rb") as g:
            g.seek(data + one(o, 2))
            raw = g.read(one(o, 3))
        if 8 in o and hashlib.sha256(raw).digest() != o[8][0]:
            raise ValueError("operation hash mismatch")
        if t == REPLACE:
            return raw
        if t == REPLACE_BZ:
            return bz2.decompress(raw)
        if t == REPLACE_XZ:
            return lzma.decompress(raw)
        raise ValueError(f"operation type {t} needs a source image")

    for name in sys.argv[4:]:
        pf = parts[name]
        nf = fields(pf[7][0])
        size, want = one(nf, 1), nf[2][0]
        dst = os.path.join(out, name + ".img")
        ops = [fields(o) for o in pf[8]]
        with open(dst, "wb") as g, ThreadPoolExecutor(12) as ex:
            g.truncate(size)
            for k in range(0, len(ops), 48):
                chunk = ops[k:k + 48]
                for o, d in zip(chunk, ex.map(decode, chunk)):
                    i = 0
                    for e in o.get(6, []):
                        ef = fields(e)
                        n = one(ef, 2) * bs
                        if d:
                            g.seek(one(ef, 1) * bs)
                            g.write(d[i:i + n])
                        i += n
        h = hashlib.sha256()
        with open(dst, "rb") as g:
            while c := g.read(1 << 22):
                h.update(c)
        print(f"{name:<14} {size:>12} sha256 {'OK' if h.digest() == want else 'MISMATCH'}")


main()
