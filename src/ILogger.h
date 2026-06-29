#pragma once

class ILogger
{
public:
    enum Level
    {
        LvlDebug = 0,
        LvlInfo,
        LvlWarning,
        LvlError,
        LvlFatal,
        LvlNone
    };
    
    enum LogTarget
    {
        SerialPort = 1,
        Spiffs = 2
    };


    virtual void Log_P(Level level, const char* format, ...) = 0;
    virtual void Log(Level level, const char*msg) = 0;
};
