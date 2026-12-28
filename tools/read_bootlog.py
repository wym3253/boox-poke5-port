# SPDX-License-Identifier: Apache-2.0
"""Split the boot log area written by device/bootlog into text files.

usage: read_bootlog.py <logdump dump> <output dir>
"""
import os, struct, sys

SLOT, LOGCAT = 16 << 20, 4 << 20
b, out = open(sys.argv[1], "rb").read(), sys.argv[2]
os.makedirs(out, exist_ok=True)
for i in range(4):
    s = b[i * SLOT:(i + 1) * SLOT]
    if s[:8] != b"BOOXLOG1":
        continue
    boot, kn, ln, trig = struct.unpack_from("<4I", s, 8)
    reason = s[24:512].split(b"\0")[0].decode(errors="replace").replace("\n", " ")
    print(f"boot {boot}: kmsg {kn} logcat {ln} trigger {trig} reason: {reason}")
    open(os.path.join(out, f"boot{boot}_kmsg.txt"), "wb").write(s[512:512 + kn])
    open(os.path.join(out, f"boot{boot}_logcat.txt"), "wb").write(s[LOGCAT:LOGCAT + ln])
