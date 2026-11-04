#!/bin/sh
set -u

# Use the DCOP server associated with the XWayland display, not a parent session.
unset DCOPSERVER DCOPAUTHORITY

starttde=@BIN_INSTALL_DIR@/starttde
dcop=@BIN_INSTALL_DIR@/dcop
tdeinit_shutdown=@BIN_INSTALL_DIR@/tdeinit_shutdown
dcopserver_shutdown=@BIN_INSTALL_DIR@/dcopserver_shutdown
xwayland_pid=
starttde_pid=
display_file=

cleanup() {
    rc=$?
    trap - 0 HUP INT TERM
    if [ -n "$starttde_pid" ] && kill -0 "$starttde_pid" 2>/dev/null; then
        kill -TERM "$starttde_pid" 2>/dev/null || :
        wait_for_pid "$starttde_pid" 3
    fi
    if [ -n "$xwayland_pid" ] && kill -0 "$xwayland_pid" 2>/dev/null; then
        kill -TERM "$xwayland_pid" 2>/dev/null || :
        wait_for_pid "$xwayland_pid" 3
    fi
    [ -z "$display_file" ] || rm -f "$display_file"
    exit "$rc"
}

wait_for_pid() {
    pid=$1
    timeout=$2
    count=0
    while [ "$count" -lt "$timeout" ] && kill -0 "$pid" 2>/dev/null; do
        sleep 1
        count=$((count + 1))
    done
    if kill -0 "$pid" 2>/dev/null; then
        kill -TERM "$pid" 2>/dev/null || :
        count=0
        while [ "$count" -lt 2 ] && kill -0 "$pid" 2>/dev/null; do
            sleep 1
            count=$((count + 1))
        done
        if kill -0 "$pid" 2>/dev/null; then
            kill -KILL "$pid" 2>/dev/null || :
        fi
        wait "$pid" 2>/dev/null || :
        wait_status=124
    else
        wait "$pid"
        wait_status=$?
    fi
    return 0
}

on_signal() {
    code=$1
    trap '' HUP INT TERM
    echo "starttde-xwayland: signal received; requesting TDE logout" >&2
    if [ -n "$starttde_pid" ] && [ -n "${display:-}" ]; then
        DISPLAY="$display" "$dcop" ksmserver ksmserver logout 0 0 1 >/dev/null 2>&1 &
        dcop_pid=$!
        wait_for_pid "$dcop_pid" 10
        if [ "$wait_status" -eq 0 ]; then
            # Let KSMServer handle application prompts and finish the session.
            wait "$starttde_pid" 2>/dev/null || :
            starttde_pid=
        else
            echo "starttde-xwayland: DCOP logout failed or timed out; requesting TDE shutdown" >&2
            if [ -x "$tdeinit_shutdown" ]; then
                DISPLAY="$display" "$tdeinit_shutdown" >/dev/null 2>&1 &
                helper_pid=$!
                wait_for_pid "$helper_pid" 10
            fi
            if [ -x "$dcopserver_shutdown" ]; then
                DISPLAY="$display" "$dcopserver_shutdown" >/dev/null 2>&1 || :
            fi
            if kill -0 "$starttde_pid" 2>/dev/null; then
                kill -TERM "$starttde_pid" 2>/dev/null || :
                wait_for_pid "$starttde_pid" 2
            fi
            starttde_pid=
        fi
    fi
    exit "$code"
}
trap cleanup 0
trap 'on_signal 129' HUP
trap 'on_signal 130' INT
trap 'on_signal 143' TERM

if [ -z "${XDG_RUNTIME_DIR:-}" ] || [ ! -d "$XDG_RUNTIME_DIR" ] || \
   [ ! -r "$XDG_RUNTIME_DIR" ] || [ ! -w "$XDG_RUNTIME_DIR" ] || [ ! -x "$XDG_RUNTIME_DIR" ]; then
    echo "starttde-xwayland: XDG_RUNTIME_DIR is unset or unusable" >&2
    exit 1
fi
if [ -z "${WAYLAND_DISPLAY:-}" ]; then
    echo "starttde-xwayland: WAYLAND_DISPLAY is unset" >&2
    exit 1
fi
case "$WAYLAND_DISPLAY" in
    /*) wayland_socket=$WAYLAND_DISPLAY ;;
    *)  wayland_socket=$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY ;;
esac
if [ ! -S "$wayland_socket" ]; then
    echo "starttde-xwayland: Wayland socket is unavailable: $wayland_socket" >&2
    exit 1
fi

xwayland_bin=$(command -v Xwayland 2>/dev/null) || {
    echo "starttde-xwayland: Xwayland executable not found" >&2
    exit 127
}
if [ ! -x "$starttde" ]; then
    echo "starttde-xwayland: starttde executable not found: $starttde" >&2
    exit 127
fi
display_file=$(umask 077; mktemp "$XDG_RUNTIME_DIR/.tde-xwayland-display.XXXXXX") || {
    echo "starttde-xwayland: cannot create private display state file" >&2
    exit 1
}
"$xwayland_bin" -fullscreen -geometry 1920x1080 -displayfd 3 3>"$display_file" &
xwayland_pid=$!

display_number=
count=0
while [ "$count" -lt 15 ]; do
    if IFS= read -r display_number < "$display_file"; then
        case "$display_number" in
            ''|*[!0-9]*) display_number= ;;
        esac
    fi
    if [ -n "$display_number" ] && kill -0 "$xwayland_pid" 2>/dev/null; then
        break
    fi
    display_number=
    if ! kill -0 "$xwayland_pid" 2>/dev/null; then
        wait "$xwayland_pid"
        rc=$?
        xwayland_pid=
        [ "$rc" -ne 0 ] || rc=1
        echo "starttde-xwayland: Xwayland exited before readiness (status $rc)" >&2
        exit "$rc"
    fi
    sleep 1
    count=$((count + 1))
done
if [ -z "$display_number" ]; then
    echo "starttde-xwayland: timed out waiting for Xwayland readiness" >&2
    exit 124
fi

display=:$display_number
export DISPLAY=$display
echo "starttde-xwayland: Xwayland PID $xwayland_pid reported ready display $display" >&2
"$starttde" &
starttde_pid=$!
wait "$starttde_pid"
rc=$?
starttde_pid=
exit "$rc"
