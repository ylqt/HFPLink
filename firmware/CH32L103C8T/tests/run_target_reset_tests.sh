#!/usr/bin/env bash
# Compile the production reset state machine against simulated GPIO and time.
set -eu
out=$(mktemp -d "${1:?pass a scratch directory}/target-reset.XXXXXX")
trap 'rm -rf "$out"' EXIT
cd "$(dirname "$0")/.."
export TMPDIR="$out"
cc -std=gnu11 -Wall -Wextra -Werror -DTARGET_RESET_HOST_TEST \
  -Itests -IUser tests/test_target_reset.c User/target_reset.c -o "$out/target-reset"
"$out/target-reset"
