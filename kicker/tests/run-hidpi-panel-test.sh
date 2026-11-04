#!/bin/bash
# Copyright (C) 2026 Trinity Desktop Project
set -euo pipefail

if [ "$#" -lt 6 ]; then
    echo "Usage: $0 TQT_SOURCE TQT_BUILD TDELIBS_BUILD TDEBASE_BUILD STAGE_PREFIX OUTPUT [scale] [orientation] [size] [custom-px] [desktops] [icon-px] [windows] [normal|large]" >&2
    exit 2
fi
tqt_source=$(realpath -e "$1")
tqt_build=$(realpath -e "$2")
tdelibs_build=$(realpath -e "$3")
tdebase_build=$(realpath -e "$4")
prefix=$(realpath -e "$5")
decoration=$(realpath -e "${TDE_HIDPI_TWIN_DECORATION_MODULE:?Set to the private-build twin_plastik.so}")
output=$(realpath -m "$6")
scale=${7:-1.0}
orientation=${8:-horizontal}
size_name=${9:-custom}
custom_px=${10:-16}
desktops=${11:-4}
icon_px=${12:-16}
window_count=${13:-4}
window_mode=${14:-large}
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
private_desktop=${TDE_HIDPI_PRIVATE_DESKTOP:-$tqt_source/tests/auto/hidpi/run-private-desktop}

for path in "$tqt_build/lib/libtqt-mt.so.3" \
    "$tdelibs_build/tdecore/libtdecore.so" "$tdelibs_build/tdeui/libtdeui.so" \
    "$tdebase_build/kicker/kicker/libtdeinit_kicker.so" \
    "$prefix/bin/tdeinit" "$prefix/bin/lnusertemp" \
    "$prefix/lib/trinity/plugins/styles/plastik.so" \
    "$prefix/lib/trinity/taskbar_panelapplet.so" \
    "$prefix/lib/trinity/minipager_panelapplet.so"; do
    [ -e "$path" ] || { echo "Required experimental artifact is missing: $path" >&2; exit 2; }
done
[ "$(basename "$decoration")" = twin_plastik.so ] || {
    echo "Expected the built twin_plastik.so module, got: $decoration" >&2; exit 2;
}
[ -x "$private_desktop" ] || { echo "Private desktop wrapper is missing: $private_desktop" >&2; exit 2; }
case "$scale" in disabled|1.0|1.25|1.5|1.75|2.0|optout) ;; *) echo "Unsupported scale: $scale" >&2; exit 2 ;; esac
case "$orientation" in horizontal) position=3; screen=1280x800x24; screen_width=1280; screen_height=800 ;; vertical) position=0; screen=1280x800x24; screen_width=1280; screen_height=800 ;; *) echo "Unsupported orientation: $orientation" >&2; exit 2 ;; esac
case "$size_name" in
    tiny) panel_size=0; logical_px=24 ;;
    small) panel_size=1; logical_px=30 ;;
    normal) panel_size=2; logical_px=46 ;;
    large) panel_size=3; logical_px=58 ;;
    custom) panel_size=4; logical_px=$custom_px ;;
    *) echo "Unsupported panel size: $size_name" >&2; exit 2 ;;
esac
if [[ ! "$custom_px" =~ ^[1-9][0-9]{0,2}$ ]] || (( custom_px < 16 || custom_px > 256 )); then
    echo "Custom panel thickness must be an integer from 16 through 256 px" >&2
    exit 2
fi
case "$desktops" in 2|4|6|8) ;; *) echo "Desktop count must be 2, 4, 6 or 8" >&2; exit 2 ;; esac
case "$icon_px" in 16|24|32) ;; *) echo "Icon size must be 16, 24 or 32" >&2; exit 2 ;; esac
case "$window_count" in 1|2|4|8) ;; *) echo "Window count must be 1, 2, 4 or 8" >&2; exit 2 ;; esac
case "$window_mode" in normal|large) ;; *) echo "Window mode must be normal or large" >&2; exit 2 ;; esac

case "$scale" in
    disabled|optout|1.0) factor_n=1; factor_d=1 ;;
    1.25) factor_n=5; factor_d=4 ;;
    1.5) factor_n=3; factor_d=2 ;;
    1.75) factor_n=7; factor_d=4 ;;
    2.0) factor_n=2; factor_d=1 ;;
esac
if [ "$scale" = optout ]; then factor_n=1; factor_d=1; fi
scaled_px=$(((logical_px * factor_n * 2 / factor_d + 1) / 2))
if [ "$panel_size" -eq 4 ]; then
    panel_inner=$logical_px
else
    panel_inner=$scaled_px
fi
expected_thickness=$((panel_inner + 1))
expected_icon=$(((icon_px * factor_n * 2 / factor_d + 1) / 2))
if [ "$scale" = optout ]; then expected_icon=$icon_px; fi
if [ "$expected_icon" -gt "$panel_inner" ]; then expected_icon=$panel_inner; fi

mkdir -p "$output"
output=$(realpath -e "$output")
case_dir="$output/kicker-${orientation}-${size_name}-${custom_px}-${scale}-d${desktops}-i${icon_px}-w${window_count}-${window_mode}"
mkdir -m 700 "$case_dir" || { echo "Refusing to overwrite existing case: $case_dir" >&2; exit 2; }
plugin_overlay="$case_dir/plugin-overlay"
mkdir -p "$plugin_overlay/lib/trinity" "$plugin_overlay/share/apps/kicker/extensions"
cp -- "$decoration" "$plugin_overlay/lib/trinity/twin_plastik.so"
cp -- "$test_dir/../kicker/core/childpanelextension.desktop" \
    "$plugin_overlay/share/apps/kicker/extensions/childpanelextension.desktop"
for dir in home home/.config home/.cache home/.local home/.local/share runtime tdehome var tde-tmp tmp xdg-config xdg-data; do
    mkdir -m 700 -p "$case_dir/$dir"
done
mkdir -p "$case_dir/tdehome/share/config"

cat > "$case_dir/tdehome/share/config/kdeglobals" <<'EOF'
[General]
widgetStyle=Plastik
EOF
cat > "$case_dir/tdehome/share/config/kcmhidpi" <<EOF
[General]
Scale=$scale
EOF
cat > "$case_dir/tdehome/share/config/twinrc" <<EOF
[Desktops]
Number=$desktops
[Style]
PluginLib=$plugin_overlay/lib/trinity/twin_plastik.so
EOF
cat > "$case_dir/tdehome/share/config/kickerrc" <<EOF
[General]
Applets2=KMenuButton_1,Applet_1,Applet_2,Applet_3,Applet_4
IExist=true
Size=$panel_size
CustomSize=$custom_px
Position=$position
[Applet_1]
ConfigFile[\$e]=minipager_panelapplet_hidpi_test_rc
DesktopFile[\$e]=minipagerapplet.desktop
FreeSpace2=0.09
WidthForHeightHint=57
[Applet_2]
ConfigFile[\$e]=taskbar_panelapplet_hidpi_test_rc
DesktopFile[\$e]=taskbarapplet.desktop
FreeSpace2=0.09
WidthForHeightHint=87
[Applet_3]
ConfigFile[\$e]=systemtray_panelappletrc
DesktopFile[\$e]=systemtrayapplet.desktop
FreeSpace2=1
WidthForHeightHint=13
[Applet_4]
ConfigFile[\$e]=clock_panelapplet_hidpi_test_rc
DesktopFile[\$e]=clockapplet.desktop
FreeSpace2=1
WidthForHeightHint=107
[KMenuButton_1]
FreeSpace2=0
EOF
cat > "$case_dir/tdehome/share/config/minipager_panelapplet_hidpi_test_rc" <<'EOF'
[General]
Preview=true
Icons=true
LabelType=LabelNumber
BackgroundType=BgPlain
EOF
cat > "$case_dir/tdehome/share/config/ktaskbarrc" <<EOF
[General]
DisplayIconsNText=DisplayIconsAndText
GroupTasks=GroupNever
ShowAllWindows=true
[Appearance]
IconSize=$icon_px
EOF

runtime_dirs=(
    "$tdebase_build/twin" "$tdebase_build/twin/lib"
    "$tdebase_build/kicker/kicker" "$tdebase_build/kicker/taskbar"
    "$tdebase_build/kicker/taskmanager" "$tdebase_build/kicker/libkicker"
    "$tdebase_build/libkonq" "$tdelibs_build/tdeui" "$tdelibs_build/tdecore"
    "$tdelibs_build/tdefx" "$tqt_build/lib" "$prefix/lib")
ld_library_path=$(IFS=:; echo "${runtime_dirs[*]}")
for dir in "${runtime_dirs[@]}"; do [ -d "$dir" ] || { echo "Runtime directory is missing: $dir" >&2; exit 2; }; done

build_case="$output/.fixture-build"
mkdir -m 700 -p "$build_case"
compile_session=$(mktemp -d /tmp/tde-hidpi-kicker-build.XXXXXX)
trap 'rm -rf -- "$compile_session"' EXIT HUP INT TERM
"$private_desktop" --run-dir "$output" --session-root "$compile_session" \
    --env "LD_LIBRARY_PATH=$ld_library_path" \
    -- "${CXX:-c++}" -Wall -Wextra -I"$tqt_build/include" \
    "$test_dir/hidpi-panel-client.cpp" -L"$tqt_build/lib" \
    -Wl,-rpath,"$tqt_build/lib" -ltqt-mt -lX11 -o "$build_case/hidpi-panel-client"
# TDE creates Unix-domain socket names below TDETMP. Keep runtime state under a
# short, unique directory to stay within sockaddr_un.sun_path on Linux; retain
# all test evidence separately in the factor/orientation-named case directory.
session_root=$(mktemp -d /tmp/tde-hidpi-kicker.XXXXXX)
mkdir -p "$session_root/tdehome/share/config"
trap 'rm -rf -- "$compile_session" "$session_root"' EXIT HUP INT TERM
cp "$case_dir/tdehome/share/config/"* "$session_root/tdehome/share/config/"

private_args=("$private_desktop" --run-dir "$output" --session-root "$session_root" --screen "$screen" \
    --env "LD_LIBRARY_PATH=$ld_library_path" \
    --env "TDEDIR=$prefix" --env "TDEDIRS=$plugin_overlay:$prefix" \
    --env "TQT_PLUGIN_PATH=$prefix/lib/plugins:$prefix/lib/trinity/plugins" \
    --env "TDE_HIDPI_STYLE_PLUGIN_PATH=$prefix/lib/trinity/plugins/styles" \
    --env "TDE_HIDPI_EXPECT_STYLE_PLUGIN=$prefix/lib/trinity/plugins/styles/plastik.so")
case "$scale" in
    disabled) ;;
    optout) private_args+=(--env TQT_UI_SCALE=2.0 --env TQT_UI_SCALE_DISABLE=1) ;;
    *) private_args+=(--env "TQT_UI_SCALE=$scale") ;;
esac
private_args+=(-- bash -c '
set -euo pipefail
prefix=$1; case_dir=$2; fixture=$3; test_dir=$4; build=$5; fixture_dir=$(dirname "$fixture")
export PATH="$build/twin:$build/kicker/kicker:$prefix/bin:/usr/bin:/bin"
for kind in cache tmp socket; do "$prefix/bin/lnusertemp" "$kind" >/dev/null; done
cleanup() {
    if [ -n "${fixture_pid:-}" ]; then kill "$fixture_pid" 2>/dev/null || true; wait "$fixture_pid" 2>/dev/null || true; fi
    "$prefix/bin/tdeinit_shutdown" >/dev/null 2>&1 || true
    "$prefix/bin/dcopserver_shutdown" >/dev/null 2>&1 || true
}
trap cleanup EXIT HUP INT TERM
"$prefix/bin/tdeinit" twin kicker >"$case_dir/tdeinit.log" 2>&1
"$fixture" "${11}" "${12}" >"$case_dir/client.log" 2>&1 & fixture_pid=$!
sleep 4
xwininfo -root -tree >"$case_dir/windows.txt"
python3 "$test_dir/measure-panel.py" "$case_dir" "$7" "$8" "$9" "${10}"
python3 "$test_dir/capture-private-maps.py" "$case_dir" "$TDE_HIDPI_SESSION_ROOT"
grep -Fq "$build/kicker/kicker/libtdeinit_kicker.so" "$case_dir/loaded-maps.txt"
grep -Fq "$build/kicker/taskbar/libtaskbar.so" "$case_dir/loaded-maps.txt"
grep -Fq "$prefix/lib/trinity/taskbar_panelapplet.so" "$case_dir/loaded-maps.txt"
grep -Fq "$prefix/lib/trinity/minipager_panelapplet.so" "$case_dir/loaded-maps.txt"
if [ -e "$prefix/lib/trinity/systemtray_panelapplet.so" ]; then
    expected_systemtray=$(realpath -e "$prefix/lib/trinity/systemtray_panelapplet.so")
    grep -Fq "$expected_systemtray" "$case_dir/loaded-maps.txt" || {
        echo "System tray module is staged but not loaded from the requested path: $expected_systemtray" >&2
        exit 1
    }
fi
grep -Fq "$case_dir/plugin-overlay/lib/trinity/twin_plastik.so" "$case_dir/loaded-maps.txt"
xwd -display "$DISPLAY" -root -out "$case_dir/root.xwd"
python3 "$test_dir/interact-kicker.py" "$case_dir" "$6" "$7"
if [ "${12}" = large ]; then python3 "$test_dir/measure-pager-icons.py" "$case_dir" "${13}" "$7"; fi
wait "$fixture_pid"
printf "KICKER_HIDPI_TEST=passed scale=%s orientation=%s size=%s desktops=%s\n" "${13}" "${14}" "${15}" "${16}"
' bash "$prefix" "$case_dir" "$build_case/hidpi-panel-client" "$test_dir" "$tdebase_build" \
    "$expected_icon" "$position" "$expected_thickness" "$screen_width" "$screen_height" \
    "$window_count" "$window_mode" "$scale" "$orientation" "$size_name" "$desktops")
"${private_args[@]}" | tee "$case_dir/runner.log"
echo "Artifacts: $case_dir"
