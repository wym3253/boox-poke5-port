#!/system/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Magisk 用它自带的 busybox sh 运行，工作目录是模块目录
M=${0%/*}

# 前光和触摸，见 booxd.c。正常情况下不会退出
chmod 755 $M/booxd    # Magisk 安装模块时会去掉执行权限
(
    while true; do
        $M/booxd 2>> /data/adb/boox_guard.log
        echo "$(date) booxd exited" >> /data/adb/boox_guard.log
        sleep 5
    done
) &

# 强制 GPU 合成成一张整屏画面。SurfaceFlinger 重启后会丢失该设置，换了进程就重设
if [ "$(getprop boox.shim)" = 1 ]; then
    (
        while true; do
            p=$(pidof surfaceflinger)
            if service call SurfaceFlinger 1008 i32 1 2>&1 | grep -q 'Parcel(NULL)'; then
                while [ -n "$p" ] && [ -d "/proc/$p" ]; do sleep 5; done
            fi
            sleep 1
        done
    ) &
fi

until [ "$(getprop sys.boot_completed)" = 1 ]; do sleep 2; done

# 动画帧在局部刷新下会留残影
for k in window_animation_scale transition_animation_scale animator_duration_scale; do
    settings put global $k 0
done
# 性能跟踪服务用不上，它的采集端每 30 秒重连一次
setprop persist.traced.enable 0

sleep 20
echo 0 > /data/adb/boox_boot_count
# 开机日志会拦截“重启到恢复模式”并改去 EDL。系统已正常启动，留着它会让恢复出厂失效
setprop ctl.stop boox_log
