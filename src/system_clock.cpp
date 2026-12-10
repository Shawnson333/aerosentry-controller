#include "system_clock.h"
#include "config.h"
#include "clock_anchor.h"
#include "rtc_chip.h"
#include <Preferences.h>
#include <time.h>

static const time_t MIN_BOOT_RTC_EPOCH = 1700000000; // Reject an unset 2000-era clock.

static ClockAnchor anchor;  // include/clock_anchor.h
static bool initialized = false;
#define CLOCK_FLASH_SAVE_MS (30UL * 60UL * 1000UL)  // software-clock fallback only
static bool rtcPresent = false;
static bool rtcReady = false;
static Preferences clockStore;

static time_t currentEpoch() {
    return anchor.now(millis());
}

static void setBaseEpoch(time_t epoch) {
    anchor.set(epoch, millis());
}

static int monthNumber(const char *name) {
    const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *position = strstr(months, name);
    return position == nullptr ? 0 : (int)((position - months) / 3);
}

void systemClockBegin() {
    if (initialized) return;

    char monthName[4] = {};
    int day = 1, year = 2026, hour = 0, minute = 0, second = 0;
    sscanf(__DATE__, "%3s %d %d", monthName, &day, &year);
    sscanf(__TIME__, "%d:%d:%d", &hour, &minute, &second);

    struct tm buildTime = {};
    buildTime.tm_year = year - 1900;
    buildTime.tm_mon = monthNumber(monthName);
    buildTime.tm_mday = day;
    buildTime.tm_hour = hour;
    buildTime.tm_min = minute;
    buildTime.tm_sec = second;
    buildTime.tm_isdst = -1;

    setBaseEpoch(mktime(&buildTime));
    clockStore.begin("aerosentry", false);
    const uint32_t saved = clockStore.getUInt("clock", 0);
    if (saved > 1700000000UL) setBaseEpoch((time_t)saved);

    rtcPresent = rtcChipPresent();
    if (rtcPresent) {
        time_t rtcEpoch = 0;
        bool running = false;
        const bool validTime = rtcChipRead(rtcEpoch, running);
        if (validTime && running && rtcEpoch > MIN_BOOT_RTC_EPOCH) {
            setBaseEpoch(rtcEpoch);
            rtcReady = true;
            Serial.printf("%s RTC ready at 0x%02X\n", rtcChipName(), rtcChipAddress());
        } else {
            Serial.printf("%s found, but its time is invalid or stopped; using fallback until Set Clock is used\n",
                          rtcChipName());
        }
    } else {
        Serial.printf("%s not found at 0x%02X; using saved software clock\n", rtcChipName(), rtcChipAddress());
    }
    initialized = true;
}

time_t systemClockEpoch() {
    return currentEpoch();
}

void systemClockSave() {
    if (!initialized) return;
    static uint32_t lastSave = 0;
    if (millis() - lastSave < 60000UL) return;
    lastSave = millis();

    if (rtcReady) {
        time_t rtcEpoch = 0;
        bool running = false;
        if (rtcChipRead(rtcEpoch, running) && running) {
            setBaseEpoch(rtcEpoch);
            return;
        }
        Serial.printf("%s refresh failed; keeping the software fallback current\n", rtcChipName());
    }
    const time_t fallbackEpoch = currentEpoch();
    // A flash write stops the CPU cache and starves the RGB panel's PSRAM
    // framebuffer, which shows as a whole-screen flash. Keep them rare.
    static uint32_t lastFlashWrite = 0;
    if (lastFlashWrite == 0 || millis() - lastFlashWrite >= CLOCK_FLASH_SAVE_MS) {
        lastFlashWrite = millis() | 1;
        clockStore.putUInt("clock", (uint32_t)fallbackEpoch);
        Serial.println(F("Clock fallback saved to flash"));
    }
    // Re-anchor periodically so millis() rollover cannot accumulate. Keep the sub-second
    // remainder: setBaseEpoch(currentEpoch()) dropped it, so the clock lost about 0.5 s a minute.
    anchor.reanchor(millis());
}

void systemClockSavePurge() {
    if (!initialized) return;
    const uint32_t now = (uint32_t)currentEpoch();
    clockStore.putUInt("purge", now);
    clockStore.putUInt("clock", now);
}

time_t systemClockSavedPurge() {
    if (!initialized) return 0;
    return (time_t)clockStore.getUInt("purge", 0);
}

void systemClockCommit() {
    if (!initialized) return;
    const time_t epoch = currentEpoch();
    if (rtcPresent) {
        if (rtcChipWrite(epoch)) {
            if (!rtcReady) Serial.printf("%s time set; battery-backed clock enabled\n", rtcChipName());
            rtcReady = true;
        } else {
            rtcReady = false;
            Serial.printf("%s write failed; time saved to the software fallback\n", rtcChipName());
        }
    }
    if (!rtcReady) clockStore.putUInt("clock", (uint32_t)epoch);
}

void systemClockAdjust(ClockField field, int delta) {
    time_t now = currentEpoch();
    struct tm adjusted = {};
    if (localtime_r(&now, &adjusted) == nullptr) return;

    switch (field) {
        case ClockField::HOUR:   adjusted.tm_hour += delta; break;
        case ClockField::MINUTE: adjusted.tm_min += delta; break;
        case ClockField::YEAR:   adjusted.tm_year += delta; break;
        case ClockField::MONTH:  adjusted.tm_mon += delta; break;
        case ClockField::DAY:    adjusted.tm_mday += delta; break;
    }

    adjusted.tm_isdst = -1;
    const time_t adjustedEpoch = mktime(&adjusted);
    if (adjustedEpoch == (time_t)-1) return;
    setBaseEpoch(adjustedEpoch);
    systemClockCommit();
}

int systemClockGet(ClockField field) {
    time_t now = currentEpoch();
    struct tm value = {};
    localtime_r(&now, &value);
    switch (field) {
        case ClockField::HOUR:   return value.tm_hour;
        case ClockField::MINUTE: return value.tm_min;
        case ClockField::YEAR:   return value.tm_year + 1900;
        case ClockField::MONTH:  return value.tm_mon + 1;
        case ClockField::DAY:    return value.tm_mday;
    }
    return 0;
}

void systemClockFormat(char *buffer, size_t size) {
    time_t now = currentEpoch();
    struct tm value = {};
    localtime_r(&now, &value);
    snprintf(buffer, size, "%02d:%02d  %02d/%02d/%04d",
             value.tm_hour, value.tm_min,
             value.tm_mon + 1, value.tm_mday, value.tm_year + 1900);
}