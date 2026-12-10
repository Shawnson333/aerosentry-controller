/* PCF85063 RTC on the 8DI-8RO's onboard I2C bus (AEROSENTRY_BOARD_8DI8RO). See rtc_chip.h.

   Registers (PCF85063A datasheet): 0x00 Control_1 (bit 5 STOP, bit 4 software reset, bit 1 12_24 with
   0 = 24 hour, bit 0 CAP_SEL), 0x04-0x0A seconds, minutes, hours, days, weekdays, months, years (BCD,
   years 00-99 = 2000-2099). Seconds bit 7 is OS: the oscillator stopped since the time was last set,
   so the time is not trusted (bring-up code B05, seen once with a flat battery on 2026-12-09). Writing
   the seconds with OS clear clears it. The software reset bit is never written. */

#include "rtc_chip.h"
#include "config.h"
#include <Wire.h>

static const uint8_t PCF_CONTROL_1 = 0x00;
static const uint8_t PCF_SECONDS = 0x04;
static const uint8_t PCF_STOP = 0x20;
static const uint8_t PCF_12H = 0x02;
static const uint8_t PCF_OS = 0x80;

static bool readRegister(uint8_t reg, uint8_t &value) {
    Wire.beginTransmission((uint8_t)PCF85063_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)PCF85063_ADDR, (uint8_t)1) != 1) return false;
    value = (uint8_t)Wire.read();
    return true;
}

static bool writeRegister(uint8_t reg, uint8_t value) {
    Wire.beginTransmission((uint8_t)PCF85063_ADDR);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

const char *rtcChipName() { return "PCF85063"; }

uint8_t rtcChipAddress() { return (uint8_t)PCF85063_ADDR; }

bool rtcChipPresent() {
    Wire.beginTransmission((uint8_t)PCF85063_ADDR);
    return Wire.endTransmission() == 0;
}

bool rtcChipRead(time_t &epoch, bool &running) {
    running = false;
    uint8_t control = 0;
    if (!readRegister(PCF_CONTROL_1, control)) return false;
    uint8_t data[7] = {};
    Wire.beginTransmission((uint8_t)PCF85063_ADDR);
    Wire.write(PCF_SECONDS);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)PCF85063_ADDR, (uint8_t)sizeof(data)) != sizeof(data)) {
        while (Wire.available()) (void)Wire.read();
        return false;
    }
    for (uint8_t &value : data) value = (uint8_t)Wire.read();

    const uint8_t secondRaw = data[0] & 0x7F;
    const uint8_t minuteRaw = data[1] & 0x7F;
    const bool hour12 = (control & PCF_12H) != 0;
    const uint8_t hourRaw = data[2] & (hour12 ? 0x1F : 0x3F);
    const uint8_t dayRaw = data[3] & 0x3F;
    const uint8_t monthRaw = data[5] & 0x1F;
    if (!rtcValidBcd(secondRaw) || !rtcValidBcd(minuteRaw) || !rtcValidBcd(hourRaw) ||
        !rtcValidBcd(dayRaw) || !rtcValidBcd(monthRaw) || !rtcValidBcd(data[6])) {
        return false;
    }
    int hour = rtcBcdToBinary(hourRaw);
    if (hour12) {
        if (hour < 1 || hour > 12) return false;
        hour %= 12;
        if ((data[2] & 0x20) != 0) hour += 12;  // PM; 12 AM becomes 0.
    }
    if (!rtcEpochFromFields(2000 + rtcBcdToBinary(data[6]), rtcBcdToBinary(monthRaw), rtcBcdToBinary(dayRaw), hour,
                            rtcBcdToBinary(minuteRaw), rtcBcdToBinary(secondRaw), epoch)) {
        return false;
    }
    running = (data[0] & PCF_OS) == 0 && (control & PCF_STOP) == 0;
    return true;
}

bool rtcChipWrite(time_t epoch) {
    struct tm value = {};
    if (localtime_r(&epoch, &value) == nullptr) return false;
    const int year = value.tm_year + 1900;
    if (year < 2000 || year > 2099) return false;

    // Oscillator running, 24 hour mode; every other control bit kept (never the software reset).
    uint8_t control = 0;
    if (!readRegister(PCF_CONTROL_1, control)) return false;
    const uint8_t wantedControl = (uint8_t)(control & ~(PCF_STOP | PCF_12H | 0x10));
    if (wantedControl != control && !writeRegister(PCF_CONTROL_1, wantedControl)) return false;

    Wire.beginTransmission((uint8_t)PCF85063_ADDR);
    Wire.write(PCF_SECONDS);
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_sec));  // OS clear: the new time is trusted
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_min));
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_hour));
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_mday));
    Wire.write((uint8_t)value.tm_wday);
    Wire.write(rtcBinaryToBcd((uint8_t)(value.tm_mon + 1)));
    Wire.write(rtcBinaryToBcd((uint8_t)(year % 100)));
    return Wire.endTransmission() == 0;
}
