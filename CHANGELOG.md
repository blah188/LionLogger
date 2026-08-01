# Changelog

All notable changes to LionLogger are documented here.
This project adheres to [Semantic Versioning](https://semver.org/).

## [1.0.1] - 2026-08-01

### Added
- `ClearOldLogs` logs a `ClearOldLogs finished, deleted N` breadcrumb after
  releasing the filesystem semaphore, so old-log cleanup is visible in field
  logs (helps distinguish a scheduled cleanup from a reboot).

## [1.0.0] - 2026-06-29

First public release. Derived from an in-tree logger and modernised for
ESP8266 / ESP32.

### Added
- Leveled logging (`Log` / `Log_P`) to Serial and/or the internal filesystem
  (SPIFFS or LittleFS), with level filtering and dated log files.
- Log rotation / cleanup: `ClearOldLogs`, `ClearOldestLogIfNeeded`,
  `CapLogFile`, `CapDatelessLogIfNeeded`, and free-space management
  (`EnsureFreeSpace`, `FreeSpaceBytes`, `IsLowSpace`).
- Optional async (FreeRTOS) logging on ESP32 (`ASYNC_LOG`, uses LionRtosTask).
- `NO_LOG_CLEARING` to compile out all clearing/rotation (lets ESP32 build
  without `ASYNC_LOG`).
- `MyLogger` is non-copyable.

### Changed (vs. the in-tree original)
- ESP8266 / ESP32 only — all AVR / ATtiny paths removed.
- SD-card support removed (internal filesystem only); `SdCard` target dropped.
- `DateTimeProvider` removed — timestamps and dated file names come from the
  system clock (`time()` / `localtime()`).
- Removed the shared global `GlobalCharBuffer`: each line is sized exactly via a
  `vsnprintf` length measurement into a small stack buffer, with an exact-size
  heap fallback for long lines (sync) or an exact `String` reserve (async).
- Header-only (no `.cpp`).

### Notes
- On ESP32, `ClearOldLogs()` / the filesystem sweep require `ASYNC_LOG`; a
  synchronous sweep deadlocked on the FS semaphore in testing, so the header
  emits a compile `#error` in that configuration (use `ASYNC_LOG` or
  `NO_LOG_CLEARING`).
