#ifndef BOARD_8DI8RO_H
#define BOARD_8DI8RO_H

/* ========================================================================
   8DI-8RO CONTROLLER BUILD (env controller-8di8ro, AEROSENTRY_BOARD_8DI8RO)
   Pins, I2C addresses, the relay map and the bus timings of the Waveshare
   ESP32-S3-ETH-8DI-8RO. config.h includes this file in place of its Waveshare
   4.3 section; cycle thresholds and timings stay in config.h. The values are the ones the
   bring-up (bringup/8di8ro/include/config.h) proved on the board, 2026-12-03
   to 2026-12-10. That file stays the bring-up's own; do not move defines
   between the two.
   ======================================================================== */

/* --- Onboard I2C (Wire): TCA9554 relays and PCF85063 RTC only --- */
#define ONBOARD_SDA_PIN     42
#define ONBOARD_SCL_PIN     41
#define ONBOARD_I2C_HZ      100000
#define ONBOARD_I2C_TIMEOUT_MS 20   // one transaction may wait this long (Wire.setTimeOut)
#define TCA9554_ADDR        0x20
#define PCF85063_ADDR       0x51

/* --- Sensor I2C (Wire1): TCA9548A mux, one sensor per channel (plan 2026-12-04) --- */
#define SENSOR_SDA_PIN      1    // header pin 23
#define SENSOR_SCL_PIN      2    // header pin 25
#define SENSOR_I2C_HZ       100000
#define MUX_RESET_PIN       21   // header pin 22, active low. The TF card CS is "NC" per the Waveshare wiki (2026-12-16): no conflict
#define TCA9548A_ADDR       0x70
#define CH_TO_ENGINE        0    // SHT40
#define CH_FROM_ENGINE      1    // SHT40
#define CH_AMBIENT          2    // SHT40
#define CH_PRESSURE         3    // DFRobot SEN0343 (LWLP5000-5XD) at 0x00, alone on its channel
#define CH_ADC              4    // ADS1115, chamber NTC
#define ADS1115_ADDR        0x48
#define LWLP_ADDR           0x00

/* Chamber NTC on the Adafruit ADS1115 (as wired, user 2026-12-09): A- (AGND) - NTC - A0 - 10k - A+ (AVDD),
   A1 tied to A+. NTC on the low side; the ratio A0/A1 cancels the supply. 100K B3950 mat thermistor. */
#define NTC_SERIES_OHMS     10000.0f
#define NTC_R0_OHMS         100000.0f
#define NTC_BETA            3950.0f
#define NTC_T0_C            25.0f

/* --- RS485 to the panel (Serial1; Waveshare wiki and a community template, proven 2026-12-10) --- */
#define RS485_TX_PIN        17
#define RS485_RX_PIN        18
#define RS485_BAUD          115200

#ifdef AEROSENTRY_SIM7080
// UART2 via the GPIO matrix. Header positions 13 and 15, not the RS485 transceiver.
#define SIM7080_TX_PIN 43
#define SIM7080_RX_PIN 44
#define SIM7080_BAUD 115200
#define SIM7080_RX_BUDGET 64
#endif

/* --- Relays: TCA9554 bit 0-7 = RO1-RO8, active high (user map, 2026-12-10) ---
   The chip powers up with output 0xFF and every pin an input (bring-up 2026-12-03):
   output 0x00 is written before the pins become outputs. */
#define RELAY_BIT_PUMP          0   // RO1
#define RELAY_BIT_HEATER        1   // RO2
#define RELAY_BIT_FAN           2   // RO3
#define RELAY_BIT_VALVE_TO      3   // RO4, To-Engine valve
#define RELAY_BIT_VALVE_FROM    4   // RO5, From-Engine valve
#define RELAY_BIT_PANEL_POWER   5   // RO6, panel 12 V on the NC contact: on = panel OFF. Only src/panel_power.cpp
#define RELAY_BIT_AUX_ENGINE    6   // RO7, AUX engine heater: Engine Heat only (src/engine_heat.cpp)
#define RELAY_BIT_AUX_ACCESSORY 7   // RO8, AUX accessory: never driven
/* What the cycles may drive through setChannel(). RO6 has its own call; RO8 none. RO7 is Engine Heat (2026-12-16). */
#define RELAY_ALLOWED_MASK  ((1 << RELAY_BIT_PUMP) | (1 << RELAY_BIT_HEATER) | (1 << RELAY_BIT_FAN) | \
                             (1 << RELAY_BIT_VALVE_TO) | (1 << RELAY_BIT_VALVE_FROM) | (1 << RELAY_BIT_AUX_ENGINE))

/* --- Sensor bus timing (src/sensors_i2c.cpp; no loop pass waits for a conversion) --- */
#define SENSOR_PRESSURE_MS      200UL   // vent pressure every 200 ms: about 50 readings in a 10 s pulse
#define SENSOR_SLOW_MS          1000UL  // To, From, ambient and chamber each once a second
#define SHT_RELAY_QUIET_MS       100UL  // maximum deferral of a routine SHT measurement
#define SENSOR_I2C_TIMEOUT_MS   20      // one I2C transaction may wait this long (Wire1.setTimeOut)
#define SENSOR_BUS_RETRY_MS     1000UL  // a missing mux is looked for this often
#define SENSOR_BUS_CLEAR_CLOCKS 9       // bus clear: up to this many SCL pulses until SDA is released (I2C standard)
#define SENSOR_BUS_CLEAR_HALF_US 5      // half a clock of the bus clear, about 100 kHz
#define SHT_MEASURE_MS          11UL    // SHT40 0xFD high precision: 8.3 ms max (datasheet)
#define ADS_CONVERT_MS          9UL     // ADS1115 at 128 SPS: 7.8 ms
#define LWLP_CONVERT_MS         35UL    // SEN0343: 30 ms or more (datasheet)
#define SENSOR_LINE_MS          1000UL  // one "Sensors" line a second
#define SENSOR_PRESSURE_LOG     1       // 1 = one "P <ms> <0.1 Pa>" line per pressure reading (vent calibration)

/* --- Relay driver checks (src/relay_tca9554.cpp) --- */
#define RELAY_VERIFY_MS         1000UL  // read the outputs back this often
#define RELAY_FAULT_RETRY_MS    250UL   // after a fault, rewrite them this often until they read back

#endif // BOARD_8DI8RO_H
