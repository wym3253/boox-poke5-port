#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# 把 BOOX 的 update.upx 解密成 OTA zip（AES-128-CFB）。
# 用法：decrypt_upx.sh <update.upx> <输出.zip> <key> <iv>
# key 和 iv 是十六进制，各机型不同，见 github.com/Hagb/decryptBooxUpdateUpx 的 BooxKeys.csv。
set -euo pipefail
dec() { openssl enc -d -aes-128-cfb -K "$1" -iv "$2"; }
magic=$(head -c 4096 "$1" | dec "$3" "$4" | head -c 4 | od -An -tx1 | tr -d ' \n')
[ "$magic" = 504b0304 ] || { echo "解密后不是 zip，key 或 iv 与机型不符" >&2; exit 1; }
dec "$3" "$4" < "$1" > "$2"
