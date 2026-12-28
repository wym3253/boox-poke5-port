// SPDX-License-Identifier: Apache-2.0
// 直接给墨水屏驱动 /dev/ebc 发命令的调试工具（需要 root）。接口见 docs/02-刷新接口.md。
// 编译：local/toolchain/zig/ziglang/zig.exe cc -target aarch64-linux-musl -static -Os -s -o local/out/ebcctl tools/ebcctl/ebcctl.c
//   ebcctl send <波形> <0局部|1整屏> <flags> [上 左 宽 高]   重刷最后一帧，并打印从提交到面板空闲的毫秒数
//   ebcctl set <命令号> <整数>                              例如 set 0x700a 1 开启 Regal
//   ebcctl wait                                            等全部刷新完成
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "ebc.h"

static long ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int num(const char *s) { return (int)strtoul(s, 0, 0); }

// 驱动空闲时 epdctask_status 为 99 或 0，且没有正在使用的 LUT
static int idle(unsigned *frame) {
    char b[512] = {0};
    int fd = open("/sys/devices/platform/onyx_epdc_fb.0/status", O_RDONLY);
    if (fd < 0 || read(fd, b, sizeof b - 1) <= 0) { perror("status"); exit(1); }
    close(fd);
    unsigned st = 1, l[4] = {1};
    char *p = strstr(b, "epdctask_status["), *q = strstr(b, "epdc_active_luts"), *r = strstr(b, "frame[");
    if (p) sscanf(p, "epdctask_status[%u]", &st);
    if (q) sscanf(q, "epdc_active_luts[%x][%x][%x][%x]", l, l + 1, l + 2, l + 3);
    if (r) sscanf(r, "frame[%u", frame);
    return (st == 0 || st == 99) && !(l[0] | l[1] | l[2] | l[3]);
}

int main(int c, char **v) {
    int fd = open(EBC_DEVICE, O_RDWR);
    if (fd < 0) { perror(EBC_DEVICE); return 1; }
    if (c >= 5 && !strcmp(v[1], "send")) {
        struct ebc_update u = {0, 0, 1448, 1072, num(v[2]), num(v[3]), 0x40000000 | (int)(ms() & 0xffffff), 0x1000, (uint32_t)num(v[4]), 0};
        if (u.flags & (EBC_FLAG_NO_IMAGE | EBC_FLAG_EBC_BUFFER | EBC_FLAG_HANDWRITE | 0x200000)) { fputs("flags not allowed\n", stderr); return 1; }
        if (c == 9) { u.top = num(v[5]); u.left = num(v[6]); u.width = num(v[7]); u.height = num(v[8]); }
        unsigned f0 = 0, f1 = 0;
        idle(&f0);
        long t0 = ms(), first = -1, end = t0;
        int r = ioctl(fd, EBC_SEND_UPDATE, &u);
        if (r < 0) perror("send");
        while (ms() - t0 < 4000) {
            int busy = !idle(&f1);
            long t = ms();
            if (busy) { if (first < 0) first = t - t0; end = t; }
            else if (t - end > 120) break;
            usleep(20000);
        }
        printf("wf=%d full=%d flags=0x%x r=%d start=%ldms end=%ldms frames=%u\n", u.waveform, u.update_mode, u.flags, r, first, end - t0, f1 - f0);
    } else if (c == 4 && !strcmp(v[1], "set")) {
        int x = num(v[3]);
        int r = ioctl(fd, num(v[2]), &x);
        if (r < 0) perror("set");
        printf("r=%d value=%d\n", r, x);
    } else if (c == 2 && !strcmp(v[1], "wait")) {
        long t0 = ms();
        int r = ioctl(fd, EBC_WAIT_ALL_COMPLETE, 0);
        printf("r=%d %ldms\n", r, ms() - t0);
    } else { fputs("usage: ebcctl send|set|wait ...\n", stderr); return 1; }
    return 0;
}
