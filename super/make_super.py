# SPDX-License-Identifier: Apache-2.0
"""Build a super image whose slot-0 system_a is a GSI. Everything outside it is kept.

usage: make_super.py <stock_super.img> <gsi.img> <out.img>

vendor_a keeps its extents, so its sectors are untouched. system_ext_a, product_a and
system_a-cow are dropped (a GSI carries its own). The output is parsed again and checked
against both inputs. Metadata layout: AOSP liblp, metadata_format.h, v10.x.
"""
import hashlib, os, shutil, struct, sys

GEOMETRY, METADATA = 4096, 12288
SEC, BLK = 512, 1 << 24


def slot0(f):
    f.seek(GEOMETRY)
    magic, = struct.unpack("<I", f.read(4))
    f.seek(GEOMETRY + 40)
    max_size, slots, _ = struct.unpack("<III", f.read(12))
    assert magic == 0x616C4467, "bad geometry"
    return METADATA, METADATA + slots * max_size, max_size


def parse(raw):
    magic, major, _, hsz, = struct.unpack_from("<IHHI", raw)
    assert magic == 0x414C5030 and major == 10, "bad header"
    head = bytearray(raw[:hsz])
    head[12:44] = bytes(32)
    assert hashlib.sha256(head).digest() == raw[12:44], "header checksum"
    tables = raw[hsz:hsz + struct.unpack_from("<I", raw, 44)[0]]
    assert hashlib.sha256(tables).digest() == raw[48:80], "table checksum"
    d = [struct.unpack_from("<III", raw, 80 + 12 * i) for i in range(4)]
    rows = [[tables[o + i * s:o + (i + 1) * s] for i in range(n)] for o, n, s in d]
    ext = [struct.unpack("<QIQI", e) for e in rows[1]]
    assert all(t == 0 and src == 0 for _, t, _, src in ext), "non-linear extent"
    parts = {}
    for p in rows[0]:
        attr, first, n, group = struct.unpack_from("<IIII", p, 36)
        parts[p[:36].rstrip(b"\0").decode()] = (attr, group, [(e[2], e[0]) for e in ext[first:first + n]])
    first_sector, = struct.unpack_from("<Q", rows[3][0])
    return bytes(raw[:hsz]), parts, rows[2], rows[3], first_sector


def serialize(head, parts, groups, devices):
    pt = et = b""
    n = 0
    for name, (attr, group, ext) in parts.items():
        pt += name.encode().ljust(36, b"\0") + struct.pack("<IIII", attr, n, len(ext), group)
        et += b"".join(struct.pack("<QIQI", c, 0, s, 0) for s, c in ext)
        n += len(ext)
    tabs = [(pt, len(parts), 52), (et, n, 24), (b"".join(groups), len(groups), 48), (b"".join(devices), len(devices), 64)]
    tables, h = b"", bytearray(head)
    for i, (t, cnt, size) in enumerate(tabs):
        struct.pack_into("<III", h, 80 + 12 * i, len(tables), cnt, size)
        tables += t
    struct.pack_into("<I", h, 44, len(tables))
    h[48:80] = hashlib.sha256(tables).digest()
    h[12:44] = bytes(32)
    h[12:44] = hashlib.sha256(h).digest()
    return bytes(h) + tables


def allocate(size, used, start, end):
    """4 KiB aligned extents for `size` bytes in the gaps between `used`."""
    need, out, cur = -(-size // 4096) * 8, [], start
    for s, c in sorted(used) + [(end, 0)]:
        a = -(-cur // 8) * 8
        take = min(need, max(0, s - a) // 8 * 8)
        if take:
            out.append((a, take))
            need -= take
        cur = max(cur, s + c)
    assert need == 0, f"image does not fit, short by {need * SEC} bytes"
    return out


def digest(f, extents, limit=None):
    h = hashlib.sha256()
    left = sum(c for _, c in extents) * SEC if limit is None else limit
    for s, c in extents:
        f.seek(s * SEC)
        n = min(c * SEC, left)
        left -= n
        while n:
            b = f.read(min(n, BLK))
            assert b, "short read"
            h.update(b)
            n -= len(b)
    return h.hexdigest()


def main(stock, gsi, out):
    size, end = os.path.getsize(gsi), os.path.getsize(stock) // SEC
    with open(stock, "rb") as f:
        prim, back, max_size = slot0(f)
        f.seek(prim)
        head, parts, groups, devices, first = parse(f.read(max_size))
        vendor_hash = digest(f, parts["vendor_a"][2])
    attr, group, _ = parts["system_a"]
    ext = allocate(size, parts["vendor_a"][2], first, end)
    new = {"system_a": (attr, group, ext), "vendor_a": parts["vendor_a"]}
    limit, = struct.unpack_from("<Q", groups[group], 40)
    assert not limit or sum(c for p in new.values() for _, c in p[2]) * SEC <= limit, "group too small"
    blob = serialize(head, new, groups, devices)
    assert len(blob) <= max_size

    shutil.copyfile(stock, out)
    gsi_hash = hashlib.sha256()
    with open(out, "r+b") as o, open(gsi, "rb") as g:
        for off in (prim, back):
            o.seek(off)
            o.write(blob.ljust(max_size, b"\0"))
        for s, c in ext:
            o.seek(s * SEC)
            n = c * SEC
            while n:
                b = g.read(min(n, BLK))
                gsi_hash.update(b)
                b = b.ljust(min(n, BLK), b"\0")
                o.write(b)
                n -= len(b)

    with open(out, "rb") as o:
        for off in (prim, back):
            o.seek(off)
            assert parse(o.read(max_size))[1] == new, "metadata read-back differs"
        assert digest(o, new["vendor_a"][2]) == vendor_hash, "vendor_a changed"
        assert digest(o, ext, size) == gsi_hash.hexdigest(), "system_a differs from the image"
    assert os.path.getsize(out) == end * SEC
    for name, p in new.items():
        print(name, p[2])
    print("vendor_a", vendor_hash)
    print("system_a", gsi_hash.hexdigest())
    print("OK")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
