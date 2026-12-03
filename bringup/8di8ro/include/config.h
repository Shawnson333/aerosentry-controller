#ifndef BRINGUP_CONFIG_H
#define BRINGUP_CONFIG_H

/* Pins from the 2026-11-29 table in docs/HARDWARE_MIGRATION_NOTES.md.
   UNVERIFIED: taken from Waveshare's header image only, not a schematic. */

/* Onboard I2C: TCA9554 relay expander and PCF85063 RTC. Waveshare's demo uses
   SDA 42 / SCL 41 (unverified); the bring-up tries the swapped order too and
   reports which one found the TCA9554. */
#define ONBOARD_SDA_PIN     42
#define ONBOARD_SCL_PIN     41
#define TCA9554_ADDR        0x20
#define PCF85063_ADDR       0x51

/* Probe buses. Both probes answer at 0x44, so they stay on separate wires and
   share I2C controller 1 by re-pinning before each read. */
#define TO_SDA_PIN          47   // SD card lines: leave the SD slot empty
#define TO_SCL_PIN          48
#define FROM_SDA_PIN        43   // UART0 TX: the ROM prints boot text here at reset
#define FROM_SCL_PIN        44
#define PROBE_I2C_HZ        100000

/* HX711 vent pressure module, 3.3 V only. */
#define PRESSURE_DOUT_PIN   2
#define PRESSURE_SCK_PIN    21
#define PRESSURE_READY_TIMEOUT_MS 150UL

/* Chamber NTC on ADC1: 3V3 -- 100K NTC 3950 -- GPIO 1 -- 10k -- GND. */
#define THERMISTOR_ADC_PIN  1
#define NTC_SERIES_OHMS     10000.0f
#define NTC_R0_OHMS         100000.0f
#define NTC_BETA            3950.0f
#define NTC_T0_C            25.0f
#define NTC_VCC             3.3f
#define NTC_MAX_SPREAD_MV   150

/* Relay order (user, 2026-11-29). RO1 is TCA9554 bit 0 (unverified). */
static const char *const RELAY_NAMES[8] = {
    "RO1 pump", "RO2 heater", "RO3 fan", "RO4 To-Engine valve",
    "RO5 From-Engine valve", "RO6 AUX engine heater", "RO7 AUX accessory", "RO8 spare"};

/* Bring-up never holds a relay: every pulse ends on its own. */
#define RELAY_PULSE_MS      1000UL
#define RELAY_SWEEP_GAP_MS  1000UL

#define STATUS_INTERVAL_MS  2000UL

#endif
