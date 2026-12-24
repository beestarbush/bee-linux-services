#!/bin/sh
set -eu

repo="$(cd "$(dirname "$0")/../.." && pwd)"
docker build -q -t bee-store-sim -f "$repo/services/store/Dockerfile" "$repo" >/dev/null
docker run --rm --network none bee-store-sim
