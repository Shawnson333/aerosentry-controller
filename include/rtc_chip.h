#pragma once

#include <Arduino.h>  // localtime_r (the host stub supplies it on MinGW)
#include <stdint.h>
#include <time.h>

/* The battery-backed RTC chip behind src/system_clock.cpp. One implementation per board:
   src/rtc_ds3231.cpp (Waveshare 4.3, DS3231M at 0x68), src/rtc_pcf85063.cpp (8DI-8RO, PCF85063 at 0x51).
   Every function talks to the chip
   on Wire; system_clock.cpp keeps the software clock, the flash fallback and the messages. */

const char *rtcChipName();
uint8_t rtcChipAddress();

/* The chip answers on its address. */
bool rtcChipPresent();

/* Reads the time. False when the chip does not answer or a field is not a valid date.
   running is false when the chip says its oscillator stopped (the time is not trusted),
   or when that flag could not be read. */
bool rtcChipRead(time_t &epoch, bool &running);

/* Sets the time, makes sure the oscillator runs, and clears the stopped flag. */
bool rtcChipWrite(time_t epoch);

/* Shared by the chip files: BCD and a checked local-time epoch. */
inline bool rtcValidBcd(uint8_t value) { return (value & 0x0F) <= 9 && (value >> 4) <= 9; }
inline uint8_t rtcBcdToBinary(uint8_t value) { return (uint8_t)((value >> 4) * 10 + (value & 0x0F)); }
inline uint8_t rtcBinaryToBcd(uint8_t value) { return (uint8_t)(((value / 10) << 4) | (value % 10)); }

inline bool rtcEpochFromFields(int year, int month, int day, int hour, int minute, int second, time_t &epoch) {
    if (second > 59 || minute > 59 || hour > 23 || day < 1 || day > 31 || month < 1 || month > 12) return false;
    struct tm value = {};
    value.tm_year = year - 1900;
    value.tm_mon = month - 1;
    value.tm_mday = day;
    value.tm_hour = hour;
    value.tm_min = minute;
    value.tm_sec = second;
    value.tm_isdst = -1;
    epoch = mktime(&value);
    if (epoch == (time_t)-1) return false;

    // mktime normalizes impossible dates such as February 31; reject those.
    struct tm checked = {};
    if (localtime_r(&epoch, &checked) == nullptr) return false;
    return checked.tm_year == year - 1900 && checked.tm_mon == month - 1 && checked.tm_mday == day &&
           checked.tm_hour == hour && checked.tm_min == minute && checked.tm_sec == second;
}
