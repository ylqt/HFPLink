#!/usr/bin/env bash
# Linux/WSL: all tests run on host models, without accessing a physical device.
set -euo pipefail
scratch=$(realpath "${1:-${TMPDIR:-/tmp}}")
cd "$(dirname "$0")/.."
for suite in drop target_reset upgrade; do
    bash "tests/run_${suite}_tests.sh" "$scratch"
done
out=$(mktemp -d "$scratch/diag.XXXXXX")
trap 'rm -rf "$out"' EXIT
export TMPDIR="$out"
cc -std=gnu11 -O2 -x c -DMCU_L103C8T6 -DENABLE_BOOTLOADER=1 -DENABLE_EP5_NOR_DIAG=1 \
   -IUser -ffunction-sections -Wl,--gc-sections tools/tests/spi_diag_harness.c.inc \
   User/nor_rmw.c User/crc32.c -o "$out/diag"
"$out/diag"
python3 -B tools/test_spi_diag.py
