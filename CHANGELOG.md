# Changelog

All notable changes to LionLogger are documented here.
This project adheres to [Semantic Versioning](https://semver.org/).

## [1.3.0] - 2026-11-20

The async queue can be a byte ring instead of a heap `String` per line. The old queue took
two `malloc`/`free` pairs for every line, for as long as the node lived; its cap limited
the peak but reserved nothing. Opt-in: without the new flag nothing changes.

### Added
- `LIONLOG_QUEUE_BYTES` (512..196608, no default): the switch **and** the size. The ring
  is allocated once, on the first line; the producer formats straight into it and the
  writer hands the text to the filesystem from there, so a line costs no allocation at
  all. A plain `malloc`, so on a board with PSRAM a large ring lands there on its own.
  With the flag set `MAX_LOG_ENTRIES_NUMBER` is ignored, and a `#warning` says so.
- `QueueBytes()`, `QueueBytesPeak()`, `QueueBytesCap()`: the queue in bytes, for a
  diagnostics page. All zero unless the queue is a ring. `QueueCap()` (in lines) answers
  0 for a ring — it has no line capacity — so a page drawing "peak of cap" should ask
  `QueueBytesCap()` first.

### Behaviour of the ring, where it differs from the old queue
- A line longer than a third of the ring is cut and ends in ` [cut]`. A third, because
  the line being written to flash is pinned in place: it can be neither dropped nor
  moved, and a new record must fit in one piece on one side of it.
- While a line is being written to flash, an overflow loses the **arriving** line
  whatever the drop policy says — room is only reclaimed from the tail, and the tail is
  pinned. Outside that window the oldest line goes, as before.
- The loss notice reads `queue of N bytes was full`.

### Fixed
- Phantom loss notices. The writer cleared the loss counter under the queue mutex and
  then subtracted the reported number from it once more; on an unsigned counter that
  turned 0 into 65536 − N, so after the first real loss a notice was written on every
  writer tick, alternating between that number and the real one. Present since 1.2.0, in
  both queue modes.

### Measured (ESP32-C3, single core, 20.11.2026)
- `Log_P`: 331–365 µs per line with the ring against 407–429 µs with the `String` queue.
- A 2 KB ring keeps 21–22 lines of an overflowing burst, a 32 KB ring about 355; the
  16-line queue kept 16. Every loss matched the notice in the file, no damaged lines.
- Heap fragmentation was **not** shown to improve on a bench: the largest free block was
  the same after 40 000 lines in both modes. A burst of same-sized lines on an otherwise
  idle node returns its blocks where it took them; whether the ring helps a busy node is
  still to be measured there.

## [1.2.0] - 2026-11-18

Async queue behaviour: a busy filesystem must not cost log lines. Prompted by a
measurement on a hub where a scene cascade of four instant actions took 1.5 s, almost
all of it inside the log writes — and where an earlier async attempt had been abandoned
because a 16-line queue dropped the overflow of exactly such a burst.

### Added
- `LIONLOG_WRITER_TICK_MS` (default 1000, 0 = notifications only): the async writer now
  wakes on a notification **and** on a period. Load-bearing rather than cosmetic — a run
  that cannot take the FS lock returns with the queue intact, and its notification is
  already spent by then (the event bit is cleared on wake), so without a tick those
  lines would wait for the next `Log()` call.
- `LIONLOG_DROP_NEWEST`: when the queue is full, drop the arriving line (one `delete`)
  instead of the oldest (a `Pop` plus a `delete`). The flag names the deviation; the
  default is to drop the **oldest**, because a log is read backwards from the event and
  losing the newest lines loses exactly the wanted ones.
- Queue accessors for a diagnostics page: `QueueDepth()`, `QueuePeak()`, `QueueLost()`,
  `QueueCap()`. Declared unconditionally and answering zeros in a synchronous build or on
  ESP8266, so a `/status` page need not know which mode the library was compiled in. No
  locking — a torn value costs one wrong digit, while taking the queue mutex would let a
  diagnostics page block the writer.
- Lost lines are reported **in the log file**, not only on a serial port nobody watches:
  one `!!! N log line(s) lost: queue of M was full`, written inside a batch that is
  opened anyway (no extra open/close) and ahead of the surviving lines, which is where
  the hole actually is. Its timestamp is the flush, not the loss.

- `TryLockFsSemaphore(waitMs = 1000)` takes an optional timeout. `0` is a pure attempt
  that never blocks, for a caller in a cooperative loop that must not stall for a second
  yet must not run while the flash is being written — an addressable LED strip is the
  case that prompted it: its frame is clocked out by an RMT interrupt that is not
  IRAM-safe, so a flash write starves it mid-frame. All existing call sites keep the old
  behaviour.

### Changed
- **A failed FS-semaphore take no longer destroys the queue.** `TaskBody()` used to drain
  it to Serial and delete the lines; it now returns, leaving them for the next run. The
  old behaviour was silent loss on a node whose serial port nobody reads, and it struck
  at the worst moment — while a file download or a settings save held the filesystem.
- `TaskBody()` checks for an empty queue **before** taking the FS semaphore. With the new
  tick an idle wake-up would otherwise claim the filesystem mutex for nothing, and that
  mutex is shared with the web server and with `SafeFile`'s generation swap: an empty
  wake could turn into a "Server Busy" page or a settings save reporting failure.
- Overflow does not notify the writer. A full queue means it is already behind or stalled
  on the filesystem, so poking it changes nothing, and the tick brings it back anyway.

### Documentation
- The header now records what the async mode is safe against and what it costs, so it
  need not be re-derived: LittleFS already serializes every VFS call on its own recursive
  mutex (established from the shipped archive), so the FS semaphore here guards
  *sequences*, not operations; the writer shares only the filesystem with the firmware,
  which is what lets a cooperative single-task design adopt the async log without
  anything else preemptive; batching is the actual win, because the per-line cost is the
  open/close wrapper plus an occasional metadata compaction; and a batch forms from the
  producer/writer rate difference, not from notification counts, so a quiet node saves
  nothing while a bursty one saves a lot.
- Marked explicitly as **not** the library's reasoning: "while the web server streams a
  file no new lines can appear". True only for a firmware that is one cooperative task,
  false wherever producers live in their own tasks.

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
