#!/bin/sh
set -eu

dbus_run_session="$1"
service_binary="$2"
test_binary="$3"

work="$(mktemp -d "${TMPDIR:-/tmp}/bee-sensors-test.XXXXXX")"
trap 'rm -rf "$work"' EXIT

mkdir "$work/iio"
printf '612\n' > "$work/iio/in_concentration_co2_raw"
printf '25000\n' > "$work/iio/in_temp_raw"
printf '2.67032\n' > "$work/iio/in_temp_scale"
printf '30000\n' > "$work/iio/in_humidityrelative_raw"
printf '1.52588\n' > "$work/iio/in_humidityrelative_scale"
printf '340\n' > "$work/ambient_lux"

"$dbus_run_session" -- sh -eu -c '
    service_binary="$1"
    test_binary="$2"
    work="$3"
    "$service_binary" --bus session --iio-dir "$work/iio" --ambient-file "$work/ambient_lux" \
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
            string:org.bee.Sensors 2>/dev/null | grep -q "boolean true"; then
            break
        fi
        if ! kill -0 "$pid" 2>/dev/null; then
            cat "$work/service.log" >&2
            exit 1
        fi
        attempt=$((attempt + 1))
        sleep 0.05
    done
    "$test_binary" "$work/iio" "$work/ambient_lux"
' bee-sensors-test "$service_binary" "$test_binary" "$work"
