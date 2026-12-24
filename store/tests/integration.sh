#!/bin/sh
set -eu

dbus_run_session="$1"
service_binary="$2"
test_binary="$3"

work="$(mktemp -d "${TMPDIR:-/tmp}/bee-store-test.XXXXXX")"
trap 'rm -rf "$work"' EXIT

# Verify bee-store refuses to start when --data-dir is missing (plan section 8.1).
if "$service_binary" --bus session --data-dir "$work/missing" >/dev/null 2>&1; then
    echo "bee-store unexpectedly started with a missing data directory" >&2
    exit 1
fi

mkdir -p "$work/data/files/media" "$work/fixtures"
printf 'abandoned\n' > "$work/data/files/media/.tmp-abandoned"
printf 'hello-wav!\n' > "$work/fixtures/hello.wav"
printf 'updated-audio\n' > "$work/fixtures/updated.wav"
dd if=/dev/zero of="$work/fixtures/oversized.wav" bs=1024 count=5 2>/dev/null

current_uid="$(id -u)"

"$dbus_run_session" -- sh -eu -c '
    service_binary="$1"
    test_binary="$2"
    work="$3"
    uid="$4"
    "$service_binary" --bus session --data-dir "$work/data" \
        --file-quota media:4096:8192 \
        --acl "settings:$uid:$uid" \
        --acl "clock-state:$uid:999999" \
        >"$work/service.log" 2>&1 &
    service_pid=$!
    cleanup() {
        kill "$service_pid" 2>/dev/null || true
        wait "$service_pid" 2>/dev/null || true
    }
    trap cleanup EXIT

    ready=false
    attempt=0
    while [ "$attempt" -lt 100 ]; do
        if dbus-send --session --print-reply --dest=org.freedesktop.DBus \
            /org/freedesktop/DBus org.freedesktop.DBus.NameHasOwner \
            string:org.bee.Store 2>/dev/null | grep -q "boolean true"; then
            ready=true
            break
        fi
        if ! kill -0 "$service_pid" 2>/dev/null; then
            cat "$work/service.log" >&2
            exit 1
        fi
        attempt=$((attempt + 1))
        sleep 0.05
    done
    if [ "$ready" != true ]; then
        cat "$work/service.log" >&2
        echo "store service readiness timed out" >&2
        exit 1
    fi

    "$test_binary" "$work/fixtures" "$work/data"
' bee-store-test "$service_binary" "$test_binary" "$work" "$current_uid"
