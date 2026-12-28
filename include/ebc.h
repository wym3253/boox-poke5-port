// SPDX-License-Identifier: Apache-2.0
/* Poke5 墨水屏刷新接口。
 * 由官方 libsurfaceflinger.so（10188）和内核 epdc_ioctl（10749）反编译还原。
 * 在设备上调用过 0x700A 和 0x700C，见 device/ebcctl；其余只来自静态分析。
 */
#pragma once
#include <stdint.h>

#define EBC_DEVICE "/dev/ebc"

#define EBC_SET_UPDATE_SCHEME   0x7006 /* int* */
#define EBC_SUPPORT_REGAL       0x7009 /* int* 输出 */
#define EBC_ENABLE_REGAL        0x700A /* int* */
#define EBC_SET_FORCE_WAVEFORM  0x700B /* int*，-1 取消 */
#define EBC_SEND_UPDATE         0x700C /* struct ebc_update* */
#define EBC_CLEAR_SCREEN_TYPE   0x700E /* int*，官方清屏前先调用 */
#define EBC_CLEAR_ALL_UPDATE    0x700F /* 无参数 */
#define EBC_WAIT_ALL_COMPLETE   0x7010 /* 无参数 */
#define EBC_SET_UPD_LIST_SIZE   0x7016 /* int* */
#define EBC_SYNC_EXT_BUFFER     0x701D /* NULL；带 int* 时用于颜色滤镜 */
#define EBC_SET_PIXEL_FORMAT    0x701E /* int* */
#define EBC_EXT_BUFFER_SYNC_FB  0x701F /* int* */
#define EBC_GET_CFA_MODE        0x7021 /* int* 输出 */
#define EBC_WAIT_INIT_COMPLETE  0x7022 /* 无参数 */
#define EBC_SET_TURBO           0x7024 /* int* */
#define EBC_SET_ORIENTATION     0x7025 /* int* */
#define EBC_SET_GRAYSCALE_MODE  0x7026 /* int* */
#define EBC_SUPPORT_NIGHT_MODE  0x7029 /* int* 输出 */
#define EBC_ENHANCE             0x720F /* int* */
#define EBC_SET_ANTI_FLICKER    0x7210 /* int* */
#define EBC_SET_DITHER_THRESHOLD 0x7211 /* int* */
#define EBC_GET_ANTI_FLICKER    0x7310 /* int* 输出 */
/* 0x7000：palma2pro-eos 记录它会永久阻塞，不要调用。 */

/* flags：三者都不带时，重刷最后一帧系统画面 */
#define EBC_FLAG_NO_IMAGE   0x10000 /* 不带图像，并等待完成 */
#define EBC_FLAG_EBC_BUFFER 0x20000 /* 取 /dev/ebc 的 mmap 缓冲 */
#define EBC_FLAG_HANDWRITE  0x40000 /* 手写 */

struct ebc_update {
    int32_t top, left, width, height; /* 物理屏坐标，先 y 后 x */
    int32_t waveform;                 /* 官方用到 1 2 3 4 5 11 12 13 255 */
    int32_t update_mode;              /* 0 局部，1 全刷 */
    int32_t marker;                   /* 每次递增，跳过 0 */
    int32_t temp;                     /* 0x1000；宽度小于半屏时官方用 40 */
    uint32_t flags;                   /* 待机图 0x21000，清屏 0x31000 */
    int32_t reserved;
};
_Static_assert(sizeof(struct ebc_update) == 40, "ebc_update must be 40 bytes");
