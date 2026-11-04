# Copyright (C) 2026 Trinity Desktop Project
from private_runner_guard import require_private_desktop
require_private_desktop()

import os
import subprocess
import sys

profile = sys.argv[1]
root = os.fsencode(sys.argv[2] if len(sys.argv) > 2 else sys.argv[1])
icon_data = []
try:
    lines = open(profile + '/windows.txt').read().splitlines()
    for line in lines:
        if 'HiDPI Task Test' in line:
            window = line.split()[0]
            result = subprocess.run(['xprop', '-id', window, '_NET_WM_ICON', 'WM_HINTS'],
                                   check=False, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   text=True)
            icon_data.append(result.stdout)
    fixture_count = sum('HiDPI Task Test ' in line for line in lines)
    open(profile + '/fixture-count.txt', 'w').write(
        'fixture_windows=%d\n' % fixture_count)
except OSError:
    pass
open(profile + '/client-icons.txt', 'w').write('\n'.join(icon_data))
out = []
for pid in os.listdir('/proc'):
    if not pid.isdigit():
        continue
    try:
        if root not in open('/proc/' + pid + '/environ', 'rb').read():
            continue
        comm = open('/proc/' + pid + '/comm').read().strip()
        maps = open('/proc/' + pid + '/maps').read().splitlines()
        relevant = [line.rsplit(None, 1)[-1] for line in maps
                    if any(x in line for x in ('libtqt-mt.so', 'libtdecore.so',
                                                 'libtdeui.so',
                                                 'libtaskbar.so', 'libtaskmanager.so',
                                                 'libkickermain.so', 'taskbar_panelapplet.so',
                                                 'minipager_panelapplet.so',
                                                 'systemtray_panelapplet.so',
                                                 'twin_plastik.so',
                                                 'libtdeinit_kicker.so', 'libtdeinit_twin.so'))]
        if relevant:
            out.append('PID ' + pid + ' ' + comm)
            out.extend('  ' + path for path in sorted(set(relevant)))
    except OSError:
        pass
open(profile + '/loaded-maps.txt', 'w').write('\n'.join(out) + '\n')
