# SPDX-License-Identifier: Apache-2.0
"""从 arm64 内核 Image（4.19，RELATIVE kallsyms）恢复符号，输出符号表和裁剪过的 ELF。

usage: kernel_elf.py <Image> <symbols.txt> [<out.elf> <regex>]
ELF 只保留名字匹配 regex 的函数代码，其余函数换成 ret，反编译器能很快分析完，
同时调用目标仍然带名字。
"""
import re, struct, sys

img = bytearray(open(sys.argv[1], "rb").read())
size = len(img)

# token_table：数字 0-9 在表里各占一个连续的单字符 token
pat = b"".join(bytes([c, 0]) for c in b"0123456789")
tt = None
for m in re.finditer(re.escape(pat), img):
    p, n = m.start(), 0
    while n < ord("0"):                      # 往回数 48 个 token 到表头
        q = img.rfind(b"\0", 0, p - 1)
        p, n = q + 1, n + 1
        if m.start() - p > 2048:
            break
    if n == ord("0"):
        s, toks = p, []
        q = p
        for _ in range(256):
            e = img.find(b"\0", q); toks.append(bytes(img[q:e])); q = e + 1
        idx, off = [], 0
        for t in toks:
            idx.append(off); off += len(t) + 1
        blob = struct.pack("<256H", *idx)
        ti = img.find(blob, q, q + 1024)
        if ti > 0:
            tt = s; break
if tt is None:
    raise SystemExit("token_table not found")

# markers 在 token_table 之前：u64，首项 0，单调递增
def find_names(tt):
    e = tt & ~7
    while struct.unpack_from("<Q", img, e - 8)[0] == 0:
        e -= 8
    p = e
    while True:
        a, b = struct.unpack_from("<QQ", img, p - 16)
        if not a < b:
            raise SystemExit("bad markers")
        p -= 8
        if a == 0:
            return p - 8, e
mk, mk_end = find_names(tt)
markers = struct.unpack_from(f"<{(mk_end - mk) // 8}Q", img, mk)

def try_names(start, count):
    p, out = start, []
    for i in range(count):
        if i % 256 == 0 and markers[i // 256] != p - start:
            return None
        n = img[p]; out.append(b"".join(toks[c] for c in img[p + 1:p + 1 + n]).decode("latin1")); p += n + 1
    return out, p

names = None
lo = mk - markers[-1] - 256 * 128
for p in range(lo & ~7, mk - markers[-1], 8):
    cnt = struct.unpack_from("<Q", img, p)[0]
    if (len(markers) - 1) * 256 < cnt <= len(markers) * 256:
        for st in (p + 8, (p + 8 + 255) & ~255):
            r = try_names(st, cnt)
            if r and 0 <= mk - r[1] <= 256:
                names, num_at = r[0], p; break
    if names: break
if not names:
    raise SystemExit("names not found")
N = len(names)
# kallsyms 各表按 256 字节对齐
base_at = num_at - 256
offs_at = (base_at - 4 * N) & ~255
offs = struct.unpack_from(f"<{N}I", img, offs_at)
if any(a > b for a, b in zip(offs, offs[1:])):
    raise SystemExit("offsets not monotonic")
base = struct.unpack_from("<Q", img, base_at)[0]
d = {n[1:]: o for n, o in zip(names, offs)}
KBASE = base or 0xFFFFFF8008080000
text0 = d["_text"] if "_text" in d else d["_head"]
va0 = KBASE + text0                          # 文件偏移 0 对应的地址
syms = [(KBASE + o - va0, n[0], n[1:]) for n, o in zip(names, offs)]
with open(sys.argv[2], "w", newline="\n") as f:
    for a, t, n in syms: f.write(f"{va0 + a:016x} {t} {n}\n")
print(f"{N} symbols, base {va0:#x}")
if len(sys.argv) < 5: sys.exit()

# 应用 R_AARCH64_RELATIVE，恢复数据里的指针
rel = 0
S = {n: a for a, t, n in syms}
for m in re.finditer(re.escape(struct.pack("<Q", 0x403)), img):
    p = m.start() - 8
    if p % 8: continue
    o, _, add = struct.unpack_from("<QQQ", img, p)
    if 0 <= o - va0 < size - 8 and 0 <= add - va0 < size + 0x4000000:
        struct.pack_into("<Q", img, o - va0, add); rel += 1
print(rel, "relocations applied")

want = re.compile(sys.argv[4])
funcs = sorted({a: n for a, t, n in syms if t in "tTwW" and S.get("_stext", 0) <= a < S.get("_etext", size)}.items())
RET = struct.pack("<I", 0xD65F03C0)
kept = 0
text = bytearray(S["_etext"])
for (a, n), (b, _) in zip(funcs, funcs[1:] + [(S["_etext"], "")]):
    if want.search(n): text[a:b] = img[a:b]; kept += 1
    elif b > a: text[a:a + 4] = RET
print(kept, "functions kept")
img[0:len(text)] = text

strtab, symtab = bytearray(b"\0"), bytearray(24)
end = max(size, S.get("_end", size))
split = len(text)
for a, t, n in syms:
    if not 0 <= a < end or n.startswith("$"): continue
    fn = t in "tTwW" and a < split
    symtab += struct.pack("<IBBHQQ", len(strtab), 0x12 if fn else 0x11, 0, 1 if a < split else 2 if a < size else 3, va0 + a, 0)
    strtab += n.encode("latin1") + b"\0"
shstr = b"\0.text\0.data\0.bss\0.symtab\0.strtab\0.shstrtab\0"
H = 0x1000
o_sym = H + size; o_str = o_sym + len(symtab); o_shs = o_str + len(strtab); o_sh = (o_shs + len(shstr) + 7) & ~7
ph = struct.pack("<IIQQQQQQ", 1, 5, H, va0, va0, split, split, 0x1000) + \
     struct.pack("<IIQQQQQQ", 1, 6, H + split, va0 + split, va0 + split, size - split, end - split, 0x1000)
eh = b"\x7fELF\2\1\1" + bytes(9) + struct.pack("<HHIQQQIHHHHHH", 2, 183, 1, va0, 64, o_sh, 0, 64, 56, 2, 64, 7, 6)
def sh(name, ty, fl, ad, of, sz, lk=0, inf=0, al=8, es=0):
    return struct.pack("<IIQQQQIIQQ", shstr.find(name), ty, fl, ad, of, sz, lk, inf, al, es)
sections = bytes(64) + sh(b".text", 1, 6, va0, H, split) + sh(b".data", 1, 3, va0 + split, H + split, size - split) + \
    sh(b".bss", 8, 3, va0 + size, H + size, end - size) + sh(b".symtab", 2, 0, 0, o_sym, len(symtab), 5, 1, 8, 24) + \
    sh(b".strtab", 3, 0, 0, o_str, len(strtab), al=1) + sh(b".shstrtab", 3, 0, 0, o_shs, len(shstr), al=1)
with open(sys.argv[3], "wb") as f:
    f.write((eh + ph).ljust(H, b"\0")); f.write(img); f.write(symtab); f.write(strtab); f.write(shstr)
    f.write(bytes(o_sh - o_shs - len(shstr))); f.write(sections)
