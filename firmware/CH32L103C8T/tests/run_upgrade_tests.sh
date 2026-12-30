#!/usr/bin/env bash
# Native Linux/WSL; all intermediate files stay in the supplied scratch directory.
set -eu
out=$(mktemp -d "${1:?pass a scratch directory}/upgrade.XXXXXX")
trap 'rm -rf "$out"' EXIT
export TMPDIR="$out"
cd "$(dirname "$0")/.."
# Stage quoted ch32v20x.h translation units so they use the SDK mock.
cp User/{update,boot_main}.c "$out/"
cc -std=gnu11 -O2 -DHOST_TEST -DMCU_L103 -DENABLE_BOOTLOADER=1 -DBOOTLOADER \
   -DFLASH_BASE=0x08000000u -I"$out" -Itests/mocks -IUser -ITusb \
   tests/test_upgrade_device.c "$out/update.c" User/{usb_descriptors,crc32}.c -o "$out/device"
"$out/device"
cc -std=gnu11 -O2 -DMCU_L103 -DENABLE_BOOTLOADER=1 -IUser -ITusb \
   tests/test_upgrade_app.c User/usb_vendor.c -o "$out/app_vendor"
"$out/app_vendor"
cc -std=gnu11 -O2 -Wall -Wextra -DMCU_L103 -DENABLE_BOOTLOADER=1 \
   -IUser -ITusb tests/test_reset_vendor.c -o "$out/reset_vendor"
"$out/reset_vendor"
python3 -B tests/test_upgrade_host.py
cc -std=gnu11 -O2 -Wall -Wextra -DMCU_L103 -DENABLE_BOOTLOADER=1 -IUser -ITusb \
   tests/test_dap_jtag.c User/dap.c -o "$out/dap_jtag"
"$out/dap_jtag"
