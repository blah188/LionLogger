#pragma once

#if defined(ESP8266) || defined (ESP32)
// Have plenty of RAM, expand...
#define GLOBAL_CHAR_BUFFER_SIZE 512
#else
#define GLOBAL_CHAR_BUFFER_SIZE 128
#endif
extern char GlobalCharBuffer[GLOBAL_CHAR_BUFFER_SIZE+1];

#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
#ifdef SDFAT
    //#define SPI_DRIVER_SELECT 2
    #include <SdFat.h>
    extern SdFat SD;
    #define SD_FILE_READ O_RDONLY
    #define SD_FILE_WRITE (O_RDWR | O_CREAT | O_AT_END)
    #define MySdFile File32
#else
    #include <SPI.h>
    #include <SD.h>
    #define SD_FILE_READ "r"
    #define SD_FILE_WRITE "w"
    #define MySdFile File
#endif
#endif
#include <DateTimeProvider.h>

#if defined(ESP8266) || defined(ESP32)

#ifdef LFS
#ifdef ESP32
#include <LittleFS.h>
//#include <esp_littlefs.h>
//#define LittleFS LITTLEFS
#else
#include <LittleFS.h>
#endif
#else
#ifdef ESP32
#include <SPIFFS.h>
#else
#include <FS.h>
#endif
#endif

#endif

#ifndef ESP32
// This is useless without esp32
#undef ASYNC_LOG
#undef TASK_NAME
#endif

#if defined(TASK_NAME) 
#include <freertos/FreeRTOS.h>
#endif

#ifdef ASYNC_LOG
#include <RtosTask.h>
#include <Array.h>
#ifndef MAX_LOG_ENTRIES_NUMBER
#define MAX_LOG_ENTRIES_NUMBER 16
#endif
//#define DETAILED_ASYNC_STATS
#ifndef CORE_LOG
#define CORE_LOG 0
#endif
#endif

// Undef to save memory/flash
#define LOG_CLEARING_ENABLED

#if defined (__AVR_ATtiny85__) || (!defined(ESP8266) && !defined(ESP32) && defined(NO_SD))
#undef LOG_CLEARING_ENABLED
#endif

#ifdef LOG_CLEARING_ENABLED
#include <Array.h>
#endif


#include "ILogger.h"

class MyLogger: public ILogger
#ifdef ASYNC_LOG
    , RtosTask
#endif
{
private:
    DateTimeProvider *_dt = NULL;
    byte _targets;
    uint8_t _pinCs;
    Level _level;
    char _fileName[17];
    static const char LevelLetters[5];
    uint16_t _errors = 0;
    bool _lowSpace = false; // latched: true while FS free space is below threshold
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
    bool _sd;
    MySdFile _logFile;
#endif
#if defined(ESP8266) || defined(ESP32)
    File _logFileSpiffs;
#endif
#ifdef ESP32
    SemaphoreHandle_t _fsSemaphore;
#ifdef ASYNC_LOG
    SemaphoreHandle_t _semaphore;
#endif
#endif
#ifdef ASYNC_LOG
    Queue<String *> _2Write;
    int _maxQueueSize = 0;
#endif
#ifdef ASYNC_LOG
#endif

public:
    MyLogger(byte targets = SerialPort, Level level = LvlDebug, uint8_t pinCs = 10)
#ifdef ASYNC_LOG
    : RtosTask(true)
#endif
    {
        _targets = targets;
        _level = level;
        _pinCs = pinCs;

        _fileName[sizeof(_fileName)-1] = 0;

#ifdef ESP32
        _fsSemaphore = xSemaphoreCreateMutex();
#ifdef ASYNC_LOG
        _semaphore = xSemaphoreCreateMutex();
#endif
#endif
    }

    void Setup(bool initSd = true)
    {

#ifdef LFS
#ifdef ESP32
        if (!LittleFS.begin(true))
#else
        if (!LittleFS.begin())
#endif        
            Serial.printf_P( PSTR("An Error has occurred while mounting LittleFS\n"));
        else
        {
#ifdef KILL_STARTUP_LOGS
            LittleFS.remove("00-00-00.log");
            LittleFS.remove("00-00-1970.log");
            LittleFS.remove("01-01-1970.log");
            LittleFS.remove("01-01-70.log");
#endif
            Serial.printf_P(PSTR("LittleFS started\n"));
        }
#endif
#ifdef USE_SPIFFS
        if (!SPIFFS.begin())
            Serial.printf_P(PSTR("An Error has occurred while mounting SPIFFS\n"));
        else
        {
#ifdef KILL_STARTUP_LOGS
            SPIFFS.remove("/00-00-00.log");
            SPIFFS.remove("/00-00-1970.log");
            SPIFFS.remove("/01-01-1970.log");
            SPIFFS.remove("/01-01-70.log");
#endif
            Serial.printf_P(PSTR("SPIFFS started\n"));
        }
#endif

        Serial.printf_P(PSTR("***Logger Started, tarets = %X, level = %d\n"), _targets, _level);
#ifdef TASK_NAME        
        Serial.printf_P(PSTR("***Task names ON\n"));
#endif
#ifdef ASYNC_LOG        
        Serial.printf_P(PSTR("***Async log ON\n"));
#endif

#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
        if (initSd)
        {
#ifdef SDFAT
            _sd = SD.begin(SdSpiConfig(_pinCs, DEDICATED_SPI, SD_SCK_MHZ(16)));
#else
#ifdef SD_HALF_SPEED
            _sd = SD.begin(_pinCs, SPI, 4000000);
#else
            _sd = SD.begin(_pinCs);
#endif            
#endif
        }
        if (_sd)
            Serial.printf_P(PSTR("***SD card initialized\n"));
        else
            Serial.printf_P(PSTR("!!!SD card failed or not present\n"));
#endif
        if (_level == LvlNone)
            return;
        if (_targets & SerialPort)
            Serial.printf_P(PSTR("***Logging to COM port ON\n"));

        if (_targets & SdCard)
        {
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
            if (_sd)
                Serial.printf_P(PSTR("***Logging to SD card ON\n"));
            else
            {
                Serial.printf_P(PSTR("!!!Logging to SD card OFF due to card error\n"));
                _targets &= ~SdCard;
            }
#else
            Serial.printf_P(PSTR("Logging to SD unavailable\n"));
#endif
        }

        if (_targets & Spiffs)
        {
#if !defined(ESP8266) && !defined(ESP32)
            Serial.printf_P(PSTR("!!!Logging to SPIFFS unavailable\n"));
            _targets &= ~Spiffs;
#else
            Serial.printf_P(PSTR("***Logging to SPIFFS card ON\n"));
#endif
        }
#ifdef ASYNC_LOG
        RtosTask::Setup("LOG", CORE_LOG, 1);
#endif
    }

    // DEPRECATED: Use TryLockFsSemaphore() instead. Will be removed in future versions.
    // void LockFsSemaphore()
    // {
    // #ifdef ESP32
    //     xSemaphoreTake(_fsSemaphore, portMAX_DELAY);
    // #endif
    // }

    // Try to acquire FS semaphore with a fixed timeout.
    // Returns true if acquired, false if timed out.
    bool TryLockFsSemaphore()
    {
#ifdef ESP32
        return xSemaphoreTake(_fsSemaphore, pdMS_TO_TICKS(1000)) == pdTRUE;
#else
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

    void SetDateTimeProvider(DateTimeProvider *dt)
    {
        _dt = dt;
    }

    bool SdCardAvailable()
    {
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
        return _sd;
#else
        return false;
#endif        
    }

    bool FileExists(const char *name)
    {
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
        return SD.exists(name);
#else
        return false;
#endif
    }


#ifdef LOG_CLEARING_ENABLED
    bool KeepFile(const char *name, int d, int m, int y, int days)
    {
        // Keep "startup" logs
#ifdef AVR
        if (strstr(name, "00-00-00.LOG") || strstr(name, "00-00-70.LOG") || strstr(name, "01-01-70.LOG") || strstr(name, "01-01-1970.LOG"))
#else
        if (strstr(name, "00-00-00.log") || strstr(name, "00-00-70.log") || strstr(name, "01-01-70.log") || strstr(name, "01-01-1970.log"))
#endif
            return true;
        char fn[15];
        for (int i = 0; i < days; i++)
        {
#ifdef AVR
            sprintf_P(fn, PSTR("%02d-%02d-%02d.LOG"), m, d, y);
#else
            sprintf_P(fn, PSTR("%02d-%02d-%02d.log"), m, d, y);
#endif
            if (strstr(name, fn)) // Keep
                return true;
            // Substract day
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
#if defined(ESP8266) || defined(ESP32)
#ifdef LFS
        fs::FS &lfs = LittleFS;
#else
        fs::FS &lfs = SPIFFS;
#endif
        if (!lfs.exists(pathWithSlash))
            return;
        File f = lfs.open(pathWithSlash, "r");
        if (!f)
            return;
        size_t sz = f.size();
        f.close();
        if (sz <= maxBytes)
            return;
        lfs.remove(pathWithSlash); // next log entry recreates the file fresh
        Log_P(LvlInfo, PSTR("Capped log %s (was %lu > %lu bytes)"), pathWithSlash, (unsigned long)sz, (unsigned long)maxBytes);
#endif
    }

    // Size-cap the "dateless" logs only. Dated logs are rotated by ClearOldLogs;
    // the no-time logs are kept forever by KeepFile() and would otherwise grow
    // unbounded (e.g. when there's no NTP time, or in offline/guest mode).
    void CapDatelessLogIfNeeded(uint32_t maxBytes)
    {
#if defined(ESP8266) || defined(ESP32)
        static const char *const datelessLogs[] = {
            "/01-01-70.log", "/00-00-00.log", "/00-00-70.log", "/01-01-1970.log"};
        for (unsigned i = 0; i < sizeof(datelessLogs) / sizeof(datelessLogs[0]); i++)
            CapLogFile(datelessLogs[i], maxBytes);
#endif
    }

    // Free bytes on the active filesystem (SPIFFS or LittleFS, ESP8266 or ESP32).
    // Returns SIZE_MAX when the FS API is unavailable, so callers treat it as "plenty".
    size_t FreeSpaceBytes()
    {
#if defined(ESP8266)
#ifdef LFS
        fs::FS &lfs = LittleFS;
#else
        fs::FS &lfs = SPIFFS;
#endif
        FSInfo fs_info;
        lfs.info(fs_info);
        return fs_info.totalBytes - fs_info.usedBytes;
#elif defined(ESP32)
#ifdef LFS
        return LittleFS.totalBytes() - LittleFS.usedBytes();
#else
        return SPIFFS.totalBytes() - SPIFFS.usedBytes();
#endif
#else
        return (size_t)-1;
#endif
    }

    // Latched low-space state, updated by EnsureFreeSpace(). Cheap to read often
    // (e.g. from a status LED) without touching the filesystem.
    bool IsLowSpace() const { return _lowSpace; }

    // Check free space; if below lowThreshold, log a warning, set the low-space
    // flag, and delete oldest log files until targetFree is reached (or none left).
    // Returns true when free space is OK (>= lowThreshold) after this call.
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

    // Delete the single oldest dated *.log file if free space is below freeSpaceNeeded.
    // Returns true if a file was deleted, false otherwise (enough space, or none found).
    bool ClearOldestLogIfNeeded(uint32_t freeSpaceNeeded)
    {
#if defined(ESP8266)
#ifdef LFS
        fs::FS &lfs = LittleFS;
#else
        fs::FS &lfs = SPIFFS;
#endif
        if (FreeSpaceBytes() >= freeSpaceNeeded)
        {
            Log_P(LvlInfo, PSTR("Have enough space on FS: >= %lu"), (unsigned long)freeSpaceNeeded);
            return false;
        }
        Log_P(LvlInfo, PSTR("Little space on FS: < %lu, deleting oldest log file"), (unsigned long)freeSpaceNeeded);
        // Never delete the log we are currently writing (today's file).
        String currentLog(GetLogFileName(true));
        Dir dir = lfs.openDir("/");
        int om = 13, od = 32, oy = 100;
        while (dir.next())
        {
            bool log = dir.fileName().endsWith(F(".log"));
            if (!log)
                continue; // Not log
            if (dir.fileName() == currentLog)
                continue; // Skip today's / active log file
            int m,d,y;
            sscanf(dir.fileName().c_str(), "/%02d-%02d-%02d", &m, &d, &y);
            if (y > oy)
                continue;
            if (y == oy && m > om)
                continue;
            if (y == oy && m == om && d > od)
                continue;
            od = d; om = m; oy = y;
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
        bool ok = lfs.remove(fn);
        Log_P(LvlInfo, PSTR("Deleted %s: %d"), fn, ok);
        return ok;
#else
        return false;
#endif
    }

    // Clear old logs
    void ClearOldLogs(int days = 7, bool sd = true, bool spiffs = true)
    {
        if (!(_targets & Spiffs) && !(_targets & SdCard))
        {
            Log_P(LvlInfo, PSTR("Not clearing old logs as logging to FS disabled"));
            return;
        }

        int d, m, y;
        if (!_dt)
        {
#if defined(ESP8266) || defined(ESP32)
            time_t now;
            time(&now);
            struct tm *tm = localtime(&now);
            d = tm->tm_mday;
            m = tm->tm_mon+1;
            y = tm->tm_year-100;
#else
            return;
#endif
        }
        else
        {
            m = _dt->Month;
            d = _dt->Day;
            y = _dt->Year >= 2000? _dt->Year-2000:_dt->Year;
        }
        
        Log_P(LvlInfo, PSTR("Deleting %d days old logs..."), days);
#ifndef NO_SD
        if (sd)
        {
            int count = 0;
            Array<String *> toDel;
#ifdef AVR
            File root = SD.open("/");
            File file;
            while (file = root.openNextFile())
            {
                char *p = strstr(file.name(), ".LOG");
                ++count;
                if (p)
                {
                    if (!KeepFile(file.name(), d, m, y, days))
                        toDel += new String(file.name());
                }
                file.close();
                //Serial.println(count); // DEBUG
                if (toDel.Length() >= 50) // Limited resources, kill 50 files max at once
                    break;
            }
            root.close();
#else            
            MySdFile root = SD.open("/", SD_FILE_READ);
            MySdFile file;
            while (file = root.openNextFile())
            {
                char *p = strstr(file.name(), ".log");
                ++count;
                if (!p)
                    continue; // Not log
                if (!KeepFile(file.name(), d, m, y, days))
                    toDel += new String(file.name());
                file.close();
            }
            root.close();
#endif
            Log_P(LvlInfo, PSTR("Listed %d files, %d will be deleted"), count, toDel.Length());
            for (int i = 0; i < toDel.Length(); i++)
            {
                Log_P(LvlInfo, PSTR("Deleting SD log %s"), toDel[i]->c_str());
                SD.remove(toDel[i]->c_str());
                delete toDel[i];
            }
        }
#endif

#if defined(ESP8266) 
#ifdef LFS
        Dir dir = LittleFS.openDir("/");
#else
        Dir dir = SPIFFS.openDir("/");
#endif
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
#ifdef LFS
            LittleFS.remove(toDel[i]->c_str());
#else
            SPIFFS.remove(toDel[i]->c_str());
#endif
            delete toDel[i];
        }
#endif

#if defined(ESP32)
        // Note: Must use ASYNC_LOG - Log_P() would try to acquire _fsSemaphore
        // from the log task while we hold it here, causing deadlock.
#ifndef ASYNC_LOG
#error ClearOldLogs on ESP32 requires ASYNC_LOG
#endif
        if (!TryLockFsSemaphore())
        {
            Serial.println(F("!!!Logger: FS semaphore lock timeout in ClearOldLogs, skipping FS cleanup"));
        }
        else
        {
#ifdef LFS
            File dir = LittleFS.open("/");
#else
            File dir = SPIFFS.open("/");
#endif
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
            // Use Serial directly while holding semaphore (Log_P would deadlock in ASYNC mode)
            Serial.printf_P(PSTR("Listed %d files, %d will be deleted\n"), count, toDel.Length());
            for (int i = 0; i < toDel.Length(); i++)
            {
                Serial.printf_P(PSTR("Deleting FS log %s\n"), toDel[i]->c_str());
#ifdef LFS
                LittleFS.remove(toDel[i]->c_str());
#else
                SPIFFS.remove(toDel[i]->c_str());
#endif
                delete toDel[i];
            }
            UnlockFsSemaphore();
        }
#endif
    }
#endif

    void CopyTodayLogToSerial()
    {
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
        CopyFile2Serial(GetLogFileName());
#endif
    }

    void CopyFile2Serial(const char *name)
    {
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
#ifdef AVR
        MySdFile dataFile = SD.open(name, FILE_READ);
#else            
        MySdFile dataFile = SD.open(name, SD_FILE_READ);
#endif

        if (dataFile) 
        {
            Serial.print(F("========================> "));
            Serial.println(name);
            while (dataFile.available()) 
                Serial.write(dataFile.read());
            dataFile.close();
            Serial.println(F("========================> END"));
        }        
        else 
        {
            Serial.print(F("Can't open "));
            Serial.println(name);
        }
#endif
    }
#ifdef ASYNC_LOG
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
            Serial.printf("!!!SKIPPED LOG\n");
            delete str;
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

    virtual void TaskBody()
    {
#ifdef DETAILED_ASYNC_STATS
        uint32_t start = millis();
#endif
        int cnt = 0;
        bool filesOpened = false;

        // Lock FS semaphore for the entire batch - held while opening files,
        // writing all entries, and closing files.
        if (!TryLockFsSemaphore())
        {
            // Failed to lock FS - drain queue and output to serial only
            Serial.println(F("!!!Logger: FS semaphore lock timeout, dumping queue to serial"));
            while (true)
            {
                if (xSemaphoreTake(_semaphore, pdMS_TO_TICKS(5000)) != pdTRUE)
                    break;
                String *str = _2Write.Pop();
                xSemaphoreGive(_semaphore);
                if (str == NULL)
                    break;
                Serial.print('!');
                Serial.print(str->c_str());
                delete str;
                ++cnt;
            }
            return;
        }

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
#ifdef DETAILED_ASYNC_STATS
                uint32_t prepstart = millis();
#endif
                PrepareLogEntry();
                filesOpened = true;
#ifdef DETAILED_ASYNC_STATS
                uint32_t prep = millis() - prepstart;
#endif
            }

            Write2Log(str->c_str());
            delete str;
            ++cnt;
        }

        if (filesOpened)
        {
#ifdef DETAILED_ASYNC_STATS
            uint32_t finishstart = millis();
#endif
            FinishLogEntry(false);
#ifdef DETAILED_ASYNC_STATS
            uint32_t finish = millis() - finishstart;
#endif
        }
        UnlockFsSemaphore();
#ifdef DETAILED_ASYNC_STATS
        uint32_t end = millis();
        Serial.printf("Flushed %d log entries. Timing: prep = %lu, write = %lu, end = %lu, total = %lu ms\n",
            cnt, prep, end-start-prep-finish, finish, end-start);
#endif
    }
#endif

    virtual void Log_P(Level level, const char* format, ...)
    {
        if (_level > level)
            return;
#ifdef ESP32
        String* logEntry = new String();
        if (!logEntry->reserve(GLOBAL_CHAR_BUFFER_SIZE)) {
            delete logEntry;
            return; 
        }
        char* buffer = (char*)logEntry->c_str();
#else
        char *buffer = GlobalCharBuffer;
#endif

#ifndef ASYNC_LOG
        PrepareLogEntry();
#else        
#endif
        PrepareTimestamp(level, buffer);
        int prefixSize = strlen(buffer);

        va_list ap;
        va_start(ap, format);
        vsnprintf_P(buffer + prefixSize, GLOBAL_CHAR_BUFFER_SIZE - prefixSize - 2, format, ap);
        va_end(ap);

#ifdef ESP32
        // ХАК: заставляем String "увидеть" записанные в неё байты.
        // Просто переприсваиваем её содержимое самой себе из буфера c_str.
        // Поскольку reserve() уже сделан, лишней аллокации не будет.
        *logEntry = buffer; 
#endif

#ifndef ASYNC_LOG
        Write2Log(buffer);
        FinishLogEntry();
#ifdef ESP32
        delete logEntry;
#endif
#else
        *logEntry += "\n";
        Add2Write(logEntry);
#endif
    }
    virtual void Log(Level level, const char* data)
    {
        if (_level > level)
            return;
#ifdef ESP32
        char buffer[GLOBAL_CHAR_BUFFER_SIZE];
#else
        char *buffer = GlobalCharBuffer;
#endif

#ifndef ASYNC_LOG
        PrepareLogEntry();
        PrepareTimestamp(level, buffer);
        Write2Log(buffer);
        Write2Log(data);
        FinishLogEntry();
#else
        PrepareTimestamp(level, buffer);
        auto str = new String(buffer);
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
        if (_dt)
            snprintf_P(p, sizeof(_fileName)-1, PSTR("%02d-%02d-%02d.log"), _dt->Month, _dt->Day, _dt->Year >= 2000? _dt->Year-2000:_dt->Year);
        else
        {
#if defined(ESP8266) || defined(ESP32)
            struct tm *timeinfo;
            time_t now;
            time(&now);
            timeinfo = localtime(&now);
            snprintf_P(p, sizeof(_fileName)-1, PSTR("%02d-%02d-%02d.log"), timeinfo->tm_mon+1, timeinfo->tm_mday, timeinfo->tm_year>100?timeinfo->tm_year-100:timeinfo->tm_year);
#else
            strcpy_P(p, PSTR("log.txt"));
#endif
        }
        return _fileName;
    }

private:
    void PrepareLogEntry()
    {
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
        if (_targets & SdCard)
        {
#ifdef AVR
            _logFile = SD.open(GetLogFileName(), FILE_WRITE);
#else            
            _logFile = SD.open(GetLogFileName(), SD_FILE_WRITE);
#endif
            if (!_logFile)
            {
                Serial.print(F("Can't open "));
                Serial.println(GetLogFileName());
                _sd = false;
            }
            else
                _sd = true;

        }
#endif
#if defined(ESP8266) || defined(ESP32)
        if (_targets & Spiffs)
        {
#ifdef LFS
            _logFileSpiffs = LittleFS.open(GetLogFileName(true), "a");
            if (!_logFileSpiffs)
            {
                ++_errors;
                Serial.print(F("Can't open (LFS) "));
                Serial.println(GetLogFileName());
            }
#else
            _logFileSpiffs = SPIFFS.open(GetLogFileName(true), "a");
            if (!_logFileSpiffs)
            {
                ++_errors;
                Serial.print(F("Can't open (SPIFFS) "));
                Serial.println(GetLogFileName());
            }
#endif
        }
#endif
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
        if (_dt)
        {
            _dt->UpdateFromDevice();
            sprintf_P(buffer, PSTR("%c %s "), chLvl, _dt->ToString());
        }
        else // Get timestamp from ticks
        {
#if defined(ESP8266) || defined(ESP32)
            struct tm *timeinfo;
            time_t now = time(NULL);
            timeinfo = localtime(&now);
            sprintf_P(buffer, PSTR("%c %02d:%02d:%02d "), chLvl, timeinfo->tm_hour, timeinfo->tm_min, timeinfo->tm_sec);
#else
            uint32_t now = millis()/1000ul;
            sprintf_P(buffer, PSTR("%c %02lu:%02lu:%02lu "), chLvl, now/3600, (now%3600)/60, now%60);
#endif
#ifdef TASK_NAME
            auto h = xTaskGetCurrentTaskHandle();
#ifdef TASK_NAME_LIMIT            
            sprintf_P(buffer+strlen(buffer), PSTR("%.*s-%d "), TASK_NAME_LIMIT, pcTaskGetTaskName(h), xPortGetCoreID());
#else
            sprintf_P(buffer+strlen(buffer), PSTR("%s-%d "), pcTaskGetTaskName(h), xPortGetCoreID());
#endif            
#endif
        }
    }
    void Write2Log(const char *str)
    {
        if (_targets & SerialPort)
            Serial.print(str);
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
        if (_targets & SdCard)
            _logFile.print(str);
#endif
#if defined(ESP8266) || defined(ESP32)
        if (_targets & Spiffs)
            _logFileSpiffs.print(str);
#endif
    }
    void Write2Log(char c)
    {
        if (_targets & SerialPort)
            Serial.print(c);
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
        if (_targets & SdCard)
            _logFile.print(c);
#endif
#if defined(ESP8266) || defined(ESP32)
        if (_targets & Spiffs)
            _logFileSpiffs.print(c);
#endif
    }
    void FinishLogEntry(bool cr = true)
    {
#if !defined (__AVR_ATtiny85__) && !defined(NO_SD)
        if (_targets & SdCard)
        {
            if (cr)
                _logFile.println();
            _logFile.close();
        }
#endif
#if defined(ESP8266) || defined(ESP32)
        if (_targets & Spiffs)
        {
            if (cr)
                _logFileSpiffs.println();
            _logFileSpiffs.close();
        }
#endif
        if (cr)
            Serial.println();
    }
};

extern MyLogger Logger;

