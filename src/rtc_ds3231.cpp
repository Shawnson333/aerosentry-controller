/* DS3231M RTC on the Waveshare 4.3's I2C bus. See rtc_chip.h. */

#include "rtc_chip.h"
#include "config.h"
#include <Wire.h>

static const uint8_t DS3231_TIME_REG = 0x00;
static const uint8_t DS3231_CONTROL_REG = 0x0E;
static const uint8_t DS3231_STATUS_REG = 0x0F;
static const uint8_t DS3231_OSF = 0x80;
static const uint8_t DS3231_EOSC = 0x80;

static bool readRtcRegister(uint8_t reg, uint8_t &value) {
    Wire.beginTransmission((uint8_t)DS3231_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)DS3231_ADDR, (uint8_t)1) != 1) return false;
    value = (uint8_t)Wire.read();
    return true;
}

static bool writeRtcRegister(uint8_t reg, uint8_t value) {
    Wire.beginTransmission((uint8_t)DS3231_ADDR);
    Wire.write(reg);
    Wire.write(value);
    return Wire.endTransmission() == 0;
}

const char *rtcChipName() { return "DS3231M"; }

uint8_t rtcChipAddress() { return (uint8_t)DS3231_ADDR; }

bool rtcChipPresent() {
    Wire.beginTransmission((uint8_t)DS3231_ADDR);
    return Wire.endTransmission() == 0;
}

bool rtcChipRead(time_t &epoch, bool &running) {
    running = false;
    uint8_t data[7] = {};
    Wire.beginTransmission((uint8_t)DS3231_ADDR);
    Wire.write(DS3231_TIME_REG);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)DS3231_ADDR, (uint8_t)sizeof(data)) != sizeof(data)) {
        while (Wire.available()) (void)Wire.read();
        return false;
    }
    for (uint8_t &value : data) value = (uint8_t)Wire.read();

    const uint8_t secondRaw = data[0] & 0x7F;
    const uint8_t minuteRaw = data[1] & 0x7F;
    const bool hour12 = (data[2] & 0x40) != 0;
    const uint8_t hourRaw = data[2] & (hour12 ? 0x1F : 0x3F);
    const uint8_t dayRaw = data[4] & 0x3F;
    const uint8_t monthRaw = data[5] & 0x1F;
    if (!rtcValidBcd(secondRaw) || !rtcValidBcd(minuteRaw) || !rtcValidBcd(hourRaw) ||
        !rtcValidBcd(dayRaw) || !rtcValidBcd(monthRaw) || !rtcValidBcd(data[6])) {
        return false;
    }

    int hour = rtcBcdToBinary(hourRaw);
    if (hour12) {
        if (hour < 1 || hour > 12) return false;
        hour %= 12;
        if ((data[2] & 0x20) != 0) hour += 12; // PM; 12 AM becomes 0.
    }
    const int year = 2000 + ((data[5] & 0x80) != 0 ? 100 : 0) + rtcBcdToBinary(data[6]);
    if (!rtcEpochFromFields(year, rtcBcdToBinary(monthRaw), rtcBcdToBinary(dayRaw), hour,
                            rtcBcdToBinary(minuteRaw), rtcBcdToBinary(secondRaw), epoch)) {
        return false;
    }

    uint8_t status = 0;
    running = readRtcRegister(DS3231_STATUS_REG, status) && (status & DS3231_OSF) == 0;
    return true;
}

bool rtcChipWrite(time_t epoch) {
    struct tm value = {};
    if (localtime_r(&epoch, &value) == nullptr) return false;
    const int year = value.tm_year + 1900;
    if (year < 2000 || year > 2199) return false;

    // EOSC is active-low. Preserve every other control bit.
    uint8_t control = 0;
    if (!readRtcRegister(DS3231_CONTROL_REG, control)) return false;
    if ((control & DS3231_EOSC) != 0 &&
        !writeRtcRegister(DS3231_CONTROL_REG, control & (uint8_t)~DS3231_EOSC)) {
        return false;
    }

    const bool century = year >= 2100;
    Wire.beginTransmission((uint8_t)DS3231_ADDR);
    Wire.write(DS3231_TIME_REG);
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_sec));
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_min));
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_hour)); // Always use 24-hour mode.
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_wday + 1));
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_mday));
    Wire.write(rtcBinaryToBcd((uint8_t)value.tm_mon + 1) | (century ? 0x80 : 0x00));
    Wire.write(rtcBinaryToBcd((uint8_t)(year % 100)));
    if (Wire.endTransmission() != 0) return false;

    // Clearing OSF says that the newly written time is now trusted.
    uint8_t status = 0;
    if (!readRtcRegister(DS3231_STATUS_REG, status)) return false;
    return writeRtcRegister(DS3231_STATUS_REG, status & (uint8_t)~DS3231_OSF);
}
