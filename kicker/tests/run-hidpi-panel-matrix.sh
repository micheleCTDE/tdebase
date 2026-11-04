#!/bin/bash
# Copyright (C) 2026 Trinity Desktop Project
set -euo pipefail

if [ "$#" -ne 6 ]; then
    echo "Usage: $0 TQT_SOURCE TQT_BUILD TDELIBS_BUILD TDEBASE_BUILD STAGE_PREFIX OUTPUT" >&2
    exit 2
fi
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
for orientation in horizontal vertical; do
    for scale in disabled 1.0 1.25 1.5 1.75 2.0 optout; do
        "$test_dir/run-hidpi-panel-test.sh" "$1" "$2" "$3" "$4" "$5" "$6" \
            "$scale" "$orientation" custom 16 4 16 4 large
    done
done
echo "PASS: 14 private Kicker panel cases (Custom 16 px, both orientations, full scale matrix)."
