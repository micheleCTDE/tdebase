#!/bin/bash
# Copyright (C) 2026 Trinity Desktop Project
# This file is part of Konsole.
set -eu

test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
build_dir=${1:?Pass a private test output directory}
tqt_root=${TQT_BUILD_ROOT:?Set TQT_BUILD_ROOT to the experimental TQt build}
tqt_source=${TQT_SOURCE_ROOT:-${TQT_BUILD_ROOT:-${tqt_root}}}
private_desktop=${TDE_HIDPI_PRIVATE_DESKTOP:-}
if [ -z "$private_desktop" ]; then
    [ -n "$tqt_source" ] || { echo "Set TQT_SOURCE_ROOT or TQT_BUILD_ROOT" >&2; exit 2; }
    private_desktop=$("$tqt_source/tests/auto/hidpi/resolve-private-desktop.sh" "$tqt_source")
fi
[ -x "$private_desktop" ] || { echo "private desktop runner is not executable: $private_desktop" >&2; exit 2; }

mkdir -p "$build_dir"
binary="$build_dir/hidpi_session_icon_test"

env -i PATH=/usr/bin:/bin ${CXX:-c++} -Wall -Wextra -I"$tqt_root/include" \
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
    pd=("$private_desktop"
        --run-dir "$build_dir" --screen 800x600x24 --session-root "$isolation"
        --env "LD_LIBRARY_PATH=$tqt_root/lib")
    if [ -n "$scale" ]; then pd+=(--env "TQT_UI_SCALE=$scale"); fi
    if [ -n "$disabled" ]; then pd+=(--env TQT_UI_SCALE_DISABLE=1); fi
    "${pd[@]}" -- "$binary" "$expected" | tee "$isolation/result.log"

}

run_case '' 16 ''
run_case 1.0 16 ''
run_case 1.25 20 ''
run_case 1.5 24 ''
run_case 1.75 28 ''
run_case 2.0 32 ''
run_case 2.0 16 1
echo "Loaded TQt library: $resolved"
