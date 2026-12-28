# SPDX-License-Identifier: Apache-2.0
"""Build a boot image with preauthorised adb and without AVB on the logical partitions.

usage: make_boot.py <magisk_patched.img> <adbkey.pub> <out.img>

Input is a header v2 boot image already patched by Magisk. Everything under
device/overlay.d goes into the ramdisk; avb/avb_keys flags are removed from its fstab files.
"""
import hashlib, os, re, struct, subprocess, sys, tempfile, zlib

TOP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
ROOT = os.path.join(TOP, "device", "overlay.d")
ZIG = os.path.join(TOP, "toolchain", "zig", "ziglang", "zig.exe")
PAGE = 4096


def pad(n, a=PAGE):
    return -n % a


def read_cpio(b):
    p, out = 0, []
    while True:
        if b[p:p + 6] != b"070701":
            raise SystemExit(f"bad cpio magic at {p}")
        h = [int(b[p + 6 + 8 * i:p + 14 + 8 * i], 16) for i in range(13)]
        name = b[p + 110:p + 109 + h[11]].decode()
        d = p + 110 + h[11] + pad(110 + h[11] + p, 4)
        if name == "TRAILER!!!":
            return out
        out.append([name, h, b[d:d + h[6]]])
        p = d + h[6] + pad(d + h[6], 4)


def write_cpio(entries):
    out = bytearray()
    for name, h, data in entries + [["TRAILER!!!", [0] * 4 + [1] + [0] * 8, b""]]:
        h = list(h)
        n = name.encode() + b"\0"
        h[6], h[11], h[12] = len(data), len(n), 0
        out += b"070701" + b"".join(b"%08x" % x for x in h) + n
        out += b"\0" * pad(len(out), 4) + data
        out += b"\0" * pad(len(out), 4)
    return bytes(out)


def strip_avb(text):
    lines = []
    for line in text.splitlines(keepends=True):
        f = line.split()
        if len(f) == 5 and not line.startswith("#"):
            flags = [x for x in f[4].split(",") if not re.match(r"avb(_keys)?(=|$)", x)]
            line = line.replace(f[4], ",".join(flags))
        lines.append(line)
    return "".join(lines)


def split(b):
    if b[:8] != b"ANDROID!" or struct.unpack_from("<I", b, 40)[0] != 2 or struct.unpack_from("<I", b, 36)[0] != PAGE:
        raise SystemExit("need a header v2 boot image with 4096-byte pages")
    ks, _, rs, _, ss = struct.unpack_from("<5I", b, 8)
    rdtbo, dtbs = struct.unpack_from("<I", b, 1632)[0], struct.unpack_from("<I", b, 1648)[0]
    if ss or rdtbo:
        raise SystemExit("unexpected second stage or recovery dtbo")
    p, parts = PAGE, []
    for n in (ks, rs, dtbs):
        parts.append(b[p:p + n])
        p += n + pad(n)
    return parts, p


def build_bootlog():
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, "boox-log")
        subprocess.run([ZIG, "cc", "-target", "aarch64-linux-musl", "-static", "-Os", "-s", "-Wall", "-o", out,
                        os.path.join(TOP, "device", "bootlog", "bootlog.c")], check=True)
        return open(out, "rb").read()


def main():
    src, key, out = sys.argv[1:4]
    b = open(src, "rb").read()
    (kernel, ramdisk, dtb), _ = split(b)
    entries = read_cpio(zlib.decompress(ramdisk, 31))
    names = {e[0]: e for e in entries}
    if ".backup/.magisk" not in names:
        raise SystemExit("not a Magisk-patched image")
    for e in entries:
        if re.fullmatch(r"fstab\.\w+", e[0]):
            e[2] = strip_avb(e[2].decode()).encode()
    pub = open(key).read().split()[0].encode() + b"\n"
    add = {"overlay.d/boox.rc": (0o100644, open(os.path.join(ROOT, "boox.rc"), "rb").read()),
           "overlay.d/sbin/boox-boot.sh": (0o100750, open(os.path.join(ROOT, "sbin", "boox-boot.sh"), "rb").read()),
           "overlay.d/sbin/boox-log": (0o100750, build_bootlog()),
           "overlay.d/sbin/boox-adbkey.pub": (0o100640, pub)}
    ino = max(e[1][0] for e in entries)
    for name, (mode, data) in add.items():
        if name in names or (b"\r" in data and data[:4] != b"\x7fELF"):
            raise SystemExit(f"{name}: already present or has CRLF")
        ino += 1
        entries.append([name, [ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, 0, 0], data])
    entries.sort(key=lambda e: e[0])
    z = zlib.compressobj(9, zlib.DEFLATED, 31)
    ramdisk = z.compress(write_cpio(entries)) + z.flush()

    hdr = bytearray(b[:PAGE])
    struct.pack_into("<I", hdr, 16, len(ramdisk))
    sha = hashlib.sha1()
    for part in (kernel, ramdisk, b"", b"", dtb):
        sha.update(part + struct.pack("<I", len(part)))
    hdr[576:608] = sha.digest() + bytes(12)
    img = bytes(hdr)
    for part in (kernel, ramdisk, dtb):
        img += part + b"\0" * pad(len(part))
    foot = bytearray(b[-64:])
    if foot[:4] == b"AVBf":
        _, off, size = struct.unpack_from(">QQQ", foot, 12)
        struct.pack_into(">QQ", foot, 12, len(img), len(img))
        img += b[off:off + size]
        img += b"\0" * (len(b) - 64 - len(img)) + foot
    else:
        img += b"\0" * (len(b) - len(img))
    if len(img) != len(b):
        raise SystemExit("image does not fit")
    open(out, "wb").write(img)
    print(hashlib.sha256(img).hexdigest(), out)


if __name__ == "__main__":
    main()
