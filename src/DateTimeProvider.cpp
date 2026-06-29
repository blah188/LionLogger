#include "DateTimeProvider.h"

static char DateTimeProviderBuffer[20];

extern const char Mon3[12 * 3 + 1] PROGMEM = "janfebmaraprmayjunjulaugsepoctnovdec";

const char *DateTimeProvider::ToString()
{
    snprintf_P(DateTimeProviderBuffer, sizeof(DateTimeProviderBuffer), PSTR("%02d/%02d/%04d %02d:%02d:%02d"), Month, Day, Year, Hour, Minute, Second);
    return DateTimeProviderBuffer;
}

void DateTimeProvider::FromString(const char *str)
{
    int month, day, year, hour, minute, second;
    sscanf(str, "%02d/%02d/%04d %02d:%02d:%02d", &month, &day, &year, &hour, &minute, &second);
    Month = month;
    Day = day;
    Year = year;
    Hour = hour;
    Minute = minute;
    Second = second;
}


const char *DateTimeProvider::ToNoYearString()
{
    snprintf_P(DateTimeProviderBuffer, sizeof(DateTimeProviderBuffer), PSTR("%02d/%02d %02d:%02d"), Month, Day, Hour, Minute);
    return DateTimeProviderBuffer;
}

const char *DateTimeProvider::ToTimeString()
{
    snprintf_P(DateTimeProviderBuffer, sizeof(DateTimeProviderBuffer), PSTR("%02d:%02d:%02d"), Hour, Minute, Second);
    return DateTimeProviderBuffer;
}

const char *DateTimeProvider::ToDateString()
{
    snprintf_P(DateTimeProviderBuffer, sizeof(DateTimeProviderBuffer), PSTR("%02d/%02d/%04d"), Month, Day, Year);
    return DateTimeProviderBuffer;
}


