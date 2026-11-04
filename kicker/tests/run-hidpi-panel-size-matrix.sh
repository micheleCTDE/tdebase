#!/bin/bash
# Copyright (C) 2026 Trinity Desktop Project
set -euo pipefail

if [ "$#" -ne 6 ]; then
    echo "Usage: $0 TQT_SOURCE TQT_BUILD TDELIBS_BUILD TDEBASE_BUILD STAGE_PREFIX OUTPUT" >&2
    exit 2
fi
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
for orientation in horizontal vertical; do
    for scale in 1.0 2.0; do
        for size in tiny small normal large; do
            "$test_dir/run-hidpi-panel-test.sh" "$1" "$2" "$3" "$4" "$5" "$6" \
                "$scale" "$orientation" "$size" 16 4 16 1 normal
        done
    done
done
echo "PASS: 16 private Kicker preset cases (four sizes, both orientations, 100% and 200%)."
