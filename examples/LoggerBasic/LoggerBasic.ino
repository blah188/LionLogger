// LionLogger — basic example (ESP8266 / ESP32)
//
// Logs to Serial and to the internal filesystem (SPIFFS by default; define LFS
// to use LittleFS). Each line is prefixed with a level letter and a timestamp
// from the system clock (configure NTP for real dates; otherwise it counts from
// boot).
//
// Build note (ESP32): this example does NOT enable ASYNC_LOG, so log clearing
// would not compile on ESP32 — it is therefore guarded with NO_LOG_CLEARING in
// platformio.ini for the esp32 env, or simply not called here.

#include <Logger.h>

// The single global logger instance the library expects (declared extern in
// Logger.h). Log to Serial + filesystem at Debug level and above.
MyLogger Logger(ILogger::SerialPort | ILogger::Spiffs, ILogger::LvlDebug);

void setup()
{
    Serial.begin(115200);
    delay(200);

    Logger.Setup(); // mounts the filesystem and prints the logger configuration

    Logger.Log(ILogger::LvlInfo, "LionLogger example started");
    Logger.Log_P(ILogger::LvlDebug, PSTR("Free heap at boot: %u bytes"), (unsigned)ESP.getFreeHeap());
    Logger.Log_P(ILogger::LvlWarning, PSTR("This is a warning #%d"), 1);
}

void loop()
{
    static uint32_t n = 0;
    Logger.Log_P(ILogger::LvlInfo, PSTR("Tick %lu, free heap %u"), (unsigned long)n++, (unsigned)ESP.getFreeHeap());
    delay(5000);
}
