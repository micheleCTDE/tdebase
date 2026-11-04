# Copyright (C) 2026 Trinity Desktop Project
from private_runner_guard import require_private_desktop
require_private_desktop()

import re
import sys

profile = sys.argv[1]
position = int(sys.argv[2])
expected_thickness = int(sys.argv[3]) if len(sys.argv) > 3 else None
screen_width = int(sys.argv[4]) if len(sys.argv) > 4 else 1280
screen_height = int(sys.argv[5]) if len(sys.argv) > 5 else 800
lines = open(profile + '/windows.txt').read().splitlines()
matches = []
for line in lines:
    if position in (2, 3):
        match = re.search(r'\b' + str(screen_width) + r'x(\d+)\+0\+0\s+\+0\+(\d+)\s*$', line)
    else:
        match = re.search(r'\b(\d+)x' + str(screen_height) + r'\+0\+0\s+\+(\d+)\+0\s*$', line)
    if match:
        if position in (2, 3):
            height, y = map(int, match.groups())
            if y + height >= screen_height and height > 1:
                matches.append((0, y, screen_width, height))
        else:
            width, x = map(int, match.groups())
            if x + width <= screen_width and width > 1:
                matches.append((x, 0, width, screen_height))
if not matches:
    raise SystemExit('FAIL could not identify full-width panel geometry: %r' % matches)
# X tree includes the outer panel window and its inset contents; the largest
# matching bounds are the panel's complete interactive window.
x, y, width, height = max(matches, key=lambda item: item[2] if position in (2, 3) else item[3])
if expected_thickness is not None:
    measured = height if position in (2, 3) else width
    if measured != expected_thickness:
        raise SystemExit('FAIL panel thickness=%d, expected=%d' %
                         (measured, expected_thickness))
open(profile + '/panel-geometry.txt', 'w').write('%d %d %d %d\n' % (x, y, width, height))
print('panel_geometry=x=%d y=%d width=%d height=%d' % (x, y, width, height))
