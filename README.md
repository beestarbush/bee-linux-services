# Reusable Linux D-Bus Services (`services/`)

Standalone, Qt-less C++20 system daemons exposing narrow D-Bus contracts under `org.bee.*`. Each service owns a single hardware or system concern and is designed to be packaged and reused independently across projects.

## Rules

- **Dedicated & single-concern**: each service owns exactly one hardware or system concern. Something becomes a service only when another Linux project would use it unchanged.
- **Zero project-specific logic**: a service must never know product words or policy (no `clock`, `watchface`, `countdown`, chimes, or alarm rules). Services report their own issues through `Health()`; the product core decides what becomes a user notification.
- **Standalone & independently packageable**: every service must be able to run, fail, restart, and be packaged (`bee-linux-services-<name>`) on its own without requiring other `org.bee.*` daemons.
- **No service-to-service coupling**: services never call each other. The only exception is `health`, which calls only the common `org.bee.Service` interface on configured peers. (`bee-notification` intentionally uses its own SQLite WAL database instead of `bee-store` to preserve fault and packaging isolation.)
- **Qt-less & no `#ifdef` platform splits**: built with C++20, `sdbus-c++`, and standard system libraries (`GStreamer` in `audio`, `SQLite3` in `store`/`notification`). Hardware paths and test backends are selected via CLI/config, never `#ifdef` target branches.
- **Capability-split contracts & least privilege**: split methods across capability interfaces (e.g., `Playback` vs. `Control`, `Read` vs. `Post` vs. `Manage`) so D-Bus policies can grant them separately; enforce per-collection/per-source caller UID ACLs inside the service; never expose LAN ports (`PrivateNetwork=yes`).
- **Plain D-Bus types, read-only FDs & common lifecycle**: every service implements `org.bee.Service` (`Info`, `Health`, `SelfTest`), returns `org.bee.Error.*` error names, uses plain D-Bus types (JSON only for open documents, `a{sv}` for optional arguments, read-only FDs `h` for files), and keeps `SelfTest()` bounded and non-destructive (no sound, no brightness changes).
- **No unnecessary frameworks**: use D-Bus for discovery and systemd for supervision—no custom registries, event buses, plugin frameworks, or service base-class hierarchies.
- **Git-derived versioning**: all services report `<tag>-<short-hash>[-dirty]` (defaulting to `0.0.0` when untagged) via [`../cmake/BeeVersion.cmake`](../cmake/BeeVersion.cmake) and [`common/Version.h`](./common/Version.h).

## Directory Layout

| Directory | Binary | Bus Name & Object Path | Purpose |
| --- | --- | --- | --- |
| [`common/`](./common) | *(header-only)* | — | Focused shared headers: [`Time.h`](./common/Time.h), [`Log.h`](./common/Log.h), [`DbusErrors.h`](./common/DbusErrors.h), [`DbusHelper.h`](./common/DbusHelper.h), [`Version.h`](./common/Version.h). |
| [`audio/`](./audio) | `bee-audio` | `org.bee.Audio` `/org/bee/Audio` | FD-based GStreamer audio playback, FIFO/replace/concurrent modes, bounded in-memory preload cache, and volume control. |
| [`store/`](./store) | `bee-store` | `org.bee.Store` `/org/bee/Store` | Atomic file storage (`Files` via read-only FDs, quotas) and SQLite WAL key-value store (`Data` with optimistic concurrency `if_rev`) + per-collection UID ACLs. |
| [`backlight/`](./backlight) | `bee-backlight` | `org.bee.Backlight` `/org/bee/Backlight` | Sysfs backlight brightness control (`0..100%`) mapped to hardware `max_brightness`. |
| [`sensors/`](./sensors) | `bee-sensors` | `org.bee.Sensors` `/org/bee/Sensors` | IIO / sysfs environmental sensors (SCD40 CO₂ / temperature / humidity + optional ambient light) with coherent group validation and staleness checks. |
| [`notification/`](./notification) | `bee-notification` | `org.bee.Notification` `/org/bee/Notification` | Persistent SQLite WAL notification store with deduplication, recurrence counters, acknowledge/dismiss/resolve lifecycle, and per-source UID ACLs. |
| [`health/`](./health) | `bee-health` | `org.bee.Health` `/org/bee/Health` | System facts, thermal monitoring with hysteresis (`85 °C` warn / `80 °C` clear), and peer `org.bee.Service` health/self-test aggregation. |

## Service Contracts & CLI Options

### `audio` (`org.bee.Audio`)
- **Contract**: [`audio/contracts/org.bee.Audio.xml`](./audio/contracts/org.bee.Audio.xml)
  - `org.bee.Audio.Playback`: `Play(source_fd, options) -> id`, `Preload(source_fd) -> handle`, `PlayPreloaded(handle, options) -> id`, `Unload(handle)`, `Stop(id) -> stopped`, `GetPlayback(id) -> state`, signal `Finished(id, reason)`.
  - `org.bee.Audio.Control`: `SetVolume(percent) -> applied`, `GetVolume() -> percent`.
- **CLI**: `bee-audio (--recording-file PATH | --sink fakesink|alsasink) [--bus system|session]`
- **Key modules**: `Config`, `PreloadCache`, `GstreamerPipeline`, `Service`.
- **Important notes**:
  - `source_fd` must be a readable regular file descriptor; write-only, directory, and `O_PATH` descriptors are rejected.
  - `--recording-file` runs a deterministic test backend (no audio hardware needed); `--sink fakesink|alsasink` runs the real GStreamer pipeline (`fdsrc`/`appsrc` -> `decodebin` -> `audioconvert` -> `audioresample` -> `volume` -> sink).

### `store` (`org.bee.Store`)
- **Contract**: [`store/contracts/org.bee.Store.xml`](./store/contracts/org.bee.Store.xml)
  - `org.bee.Store.Files`: `List`, `Put(collection, name, fd, overwrite)`, `Open`, `Delete`, signal `Changed(collection, name)`.
  - `org.bee.Store.Data`: `Get`, `Put(collection, key, value, if_rev)`, `Delete(collection, key, if_rev)`, `List(collection, prefix, limit, after)`, signal `Changed(collection, key)`.
- **CLI**: `bee-store --data-dir PATH [--bus system|session] [--file-quota COL:MAX:QUOTA] [--acl COL:READERS_CSV:WRITERS_CSV]`
- **Key modules**: `Config`, `FileRepository`, `DataRepository`, `Service`.
- **Important notes**:
  - Default collections: file collection `media`; data collections `settings` and `clock-state`.
  - File writes are staged to a temporary file, `fsync`ed, and atomically renamed; `Open` returns a read-only FD.
  - `if_rev` enables optimistic concurrency on `Data.Put`/`Data.Delete` (mismatch returns `org.bee.Error.Conflict`).

### `backlight` (`org.bee.Backlight`)
- **Contract**: [`backlight/contracts/org.bee.Backlight.xml`](./backlight/contracts/org.bee.Backlight.xml)
  - `org.bee.Backlight.Control`: `SetBrightness(percent) -> applied`.
  - `org.bee.Backlight.Status`: `GetBrightness() -> percent`, signal `BrightnessChanged(percent)`.
- **CLI**: `bee-backlight --sysfs-dir PATH [--bus system|session]`
- **Important notes**: expects `brightness` and `max_brightness` files under `--sysfs-dir` (real `/sys/class/backlight/<dev>` or a simulated directory).

### `sensors` (`org.bee.Sensors`)
- **Contract**: [`sensors/contracts/org.bee.Sensors.xml`](./sensors/contracts/org.bee.Sensors.xml)
  - `org.bee.Sensors.Read`: `Channels()`, `Read(name)`, `Snapshot()`, signal `Changed(name)`.
- **CLI**: `bee-sensors [--iio-dir PATH] [--ambient-file PATH] [--max-age-s N] [--bus system|session]`
- **Important notes**: SCD40 channels (`co2`, `temperature`, `humidity`) are validated as a coherent group—if one reading in the group is invalid, the whole group is rejected rather than emitting partial/corrupt data.

### `notification` (`org.bee.Notification`)
- **Contract**: [`notification/contracts/org.bee.Notification.xml`](./notification/contracts/org.bee.Notification.xml)
  - `org.bee.Notification.Post`: `Post(source, priority, title, body, options) -> id`.
  - `org.bee.Notification.Read`: `Get(id)`, `List(filter)`, signals `Posted(id)`, `Updated(id)`.
  - `org.bee.Notification.Manage`: `Acknowledge(id)`, `Dismiss(id)`, `Resolve(id)`.
- **CLI**: `bee-notification --data-dir PATH [--bus system|session] [--max-items N] [--source-acl SOURCE:UID1,UID2]`
- **Key modules**: `NotificationRepository`, `Service`.
- **Important notes**: supports deduplication/recurrence via `dedup_key` in `options`, enforces per-source caller UID ACLs via `org.freedesktop.DBus.GetConnectionUnixUser`, and persists to SQLite WAL under `--data-dir`.

### `health` (`org.bee.Health`)
- **Contract**: [`health/contracts/org.bee.Health.xml`](./health/contracts/org.bee.Health.xml)
  - `org.bee.Health.Read`: `Snapshot() -> (overall, checks)`, `Facts()`, `RunSelfTest(ids)`, signal `CheckChanged(id, status)`.
- **CLI**: `bee-health [--bus system|session] [--thermal-file PATH] [--peer ID:BUS_NAME:OBJECT_PATH:required|optional]...`
- **Important notes**: refuses to peer itself (`org.bee.Health`); thermal check applies hysteresis (`85 °C` high threshold, `80 °C` recovery) to prevent flapping.

## Building & Testing

- **Standalone service tests** (Docker-backed, isolated private D-Bus):
  ```sh
  sh services/audio/test.sh
  sh services/store/test.sh
  ```
- **Full service & stack test suite** (builds all 6 services + core + hmi + gateway and runs 15 CTests):
  ```sh
  sh simulator/next/test.sh
  ```
- **D-Bus policy matrix test** (verifies user/group `system.d` policies against `bee-audio`):
  ```sh
  sh docs/sim/dbus-policy-test/run.sh
  ```

## Conventions & Useful Notes

- **Dependencies**: C++20, `sdbus-c++`, `nlohmann/json` (MIT), `gstreamer-1.0` (`audio`), `sqlite3` (`store`, `notification`).
- **Code style**: thin `main.cpp` (~30–50 lines), single-responsibility `.h`/`.cpp` classes, full descriptive variable names (no abbreviations like `db`, `stmt`, `dir`, `cfg`), formatted with root [`.clang-format`](../.clang-format) (`-Wall -Wextra -Wpedantic -Werror`).
- **Adding a shared helper**: place it in its own focused header under [`common/`](./common) rather than a catch-all header.
- **Reference plan**: see [`../docs/SERVICES_PLAN.md`](../docs/SERVICES_PLAN.md) for system-wide architecture decisions and Yocto packaging notes.
