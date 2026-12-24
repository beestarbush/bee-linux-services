#!/bin/sh
set -eu

dbus_run_session="$1"
service_binary="$2"
test_binary="$3"

work="$(mktemp -d "${TMPDIR:-/tmp}/bee-notif-test.XXXXXX")"
trap 'rm -rf "$work"' EXIT
mkdir "$work/data"
uid="$(id -u)"

"$dbus_run_session" -- sh -eu -c '
    service_binary="$1"
    test_binary="$2"
    work="$3"
    uid="$4"
    pid=""
    cleanup() {
        if [ -n "$pid" ]; then
            kill "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
        fi
    }
    trap cleanup EXIT

    start_service() {
        "$service_binary" --bus session --data-dir "$work/data" \
            --source-acl "health:$uid" --source-acl "restricted:999999" \
            >>"$work/service.log" 2>&1 &
        pid=$!
        attempt=0
        while [ "$attempt" -lt 100 ]; do
            if dbus-send --session --print-reply --dest=org.freedesktop.DBus \
                /org/freedesktop/DBus org.freedesktop.DBus.NameHasOwner \
                string:org.bee.Notification 2>/dev/null | grep -q "boolean true"; then
                return 0
            fi
            if ! kill -0 "$pid" 2>/dev/null; then
                cat "$work/service.log" >&2
                return 1
            fi
            attempt=$((attempt + 1))
            sleep 0.05
        done
        return 1
    }

    start_service
    "$test_binary"

    # Restart service and verify persistent incidents survived in SQLite.
    kill "$pid"
    wait "$pid" 2>/dev/null || true
    pid=""
    start_service
    "$test_binary" --after-restart
' bee-notif-test "$service_binary" "$test_binary" "$work" "$uid"
