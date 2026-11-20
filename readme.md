# LionLogger

A small, header-only **leveled logger for ESP8266 / ESP32**. Logs to Serial
and/or the internal filesystem (SPIFFS or LittleFS), with level filtering, dated
log files, rotation/cleanup and free-space management. Optional async
(FreeRTOS) logging on ESP32.

```cpp
#include <Logger.h>

MyLogger Logger(ILogger::SerialPort | ILogger::Spiffs, ILogger::LvlDebug);

void setup() {
    Serial.begin(115200);
    Logger.Setup();
    Logger.Log_P(ILogger::LvlInfo, PSTR("Booted, heap=%u"), (unsigned)ESP.getFreeHeap());
}
```

Output: `I 12:34:56 Booted, heap=41234`

## ⚠️ Contract — read this first

- **ESP8266 / ESP32 only.** The header `#error`s on any other target (no AVR, no
  SD card).
- **One global instance named `Logger`.** The library declares it `extern`; you
  define it once (as above). `MyLogger` is **non-copyable**.
- **Targets** (`ILogger::LogTarget`, bitmask): `SerialPort | Spiffs`
  (`Spiffs` = the internal filesystem, SPIFFS or LittleFS).
- **Levels** (`ILogger::Level`): `LvlDebug < LvlInfo < LvlWarning < LvlError <
  LvlFatal < LvlNone`. Messages below the configured level are dropped.
- **Timestamps** come from the system clock (`time()`/`localtime()`); set it via
  NTP (`configTime(...)`) for real dates. Without it, time counts from boot and
  logs land in dateless files (e.g. `01-01-70.log`).
- **Line buffering:** each line is sized exactly — a small stack buffer
  (`LIONLOG_SMALL_BUFFER`, default 96 B) for short lines, with an exact-size
  heap fallback for longer ones (sync) or an exact `String` reserve (async). No
  big always-on buffer.
- **ESP32 without `ASYNC_LOG`: one logging task for the whole firmware.** Not
  "one at a time" — one, period. Synchronous `Log_P()` opens, writes and closes
  the shared `_logFileSpiffs` member in the caller's own context, so a second
  logging task closes the `File` handle out from under the first: corruption, not
  interleaved text. No lock fixes that, which is why this is a rule rather than a
  mutex. In practice synchronous mode needs a cooperative design — no connector
  task (`NO_WIFI_TASK`), a synchronous web server (async route callbacks arrive in
  the AsyncTCP task), and no task of your own that logs; LionWifi turns the first
  two into `#error`s. `ASYNC_LOG` removes the restriction entirely — `Log_P()` only
  queues the line and the single writer task owns the file — so it is the ESP32
  default. ESP8266 is single-threaded and unaffected. Log clearing works in both
  modes: the sweep keeps the filesystem to itself while it runs.

## Install

PlatformIO (`platformio.ini`):

```ini
lib_deps = leva/LionLogger
```

This pulls its dependencies, [`leva/LionArray`](https://github.com/blah188/LionArray)
and [`leva/LionRtosTask`](https://github.com/blah188/LionRtosTask), automatically.
(LionRtosTask is only compiled on ESP32 when `ASYNC_LOG` is enabled.)

Arduino IDE: **Library Manager → search "LionLogger"**.

## Usage

### Basic (ESP8266 or ESP32, synchronous)

```cpp
MyLogger Logger(ILogger::SerialPort | ILogger::Spiffs, ILogger::LvlInfo);

Logger.Setup();
Logger.Log(ILogger::LvlInfo, "plain message");
Logger.Log_P(ILogger::LvlError, PSTR("code=%d, name=%s"), code, name);
```

### Async logging on ESP32

Build with `-D ASYNC_LOG` (and optionally `-D TASK_NAME`, `-D CORE_LOG=1`, ...).
Filesystem writes are batched on a dedicated FreeRTOS task; your `Log*()` calls
just enqueue and return.

### Log rotation / free space

```ini
build_flags = -D FS_LOW_SPACE_AUTOCLEAN -D MAX_LOG_BYTES=20000
```

```cpp
Logger.ClearOldLogs(7);                 // delete dated logs older than 7 days
Logger.EnsureFreeSpace(8000, 16000);    // warn/clean below 8 KB, target 16 KB
if (Logger.IsLowSpace()) { /* light a LED */ }
```

To compile out all clearing and save the flash it takes:
`build_flags = -D NO_LOG_CLEARING`. `FreeSpaceBytes()` / `IsLowSpace()` remain.

Under `FS_LOW_SPACE_AUTOCLEAN`, `EnsureFreeSpace()` reclaims by calling
`ClearOldestLogIfNeeded()` in a loop — one dated log per call, oldest first,
today's file always kept — until the target is met or nothing is left to drop.

## Compile-time options

| Flag | Effect |
| ---- | ------ |
| `LFS` | Use LittleFS instead of SPIFFS. |
| `ASYNC_LOG` (ESP32) | Offload FS writes to a FreeRTOS task (needs LionRtosTask). Required unless the whole firmware logs from a single task — see above. |
| `TASK_NAME` (ESP32) | Tag each line with the FreeRTOS task name + core. |
| `TASK_NAME_LIMIT` | Truncate the task name to N chars. |
| `MAX_LOG_ENTRIES_NUMBER` | Async queue cap in lines (default 16). Ignored when `LIONLOG_QUEUE_BYTES` is set. |
| `LIONLOG_QUEUE_BYTES` | Make the async queue a byte ring of this size (512..196608), allocated once, instead of a heap `String` per line. No default — it is the switch and the size. Lines longer than a third of the ring are cut and end in ` [cut]`. |
| `CORE_LOG` | Core the async log task is pinned to (default 0). |
| `FS_LOW_SPACE_AUTOCLEAN` / `MAX_LOG_BYTES` | Auto-clean policy for `EnsureFreeSpace`. |
| `KILL_STARTUP_LOGS` | Delete dateless "no-NTP" logs on boot. |
| `NO_LOG_CLEARING` | Compile out all clearing/rotation. |
| `LIONLOG_SMALL_BUFFER` | Short-line stack buffer size (default 96). |

## API summary

| Member | Description |
| ------ | ----------- |
| `MyLogger(targets, level)` | Construct (define the global `Logger`). |
| `void Setup()` | Mount the filesystem and report configuration. Call once. |
| `void Log(Level, const char*)` | Log a plain string. |
| `void Log_P(Level, const char* fmt, ...)` | Log a printf-style line (`fmt` in PROGMEM). |
| `void ClearOldLogs(int days = 7)` | Delete dated logs older than `days`. |
| `bool EnsureFreeSpace(low, target)` | Warn/clean when free space drops below `low`. |
| `size_t FreeSpaceBytes()` / `bool IsLowSpace()` | Free-space query / latched flag. |
| `uint16_t GetErrorNo()` / `void ResetErrorNo()` | FS write-error counter. |

## License

0BSD — see [LICENSE](LICENSE).
