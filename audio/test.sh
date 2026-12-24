#!/bin/sh
set -eu

repo="$(cd "$(dirname "$0")/../.." && pwd)"
docker build -q -t bee-audio-sim -f "$repo/services/audio/Dockerfile" "$repo" >/dev/null
docker run --rm --network none bee-audio-sim
