# SPDX-License-Identifier: Apache-2.0
"""Build libbooxepdc.so and booxd, and pack the Magisk module.

usage: build.py [zig.exe]      (default: toolchain/zig/ziglang/zig.exe)
Output: libbooxepdc.so, booxd and boox_epdc.zip in firmware/shim/
"""
import os, subprocess, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
ZIG = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "toolchain", "zig", "ziglang", "zig.exe")
OUT = os.path.join(ROOT, "firmware", "shim")
CC = [ZIG, "cc", "-target", "aarch64-linux-android.30", "-O2", "-fPIC", "-nostdlib", "-shared", "-g0",
      "-fno-stack-protector", "-fno-sanitize=all", "-ffreestanding"]
# Link stubs only carry names; the composer loads the device's own libraries.
IMPORTS = {
    "liblog": ["__android_log_print"],
    "libdl": ["dlsym"],
    "libdrm": ["drmModeGetPlaneResources", "drmModeGetProperty", "drmModeObjectGetProperties"],
    "libc": ["__system_property_get", "atoi", "clock_gettime", "getauxval", "memset", "mprotect", "pthread_create",
             "sem_init", "sem_post", "sem_wait", "strcmp", "usleep"],
}

stubs = os.path.join(OUT, "stubs")
os.makedirs(stubs, exist_ok=True)
libs = []
for lib, names in IMPORTS.items():
    src, so = os.path.join(stubs, lib + ".c"), os.path.join(stubs, lib + ".so")
    with open(src, "w") as f:
        f.writelines(f"void {n}(void) {{}}\n" for n in names)
    subprocess.run(CC + ["-w", "-fno-builtin", f"-Wl,-soname,{lib}.so", "-o", so, src], check=True)
    libs.append(so)
so = os.path.join(OUT, "libbooxepdc.so")
subprocess.run(CC + ["-Wall", "-Wl,--no-undefined", "-Wl,-soname,libbooxepdc.so", "-o", so,
                     os.path.join(HERE, "epdcshim.c")] + libs, check=True)

booxd = os.path.join(OUT, "booxd")
subprocess.run([ZIG, "cc", "-target", "aarch64-linux-musl", "-static", "-Os", "-s", "-Wall", "-o", booxd,
                os.path.join(HERE, "booxd.c")], check=True)

with zipfile.ZipFile(os.path.join(OUT, "boox_epdc.zip"), "w", zipfile.ZIP_DEFLATED) as z:
    module = os.path.join(HERE, "module")
    for d, _, names in os.walk(module):
        for name in sorted(names):
            z.write(os.path.join(d, name), os.path.relpath(os.path.join(d, name), module))
    for name in ("LICENSE", "NOTICE"):
        z.write(os.path.join(ROOT, name), name)
    z.write(booxd, "booxd")
    z.write(so, "system/vendor/lib64/libbooxepdc.so")
print("built", so)
