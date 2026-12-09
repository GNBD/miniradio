#!/bin/sh
# SPDX-License-Identifier: MIT
# Host build of the decoder chain and its loopback tests.
#
#   ./v2/test/host/build.sh && ./v2/test/host/run
#
# Uses the C compiler named by $CC (default: cc).  The workspace image ships
# zig, so the script falls back to `zig cc` when plain cc is missing.
set -e
cd "$(dirname "$0")"
mkdir -p out

if [ -z "$CC" ]; then
    if command -v cc >/dev/null 2>&1; then
        CC=cc
    elif command -v zig >/dev/null 2>&1; then
        CC="zig cc"
    elif [ -x /workspace/tools/zig/zig ]; then
        CC="/workspace/tools/zig/zig cc"
    else
        echo "no C compiler found" >&2
        exit 1
    fi
fi

DSP=../../main/dsp
CFLAGS="-D_GNU_SOURCE -D_GNU_SOURCE -O2 -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function"
INC="-DDSP_ENABLE_ENCODE -I$DSP -I$DSP/ft8lib -I$DSP/kissfft"

set -- \
    "$DSP"/*.c \
    "$DSP"/ft8lib/*.c \
    "$DSP"/kissfft/*.c \
    wav.c test_decoders.c

$CC $CFLAGS $INC -o run "$@" -lm
echo "built test/host/run"
