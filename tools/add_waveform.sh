#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# 把面板波形写进 GSI 镜像的 /waveform/（在 Linux 或 WSL 里运行，需要 e2fsprogs）
# 用法：add_waveform.sh <gsi.img> <eink_waveform.wbf>
set -e
export PATH=$PATH:/sbin:/usr/sbin
debugfs -w -f - "$1" <<EOF
mkdir /waveform
write $2 /waveform/eink_waveform.wbf
sif /waveform mode 040755
sif /waveform uid 0
sif /waveform gid 0
sif /waveform/eink_waveform.wbf mode 0100644
sif /waveform/eink_waveform.wbf uid 0
sif /waveform/eink_waveform.wbf gid 0
ea_set /waveform security.selinux u:object_r:rootfs:s0\000
ea_set /waveform/eink_waveform.wbf security.selinux u:object_r:rootfs:s0\000
EOF
e2fsck -fn "$1"
debugfs -R "cat /waveform/eink_waveform.wbf" "$1" 2>/dev/null | cmp - "$2"
debugfs -R "ls -l /waveform" "$1" 2>/dev/null
debugfs -R "ea_get /waveform/eink_waveform.wbf security.selinux" "$1" 2>/dev/null
echo OK
