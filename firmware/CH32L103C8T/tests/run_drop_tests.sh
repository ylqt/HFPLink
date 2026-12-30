#!/usr/bin/env bash
# Native Linux/WSL, with mocked NOR and the App's real MSC callbacks.
set -eu
out=$(mktemp -d "${1:?pass a scratch directory}/drop.XXXXXX")
trap 'rm -rf "$out"' EXIT
export TMPDIR="$out"
cd "$(dirname "$0")/.."
{
    printf '#include "project.h"\n#include "tusb.h"\n#include <string.h>\n'
    sed -n '/^void tud_msc_inquiry_cb(/,/^\/\*.*DBG_UART/{ /^\/\*.*DBG_UART/!p; }' User/main.c
} > "$out/msc_callbacks.c"
cc -std=gnu11 -O2 -DMCU_L103C8T6 -DENABLE_BOOTLOADER=1 -DENABLE_EP5_NOR_DIAG=1 \
    -IUser -ITusb -x c tools/tests/lazy_mount.c.inc "$out/msc_callbacks.c" \
    User/disk.c User/crc32.c User/nor_rmw.c -o "$out/drop"
"$out/drop"
