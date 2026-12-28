# SPDX-License-Identifier: Apache-2.0
# 在新系统上以 root 运行：恢复 Magisk 运行文件并放好垫片模块，重启后生效。
# 先把 databin.tar（firmware/magisk/）、libbooxepdc.so 和 booxd（firmware/shim/）、整个 module/ 目录推到 $T
set -e
T=/data/local/tmp/bx
tar -C /data/adb -xf $T/databin.tar
chown -R 0:0 /data/adb/magisk; chmod -R 755 /data/adb/magisk
M=/data/adb/modules/boox_epdc
rm -rf $M; mkdir -p $M/system/vendor/lib64
cp -r $T/module/. $T/booxd $M/
cp $T/libbooxepdc.so $M/system/vendor/lib64/
chown -R 0:0 $M; chmod -R u=rwX,go=rX $M
chcon -R u:object_r:system_file:s0 $M
echo 0 > /data/adb/boox_boot_count
# 锁屏和状态栏的“双击休眠”：墨水屏反馈慢，连滑两下会被当成双击而熄屏
settings --lineage put system double_tap_sleep_gesture 0
# 锁屏防误触的滑动距离从 1.5 英寸降到 0.6 英寸，否则短滑解不了锁
device_config put systemui brightline_falsing_distance_vertical_fling_threshold_in 0.6
ls -laZ $M $M/system/vendor/lib64 /data/adb; sync
