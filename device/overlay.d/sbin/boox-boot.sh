#!/system/bin/sh
# SPDX-License-Identifier: Apache-2.0
# 用法：boox-boot.sh adb|root|log|rescue <MAGISKTMP>
M=$2/magisk
case $1 in
adb)
    # 新系统首次开机时屏幕可能没有画面，无法点授权，所以预先放好电脑的公钥
    K=/data/misc/adb/adb_keys
    mkdir -p /data/misc/adb
    key=$(cat "$2/boox-adbkey.pub")
    grep -qF "$key" $K 2>/dev/null || echo "$key" >> $K
    chown system:shell /data/misc/adb $K
    chmod 02750 /data/misc/adb
    chmod 0640 $K
    restorecon -R /data/misc/adb
    $M resetprop -n ro.adb.secure 0
    setprop persist.sys.usb.config adb
    setprop ctl.restart adbd
    ;;
root)
    settings put global adb_enabled 1
    $M --sqlite "REPLACE INTO settings (key,value) VALUES('root_access',3)"
    $M --sqlite "REPLACE INTO policies (uid,policy,until,logging,notification) VALUES(2000,2,0,1,0)"
    ;;
log)
    B=/dev/block/by-name
    # 放在 tmpfs 里，由 boox-log 转存
    ( while [ ! -e /dev/socket/logdr ]; do sleep 0.2; done
      exec timeout 600 logcat -b main,system,crash -v threadtime -r 11000 -n 1 -f "$2/logcat.txt" ) &
    exec "$2/boox-log" /dev/kmsg $B/logdump $B/misc "$2/logcat.txt"
    ;;
rescue)
    while [ "$(getprop sys.boot_completed)" != 1 ]; do
        read -r up _ < /proc/uptime
        [ "${up%.*}" -ge 900 ] && exec reboot edl
        sleep 10
    done
    ;;
esac
