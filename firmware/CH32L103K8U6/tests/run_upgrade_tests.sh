#!/usr/bin/env bash
# Native Linux/WSL; all intermediate files stay in the supplied scratch directory.
set -eu
out=$(mktemp -d "${1:?pass a scratch directory}/upgrade.XXXXXX")
trap 'rm -rf "$out"' EXIT
export TMPDIR="$out"
cd "$(dirname "$0")/.."
flags=(-std=gnu11 -O2 -DMCU_L103K8U6 -DENABLE_BOOTLOADER=1 -IUser -ITusb)
cc "${flags[@]}" -DHOST_TEST -DBOOTLOADER -DFLASH_BASE=0x08000000u -Itests/mocks \
   tests/test_upgrade_device.c User/{update,usb_descriptors,crc32}.c -o "$out/device"
"$out/device"
cc "${flags[@]}" \
   tests/test_upgrade_app.c User/usb_vendor.c -o "$out/app_vendor"
"$out/app_vendor"
cc "${flags[@]}" -Wall -Wextra tests/test_reset_vendor.c -o "$out/reset_vendor"
"$out/reset_vendor"
python3 -B tests/test_upgrade_host.py
cc "${flags[@]}" -Wall -Wextra \
   tests/test_dap_jtag.c User/dap.c -o "$out/dap_jtag"
"$out/dap_jtag"
