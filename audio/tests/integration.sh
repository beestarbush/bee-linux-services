#!/bin/sh
set -eu

dbus_run_session="$1"
service_binary="$2"
test_binary="$3"
gst_launch="${4:-}"
work="$(mktemp -d "${TMPDIR:-/tmp}/bee-audio-test.XXXXXX")"
trap 'rm -rf "$work"' EXIT

mkdir "$work/media"
printf 'simulated tone\n' > "$work/media/tone.wav"
if [ -n "$gst_launch" ]; then
    "$gst_launch" -q audiotestsrc num-buffers=5 samplesperbuffer=1600 \
        ! 'audio/x-raw,format=S16LE,channels=1,rate=16000' \
        ! wavenc ! filesink location="$work/media/valid.wav"
    "$gst_launch" -q audiotestsrc num-buffers=5 samplesperbuffer=1600 \
        ! 'audio/x-raw,format=S16LE,channels=1,rate=16000' \
        ! lamemp3enc ! filesink location="$work/media/valid.mp3"
fi

"$dbus_run_session" -- sh -eu -c '
    service_binary="$1"
    test_binary="$2"
    work="$3"
    if [ -f "$work/media/valid.wav" ]; then
        set -- --sink fakesink
    else
        set -- --recording-file "$work/records.log"
    fi
    "$service_binary" --bus session "$@" \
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
            string:org.bee.Audio 2>/dev/null | grep -q "boolean true"; then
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
        echo "audio service readiness timed out" >&2
        exit 1
    fi
    if [ -f "$work/media/valid.wav" ]; then
        "$test_binary" --gstreamer "$work/media/valid.wav" "$work/media/valid.mp3" "$work/media/tone.wav"
    else
        "$test_binary" "$work/records.log" "$work/media/tone.wav"
    fi
' bee-audio-test "$service_binary" "$test_binary" "$work"
