# Copyright (C) 2026 Trinity Desktop Project
from private_runner_guard import require_private_desktop
require_private_desktop()

import ctypes
import ctypes.util
import re
from collections import Counter
import subprocess
import sys
import time

profile = sys.argv[1]
expected_icon = int(sys.argv[2])
position = int(sys.argv[3])
vertical = position in (0, 1)
windows = open(profile + '/windows.txt').read().splitlines()
fixture_count = sum('HiDPI Task Test ' in line for line in windows)
target = None
for line in windows:
    if 'HiDPI Task Test 1' in line:
        target = int(line.split()[0], 16)
        break
if target is None:
    raise SystemExit('FAIL no first fixture window in X tree')

raw = profile + '/panel.rgb'
panel_x, panel_y, panel_width, panel_height = map(
    int, open(profile + '/panel-geometry.txt').read().split())
crop_x, crop_y = (panel_x, panel_y) if vertical else (0, panel_y)
crop_width, crop_height = ((min(panel_width, 120), 800) if vertical
                           else (1280, min(panel_height, 120)))
subprocess.run(['convert', profile + '/root.xwd', '-crop',
                '%dx%d+%d+%d' % (crop_width, crop_height, crop_x, crop_y),
                '-depth', '8', 'rgb:' + raw], check=True)
data = open(raw, 'rb').read()
if len(data) != crop_width * crop_height * 3:
    raise SystemExit('FAIL unexpected X11 panel capture size')
mask = bytearray(crop_width * crop_height)
for i in range(crop_width * crop_height):
    red, green, blue = data[i*3:i*3+3]
    mask[i] = red > 170 and green < 100 and blue < 100
seen = bytearray(crop_width * crop_height)
components = []
for start, is_red in enumerate(mask):
    if not is_red or seen[start]:
        continue
    pending = [start]
    seen[start] = 1
    xs, ys = [], []
    while pending:
        current = pending.pop()
        x, y = current % crop_width, current // crop_width
        xs.append(x)
        ys.append(y)
        for ny in range(max(0, y-1), min(crop_height, y+2)):
            for nx in range(max(0, x-1), min(crop_width, x+2)):
                neighbor = ny * crop_width + nx
                if mask[neighbor] and not seen[neighbor]:
                    seen[neighbor] = 1
                    pending.append(neighbor)
    box = (min(xs), min(ys), max(xs), max(ys))
    width, height = box[2] - box[0] + 1, box[3] - box[1] + 1
    if width >= 4 and height >= 4:
        components.append((box, len(xs)))
# MiniPager cells are measured from the real X child geometry. Exclude their
# red preview icons, then choose the first matching Taskbar icon.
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
                       cell_x >= panel_height + 20 and cell_x < 600)
    if in_panel and likely_cell:
        cell_boxes.append((cell_x, cell_y, cell_x + cell_w - 1,
                           cell_y + cell_h - 1))
if not cell_boxes:
    raise SystemExit('FAIL could not locate MiniPager preview cells')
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
pager_left = min(item[0] for item in cell_boxes)
pager_top = min(item[1] for item in cell_boxes)
pager_right = max(item[2] for item in cell_boxes)
pager_bottom = max(item[3] for item in cell_boxes)
task_components = []
for item in components:
    box = item[0]
    global_box = (box[0] + crop_x, box[1] + crop_y,
                  box[2] + crop_x, box[3] + crop_y)
    inside_pager = (global_box[0] >= pager_left and global_box[2] <= pager_right and
                    global_box[1] >= pager_top and global_box[3] <= pager_bottom)
    if not inside_pager:
        task_components.append(box)
if not task_components:
    raise SystemExit('FAIL no Taskbar icon outside measured MiniPager cells')
panel_content = max(1, (panel_width if vertical else panel_height) - 1)
# Allow the panel frame and the TQToolButton contents inset to consume pixels
# in a Custom 16 px panel, while still rejecting a clipped-to-a-sliver icon.
minimum_visible = max(1, min(expected_icon, panel_content) - 6)
task_components = [box for box in task_components
                   if box[2] - box[0] + 1 >= minimum_visible and
                   box[3] - box[1] + 1 >= minimum_visible]
if not task_components:
    raise SystemExit('FAIL Taskbar icon paint is smaller than the available button interior')
box = min(task_components, key=lambda item: (item[1], item[0]) if vertical
          else (item[0], item[1]))
width, height = box[2] - box[0] + 1, box[3] - box[1] + 1

lib_name = ctypes.util.find_library('Xtst')
if not lib_name:
    raise SystemExit('FAIL libXtst not available for isolated pointer input')
xtst = ctypes.CDLL(lib_name)
x11 = ctypes.CDLL(ctypes.util.find_library('X11'))
x11.XOpenDisplay.restype = ctypes.c_void_p
x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
display = x11.XOpenDisplay(None)
if not display:
    raise SystemExit('FAIL cannot open the private Xvfb display')
xtst.XTestFakeMotionEvent.argtypes = [ctypes.c_void_p, ctypes.c_int,
                                      ctypes.c_int, ctypes.c_int, ctypes.c_ulong]
xtst.XTestFakeButtonEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint,
                                      ctypes.c_int, ctypes.c_ulong]
x11.XFlush.argtypes = [ctypes.c_void_p]
x11.XCloseDisplay.argtypes = [ctypes.c_void_p]

def click(x, y):
    xtst.XTestFakeMotionEvent(display, -1, x, y, 0)
    xtst.XTestFakeButtonEvent(display, 1, 1, 0)
    xtst.XTestFakeButtonEvent(display, 1, 0, 0)
    x11.XFlush(display)
    time.sleep(0.35)

icon_x = crop_x + (box[0] + box[2]) // 2
icon_y = crop_y + (box[1] + box[3]) // 2
before = subprocess.check_output(['xprop', '-root', '_NET_ACTIVE_WINDOW'], text=True)
match = re.search(r'0x[0-9a-fA-F]+', before)
before_id = int(match.group(0), 16) if match else None
click(icon_x, icon_y)
active = subprocess.check_output(['xprop', '-root', '_NET_ACTIVE_WINDOW'], text=True)
match = re.search(r'0x[0-9a-fA-F]+', active)
active_id = int(match.group(0), 16) if match else None
task_action = 'activated'
if fixture_count == 1 and before_id == target and active_id != target:
    state = subprocess.check_output(['xprop', '-id', hex(target), 'WM_STATE'],
                                    text=True, stderr=subprocess.STDOUT)
    if 'Iconic' not in state:
        raise SystemExit('FAIL click on active single task neither activated nor minimized it')
    task_action = 'minimized_active_task'
elif active_id != target:
    raise SystemExit('FAIL task icon hit target %s; expected %s' %
                     (active_id, target))

number = subprocess.check_output(['xprop', '-root', '_NET_NUMBER_OF_DESKTOPS'], text=True)
match = re.search(r'=\s*(\d+)', number)
desktop_count = int(match.group(1)) if match else 0
if desktop_count not in (2, 4, 6, 8):
    raise SystemExit('FAIL unexpected private Twin desktop count: %s' % desktop_count)
# Find the second desktop's preview cell inside MiniPager. Its cell geometry
# changes when the panel thickness changes, so use the real X child windows.
cells = set((item[0], item[1], item[2] - item[0] + 1,
             item[3] - item[1] + 1) for item in cell_boxes)
if vertical:
    first_column_x = min(cell[0] for cell in cells)
    first_column = sorted(cell for cell in cells if cell[0] == first_column_x)
    if len(first_column) < 2:
        raise SystemExit('FAIL could not locate two vertical MiniPager cells: %r' % sorted(cells))
    second = first_column[1]
else:
    first_row_y = min(cell[1] for cell in cells)
    row_cells = [cell for cell in cells if cell[1] == first_row_y]
    narrowest = min(cell[2] for cell in row_cells)
    first_row = sorted(cell for cell in row_cells if cell[2] == narrowest)
    if len(first_row) < 2:
        raise SystemExit('FAIL could not locate two MiniPager cells: %r' % sorted(cells))
    second = first_row[1]
pager_x = second[0] + second[2] // 2
pager_y = second[1] + second[3] // 2
before_current = subprocess.check_output(['xprop', '-root', '_NET_CURRENT_DESKTOP'], text=True)
match = re.search(r'=\s*(\d+)', before_current)
before_desktop = int(match.group(1)) if match else None
click(pager_x, pager_y)
current = subprocess.check_output(['xprop', '-root', '_NET_CURRENT_DESKTOP'], text=True)
match = re.search(r'=\s*(\d+)', current)
current_desktop = int(match.group(1)) if match else None
x11.XCloseDisplay(display)
if current_desktop is None or current_desktop == before_desktop:
    raise SystemExit('FAIL MiniPager click did not change the current desktop: before=%s after=%s' %
                     (before_desktop, current_desktop))

with open(profile + '/interaction.txt', 'w') as out:
    out.write('task_icon_bbox_px=%d,%d-%d,%d size=%dx%d\n' %
              (box[0], box[1], box[2], box[3], width, height))
    out.write('task_icon_click=%d,%d action=%s target=0x%x before=%s after=%s\n' %
              (icon_x, icon_y, task_action, target,
               ('0x%x' % before_id) if before_id is not None else 'none',
               ('0x%x' % active_id) if active_id is not None else 'none'))
    out.write('minipager_click=%d,%d desktops=%d before=%d current_desktop=%d\n' %
              (pager_x, pager_y,
               desktop_count, before_desktop, current_desktop))
print(open(profile + '/interaction.txt').read(), end='')
