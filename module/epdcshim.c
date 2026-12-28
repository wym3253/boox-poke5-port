// SPDX-License-Identifier: Apache-2.0
// Poke5（固件 10749）官方合成服务的 LD_PRELOAD 垫片：让通用系统也能刷新墨水屏。
//
// 官方 SurfaceFlinger 每帧出图前会发一条更新列表，通用系统不会，所以屏幕不动。
// HWCSession::PresentDisplay 的顺序是：BeginTrace → 加锁 → 取走列表 → 提交画面。
// 垫片接管 BeginTrace 这个虚函数，在加锁前调用官方的 CommitEpdc 放入一条整屏更新，
// 于是更新与画面在同一帧提交，和官方系统一致。局部差异由内核自己比较。
//
// 整屏画面保护（拒绝窄图层）的做法来自 https://github.com/jonaseck2/boox-note5
// device/epdcshim（提交 7e3ed40，Apache-2.0，见根目录的 NOTICE）；其余部分按 Poke5 重写。
typedef unsigned int u32;
typedef unsigned long uptr;
typedef unsigned long long u64;

extern void *dlsym(void *, const char *);
extern int __android_log_print(int, const char *, const char *, ...);
extern int __system_property_get(const char *, char *);
extern int atoi(const char *);
extern int strcmp(const char *, const char *);
extern unsigned long getauxval(unsigned long);
extern int mprotect(void *, unsigned long, int);
extern int usleep(u32);
extern int sem_init(long *, int, u32), sem_post(long *), sem_wait(long *);
extern int pthread_create(long *, const void *, void *(*)(void *), void *);
struct timespec { long tv_sec, tv_nsec; };
extern int clock_gettime(int, struct timespec *);

struct plane_res { u32 count; u32 *planes; };
struct obj_props { u32 count; u32 *props; u64 *values; };
struct prop_res { u32 prop_id, flags; char name[32]; };
extern struct plane_res *drmModeGetPlaneResources(int);
extern struct obj_props *drmModeObjectGetProperties(int, u32, u32);
extern struct prop_res *drmModeGetProperty(int, u32);

#define RTLD_NEXT ((void *)-1L)
#define TAG "boox-epdc"
#define LOGI(...) __android_log_print(4, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(6, TAG, __VA_ARGS__)

#define PANEL_W 1448
#define PANEL_H 1072

/* 地址只对固件 10749 的合成服务有效
 * （SHA-256 eaf4021b4be322fd4b731b6b2f1732eee1bca6cc768604c4fc2d2308469db5b5） */
#define COMMIT_EPDC      0x412a8
#define BEGIN_TRACE      0x6a0e0
#define BEGIN_TRACE_SLOT 0x7cb60    // HWCDebugHandler 虚表里的 BeginTrace
#define REFRESH          0x6e7ac    // HWCCallbacks::Refresh，让 SurfaceFlinger 重出一帧
#define SESSION_REFRESH  0x48f40    // HWCSession::Refresh：add x0, x0, #472 后跳到上面
#define SESSION_PTR      0x82108    // HWCSession::GetInstance 的静态变量
#define CALLBACKS_OFFSET 472        // HWCSession 里的 HWCCallbacks

/* ---- 每帧放入一条更新 ----
 * 每帧都是整屏局部更新，波形 255，内核按 GC16 只刷新变化的像素（约 0.43 秒），与官方相同。
 * 清残影要整屏闪一次，放在静止时做。静止时系统不出帧，所以由 idle_thread
 * 通过 HWCCallbacks::Refresh 主动要一帧。
 * 可选的快速模式：连续出帧超过 motion_after 毫秒后改用快速波形，停下后补一次普通更新恢复灰阶。
 * 实测每秒画出的张数不比自动波形多，所以默认关闭，见 docs/02-刷新接口.md。
 *
 * 属性（persist.vendor.boox.*，立即生效）：
 *   enable        1    0 = 不发更新
 *   full_every    12   多少次操作后清一次残影，0 = 不清
 *   motion        0    快速模式用的 mode（十进制）：1 = DU，4 = A2，257、260 = 同上并抖动成黑白，0 = 关闭
 *   motion_after  900  点按和页面切换的动画实测 0.25～0.8 秒，阈值要比它长 */

#define MODE_AUTO 0x005    // 波形 255（自动），局部：平时
#define MODE_FULL 0x062    // 波形 2，整屏闪一次：清残影

#define BURST_GAP_MS  150     // 两帧相隔不到这么久，算同一段连续画面
#define GESTURE_MS    300     // 相隔这么久以上，算一次新操作
#define COUNT_MS      1000    // 画面一直在动时，每隔这么久也算一次
#define SETTLE_MS     250     // 快速波形停下多久后恢复灰阶
#define CLEAN_MS      1500    // 静止多久后清残影
#define REFRESH_TRIES 3       // 要帧没有回应（例如已熄屏）时的重试次数

struct item { int left, top, right, bottom, mode; };
struct vec { struct item *begin, *end, *cap; };
typedef u32 (*commit_epdc_fn)(void *unused, uptr display, const struct vec *);
typedef void (*begin_trace_fn)(void *, const char *, const char *, const char *);
typedef int (*refresh_fn)(void *callbacks, uptr display);
static commit_epdc_fn commit_epdc;
static begin_trace_fn real_begin_trace;
static refresh_fn refresh;
static char **session;    // HWCSession 单例的指针变量

static int prop_int(const char *name, int dflt) {
    char v[92] = {0};
    return __system_property_get(name, v) > 0 ? atoi(v) : dflt;
}

static long now_ms(void) {
    struct timespec t;
    clock_gettime(1 /*CLOCK_MONOTONIC*/, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

// 内联写法：编译器默认会调用 __aarch64_swp4_acq，而这里不链接它所在的运行库
static int try_lock(int *l) {
    int old, fail;
    __asm__ volatile("1: ldaxr %w0, [%2]\n   stxr %w1, %w3, [%2]\n   cbnz %w1, 1b"
                     : "=&r"(old), "=&r"(fail) : "r"(l), "r"(1) : "memory");
    return !old;
}
static void lock(int *l) { while (!try_lock(l)) usleep(50); }
static void unlock(int *l) { __atomic_store_n(l, 0, __ATOMIC_RELEASE); }

static int st_lock;             // 保护下面这组状态
static long last_ms, burst_ms, counted_ms;    // 上一帧、本段连续画面的开始、上次计数的时间
static int gestures, tries;
static int fast_shown;          // 屏幕上是快速波形画的黑白画面
static int asked;               // idle_thread 要的帧还没到，值为该帧要用的模式
static int thread_waiting;
static long wake_sem[4];        // sem_t

static int clean_due(void) {
    int every = prop_int("persist.vendor.boox.full_every", 12);
    return every > 0 && gestures >= every;
}

static int pick_mode(void) {
    static int started;
    int mode = MODE_AUTO, wake = 0;
    lock(&st_lock);
    long now = now_ms(), gap = now - last_ms;
    if (asked) {
        mode = asked;           // 自己要的帧不算用户操作；后面紧跟的一两帧也不算连续画面
        burst_ms = now;
    } else {
        if (gap >= GESTURE_MS || now - counted_ms >= COUNT_MS) { gestures++; counted_ms = now; }
        if (gap >= BURST_GAP_MS) burst_ms = now;
        else if (now - burst_ms >= prop_int("persist.vendor.boox.motion_after", 900)) {
            int m = prop_int("persist.vendor.boox.motion", 0);
            if (m == 0x001 || m == 0x004 || m == 0x101 || m == 0x104) mode = m;
        }
    }
    if (!started) mode = MODE_FULL;
    started = 1;
    asked = 0;
    tries = 0;
    last_ms = now;
    fast_shown = mode != MODE_AUTO && mode != MODE_FULL;
    if (mode == MODE_FULL) gestures = 0;
    if (thread_waiting && (fast_shown || clean_due())) { thread_waiting = 0; wake = 1; }
    unlock(&st_lock);
    if (wake) sem_post(wake_sem);
    return mode;
}

// 平时睡在信号量上，不耗电；有事要补时才每 50 ms 看一次
static void *idle_thread(void *arg) {
    for (;;) {
        int ask = 0, sleep_now = 0;
        lock(&st_lock);
        long idle = now_ms() - last_ms;
        if (tries >= REFRESH_TRIES || (!fast_shown && !clean_due())) thread_waiting = sleep_now = 1;
        else if (idle >= CLEAN_MS && clean_due()) ask = MODE_FULL;
        else if (idle >= SETTLE_MS && fast_shown) ask = MODE_AUTO;
        if (ask) { asked = ask; tries++; }
        unlock(&st_lock);
        if (sleep_now) {
            while (sem_wait(wake_sem)) {}
        } else if (ask) {
            LOGI("idle %ld ms, ask for a frame, mode 0x%x", idle, ask);
            if (*session) refresh(*session + CALLBACKS_OFFSET, 0);
            usleep(500000);     // 等这一帧到来
            lock(&st_lock);
            asked = 0;          // 没等到就作废，免得误用在以后的帧上
            unlock(&st_lock);
        } else {
            usleep(50000);
        }
    }
    return arg;
}

static void begin_trace(void *self, const char *cls, const char *fn, const char *custom) {
    if (fn && cls && !strcmp(fn, "PresentDisplay") && !strcmp(cls, "HWCSession") &&
        prop_int("persist.vendor.boox.enable", 1)) {
        static u32 n;
        static int last_mode;
        if (!n) {
            long tid;
            sem_init(wake_sem, 0, 0);
            if (pthread_create(&tid, 0, idle_thread, 0)) LOGE("no idle thread");
        }
        struct item it = {0, 0, PANEL_W, PANEL_H, pick_mode()};
        struct vec v = {&it, &it + 1, &it + 1};
        u32 r = commit_epdc(0, 0, &v);
        if (++n <= 3 || n % 1000 == 0 || it.mode != last_mode) LOGI("update #%u mode=0x%x -> %u", n, it.mode, r);
        last_mode = it.mode;
    }
    real_begin_trace(self, cls, fn, custom);
}

/* ---- 整屏画面保护 ----
 * 面板驱动把画面一律按整屏宽度读取，窄图层会让它越界、内核崩溃（Note5 上发生过）。
 * 因此凡是带画面、但不是恰好一张整屏画面的提交都拒绝（含试探性提交），
 * SDM 会退回到由 GPU 合成一张整屏画面。 */

#define DRM_IOCTL_MODE_ADDFB2 0xC06864B8u
#define DRM_IOCTL_MODE_RMFB   0xC00464AFu
#define DRM_IOCTL_MSM_RMFB2   0x40046483u    // Poke5 的 libsdedrm、libdrmutils 用的是这个
#define DRM_MODE_OBJECT_PLANE 0xEEEEEEEEu
#define NFB 256
#define NPL 32

struct fb_cmd2 { u32 fb_id, width, height; };    // 只用开头三项
static struct { u32 id, w, h; } g_fb[NFB];
static int g_lock;

int drmIoctl(int fd, unsigned long req, void *arg) {
    static int (*real)(int, unsigned long, void *);
    if (!real) real = (int (*)(int, unsigned long, void *))dlsym(RTLD_NEXT, "drmIoctl");
    int r = real(fd, req, arg);
    if (r) return r;
    if ((u32)req == DRM_IOCTL_MODE_ADDFB2) {
        const struct fb_cmd2 *c = arg;
        int slot = -1;
        lock(&g_lock);
        for (int i = 0; i < NFB && slot < 0; i++) if (!g_fb[i].id) slot = i;
        if (slot >= 0) { g_fb[slot].id = c->fb_id; g_fb[slot].w = c->width; g_fb[slot].h = c->height; }
        unlock(&g_lock);
        if (slot < 0) LOGE("fb table full, fb %u not tracked", c->fb_id);
    } else if ((u32)req == DRM_IOCTL_MODE_RMFB || (u32)req == DRM_IOCTL_MSM_RMFB2) {
        u32 id = *(const u32 *)arg;
        lock(&g_lock);
        for (int i = 0; i < NFB; i++) if (g_fb[i].id == id) g_fb[i].id = 0;
        unlock(&g_lock);
    }
    return r;
}

static int is_full(u32 id) {
    int full = 0;
    lock(&g_lock);
    for (int i = 0; i < NFB; i++) if (g_fb[i].id == id) full = g_fb[i].w >= PANEL_W && g_fb[i].h >= PANEL_H;
    unlock(&g_lock);
    return full;
}

static u32 g_planes, g_plane[NPL], g_fb_prop[NPL];    // 每个图层的 FB_ID 属性编号

static void find_planes(int fd) {
    struct plane_res *pr = drmModeGetPlaneResources(fd);
    for (u32 i = 0; pr && i < pr->count && g_planes < NPL; i++) {
        struct obj_props *op = drmModeObjectGetProperties(fd, pr->planes[i], DRM_MODE_OBJECT_PLANE);
        for (u32 j = 0; op && j < op->count; j++) {
            struct prop_res *p = drmModeGetProperty(fd, op->props[j]);
            if (!p || strcmp(p->name, "FB_ID")) continue;
            g_plane[g_planes] = pr->planes[i];
            g_fb_prop[g_planes++] = p->prop_id;
            break;
        }
    }
    LOGI("planes: %u", g_planes);
}

struct req_item { u32 obj, prop; u64 val; };    // 本机 libdrm 是 16 字节一项（新版 libdrm 多一个 cursor，是 24 字节）
struct atomic_req { u32 cursor, size; struct req_item *items; };

int drmModeAtomicCommit(int fd, struct atomic_req *req, u32 flags, void *user) {
    static int (*real)(int, struct atomic_req *, u32, void *);
    if (!real) real = (int (*)(int, struct atomic_req *, u32, void *))dlsym(RTLD_NEXT, "drmModeAtomicCommit");
    if (req) {
        if (!g_planes) find_planes(fd);
        u32 shown = 0, full = 0;
        for (u32 i = 0; i < req->cursor; i++) {
            const struct req_item *it = &req->items[i];
            if (!it->val) continue;
            for (u32 k = 0; k < g_planes; k++)
                if (g_plane[k] == it->obj && g_fb_prop[k] == it->prop) { shown++; full += is_full((u32)it->val); }
        }
        if (shown && !(shown == 1 && full == 1)) {
            static u32 n;
            if (++n <= 5 || n % 100 == 0) LOGE("reject commit flags=0x%x planes=%u full=%u (#%u)", flags, shown, full, n);
            return -22;
        }
    }
    return real(fd, req, flags, user);
}

/* ---- 安装 ----
 * 先核对程序段布局，再核对函数开头和虚表内容，任何一项不符就什么都不改。 */

struct phdr { u32 type, flags; u64 off, vaddr, paddr, filesz, memsz, align; };

__attribute__((constructor)) static void init(void) {
    const struct phdr *ph = (const struct phdr *)getauxval(3 /*AT_PHDR*/);
    uptr n = getauxval(5 /*AT_PHNUM*/), base = (uptr)ph - 0x40;
    int text = 0, relro = 0;
    for (uptr i = 0; i < n; i++) {
        if (ph[i].type != 1) continue;
        if (ph[i].vaddr == 0x2e000 && ph[i].memsz == 0x4a560) text = 1;
        if (ph[i].vaddr == 0x79000 && ph[i].memsz == 0x5c08) relro = 1;
    }
    if (!text || !relro) { LOGE("not the 10749 composer, shim inactive"); return; }

    const u32 *code = (const u32 *)(base + COMMIT_EPDC);
    begin_trace_fn *slot = (begin_trace_fn *)(base + BEGIN_TRACE_SLOT);
    if (code[0] != 0xa9be7bfd || code[1] != 0xa9014ff4 || code[2] != 0x910003fd || code[3] != 0xb0000200 ||
        ((const u32 *)(base + SESSION_REFRESH))[0] != 0x91076000 ||
        ((const u32 *)(base + SESSION_REFRESH))[1] != 0x1400961a ||
        (uptr)*slot != base + BEGIN_TRACE) {
        LOGE("composer code mismatch, shim inactive");
        return;
    }
    commit_epdc = (commit_epdc_fn)code;
    real_begin_trace = *slot;
    refresh = (refresh_fn)(base + REFRESH);
    session = (char **)(base + SESSION_PTR);
    void *page = (void *)((uptr)slot & ~0xfffUL);
    if (mprotect(page, 0x1000, 3 /*RW*/)) { LOGE("mprotect failed, shim inactive"); return; }
    *slot = begin_trace;
    mprotect(page, 0x1000, 1 /*R*/);
    LOGI("shim active");
}
