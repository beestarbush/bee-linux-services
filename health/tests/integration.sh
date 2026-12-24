#!/bin/sh
set -eu

dbus_run_session="$1"
service_binary="$2"
test_binary="$3"

work="$(mktemp -d "${TMPDIR:-/tmp}/bee-health-test.XXXXXX")"
trap 'rm -rf "$work"' EXIT
printf '50000\n' > "$work/temp1_input"

"$dbus_run_session" -- sh -eu -c '
    service_binary="$1"
    test_binary="$2"
    work="$3"
    "$service_binary" --bus session --thermal-file "$work/temp1_input" \
        --peer "optional-sensor:org.bee.Sensors:/org/bee/Sensors:optional" \
        >"$work/service.log" 2>&1 &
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
            string:org.bee.Health 2>/dev/null | grep -q "boolean true"; then
            break
        fi
        if ! kill -0 "$pid" 2>/dev/null; then
            cat "$work/service.log" >&2
            exit 1
        fi
        attempt=$((attempt + 1))
        sleep 0.05
    done
    "$test_binary" "$work/temp1_input"
' bee-health-test "$service_binary" "$test_binary" "$work"
