#pragma once

// =============================================================================
// LionLogger — small leveled logger for ESP8266 / ESP32 (Arduino).
//
// Targets (bitmask, ILogger::LogTarget): SerialPort | Spiffs (internal FS only).
// Levels (ILogger::Level): LvlDebug < LvlInfo < LvlWarning < LvlError <
//   LvlFatal < LvlNone. Anything below the configured level is dropped.
//
// Timestamps and dated log file names come from the system clock
// (time()/localtime()); configure it once (e.g. via configTime()/NTP).
//
// Usage:
//   * Define ONE global instance named `Logger` (declared `extern` below):
//       MyLogger Logger(ILogger::SerialPort | ILogger::Spiffs, ILogger::LvlDebug);
//   * Call Logger.Setup() once from setup(); then Log()/Log_P() anywhere.
//   * Non-copyable (owns OS handles / open files / a task). Header-only.
//
// Compile-time configuration (define before including, e.g. via build_flags):
//   LFS                    — use LittleFS instead of the default SPIFFS.
//   ASYNC_LOG  (ESP32)     — offload filesystem writes to a FreeRTOS task, which
//                            is what makes logging from several tasks safe (see
//                            the warning below). The ESP32 default; leave it out
//                            only for a single-task firmware. Pulls in LionRtosTask.
//   TASK_NAME  (ESP32)     — tag each line with the FreeRTOS task name + core.
//   TASK_NAME_LIMIT        — truncate the task name to N chars.
//   MAX_LOG_ENTRIES_NUMBER — async queue cap (default 16); CORE_LOG — task core.
//                            Insurance against a busy filesystem, not throughput: see
//                            the notes below before raising it. Roughly 70-130 bytes
//                            per queued line, and only while lines are queued.
//   LIONLOG_QUEUE_BYTES    — make the async queue a byte ring of this size (512..196608),
//                            allocated once on the first line, instead of a heap String
//                            per line (two malloc/free pairs each, for as long as the
//                            node lives). No default: without it the queue above stays.
//                            With it MAX_LOG_ENTRIES_NUMBER is ignored (and warned
//                            about), QueueCap() answers 0 and QueueBytes*() take over.
//                            A line longer than a third of the ring is cut and ends in
//                            " [cut]". While a line is being written to flash it cannot
//                            be dropped, so an overflow in that window loses the
//                            ARRIVING line whatever the drop policy says.
//   LIONLOG_WRITER_TICK_MS — async writer also wakes every N ms (default 1000, 0 =
//                            only on notifications). Needed so a run that could not
//                            take the FS lock comes back on its own.
//   LIONLOG_DROP_NEWEST    — when the async queue is full, drop the ARRIVING line
//                            (one delete) instead of the oldest one (a Pop and a
//                            delete). Default is to drop the oldest: a log is read
//                            backwards from the event. Either way the loss is counted
//                            and reported in the file.
//   FS_LOW_SPACE_AUTOCLEAN / MAX_LOG_BYTES — auto-clean policy for EnsureFreeSpace.
//   KILL_STARTUP_LOGS      — delete dateless "no-NTP" logs on boot.
//   NO_LOG_CLEARING        — compile out all log rotation/cleanup (ClearOldLogs,
//                            EnsureFreeSpace, ...) to save flash. FreeSpaceBytes()
//                            and IsLowSpace() stay available either way.
//   LIONLOG_SMALL_BUFFER   — stack buffer for short lines (default 96); longer
//                            lines use a temporary exact-size heap allocation.
//
// ⚠️ ESP32 WITHOUT ASYNC_LOG is allowed ONLY in a firmware that logs from exactly
//    ONE FreeRTOS task — one for the whole firmware, not "one at a time". There is
//    no lock that can fix this: synchronous Log_P() opens, writes and closes the
//    shared member `_logFileSpiffs` in the caller's own context, so a second
//    logging task closes the File handle out from under the first one. That is
//    object corruption, not merely interleaved text.
//    In practice it means a cooperative design: no connector task (NO_WIFI_TASK),
//    a synchronous web server (async route callbacks arrive in the AsyncTCP task),
//    and no task of your own that logs. LionWifi turns both of those into #errors.
//    ASYNC_LOG lifts the restriction completely — Log_P() only queues the line, and
//    the single writer task owns the file. That is why it is the ESP32 default here.
//    ESP8266 is single-threaded, so none of this applies to it.
//
// What ASYNC_LOG costs and what it is safe against (established by measurement and by
// reading the shipped binaries, 18.11.2026 — do not re-derive it):
//
//   * The writer shares exactly ONE thing with the rest of the firmware: the
//     filesystem. It never touches application state, which is why a cooperative,
//     single-task firmware can adopt the async LOG without adopting an async web
//     server or anything else preemptive.
//   * LittleFS on ESP32 already serializes every VFS call on its own recursive mutex
//     (all 23 of open/read/write/close/lseek/stat/.../rename/unlink and the directory
//     calls, with portMAX_DELAY). So concurrent access cannot corrupt the filesystem —
//     a second task merely blocks inside the call. The FS semaphore here is NOT for
//     that: it guards SEQUENCES that must not interleave — a generation swap
//     (remove+rename+rename) against a directory walk, and a walk against the
//     creation or deletion of a file. Appending a line is not such a sequence, which
//     is why the synchronous per-line path deliberately does not take it.
//   * Batching is the real win, not the moved latency. Per line the cost is the
//     wrapper — a directory lookup on open, a cache flush and a metadata commit on
//     close, plus a block compaction when the metadata pair fills — so N lines in one
//     open/close cost far less than N separate cycles, and wear the flash less. On a
//     hub a single line was measured at up to ~700 ms of CPU when it hit a compaction;
//     the same lines batched are one such risk instead of sixteen.
//   * A batch forms from the rate difference, not from the notification count: the
//     producer needs microseconds, the writer tens of milliseconds, and the drain loop
//     runs until the queue is empty. In steady state (a line every few seconds) a
//     batch is one line and nothing is saved — bursts are where this pays.
//   * The queue cap is insurance for when the writer CANNOT write (the filesystem is
//     busy), not a throughput parameter. 16 is enough for a quiet node and far too
//     little for one that logs a burst while serving a file.
//
// ⚠️ One piece of reasoning that is NOT the library's to make: "while the web server
//    streams a file, no new lines can appear, because the handler runs in our own
//    cooperative task". That is true for a firmware built the way described above —
//    and false for any firmware with tasks of its own (its producers log
//    independently). Judge the exposure per project; the library must behave correctly
//    either way, which is why a failed FS lock keeps the queue instead of dropping it.
// =============================================================================

#if !defined(ESP8266) && !defined(ESP32)
#error "LionLogger targets ESP8266 and ESP32 only."
#endif

#include <Arduino.h>
#include <time.h>

// ---- Filesystem selection: LittleFS (define LFS) or SPIFFS (default) --------
#ifdef LFS
#include <LittleFS.h>
#define LIONLOG_FS LittleFS
#else
#ifdef ESP32
#include <SPIFFS.h>
#else
#include <FS.h>
#endif
#define LIONLOG_FS SPIFFS
#endif

#ifndef ESP32
// Async logging and task-name tagging need FreeRTOS; ESP8266 has neither.
#undef ASYNC_LOG
#undef TASK_NAME
#endif

#if defined(TASK_NAME)
#include <freertos/FreeRTOS.h>
#endif

#ifdef ASYNC_LOG
#include <RtosTask.h>
#include <Array.h>
// LIONLOG_QUEUE_BYTES switches the queue from heap Strings to a byte ring of that size,
// allocated once. It is the switch AND the size on purpose: there is no default, so a
// firmware that did not ask keeps the old queue untouched.
#ifdef LIONLOG_QUEUE_BYTES
#define LIONLOG_RING
#ifdef MAX_LOG_ENTRIES_NUMBER
#warning "MAX_LOG_ENTRIES_NUMBER is ignored: LIONLOG_QUEUE_BYTES sizes the log queue in bytes"
#endif
// A line may take at most a third of the ring (see RingMaxText), and the smallest ring
// must still hold an ordinary line with its prefix. The upper bound is not about RAM:
// record lengths are 16-bit, and a third of this is the largest one they can describe.
#if (LIONLOG_QUEUE_BYTES) < 512 || (LIONLOG_QUEUE_BYTES) > 196608
#error "LIONLOG_QUEUE_BYTES must be between 512 and 196608"
#endif
#endif
#ifndef MAX_LOG_ENTRIES_NUMBER
#define MAX_LOG_ENTRIES_NUMBER 16
#endif
//#define DETAILED_ASYNC_STATS
#ifndef CORE_LOG
#define CORE_LOG 0
#endif
// The writer wakes on a notification AND on this period. The timer is not a
// nicety: a run that could not take the FS lock now returns with the queue
// intact, and by then its notification is already spent (the event bit is
// cleared on wake). Without a tick those lines would wait for the next Log()
// call — which on a quiet node, or while a synchronous web handler streams a
// file, may be a long way off. 0 = wait for notifications only.
#ifndef LIONLOG_WRITER_TICK_MS
#define LIONLOG_WRITER_TICK_MS 1000
#endif
#endif

// Stack buffer for the timestamp prefix and short log lines. Lines longer than
// this fall back to a short-lived heap allocation sized exactly to the message.
#ifndef LIONLOG_SMALL_BUFFER
#define LIONLOG_SMALL_BUFFER 96
#endif

// Log rotation / cleanup (ClearOldLogs, EnsureFreeSpace, ...) is on by default.
// Define NO_LOG_CLEARING to compile it out — saves flash. FreeSpaceBytes() and
// IsLowSpace() stay available either way. Works in both logging modes: the sweep
// keeps the filesystem to itself (see ClearOldLogs) rather than relying on the
// writer being a separate task.
#ifndef NO_LOG_CLEARING
#define LOG_CLEARING_ENABLED
#endif

#ifdef LOG_CLEARING_ENABLED
#include <Array.h> // the cleanup helpers collect victims in an Array
#endif

#include "ILogger.h"

class MyLogger: public ILogger
#ifdef ASYNC_LOG
    , RtosTask
#endif
{
private:
    byte _targets;
    Level _level;
    char _fileName[17];
    uint16_t _errors = 0;
    bool _lowSpace = false; // latched: true while FS free space is below threshold
    File _logFileSpiffs;
#ifdef ESP32
    SemaphoreHandle_t _fsSemaphore;
#ifdef ASYNC_LOG
    SemaphoreHandle_t _semaphore;
#ifdef LIONLOG_RING
    // The ring. A record is a 16-bit length followed by that many bytes of text — the
    // line with its '\n' and terminating null, so the writer can hand it out as a C
    // string. A record never wraps: one that does not fit before the end of the buffer
    // starts at offset 0, and the bytes left behind are marked skipped (RING_SKIP in the
    // length field, or implied when fewer than two bytes remain).
    //
    // Everything below is guarded by `_semaphore`, with ONE exception: the text of the
    // record at `_tail` while `_pinned` is set. The writer reads that one without the
    // mutex, for as long as the flash write takes; nobody else may move `_tail` past it.
    uint8_t *_ring = nullptr; // allocated on the first line, not in the constructor: this
                              // is a global object, built before the heap knows of PSRAM
    size_t _head = 0;         // where the next record goes
    size_t _tail = 0;         // the oldest record
    size_t _used = 0;         // bytes from _tail to _head, skipped ones included
    size_t _usedPeak = 0;
    int _lines = 0;           // records in the ring
    bool _pinned = false;     // the writer is writing the record at _tail
    static const uint16_t RING_SKIP = 0xFFFF;
#else
    Queue<String *> _2Write;
#endif
    int _maxQueueSize = 0;
    // Lines the queue could not hold, since boot. Kept as a number rather than a
    // log line of its own: the overflow path must stay cheap (it runs exactly when
    // the system is already behind), so it only counts. The writer then reports
    // the total INSIDE a batch it has already opened — see FlushLostNotice().
    uint16_t _lost = 0;
#endif
#endif

public:
    // `pinCs` is a legacy/ignored parameter (was the SD chip-select pin); kept
    // so existing `MyLogger(targets, level, pin)` call sites still compile.
    MyLogger(byte targets = SerialPort, Level level = LvlDebug, int pinCs = -1)
#ifdef ASYNC_LOG
    // Waiting task WITH a period: TaskBody() runs on every TaskNotify() and, in
    // addition, every LIONLOG_WRITER_TICK_MS — see that macro for why the timer
    // is load-bearing and not decoration.
    : RtosTask(true, LIONLOG_WRITER_TICK_MS)
#endif
    {
        (void)pinCs;
        _targets = targets;
        _level = level;
        _fileName[sizeof(_fileName) - 1] = 0;

#ifdef ESP32
        _fsSemaphore = xSemaphoreCreateMutex();
#ifdef ASYNC_LOG
        _semaphore = xSemaphoreCreateMutex();
#endif
#endif
    }

    // Owns OS handles / open files / (async) a FreeRTOS task and is meant to be
    // a single global instance; copying would duplicate/double-free those.
    MyLogger(const MyLogger &) = delete;
    MyLogger &operator=(const MyLogger &) = delete;

    // `initSd` is a legacy/ignored parameter (there is no SD anymore); kept so
    // existing `Setup(false)` call sites still compile.
    void Setup(bool initSd = true)
    {
        (void)initSd;
#if defined(ESP32) && defined(LFS)
        if (!LittleFS.begin(true)) // format on failed mount (ESP32 only)
#else
        if (!LIONLOG_FS.begin())
#endif
            Serial.printf_P(PSTR("An Error has occurred while mounting the filesystem\n"));
        else
        {
#ifdef KILL_STARTUP_LOGS
            LIONLOG_FS.remove("/00-00-00.log");
            LIONLOG_FS.remove("/00-00-1970.log");
            LIONLOG_FS.remove("/01-01-1970.log");
            LIONLOG_FS.remove("/01-01-70.log");
#endif
            Serial.printf_P(PSTR("Filesystem started\n"));
        }

        Serial.printf_P(PSTR("***Logger Started, targets = %X, level = %d\n"), _targets, _level);
#ifdef TASK_NAME
        Serial.printf_P(PSTR("***Task names ON\n"));
#endif
#ifdef ASYNC_LOG
        Serial.printf_P(PSTR("***Async log ON\n"));
#endif
        if (_level == LvlNone)
            return;
        if (_targets & SerialPort)
            Serial.printf_P(PSTR("***Logging to COM port ON\n"));
        if (_targets & Spiffs)
            Serial.printf_P(PSTR("***Logging to filesystem ON\n"));
#ifdef ASYNC_LOG
        RtosTask::Setup("LOG", CORE_LOG, 1);
#endif
    }

    // Try to acquire the FS semaphore (ESP32 only). Returns true if acquired, false if it
    // timed out. No-op (true) on ESP8266, which has no such mutex.
    //
    // `waitMs = 0` makes it a pure attempt that never blocks. That exists for a caller in
    // a cooperative loop which must not stall for a second but also must not run while the
    // flash is being written — the LED strip on a hub is one: its frame is clocked out by
    // an RMT interrupt that is NOT IRAM-safe, so a flash write (which disables the cache)
    // starves it mid-frame and the strip latches garbage. Such a caller would rather skip
    // its turn than wait, and skipping is also what keeps a non-recursive mutex safe if it
    // is ever reached from a context that already holds this lock.
    bool TryLockFsSemaphore(uint32_t waitMs = 1000)
    {
#ifdef ESP32
        return xSemaphoreTake(_fsSemaphore, pdMS_TO_TICKS(waitMs)) == pdTRUE;
#else
        (void)waitMs;
        return true;
#endif
    }
    void UnlockFsSemaphore()
    {
#ifdef ESP32
        xSemaphoreGive(_fsSemaphore);
#endif
    }

    uint16_t GetErrorNo() { return _errors; }
    void ResetErrorNo() { _errors = 0; }

    // ---- Async queue, for a diagnostics page -----------------------------------------
    //
    // Declared UNCONDITIONALLY and answering zeros in a synchronous build on purpose:
    // a /status page that shows these must not have to know which mode the library was
    // compiled in. QueueCap() answers 0 when there is no queue at all, which is the
    // honest way to say "not applicable" without a second accessor to ask first.
    //
    // No locking: these are plain words read for display. A torn value here costs a
    // wrong digit on a page; taking the queue mutex to print it would let a diagnostics
    // page block the writer, which is a worse trade.
    int QueueDepth()
    {
#if defined(ESP32) && defined(ASYNC_LOG)
#ifdef LIONLOG_RING
        return _lines;
#else
        return _2Write.Count();
#endif
#else
        return 0;
#endif
    }
    // High-water mark since boot — the number that actually matters when choosing
    // MAX_LOG_ENTRIES_NUMBER: the instantaneous depth is almost always 0.
    int QueuePeak()
    {
#if defined(ESP32) && defined(ASYNC_LOG)
        return _maxQueueSize;
#else
        return 0;
#endif
    }
    uint16_t QueueLost()
    {
#if defined(ESP32) && defined(ASYNC_LOG)
        return _lost;
#else
        return 0;
#endif
    }
    // In LINES, so it is 0 for the byte ring as well: a ring has no line capacity to
    // report. A page that draws "depth/peak/cap" asks QueueBytesCap() for that mode.
    int QueueCap()
    {
#if defined(ESP32) && defined(ASYNC_LOG) && !defined(LIONLOG_RING)
        return MAX_LOG_ENTRIES_NUMBER;
#else
        return 0;
#endif
    }
    // The same three numbers in bytes; all zero unless the queue is a ring
    // (LIONLOG_QUEUE_BYTES). Used bytes include record headers and the skipped tail of
    // the buffer, so the peak can be compared with the cap directly.
    size_t QueueBytes()
    {
#ifdef LIONLOG_RING
        return _used;
#else
        return 0;
#endif
    }
    size_t QueueBytesPeak()
    {
#ifdef LIONLOG_RING
        return _usedPeak;
#else
        return 0;
#endif
    }
    size_t QueueBytesCap()
    {
#ifdef LIONLOG_RING
        return LIONLOG_QUEUE_BYTES;
#else
        return 0;
#endif
    }

#ifdef LOG_CLEARING_ENABLED
    bool KeepFile(const char *name, int d, int m, int y, int days)
    {
        // Keep "startup" (dateless / no-NTP) logs.
        if (strstr(name, "00-00-00.log") || strstr(name, "00-00-70.log") ||
            strstr(name, "01-01-70.log") || strstr(name, "01-01-1970.log"))
            return true;
        char fn[15];
        for (int i = 0; i < days; i++)
        {
            sprintf_P(fn, PSTR("%02d-%02d-%02d.log"), m, d, y);
            if (strstr(name, fn)) // Keep
                return true;
            // Subtract a day
            if (--d == 0)
            {
                if (--m == 0)
                {
                    --y;
                    m = 12;
                }
                if (m == 1 || m == 3 || m == 5 || m == 7 || m == 8 || m == 10 || m == 12)
                    d = 31;
                else if (m == 2)
                    d = 28; // This will fail every 4 years but who cares?
                else
                    d = 30;
            }
        }
        return false;
    }

    // Reset a single log file if it grew beyond maxBytes (size-based cleaning).
    void CapLogFile(const char *pathWithSlash, uint32_t maxBytes)
    {
        fs::FS &fs = LIONLOG_FS;
        if (!fs.exists(pathWithSlash))
            return;
        File f = fs.open(pathWithSlash, "r");
        if (!f)
            return;
        size_t sz = f.size();
        f.close();
        if (sz <= maxBytes)
            return;
        fs.remove(pathWithSlash); // next log entry recreates the file fresh
        Log_P(LvlInfo, PSTR("Capped log %s (was %lu > %lu bytes)"), pathWithSlash, (unsigned long)sz, (unsigned long)maxBytes);
    }

    // Size-cap the "dateless" logs only. Dated logs are rotated by ClearOldLogs;
    // the no-time logs are kept forever by KeepFile() and would otherwise grow
    // unbounded (e.g. when there's no NTP time, or in offline/guest mode).
    void CapDatelessLogIfNeeded(uint32_t maxBytes)
    {
        static const char *const datelessLogs[] = {
            "/01-01-70.log", "/00-00-00.log", "/00-00-70.log", "/01-01-1970.log"};
        for (unsigned i = 0; i < sizeof(datelessLogs) / sizeof(datelessLogs[0]); i++)
            CapLogFile(datelessLogs[i], maxBytes);
    }
#endif // LOG_CLEARING_ENABLED

    // Free bytes on the active filesystem.
    size_t FreeSpaceBytes()
    {
#if defined(ESP8266)
        fs::FS &fs = LIONLOG_FS;
        FSInfo fs_info;
        fs.info(fs_info);
        return fs_info.totalBytes - fs_info.usedBytes;
#else // ESP32
        return LIONLOG_FS.totalBytes() - LIONLOG_FS.usedBytes();
#endif
    }

    // Latched low-space state, updated by EnsureFreeSpace(). Cheap to read often
    // (e.g. from a status LED) without touching the filesystem.
    bool IsLowSpace() const { return _lowSpace; }

#ifdef LOG_CLEARING_ENABLED
    // Check free space; if below lowThreshold, log a warning, set the low-space
    // flag, and (with FS_LOW_SPACE_AUTOCLEAN) delete oldest logs until targetFree
    // is reached. Returns true when free space is OK (>= lowThreshold) afterwards.
    bool EnsureFreeSpace(uint32_t lowThreshold, uint32_t targetFree)
    {
        size_t free = FreeSpaceBytes();
        bool wasLow = _lowSpace;
        _lowSpace = free < lowThreshold;
        if (!_lowSpace)
        {
            if (wasLow)
                Log_P(LvlInfo, PSTR("FS space OK again: %lu"), (unsigned long)free);
            return true;
        }

        if (!wasLow)
            Log_P(LvlWarning, PSTR("Low FS space: %lu < %lu"), (unsigned long)free, (unsigned long)lowThreshold);

#ifdef FS_LOW_SPACE_AUTOCLEAN
        // Free space by deleting oldest dated logs (today's log is always kept).
#ifdef MAX_LOG_BYTES
        CapDatelessLogIfNeeded(MAX_LOG_BYTES);
#endif
        for (int i = 0; i < 32 && FreeSpaceBytes() < targetFree; i++)
            if (!ClearOldestLogIfNeeded(targetFree))
                break; // nothing left to delete

        free = FreeSpaceBytes();
        _lowSpace = free < lowThreshold;
        if (_lowSpace)
            Log_P(LvlError, PSTR("FS still low after cleanup: %lu < %lu"), (unsigned long)free, (unsigned long)lowThreshold);
        else
            Log_P(LvlInfo, PSTR("FS space recovered: %lu"), (unsigned long)free);
#else
        (void)targetFree; // auto-clean disabled: only warn + flag low space
#endif
        return !_lowSpace;
    }

    // Delete the single oldest dated *.log file if free space is below
    // freeSpaceNeeded. Returns true if a file was deleted. EnsureFreeSpace()
    // calls this in a loop, so one call frees one file.
    bool ClearOldestLogIfNeeded(uint32_t freeSpaceNeeded)
    {
#if defined(ESP8266)
        if (FreeSpaceBytes() >= freeSpaceNeeded)
        {
            Log_P(LvlInfo, PSTR("Have enough space on FS: >= %lu"), (unsigned long)freeSpaceNeeded);
            return false;
        }
        Log_P(LvlInfo, PSTR("Little space on FS: < %lu, deleting oldest log file"), (unsigned long)freeSpaceNeeded);
        // Never delete the log we are currently writing (today's file).
        String currentLog(GetLogFileName(true));
        Dir dir = LIONLOG_FS.openDir("/");
        int om = 13, od = 32, oy = 100;
        while (dir.next())
        {
            bool log = dir.fileName().endsWith(F(".log"));
            if (!log)
                continue; // Not log
            if (dir.fileName() == currentLog)
                continue; // Skip today's / active log file
            int m, d, y;
            sscanf(dir.fileName().c_str(), "/%02d-%02d-%02d", &m, &d, &y);
            if (y > oy)
                continue;
            if (y == oy && m > om)
                continue;
            if (y == oy && m == om && d > od)
                continue;
            od = d;
            om = m;
            oy = y;
        }
        if (oy == 100) // Ups
        {
            Log_P(LvlWarning, PSTR("No deletable log files (keeping today's), nothing to clear"));
            return false;
        }
        char fn[32];
        sprintf_P(fn, PSTR("/%02d-%02d-%02d.log"), om, od, oy);
        if (currentLog == fn) // Safety: never remove the active log
        {
            Log_P(LvlWarning, PSTR("Oldest log is today's (%s), keeping it"), fn);
            return false;
        }
        bool ok = LIONLOG_FS.remove(fn);
        Log_P(LvlInfo, PSTR("Deleted %s: %d"), fn, ok);
        return ok;
#else // ESP32
        if (FreeSpaceBytes() >= freeSpaceNeeded)
        {
            Log_P(LvlInfo, PSTR("Have enough space on FS: >= %lu"), (unsigned long)freeSpaceNeeded);
            return false;
        }
        Log_P(LvlInfo, PSTR("Little space on FS: < %lu, deleting oldest log file"), (unsigned long)freeSpaceNeeded);

        // Never delete the log we are currently writing (today's file). Copy the
        // name out: GetLogFileName() hands back the shared _fileName buffer.
        String currentLog(GetLogFileName(true));
        const char *current = currentLog.c_str() + 1; // drop the leading slash

        // The scan and the delete both run under the FS semaphore, with progress on
        // Serial only — the same contract as ClearOldLogs, and for the same reasons.
        if (!TryLockFsSemaphore())
        {
            Serial.println(F("!!!Logger: FS semaphore lock timeout in ClearOldestLogIfNeeded, skipping"));
            return false;
        }

        char oldest[32];
        oldest[0] = 0;
        int om = 13, od = 32, oy = 100;
        File dir = LIONLOG_FS.open("/");
        File file;
        while (file = dir.openNextFile())
        {
            const char *name = file.name();
            if (*name == '/')
                ++name; // cores differ on whether the listing carries the slash
            size_t len = strlen(name);
            if (len < 5 || len >= sizeof(oldest) || strcmp(name + len - 4, ".log"))
                continue; // Not a log (or a name we could not hold to delete later)
            if (!strcmp(name, current))
                continue; // Skip today's / active log file
            int m, d, y;
            // Unlike the ESP8266 branch this checks the conversion count: a *.log
            // with an off-format name would otherwise feed uninitialised m/d/y into
            // the comparison below and could win the "oldest" contest.
            if (sscanf(name, "%02d-%02d-%02d", &m, &d, &y) != 3)
                continue;
            if (y > oy)
                continue;
            if (y == oy && m > om)
                continue;
            if (y == oy && m == om && d > od)
                continue;
            od = d;
            om = m;
            oy = y;
            // Keep the name as listed rather than rebuilding it from m/d/y: an
            // unpadded "1-2-3.log" would rebuild as "01-02-03.log" and delete a
            // different (or non-existent) file.
            strcpy(oldest, name);
        }
        dir.close();

        bool ok = false;
        char path[sizeof(oldest) + 1]; // "/" + name + NUL
        path[0] = 0;
        if (oldest[0])
        {
            snprintf_P(path, sizeof(path), PSTR("/%s"), oldest);
            ok = LIONLOG_FS.remove(path);
            Serial.printf_P(PSTR("Deleting FS log %s: %d\n"), path, ok);
        }
        UnlockFsSemaphore();

        if (!oldest[0])
        {
            Log_P(LvlWarning, PSTR("No deletable log files (keeping today's), nothing to clear"));
            return false;
        }
        Log_P(LvlInfo, PSTR("Deleted %s: %d"), path, ok);
        return ok;
#endif
    }

    // Delete dated logs older than `days`.
    void ClearOldLogs(int days = 7)
    {
        if (!(_targets & Spiffs))
        {
            Log_P(LvlInfo, PSTR("Not clearing old logs as logging to FS disabled"));
            return;
        }

        time_t now;
        time(&now);
        struct tm *tm = localtime(&now);
        int d = tm->tm_mday;
        int m = tm->tm_mon + 1;
        int y = tm->tm_year - 100;

        Log_P(LvlInfo, PSTR("Deleting %d days old logs..."), days);

#if defined(ESP8266)
        Dir dir = LIONLOG_FS.openDir("/");
        Array<String *> toDel;
        int count = 0;
        while (dir.next())
        {
            bool log = dir.fileName().endsWith(F(".log"));
            ++count;
            if (!log)
                continue; // Not log
            if (!KeepFile(dir.fileName().c_str(), d, m, y, days))
                toDel += new String(dir.fileName());
        }
        Log_P(LvlInfo, PSTR("Listed %d files, %d will be deleted"), count, toDel.Length());
        for (int i = 0; i < toDel.Length(); i++)
        {
            Log_P(LvlInfo, PSTR("Deleting FS log %s"), toDel[i]->c_str());
            LIONLOG_FS.remove(toDel[i]->c_str());
            delete toDel[i];
        }
#endif

#if defined(ESP32)
        // Progress is reported over Serial, never through Log_P(), for the whole
        // locked section — in either logging mode, and for two separate reasons:
        //   * the directory handle is open and being walked, and appending to
        //     today's .log mid-sweep can disturb that iteration (sync mode);
        //   * the writer task needs _fsSemaphore, which we are holding (async
        //     mode) — that is the deadlock this comment used to warn about.
        // The summary line at the end is logged normally, after the unlock.
        size_t nDeleted = 0;
        if (!TryLockFsSemaphore())
        {
            Serial.println(F("!!!Logger: FS semaphore lock timeout in ClearOldLogs, skipping FS cleanup"));
        }
        else
        {
            File dir = LIONLOG_FS.open("/");
            Array<String *> toDel;
            int count = 0;
            File file;
            while (file = dir.openNextFile())
            {
                bool log = String(file.name()).endsWith(F(".log"));
                ++count;
                if (!log)
                    continue; // Not log
                if (!KeepFile(file.name(), d, m, y, days))
                    toDel += new String(String("/") + file.name());
            }
            // Use Serial directly while holding the semaphore (Log_P would deadlock).
            nDeleted = toDel.Length();
            Serial.printf_P(PSTR("Listed %d files, %d will be deleted\n"), count, toDel.Length());
            for (int i = 0; i < toDel.Length(); i++)
            {
                Serial.printf_P(PSTR("Deleting FS log %s\n"), toDel[i]->c_str());
                LIONLOG_FS.remove(toDel[i]->c_str());
                delete toDel[i];
            }
            UnlockFsSemaphore();
        }
        Log_P(LvlDebug, PSTR("ClearOldLogs finished, deleted %u"), (unsigned)nDeleted);
#endif
    }

    // Legacy-compatible overload: the old API was ClearOldLogs(days, sd, spiffs).
    // SD is no longer supported, so `sd` is ignored; `spiffs` still gates the
    // (only) filesystem cleanup.
    void ClearOldLogs(int days, bool sd, bool spiffs)
    {
        (void)sd;
        if (spiffs)
            ClearOldLogs(days);
    }
#endif // LOG_CLEARING_ENABLED

#ifdef ASYNC_LOG
#ifdef LIONLOG_RING
    // ---- The byte ring (LIONLOG_QUEUE_BYTES) ----------------------------------------
    //
    // Longest text a record may carry, '\n' and null included: a third of the ring.
    // Why a third and not "whatever fits": the record being written to flash is pinned,
    // it can be neither dropped nor moved, and a new record must lie in one piece on one
    // side of it. With a pinned record of length L in the worst place the free space is
    // two pieces of (N - L) / 2, and a new record of the same L fits one of them only if
    // L <= N / 3. Up to that size a line is lost to a full ring and to nothing else;
    // above it, placement would depend on where the pinned record happens to sit.
    static size_t RingMaxText() { return (size_t)(LIONLOG_QUEUE_BYTES) / 3 - 2; }

    uint16_t RingLenAt(size_t at) const
    {
        uint16_t n;
        memcpy(&n, _ring + at, sizeof(n)); // records are not aligned
        return n;
    }

    // Step _tail over the record it points at — the record is gone after this. Queue
    // mutex held; never called while that record is pinned, except by RingUnpin().
    void RingAdvanceTail()
    {
        const size_t N = LIONLOG_QUEUE_BYTES;
        const size_t rec = (size_t)RingLenAt(_tail) + sizeof(uint16_t);
        _tail += rec;
        _used -= rec;
        _lines--;
        if (_lines == 0)
        {
            // Empty: start over from offset 0. In steady state (a line every few seconds,
            // written at once) every record therefore begins at 0 and nothing is ever
            // skipped; the wrap logic only works during bursts.
            _head = _tail = 0;
            _used = 0;
            return;
        }
        // The next record is either right here or, if the producer had no room before
        // the end of the buffer, at offset 0. The length is not read when fewer than two
        // bytes remain — the producer could not have written a marker there either.
        if (N - _tail < sizeof(uint16_t) || RingLenAt(_tail) == RING_SKIP)
        {
            _used -= N - _tail;
            _tail = 0;
        }
    }

    // Producer, step 1: make room for `textLen` bytes of text (at most RingMaxText())
    // and return where to put them. NULL = the line is lost, and has been counted.
    //
    // ON SUCCESS THE QUEUE MUTEX IS HELD. The caller formats the line in place and calls
    // RingEnd(). Holding the mutex across one vsnprintf is deliberate: the record is
    // already linked into the ring, and the writer must not see it half-written.
    char *RingBegin(size_t textLen)
    {
        if (xSemaphoreTake(_semaphore, pdMS_TO_TICKS(1000)) != pdTRUE)
        {
            Serial.println(F("!!!Logger: dropping log entry\n"));
            return NULL;
        }
        const size_t N = LIONLOG_QUEUE_BYTES;
        if (!_ring)
            _ring = (uint8_t *)malloc(N); // once; a failure is retried on the next line

        const size_t rec = textLen + sizeof(uint16_t);
        size_t at = 0, skip = 0;
        bool fits = false;
        while (_ring)
        {
            // In one piece at _head, or from offset 0 with the rest of the buffer skipped.
            // Recomputed on every pass: dropping the last record resets _head.
            at = _head;
            skip = 0;
            if (N - at < rec)
            {
                skip = N - at;
                at = 0;
            }
            // Everything in use lies between _tail and _head, so the new bytes — skipped
            // ones included — fit exactly when that many are free.
            if (skip + rec <= N - _used)
            {
                fits = true;
                break;
            }
#ifndef LIONLOG_DROP_NEWEST
            // Full: the OLDEST line goes (a log is read backwards from the event) — unless
            // the writer has it pinned. Then nothing can be dropped at all, because room
            // is only ever reclaimed from the tail, and the arriving line is lost instead.
            if (!_pinned && _lines > 0)
            {
                RingAdvanceTail();
                if (_lost < 0xFFFF)
                    _lost++;
                Serial.printf("!!!SKIPPED LOG (oldest, %u total)\n", (unsigned)_lost);
                continue;
            }
#endif
            break;
        }
        if (!fits)
        {
            if (_lost < 0xFFFF)
                _lost++;
            Serial.printf("!!!SKIPPED LOG (newest, %u total)\n", (unsigned)_lost);
            xSemaphoreGive(_semaphore);
            return NULL;
        }

        if (skip >= sizeof(uint16_t))
        {
            const uint16_t marker = RING_SKIP;
            memcpy(_ring + _head, &marker, sizeof(marker));
        }
        const uint16_t len = (uint16_t)textLen;
        memcpy(_ring + at, &len, sizeof(len));
        _head = at + rec;
        if (_head == N)
            _head = 0;
        _used += skip + rec;
        _lines++;
        return (char *)(_ring + at + sizeof(uint16_t));
    }

    // Finish a record of `len` bytes whose last two are still unwritten: '\n' and the
    // null — or, for a line that had to be shortened to RingMaxText(), a visible mark
    // over its last bytes. A cut line must say so in the file: a silently shortened
    // line reads as a complete one.
    static void RingSeal(char *text, size_t len, bool cut)
    {
        static const char mark[] = " [cut]\n"; // sizeof counts the null too
        if (cut)
            memcpy(text + len - sizeof(mark), mark, sizeof(mark));
        else
        {
            text[len - 2] = '\n';
            text[len - 1] = 0;
        }
    }

    // Producer, step 2: the line is in place. Releases the queue mutex.
    void RingEnd()
    {
        if (_used > _usedPeak)
            _usedPeak = _used;
        if (_lines > _maxQueueSize)
        {
            _maxQueueSize = _lines;
            Serial.printf("*!* New max log queue count: %d\n", _maxQueueSize);
        }
        xSemaphoreGive(_semaphore);
        TaskNotify();
    }

    // Writer: pin the oldest record and return its text, NULL when the ring is empty.
    // Queue mutex held. The text stays valid, and readable WITHOUT the mutex, until
    // RingUnpin().
    const char *RingPin()
    {
        if (_lines == 0)
            return NULL;
        _pinned = true;
        return (const char *)(_ring + _tail + sizeof(uint16_t));
    }

    // Writer: the pinned record is in the file — release it. Queue mutex held.
    void RingUnpin()
    {
        _pinned = false;
        RingAdvanceTail();
    }
#else
    void Add2Write(String *str)
    {
        if (xSemaphoreTake(_semaphore, pdMS_TO_TICKS(1000)) != pdTRUE)
        {
            Serial.println(F("!!!Logger: dropping log entry\n"));
            delete str;
            return;
        }
        if (_2Write.Count() >= MAX_LOG_ENTRIES_NUMBER) // Ups
        {
            // Which line dies when the queue is full.
            //
            // By default the OLDEST one does: diagnostics are read backwards from the
            // event, so losing the newest lines is losing exactly the ones that were
            // wanted. The cost is one Pop() — a memmove of at most
            // MAX_LOG_ENTRIES_NUMBER pointers — on a path that is already pathological.
            //
            // -D LIONLOG_DROP_NEWEST buys that back: dropping the arriving line is one
            // delete and nothing else. The flag names the deviation, not the norm, so a
            // node that needs the cheap path says so out loud.
            //
            // Either way we only COUNT the loss here and never log it: this runs when
            // the writer is already behind, and a line about a lost line would need the
            // very queue that is full. The notice goes out from the writer instead.
            if (_lost < 0xFFFF)
                _lost++;
#ifdef LIONLOG_DROP_NEWEST
            Serial.printf("!!!SKIPPED LOG (newest, %u total)\n", (unsigned)_lost);
            delete str;
#else
            String *oldest = _2Write.Pop();
            delete oldest; // Pop() on a non-empty queue cannot be NULL — Count() checked above
            Serial.printf("!!!SKIPPED LOG (oldest, %u total)\n", (unsigned)_lost);
            _2Write.Push(str);
            // Deliberately NO TaskNotify() here, although a line was just enqueued: a full
            // queue means the writer is already behind or stalled on the FS, and poking it
            // changes nothing. LIONLOG_WRITER_TICK_MS brings it back anyway.
#endif
        }
        else
        {
            _2Write.Push(str);
            if (_2Write.Count() > _maxQueueSize)
            {
                _maxQueueSize = _2Write.Count();
                Serial.printf("*!* New max log queue count: %d\n", _maxQueueSize);
            }
            TaskNotify();
        }
        xSemaphoreGive(_semaphore);
    }
#endif // LIONLOG_RING

    virtual void TaskBody()
    {
        int cnt = 0;
        bool filesOpened = false;

        // Nothing to write — leave BEFORE touching the FS semaphore. Since the task also
        // wakes on a timer, every idle tick would otherwise take the filesystem mutex for
        // nothing, and that mutex is shared with the web server and with SafeFile's
        // generation swap: an empty wake-up could make a page answer "Server Busy" or a
        // settings save report failure. Reading the depth without the queue mutex is safe
        // here — a wrong answer only costs one wasted or one deferred wake-up, and the
        // timer covers both.
        //
        // `_lost` is in the condition so an outstanding loss notice cannot be stranded by
        // an empty queue. That state should be unreachable (a line is only ever dropped
        // while the queue is FULL, and the run that empties it writes the notice), but the
        // check costs one word and removes the need to trust that argument.
#ifdef LIONLOG_RING
        if (_lines == 0 && _lost == 0)
            return;
#else
        if (_2Write.Count() == 0 && _lost == 0)
            return;
#endif

        // Lock FS semaphore for the entire batch - held while opening files,
        // writing all entries, and closing files.
        if (!TryLockFsSemaphore())
        {
            // Could not get the filesystem: come back later with the queue INTACT.
            //
            // It used to drain the queue to Serial and delete it, which on a node whose
            // serial port nobody watches is simply silent loss — and it happened at the
            // worst possible moment, while something else (a file download, a config
            // save) was holding the FS. Lines are cheap to keep and impossible to
            // recover, so keeping them is the only defensible choice.
            //
            // Nothing re-arms the notification here: the event bit was consumed by the
            // wake-up that brought us in. LIONLOG_WRITER_TICK_MS is what guarantees the
            // retry — with the tick disabled (0) these lines wait for the next Log()
            // call, which is why 0 is a deliberate choice and not a tuning knob.
            Serial.println(F("!!!Logger: FS semaphore lock timeout, keeping queue for later"));
            return;
        }

        // A gap belongs IN the file, not only on a serial port nobody reads. Written
        // first, because the lines that were dropped are older than the ones about to go
        // out (the default policy drops from the front of the queue), so this is where
        // the hole actually is.
        //
        // It costs one extra line inside a batch that is opened anyway — no extra
        // open/close, which is the whole reason the counting is split from the
        // reporting. Its timestamp is the moment of the FLUSH, not of the loss; the
        // surrounding lines bracket the real window.
        //
        // Read and cleared under the QUEUE mutex, not bare: `_lost` is incremented there
        // too, and a read-modify-write race would quietly forgive a loss. Taking the
        // queue mutex while holding the filesystem one is the order this file already
        // uses below, in the drain loop — not a new nesting.
        uint16_t lost = 0;
        if (xSemaphoreTake(_semaphore, pdMS_TO_TICKS(1000)) == pdTRUE)
        {
            lost = _lost;
            _lost = 0;
            xSemaphoreGive(_semaphore);
        }
        if (lost > 0)
        {
            PrepareLogEntry();
            filesOpened = true;
            char notice[LIONLOG_SMALL_BUFFER];
            PrepareTimestamp(LvlError, notice);
            size_t at = strlen(notice);
#ifdef LIONLOG_RING
            snprintf_P(notice + at, sizeof(notice) - at,
                       PSTR("!!! %u log line(s) lost: queue of %u bytes was full\n"),
                       (unsigned)lost, (unsigned)(LIONLOG_QUEUE_BYTES));
#else
            snprintf_P(notice + at, sizeof(notice) - at,
                       PSTR("!!! %u log line(s) lost: queue of %d was full\n"),
                       (unsigned)lost, (int)MAX_LOG_ENTRIES_NUMBER);
#endif
            Write2Log(notice);
            // `_lost` was already zeroed above, under the queue mutex. A second
            // `_lost -= lost` used to stand here: on an unsigned counter that turned 0
            // into 65536 - lost, and the writer then reported a phantom loss on every
            // tick, alternating between that number and the real one.
        }

#ifdef LIONLOG_RING
        while (true)
        {
            if (xSemaphoreTake(_semaphore, pdMS_TO_TICKS(5000)) != pdTRUE)
                break;
            const char *text = RingPin();
            xSemaphoreGive(_semaphore);
            if (text == NULL)
                break;

            if (!filesOpened)
            {
                PrepareLogEntry();
                filesOpened = true;
            }

            // Straight from the ring, without the queue mutex: this is the slow part (a
            // flash write, up to hundreds of milliseconds on a compaction), and producers
            // must keep queueing meanwhile. The pin is what makes it safe.
            Write2Log(text);

            // No timeout here, unlike everywhere else: giving up would leave the record
            // pinned forever, and with it the whole ring. The wait is bounded anyway — a
            // producer holds this mutex for one vsnprintf.
            xSemaphoreTake(_semaphore, portMAX_DELAY);
            RingUnpin();
            xSemaphoreGive(_semaphore);
            ++cnt;
        }
#else
        while (true)
        {
            if (xSemaphoreTake(_semaphore, pdMS_TO_TICKS(5000)) != pdTRUE)
                break;
            String *str = _2Write.Pop();
            xSemaphoreGive(_semaphore);
            if (str == NULL)
                break;

            if (!filesOpened)
            {
                PrepareLogEntry();
                filesOpened = true;
            }

            Write2Log(str->c_str());
            delete str;
            ++cnt;
        }
#endif

        if (filesOpened)
            FinishLogEntry(false);
        UnlockFsSemaphore();
    }
#endif

    virtual void Log_P(Level level, const char *format, ...)
    {
        if (_level > level)
            return;

        // Format the timestamp prefix into a small stack buffer, then measure
        // the message body (vsnprintf with a NULL/0 buffer returns the length it
        // would write) so the line can be sized exactly.
        char small[LIONLOG_SMALL_BUFFER];
        PrepareTimestamp(level, small);
        int prefixLen = strlen(small);

        va_list ap;
        va_start(ap, format);
        int bodyLen = vsnprintf_P(NULL, 0, format, ap);
        va_end(ap);
        if (bodyLen < 0)
            bodyLen = 0;
        int total = prefixLen + bodyLen + 1; // including the terminating null

#if defined(LIONLOG_RING)
        // ESP32 async, byte ring: format straight into the queue — no allocation at all.
        (void)total;
        size_t need = (size_t)prefixLen + (size_t)bodyLen + 2; // '\n' and the null
        const bool cut = need > RingMaxText();
        if (cut)
            need = RingMaxText();
        char *buffer = RingBegin(need);
        if (!buffer)
            return; // lost and counted — see RingBegin()
        memcpy(buffer, small, prefixLen);
        va_start(ap, format);
        // Size leaves the last byte for RingSeal(): vsnprintf's own null lands where the
        // '\n' goes, and on a cut line it simply stops early.
        vsnprintf_P(buffer + prefixLen, need - 1 - prefixLen, format, ap);
        va_end(ap);
        RingSeal(buffer, need, cut);
        RingEnd();
#elif defined(ASYNC_LOG)
        // ESP32 async: own the line in a heap String so it can be queued.
        String *logEntry = new String();
        if (!logEntry->reserve(total + 1)) // +1 for the trailing '\n'
        {
            delete logEntry;
            return;
        }
        char *buffer = (char *)logEntry->c_str();
        memcpy(buffer, small, prefixLen);
        va_start(ap, format);
        vsnprintf_P(buffer + prefixLen, bodyLen + 1, format, ap);
        va_end(ap);
        *logEntry = buffer; // resync the String length to the written bytes
        *logEntry += "\n";
        Add2Write(logEntry);
#else
        // Sync: use the small stack buffer for typical lines; for longer ones
        // fall back to an exact-size heap buffer freed right away (so it churns
        // a same-sized block at worst, not lasting fragmentation).
        PrepareLogEntry();
        char *buffer = small;
        char *heap = NULL;
        if (total > (int)sizeof(small))
        {
            heap = (char *)malloc(total);
            if (heap)
            {
                memcpy(heap, small, prefixLen);
                buffer = heap;
            }
            // else: malloc failed — keep `small`; the message will be truncated.
        }
        int cap = (buffer == small ? (int)sizeof(small) : total);
        va_start(ap, format);
        vsnprintf_P(buffer + prefixLen, cap - prefixLen, format, ap);
        va_end(ap);
        Write2Log(buffer);
        FinishLogEntry();
        if (heap)
            free(heap);
#endif
    }

    virtual void Log(Level level, const char *data)
    {
        if (_level > level)
            return;
        char prefix[LIONLOG_SMALL_BUFFER];
        PrepareTimestamp(level, prefix);

#ifndef ASYNC_LOG
        // No concatenation: write the prefix and the caller's data directly.
        PrepareLogEntry();
        Write2Log(prefix);
        Write2Log(data);
        FinishLogEntry();
#elif defined(LIONLOG_RING)
        const size_t prefixLen = strlen(prefix);
        size_t need = prefixLen + strlen(data) + 2; // '\n' and the null
        const bool cut = need > RingMaxText();
        if (cut)
            need = RingMaxText();
        char *buffer = RingBegin(need);
        if (!buffer)
            return; // lost and counted — see RingBegin()
        memcpy(buffer, prefix, prefixLen);
        memcpy(buffer + prefixLen, data, need - 2 - prefixLen);
        RingSeal(buffer, need, cut);
        RingEnd();
#else
        auto str = new String();
        if (!str->reserve(strlen(prefix) + strlen(data) + 2)) // +2: '\n' and null
        {
            delete str;
            return;
        }
        *str = prefix;
        *str += data;
        *str += '\n';
        Add2Write(str);
#endif
    }

    const char *GetLogFileName(bool includeSlash = false)
    {
        char *p = _fileName;
        if (includeSlash)
            *(p++) = '/';
        struct tm *timeinfo;
        time_t now;
        time(&now);
        timeinfo = localtime(&now);
        snprintf_P(p, sizeof(_fileName) - 1, PSTR("%02d-%02d-%02d.log"), timeinfo->tm_mon + 1, timeinfo->tm_mday, timeinfo->tm_year > 100 ? timeinfo->tm_year - 100 : timeinfo->tm_year);
        return _fileName;
    }

private:
    void PrepareLogEntry()
    {
        if (_targets & Spiffs)
        {
            _logFileSpiffs = LIONLOG_FS.open(GetLogFileName(true), "a");
            if (!_logFileSpiffs)
            {
                ++_errors;
                Serial.print(F("Can't open "));
                Serial.println(GetLogFileName());
            }
        }
    }

    char LevelLetter(Level level)
    {
        switch (level)
        {
        case LvlDebug:
            return 'D';
        case LvlInfo:
            return 'I';
        case LvlWarning:
            return 'W';
        case LvlError:
            return 'E';
        default:
            return 'F';
        }
    }

    void PrepareTimestamp(Level level, char *buffer)
    {
        char chLvl = LevelLetter(level);
        struct tm *timeinfo;
        time_t now = time(NULL);
        timeinfo = localtime(&now);
        sprintf_P(buffer, PSTR("%c %02d:%02d:%02d "), chLvl, timeinfo->tm_hour, timeinfo->tm_min, timeinfo->tm_sec);
#ifdef TASK_NAME
        auto h = xTaskGetCurrentTaskHandle();
#ifdef TASK_NAME_LIMIT
        sprintf_P(buffer + strlen(buffer), PSTR("%.*s-%d "), TASK_NAME_LIMIT, pcTaskGetTaskName(h), xPortGetCoreID());
#else
        sprintf_P(buffer + strlen(buffer), PSTR("%s-%d "), pcTaskGetTaskName(h), xPortGetCoreID());
#endif
#endif
    }

    void Write2Log(const char *str)
    {
        if (_targets & SerialPort)
            Serial.print(str);
        if (_targets & Spiffs)
            _logFileSpiffs.print(str);
    }

    void FinishLogEntry(bool cr = true)
    {
        if (_targets & Spiffs)
        {
            if (cr)
                _logFileSpiffs.println();
            _logFileSpiffs.close();
        }
        if (cr)
            Serial.println();
    }
};

extern MyLogger Logger;
