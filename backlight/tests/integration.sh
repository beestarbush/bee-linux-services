#!/bin/sh
set -eu

dbus_run_session="$1"
service_binary="$2"
test_binary="$3"

work="$(mktemp -d "${TMPDIR:-/tmp}/bee-backlight-test.XXXXXX")"
trap 'rm -rf "$work"' EXIT

mkdir "$work/sysfs"
printf '31\n' > "$work/sysfs/max_brightness"
printf '31\n' > "$work/sysfs/brightness"

"$dbus_run_session" -- sh -eu -c '
    service_binary="$1"
    test_binary="$2"
    work="$3"
    "$service_binary" --bus session --sysfs-dir "$work/sysfs" >"$work/service.log" 2>&1 &
    pid=$!
    cleanup() {
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    }
    trap cleanup EXIT

    attempt=0
    while [ "$attempt" -lt 100 ]; do
        if dbus-send --session --print-reply --dest=org.freedesktop.DBus \
            /org/freedesktop/DBus org.freedesktop.DBus.NameHasOwner \
            string:org.bee.Backlight 2>/dev/null | grep -q "boolean true"; then
            break
        fi
        if ! kill -0 "$pid" 2>/dev/null; then
            cat "$work/service.log" >&2
            exit 1
        fi
        attempt=$((attempt + 1))
        sleep 0.05
    done
    "$test_binary" "$work/sysfs"
' bee-backlight-test "$service_binary" "$test_binary" "$work"
