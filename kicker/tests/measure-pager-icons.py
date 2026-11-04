# Copyright (C) 2026 Trinity Desktop Project
from private_runner_guard import require_private_desktop
require_private_desktop()

import subprocess
import sys
import re
from collections import Counter

profile = sys.argv[1]
scale = sys.argv[2]
position = int(sys.argv[3])
vertical = position in (0, 1)
if scale not in ('disabled', '1.0', '1.25', '1.5', '1.75', '2.0', 'optout'):
    raise SystemExit('unsupported scale: ' + scale)
raw = profile + '/pager.rgb'
panel_x, panel_y, panel_width, panel_height = map(
    int, open(profile + '/panel-geometry.txt').read().split())
scale_factor = {'disabled': 1.0, '1.0': 1.0, '1.25': 1.25,
                '1.5': 1.5, '1.75': 1.75, '2.0': 2.0,
                'optout': 1.0}[scale]
expected_icon = int(16 * scale_factor)
# Require the icon only when an actual MiniPager cell can contain its scaled
# target. This also checks the auto-row layout without guessing its threshold.
crop_x, crop_y = (panel_x, 0) if vertical else (0, panel_y)
width, height = ((min(panel_width, 120), 800) if vertical
                 else (310, min(panel_height, 120)))
subprocess.run(['convert', profile + '/root.xwd', '-crop',
                '%dx%d+%d+%d' % (width, height, crop_x, crop_y),
                '-depth', '8', 'rgb:' + raw], check=True)
pixels = open(raw, 'rb').read()
cell_boxes = []
for line in open(profile + '/windows.txt'):
    match = re.search(r'\b(\d+)x(\d+)\+\d+\+\d+\s+\+(\d+)\+(\d+)\s*$', line)
    if not match:
        continue
    cell_w, cell_h, cell_x, cell_y = map(int, match.groups())
    if vertical:
        in_panel = panel_x <= cell_x < panel_x + panel_width
        likely_cell = (panel_width * 4 // 10 <= cell_w <= panel_width and
                       panel_width * 3 // 10 <= cell_h <= panel_width and
                       cell_y >= panel_y + panel_width * 2 // 3)
    else:
        in_panel = panel_y <= cell_y < panel_y + panel_height
        likely_cell = (panel_height * 2 // 5 <= cell_h <= panel_height and
                       panel_height * 55 // 100 <= cell_w <= panel_height * 17 // 10 and
                       panel_height + 20 <= cell_x < 600)
    if in_panel and likely_cell:
        cell_boxes.append((cell_x, cell_y, cell_x + cell_w - 1,
                           cell_y + cell_h - 1))
if not cell_boxes:
    raise SystemExit('FAIL could not locate MiniPager cells from X window geometry')
if vertical:
    intervals = sorted(set((box[1], box[3]) for box in cell_boxes))
    clusters, cluster = [], []
    for interval in intervals:
        if cluster and interval[0] - (cluster[-1][1] + 1) > 3:
            clusters.append(cluster)
            cluster = []
        cluster.append(interval)
    if cluster:
        clusters.append(cluster)
    first_cluster = min(clusters, key=lambda items: items[0][0])
    cluster_top, cluster_bottom = first_cluster[0][0], first_cluster[-1][1]
    cell_boxes = [box for box in cell_boxes
                  if box[1] >= cluster_top and box[3] <= cluster_bottom]
cell_sizes = Counter((box[2] - box[0] + 1, box[3] - box[1] + 1)
                     for box in set(cell_boxes))
unique_cells = set(cell_boxes)
cell_groups = [[box for box in unique_cells
                if abs((box[2] - box[0] + 1) - width) <= 1 and
                   abs((box[3] - box[1] + 1) - height) <= 1]
               for width, height in cell_sizes]
cell_boxes = max(cell_groups, key=len)
if vertical:
    ordered = sorted(cell_boxes, key=lambda box: box[1])
    clusters, cluster = [], []
    for box in ordered:
        if cluster and box[1] - (cluster[-1][3] + 1) > 3:
            clusters.append(cluster)
            cluster = []
        cluster.append(box)
    if cluster:
        clusters.append(cluster)
    cell_boxes = max(clusters, key=len)
cell_width = min(box[2] - box[0] + 1 for box in cell_boxes)
smallest_cells = [box for box in cell_boxes
                  if box[2] - box[0] + 1 == cell_width]
cell_height = min(box[3] - box[1] + 1 for box in smallest_cells)
# The painted icon belongs to each scaled window rectangle, not to the full
# desktop cell. The fixture window is 1200x748 on a 1280x800 virtual desktop;
# use that exact ratio when deciding whether a 16 px source icon can fit.
preview_width = cell_width * 1200 // 1280
preview_height = cell_height * 748 // 800
expected = (expected_icon if preview_width >= expected_icon and
            preview_height >= expected_icon else None)
pager_left = min(box[0] for box in cell_boxes) - crop_x
pager_right = max(box[2] for box in cell_boxes) - crop_x
pager_top = min(box[1] for box in cell_boxes) - crop_y
pager_bottom = max(box[3] for box in cell_boxes) - crop_y
mask = bytearray(width * height)
for i in range(width * height):
    red, green, blue = pixels[i*3:i*3+3]
    mask[i] = red > 170 and green < 100 and blue < 100
seen = bytearray(width * height)
components = []
for start, is_red in enumerate(mask):
    if not is_red or seen[start]:
        continue
    pending = [start]
    seen[start] = 1
    xs, ys = [], []
    while pending:
        current = pending.pop()
        x, y = current % width, current // width
        xs.append(x)
        ys.append(y)
        for ny in range(max(0, y-1), min(height, y+2)):
            for nx in range(max(0, x-1), min(width, x+2)):
                neighbor = ny * width + nx
                if mask[neighbor] and not seen[neighbor]:
                    seen[neighbor] = 1
                    pending.append(neighbor)
    box = (min(xs), min(ys), max(xs), max(ys))
    if (box[0] >= pager_left and box[2] <= pager_right and
            box[1] >= pager_top and box[3] <= pager_bottom):
        components.append((len(xs), box))
if not components:
    if expected is not None:
        raise SystemExit('FAIL expected a %d px MiniPager icon at %s' %
                         (expected, scale))
    print('pager_red_components=none (window preview=%dx%d cannot hold %d px icon)' %
          (preview_width, preview_height, expected_icon))
else:
    if expected is None:
        raise SystemExit('FAIL MiniPager drew an icon where the %dx%d window preview cannot hold %d px' %
                         (preview_width, preview_height, expected_icon))
    matching = [item for item in components
                if item[1][2]-item[1][0]+1 == expected and
                   item[1][3]-item[1][1]+1 == expected]
    if not matching:
        raise SystemExit('FAIL no %d px MiniPager icon at %s: %r' %
                         (expected, scale, components))
    for size, box in sorted(components, reverse=True):
        print('pager_red_component=%d,%d-%d,%d pixel_count=%d size=%dx%d' %
              (box[0], box[1], box[2], box[3], size,
               box[2]-box[0]+1, box[3]-box[1]+1))
