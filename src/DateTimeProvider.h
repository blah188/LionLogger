#pragma once
#include <Arduino.h>

class DateTimeProvider
{
public:
    const char *ToNoYearString();
    const char *ToString();
    void FromString(const char *str);
    const char *ToTimeString();
    const char *ToDateString();

    void PrintToComPort()
    {
        #if !defined(PRODUCTION) || defined(FORCE_COM_OUTPUT)
        Serial.print(ToString());
        #endif
    }

    int8_t Hour = 0, Minute = 0, Second = 0;
    int8_t Month = 1, Day = 1, DayOfWeek = 0;
    int16_t Year = 1900;

    DateTimeProvider& operator=(const DateTimeProvider &t)
    {
        Hour = t.Hour;
        Minute = t.Minute;
        Second = t.Second;
        Day = t.Day;
        Month = t.Month;
        Year = t.Year;
        DayOfWeek = t.DayOfWeek;
        return *this;
    }

    virtual void UpdateFromDevice()
    {
        // If not overriden, makes time from millis()
        uint32_t ms = millis();
        Hour = ms/3600000;
        Minute = ms/60000%60;
        Second = ms/1000%60;
        Day = 1;
        Month = 1;
        Year = 0;
    }
};

// Holds times up to 2083 year
class CompactDateTime: public DateTimeProvider
{
public:
    CompactDateTime(DateTimeProvider &t)
    {
        t.UpdateFromDevice();

        Hour = t.Hour;
        Minute = t.Minute;
        Second = t.Second;
        Day = t.Day;
        Month = t.Month;
        Year = t.Year;
        DayOfWeek = t.DayOfWeek;
    }

    CompactDateTime(int8_t hour = 0, int8_t minute = 0, int8_t second = 0, int8_t day = 0, int8_t month = 0, int16_t year = 0, int8_t dayOfWeek = 0)
    {
        Hour = hour;
        Minute = minute;
        Second = second;
        Day = day;
        Month = month;
        Year = year;
        DayOfWeek = dayOfWeek;
    }

    CompactDateTime(uint32_t c)
    {
        Load(c);
    }

    void Load(uint32_t c)
    {
        Second = c & 0x3f;
        Minute = (c >> 6) & 0x3f;
        Hour = (c >> 12) & 0x1f;
        Day = (c >> 17) & 0x1f;
        Month = (c >> 22) & 0xf;
        Year = ((c >> 26) & 0x3f) + 2020;
    }

    operator uint32_t()
    {
        return Second | (((uint32_t)Minute) << 6) | (((uint32_t)Hour) << 12)| (((uint32_t)Day) << 17) | (((uint32_t)Month) << 22) | (((uint32_t)(Year-2020)) << 26 );
    }
};
