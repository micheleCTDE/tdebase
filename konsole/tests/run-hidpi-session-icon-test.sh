#!/bin/sh
# Copyright (C) 2026 Trinity Desktop Project
# This file is part of Konsole.
set -eu

test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
build_dir=${1:?Pass a private test output directory}
tqt_root=${TQT_BUILD_ROOT:?Set TQT_BUILD_ROOT to the experimental TQt build}
mkdir -p "$build_dir"
binary="$build_dir/hidpi_session_icon_test"

${CXX:-c++} -Wall -Wextra -I"$tqt_root/include" \
    "$test_dir/hidpi_session_icon_test.cpp" \
    -L"$tqt_root/lib" -Wl,-rpath,"$tqt_root/lib" -ltqt-mt -o "$binary"

resolved=$(LD_LIBRARY_PATH="$tqt_root/lib" ldd "$binary" |
    sed -n 's/.*libtqt-mt\.so[^ ]* => \([^ ]*\).*/\1/p')
case "$resolved" in
    "$tqt_root"/lib/libtqt-mt.so*) ;;
    *) echo "Test did not resolve experimental TQt: $resolved" >&2; exit 1 ;;
esac

run_case()
{
    scale=$1
    expected=$2
    disabled=$3
    isolation=$(mktemp -d "$build_dir/private.XXXXXX")
    chmod 700 "$isolation"
    mkdir -m 700 "$isolation/home" "$isolation/runtime" "$isolation/tmp"
    set -- env -i PATH=/usr/bin:/bin HOME="$isolation/home" \
        TMPDIR="$isolation/tmp" TDEHOME="$isolation/home/.tde" \
        TDETMP="$isolation/tmp" TDEVARTMP="$isolation/tmp" \
        XDG_RUNTIME_DIR="$isolation/runtime" ICEAUTHORITY="$isolation/iceauthority" \
        LD_LIBRARY_PATH="$tqt_root/lib"
    if [ -n "$scale" ]; then set -- "$@" "TQT_UI_SCALE=$scale"; fi
    if [ -n "$disabled" ]; then set -- "$@" TQT_UI_SCALE_DISABLE=1; fi
    "$@" dbus-run-session -- xvfb-run -a -s '-screen 0 800x600x24' \
        "$binary" "$expected" | tee "$isolation/result.log"
}

run_case '' 16 ''
run_case 1.0 16 ''
run_case 1.25 20 ''
run_case 1.5 24 ''
run_case 1.75 28 ''
run_case 2.0 32 ''
run_case 2.0 16 1
echo "Loaded TQt library: $resolved"
