// SPDX-License-Identifier: Apache-2.0
/* 开机黑匣子：把内核日志和 logcat 持续写进闲置的 logdump 分区（64 MiB）。发现 init 要求
 * 进恢复模式时，先保存原因，再清掉这条请求并重启到 EDL，这样电脑可以直接取日志。
 *
 * 用法：boox-log <kmsg> <logdump> <misc> <logcat 文件> [dry]
 * 布局：4 个槽轮流用，每槽 16 MiB：512 字节头，内核日志到 4 MiB，其余为 logcat。
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define MIB (1024 * 1024)
#define SLOTS 4
#define SLOT_SIZE (16 * MIB)
#define KMSG_END (4 * MIB)
#define HEAD 512
#define BCB 832             /* command + status + recovery */
#define LIFETIME 600        /* 开机 10 分钟后退出 */

struct head {
    char magic[8];
    uint32_t boot, kmsg_len, logcat_len, trigger;
    char reason[HEAD - 24];
};

static int dev, dry;
static off_t base;
static struct head h;

static double uptime(void) {
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void put(const void *p, size_t n, off_t at) {
    if (pwrite(dev, p, n, base + at) != (ssize_t)n) exit(3);
}

static void add_kmsg(const char *p, size_t n) {
    if (HEAD + h.kmsg_len + n > KMSG_END) return;
    put(p, n, HEAD + h.kmsg_len);
    h.kmsg_len += n;
}

static void add_logcat(const char *path) {
    static char buf[65536];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    ssize_t n;
    while (h.logcat_len + sizeof buf <= SLOT_SIZE - KMSG_END &&
           (n = pread(fd, buf, sizeof buf, h.logcat_len)) > 0) {
        put(buf, n, KMSG_END + h.logcat_len);
        h.logcat_len += n;
    }
    close(fd);
}

static void flush(void) {
    put(&h, sizeof h, 0);
    fdatasync(dev);
}

/* init 先打日志再写 misc，所以要等请求真正写进去 */
static void to_edl(const char *misc, const char *logcat) {
    static char zero[BCB];
    char b[BCB] = {0};
    h.trigger = 1;
    flush();
    int fd = open(misc, O_RDWR);
    for (int i = 0; fd >= 0 && i < 60; i++) {
        if (pread(fd, b, BCB, 0) == BCB && !memcmp(b, "boot-recovery", 13)) {
            memcpy(h.reason, b + 64, sizeof h.reason - 1);
            pwrite(fd, zero, BCB, 0);
            fsync(fd);
            h.trigger = 2;
            break;
        }
        usleep(50000);
    }
    add_logcat(logcat);
    flush();
    if (dry) {
        printf("would reboot to edl, reason: %s\n", h.reason);
        exit(0);
    }
    syscall(SYS_reboot, 0xfee1dead, 672274793, 0xA1B2C3D4, "edl");
}

int main(int argc, char **argv) {
    static char line[16384];
    if (argc < 5) return 2;
    dry = argc > 5;
    int k = open(argv[1], O_RDONLY | O_NONBLOCK);
    dev = open(argv[2], O_RDWR);
    if (k < 0 || dev < 0) { perror("open"); return 1; }

    uint32_t last = 0;
    for (int i = 0; i < SLOTS; i++) {
        struct head o;
        if (pread(dev, &o, sizeof o, i * (off_t)SLOT_SIZE) == sizeof o &&
            !memcmp(o.magic, "BOOXLOG1", 8) && o.boot > last) last = o.boot;
    }
    memcpy(h.magic, "BOOXLOG1", 8);
    h.boot = last + 1;
    base = (h.boot % SLOTS) * (off_t)SLOT_SIZE;
    flush();

    double next = 0;
    while (uptime() < LIFETIME || dry) {
        ssize_t n = read(k, line, sizeof line - 1);
        if (n > 0) {
            line[n] = 0;
            add_kmsg(line, n);
            if (strstr(line, "Rebooting into recovery") || strstr(line, "reboot,recovery"))
                to_edl(argv[3], argv[4]);
            continue;
        }
        if (n < 0 && errno == EPIPE) continue;      /* 被覆盖的旧记录 */
        if (n < 0 && errno != EAGAIN) return 4;
        if (dry) break;
        if (uptime() >= next) {
            add_logcat(argv[4]);
            flush();
            next = uptime() + 1;
        }
        usleep(50000);
    }
    add_logcat(argv[4]);
    flush();
    return 0;
}
