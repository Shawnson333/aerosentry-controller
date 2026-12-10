#ifndef BRINGUP_CONFIG_H
#define BRINGUP_CONFIG_H

/* 8DI-8RO bring-up, I2C sensor plan (user, 2026-12-04).
   Header pin numbers come from Waveshare's header image only (unverified). */

/* Onboard I2C (confirmed 2026-12-03): TCA9554 relays and PCF85063 RTC only. */
#define ONBOARD_SDA_PIN     42
#define ONBOARD_SCL_PIN     41
#define TCA9554_ADDR        0x20
#define PCF85063_ADDR       0x51

/* Sensor I2C bus on the second controller. GPIO 47/48 stay with the SD card. */
#define SENSOR_SDA_PIN      1    // header pin 23
#define SENSOR_SCL_PIN      2    // header pin 25
#define SENSOR_I2C_HZ       100000
#define MUX_RESET_PIN       21   // header pin 22, active low, 10k pull-up to 3V3
#define TCA9548A_ADDR       0x70

/* Mux channels. Every sensor sits on its own channel; only the mux is on the main side. */
#define CH_TO_ENGINE        0    // SHT40
#define CH_FROM_ENGINE      1    // SHT40
#define CH_AMBIENT          2    // SHT40
#define CH_PRESSURE         3    // DFRobot SEN0343 (LWLP5000-5XD), address 0x00, alone
#define CH_ADC              4    // ADS1115, ADDR to GND

#define ADS1115_ADDR        0x48
#define LWLP_ADDR           0x00

/* Chamber NTC on the Adafruit ADS1115 (as wired, user 2026-12-09): A- (AGND) -- NTC -- A0 -- 10k -- A+ (AVDD,
   3V3), and A1 tied to A+. NTC on the low side. The ratio A0/A1 cancels the supply voltage. */
#define NTC_SERIES_OHMS     10000.0f
#define NTC_R0_OHMS         100000.0f
#define NTC_BETA            3950.0f
#define NTC_T0_C            25.0f

static const char *const RELAY_NAMES[8] = {
    "RO1 pump", "RO2 heater", "RO3 fan", "RO4 To-Engine valve",
    "RO5 From-Engine valve", "RO6 panel power (NC: on = panel off)", "RO7 AUX engine heater",
    "RO8 AUX accessory"};  // map changed by the user 2026-12-10

#define RELAY_PULSE_MS      1000UL
#define RELAY_SWEEP_GAP_MS  1000UL
#define STATUS_INTERVAL_MS  2000UL

/* RS485 link test (2026-12-10, docs/RS485_PANEL_LINK.md step 3). Pins from the Waveshare wiki
   and a community ESPHome template (TX 17, RX 18, no direction pin). */
#define RS485_TX_PIN        17
#define RS485_RX_PIN        18
#define RS485_BAUD          115200

#endif
