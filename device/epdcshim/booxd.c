// SPDX-License-Identifier: Apache-2.0
// 补上两件通用系统不做、但官方内核需要的事。由内核事件驱动，平时不占 CPU。
//
// 1. 前光：系统只调 panel0-backlight，把它换算后转给真正的前光 onyx_bl_br。
// 2. 触摸：写 /sys/power/state 休眠时（无论成败），内核把 ONYX 电源状态设为 mem，
//    触摸随之断电。这个状态只有往 /sys/power/autosleep 写 off 才会回到 on。
//    官方系统会写，通用系统不会，于是醒来后触摸一直失灵。
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PANEL "/sys/class/backlight/panel0-backlight/"
#define FRONT "/sys/class/backlight/onyx_bl_br/"
#define STATS "/sys/power/suspend_stats/"

#define RECHECKS   4      // 亮屏时可能还有一次休眠没结束，所以多看几次
#define RECHECK_MS 500

static int get(const char *path) {
    char b[32] = {0};
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || read(fd, b, sizeof b - 1) <= 0) { perror(path); exit(1); }
    close(fd);
    return atoi(b);
}

static void put(const char *path, const char *s) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0 || write(fd, s, strlen(s)) < 0) { perror(path); exit(1); }
    close(fd);
}

int main(void) {
    struct sockaddr_nl a = {.nl_family = AF_NETLINK, .nl_groups = 1};
    int s = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
    if (s < 0 || bind(s, (void *)&a, sizeof a)) { perror("uevent"); return 1; }

    int panel_max = get(PANEL "max_brightness"), front_max = get(FRONT "max_brightness");
    int panel = -1, front = -1, sleeps = -1, left = 0;
    for (int changed = 1;;) {
        if (changed) {
            int p = get(PANEL "brightness");
            // 向上取整，避免低亮度直接变成熄灭
            int f = (p * front_max + panel_max - 1) / panel_max;
            if (f != front) {    // 渐变时系统会写很多级，而驱动写一次前光要几十毫秒，关灯要 0.56 秒
                char v[16];
                snprintf(v, sizeof v, "%d", f);
                put(FRONT "brightness", v);
                front = f;
            }
            if (p > 0 && panel <= 0) left = RECHECKS;
            panel = p;
        }
        if (panel > 0) {
            int n = get(STATS "success") + get(STATS "fail");
            if (n != sleeps) {
                put("/sys/power/autosleep", "off");
                sleeps = n;
            }
        } else {
            left = 0;
        }

        struct pollfd pf = {s, POLLIN, 0};
        int r = poll(&pf, 1, left ? RECHECK_MS : -1);
        if (r < 0 && errno != EINTR) { perror("poll"); return 1; }
        if (r == 0) left--;

        changed = 0;
        char m[4096];
        for (;;) {
            ssize_t n = recv(s, m, sizeof m - 1, 0);
            if (n < 0 && errno == ENOBUFS) { changed = 1; continue; }    // 丢过事件，重新读一次
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && errno == EAGAIN) break;
            if (n < 0) { perror("recv"); return 1; }
            m[n] = 0;    // 开头是“动作@设备路径”
            if (strstr(m, "/backlight/panel0-backlight")) changed = 1;
        }
    }
}
