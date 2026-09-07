# Changelog

All notable changes to LionLogger are documented here.
This project adheres to [Semantic Versioning](https://semver.org/).

## [1.1.0] - 2026-09-06

### Added
- `ClearOldestLogIfNeeded()` is implemented on ESP32 (it was an ESP8266-only
  function returning `false` there). Low-space auto-clean under
  `FS_LOW_SPACE_AUTOCLEAN` now actually reclaims dated logs on ESP32 instead of
  relying on `CapDatelessLogIfNeeded()` alone. The ESP32 branch scans and deletes
  under the FS semaphore, reports progress over Serial while holding it, and
  deletes the file under the name as listed rather than one rebuilt from the
  parsed date; it also requires a full `MM-DD-YY` match before considering a file.

### Changed
- **Synchronous logging is available on ESP32 again.** The `#error` demanding
  `ASYNC_LOG` whenever log clearing was enabled is gone: it described an older
  structure in which the write path took the FS semaphore, so a `Log_P()` from
  inside the sweep deadlocked. The sweep has since reported progress over Serial,
  and the synchronous write path takes no lock at all, so the combination is
  sound.
- The real constraint is now stated where it belongs: on ESP32 **without**
  `ASYNC_LOG` the whole firmware must log from exactly one FreeRTOS task, because
  synchronous `Log_P()` opens/writes/closes the shared `_logFileSpiffs` member in
  the caller's context and a second logging task closes that handle underneath the
  first. LionWifi enforces the two configurations it knows about (`NO_WIFI_TASK`,
  `NO_ASYNC_WEB_SERVER`) with `#error`s.
- `NO_LOG_CLEARING` is now purely a flash-saving option; it is no longer the
  workaround for building an ESP32 without `ASYNC_LOG`.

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
