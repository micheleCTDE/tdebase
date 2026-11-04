#!/bin/bash
# Copyright (C) 2026 Trinity Desktop Project
set -euo pipefail

if [ "$#" -ne 6 ]; then
    echo "Usage: $0 TQT_SOURCE TQT_BUILD TDELIBS_BUILD TDEBASE_BUILD STAGE_PREFIX OUTPUT" >&2
    exit 2
fi

test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
for custom_px in 17 21 22 23; do
    for orientation in horizontal vertical; do
        "$test_dir/run-hidpi-panel-test.sh" "$1" "$2" "$3" "$4" "$5" "$6" \
            1.5 "$orientation" custom "$custom_px" 4 16 4 large
    done
done

# With a single large window the preview icon is not hidden behind another
# fixture window, so this pair checks the positive paint path once the miniature
# has enough room for the scaled 32 px icon.
for orientation in horizontal vertical; do
    "$test_dir/run-hidpi-panel-test.sh" "$1" "$2" "$3" "$4" "$5" "$6" \
        2.0 "$orientation" custom 40 4 16 1 large
done

echo "PASS: 10 private Kicker custom-edge cases (17/21/22/23 px at 150%, plus 40 px at 200%, both orientations)."
