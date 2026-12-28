#!/system/bin/sh
# SPDX-License-Identifier: Apache-2.0
# 在合成服务启动前运行，用带垫片的 boox_composer（定义在 boot 的 boox.rc）代替官方服务。
C=/data/adb/boox_boot_count
n=$(cat $C 2>/dev/null); n=$(( ${n:-0} + 1 ))
echo $n > $C

# 内核崩溃后自动重启，而不是停在高通转储模式
echo 0 > /sys/module/msm_poweroff/parameters/download_mode
echo 10 > /proc/sys/kernel/panic
if ls /sys/fs/pstore/dmesg-ramoops-* >/dev/null 2>&1; then
    D=/data/adb/boox_crash; mkdir -p $D
    cp /sys/fs/pstore/dmesg-ramoops-* $D/
fi

# 连续两次没能正常运行满 20 秒（计数由 service.sh 清零），这次就不启用垫片
if [ $n -ge 3 ]; then
    echo "$(date) shim skipped after $((n - 1)) bad boots" >> /data/adb/boox_guard.log
    echo 0 > $C
    exit 0
fi

L=${0%/*}/system/vendor/lib64/libbooxepdc.so
STOCK=vendor.qti.hardware.display.composer
# Magisk 默认的 system_file 标签不允许合成服务读取，链接器会报错退出并反复重启
chcon u:object_r:same_process_hal_file:s0 $L
# noatsecure：否则 init 启动服务时链接器会忽略 LD_PRELOAD；另一条用于读取 persist.vendor.boox.*
magiskpolicy --live "allow init hal_graphics_composer_default process noatsecure" \
    "allow hal_graphics_composer_default vendor_default_prop file { read open getattr map }"
# 只留一个硬件图层：驱动把任何画面都当整屏读取，窄图层会让内核崩溃
resetprop -n vendor.display.primary_mixer_stages 1
resetprop -n boox.shim 1

# 必须在官方服务启动之前就停用它。先启动再杀掉换人，内核会在新进程接管屏幕时卡死
setprop ctl.stop $STOCK
(
    # 模块文件在所有 post-fs-data 脚本跑完后才挂载
    i=0
    while [ ! -e /vendor/lib64/libbooxepdc.so ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    [ $i -lt 100 ] && setprop ctl.start boox_composer
    # 起不来就退回官方服务
    i=0
    while [ $i -lt 50 ]; do
        sleep 0.2; i=$((i + 1))
        case $(getprop init.svc.boox_composer) in
            running) continue ;;
            "") [ $i -lt 25 ] && continue ;;    # init 可能还没处理到启动请求
        esac
        setprop ctl.stop boox_composer
        resetprop -n boox.shim 0
        setprop ctl.start $STOCK
        echo "$(date) boox_composer failed, stock composer started" >> /data/adb/boox_guard.log
        break
    done
) >/dev/null 2>&1 &
