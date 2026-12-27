#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>

/* ========================================================================
   AEROSENTRY CONFIGURATION
   All hardware pins, I2C addresses, safety thresholds, and UI colors live here.
   Change hardware settings in ONE place only.
   ======================================================================== */

/* --- Firmware identity. Printed at boot and shown on the Admin page. --- */
#define FIRMWARE_VERSION    "1.0.0-beta.1"

/* --- Loop watchdog (2026-11-24) ---
   The Arduino core already runs the ESP-IDF task watchdog (5 s, reset on
   timeout), but only on the core 0 idle task. loop() runs on core 1 and was
   not watched, so a hang (I2C lock-up, LVGL stall) could leave the heater
   relay latched on in the XL9535 with only the 266 F fuse as protection.
   1 = also watch loop(): if one pass takes longer than 5 s the chip resets,
   setup() turns every relay off, and the boot screen reports code S18.
   Sensor dropouts do not trip it: they are handled inside loop(), which
   keeps running. The slowest loop pass since boot is shown on the Admin
   page ("Loop max") so the margin can be checked on the bench. */
#define LOOP_WATCHDOG_ENABLED   1

#ifdef AEROSENTRY_BOARD_8DI8RO
/* --- 8DI-8RO controller build: pins, addresses, relay map (2026-12-10) --- */
#include "board_8di8ro.h"
#define HEATER_RELAY_NAME   "RO2"
#define RELAY_LABEL         "RO"
#define VENT_PRESSURE_UNIT  "x0.1 Pa"
#else
/* --- I2C Bus (shared by display + relay expander + RTC) --- */
#define I2C_SDA_PIN     8
#define I2C_SCL_PIN     9

/* --- Display: Waveshare ESP32-S3 4.3-inch Type B, 800x480 --- */
#define DISPLAY_WIDTH       800
#define DISPLAY_HEIGHT      480

/* RGB pixel clock (2026-11-24, was 16 MHz). The magenta / gold full-screen
   flashes are the panel showing a frame whose pixel stream slipped by one
   byte: the navy background 0x0A1628 is RGB565 0x08A5, byte-swapped 0xA508
   is gold; the panel blue 0x1A2E4A is 0x1969, byte-swapped 0x6919 is
   magenta. That happens when the LCD DMA cannot fetch the framebuffer from
   PSRAM in time. Flash and PSRAM share one bus on this module, so a page
   change (a full-screen copy into PSRAM plus font and image reads from
   flash) can starve it. ESP-IDF 4.4 (Arduino core 2.0.17) has no bounce
   buffer and no restart-on-underrun, so the lever here is the PSRAM load
   the panel needs: 16 MHz = 32 MB/s, 14 MHz = 28 MB/s. Frame rate goes from
   39 Hz to 34 Hz. NOT VERIFIED ON THE PANEL. If flashes remain, try 12 MHz
   (29 Hz); the full fix is Arduino core 3.x (ESP-IDF 5) with bounce buffers.
   Timing per frame: (800+4+8+8) x (480+4+8+8) = 410,000 pixel clocks. */
#define DISPLAY_PCLK_HZ     14000000

/* --- XL9535 Relay Expander --- */
/* Board is marked XL9535. DIP address 0x21. Active-high outputs.
   Register writes contain port 0 then port 1.
   K1 / P0.0 has been reported dead on three relay boards. The driver matches
   the reference XL9535 driver, so the cause is not known (2026-11-24). Leave
   it unused until Admin > Relay test has been run on the bench. */
#define RELAY_DRIVER_ENABLED    1
#define XL9535_ADDR             0x21

/* --- DS3231M real-time clock, on the shared I2C bus --- */
#define DS3231_ADDR             0x68

/* Relay map, XL9535 port 0, active-high. K1 is P0.0 (reported dead, see above).
   K2 was confirmed on P0.1. K3-K8 follow that order from the port-0 sweep.
      bit 1 / K2 = Pump
      bit 2 / K3 = Heater mat
      bit 3 / K4 = Case fan. On while the pump runs, for all of recharge,
                   and while the Waveshare chip is hot.
      bit 4 / K5 = To-Engine valve. Energized = dump the regen exhaust to
               atmosphere (the vent line the pressure sensor watches).
      bit 5 / K6 = From-Engine valve. Energized = pull fresh ambient air into
               the chamber for recharge, so no engine air is drawn in.
      bit 6 / K7 = AUX, future engine heater
      bit 7 / K8 = AUX, future user accessory
      bit 0 / K1 = unused, never energized
*/
#define RELAY_BIT_AUX_12V   0
#define RELAY_BIT_PUMP      1
#define RELAY_BIT_HEATER    2
#define RELAY_BIT_FAN       3
#define RELAY_BIT_VALVE_TO  4
#define RELAY_BIT_VALVE_FROM 5
#define RELAY_BIT_AUX_AC1   6
#define RELAY_BIT_AUX_AC2   7
#define RELAY_ALLOWED_MASK  ((1 << RELAY_BIT_AUX_12V) | (1 << RELAY_BIT_PUMP) | \
                             (1 << RELAY_BIT_HEATER) | (1 << RELAY_BIT_FAN) | \
                             (1 << RELAY_BIT_VALVE_TO) | (1 << RELAY_BIT_VALVE_FROM) | \
                             (1 << RELAY_BIT_AUX_AC1) | (1 << RELAY_BIT_AUX_AC2))
#define HEATER_RELAY_NAME   "K3"
#define RELAY_LABEL         "K"
#define VENT_PRESSURE_UNIT  "raw"
#endif  // AEROSENTRY_BOARD_8DI8RO

/* --- Remote control (user decision 2026-11-24) ---
   Starts are accepted only from the radio bridge Heltec. Its MAC is the
   sender of every "Heltec beacon" line in the bench logs (37,165 beacons in
   the 2026-11-23 dryer run). STOP is accepted from any sender.
   Recharge is never started remotely, and a remote dryer start never arms
   Auto Recharge: nobody at a phone can see that the unit is somewhere safe
   to get hot and expel water. */
#define REMOTE_BRIDGE_MAC           {0x10, 0xBD, 0xA3, 0x5A, 0x7C, 0x94}
#define REMOTE_REQUIRE_BRIDGE_MAC   1
#define REMOTE_RECHARGE_ALLOWED     0
/* Status to the bridge (user, 2026-11-29): readings every 10 s; a change of mode, outputs, valve,
   running, relay board or Auto Recharge goes out at once. Sensor validity rides the 10 s cadence;
   the bridge decides when a missing sensor is a real loss. */
#define REMOTE_STATUS_INTERVAL_MS   10000UL

/* --- RS485 panel link (docs/RS485_PANEL_LINK.md) --- */
#define NETWORK_REPORT_MS           1000UL
#define NETWORK_STALE_MS            4000UL
#define NETWORK_BACKUP_MS          30000UL
#define NETWORK_PEER_MS            30000UL
#define NETWORK_JOIN_MS            20000UL
#define NETWORK_RETRY_MS           30000UL
#define PANEL_LOSS_MS               30000UL  // no panel request this long: E01 logged, the cycle carries on
#define PANEL_DIAG_INTERVAL_MS      1000UL   // Admin lines at most this often (only while the panel asks)
#define PANEL_CMD_HISTORY           8        // applied command ids remembered: a resent one is never applied twice
/* RO6 panel power reset, 8DI-8RO only (user, 2026-12-10): after PANEL_LOSS_MS the panel's 12 V is cut for
   PANEL_RESET_OFF_MS (event E02), then again no sooner than PANEL_RESET_RETRY_MS while the link stays down. */
#define PANEL_RESET_OFF_MS          3000UL
#define PANEL_RESET_RETRY_MS        120000UL
/* Panel side (4.3 Type B, Waveshare's 02_RS485_Test: Serial1, RX 43, TX 44, automatic direction). */
#define PANEL_RS485_RX_PIN          43
#define PANEL_RS485_TX_PIN          44
#define PANEL_RS485_BAUD            115200
#define PANEL_POLL_MS               200UL    // one request this often
#define PANEL_LINK_LOST_MS          2000UL   // no valid STATUS this long: "No link to the controller"
#define PANEL_CMD_TIMEOUT_MS        2000UL   // a command not confirmed this long: given up, the screen says so

/* --- Safety / cycle timing (best guesses; tune after testing) --- */
#define SAT_LIMIT_RH            40.0f   // To-Engine RH hard-stop (%). Not used in Recharge.
#define SAT_HOLD_MS             30000UL // Continuous time above limit while the pump is on
#define GRACE_MS                2000UL  // Ignore saturation briefly after a cycle starts
#define SENSOR_STALE_MS         15000UL // No packet this long = sensor offline
#define SAMPLE_MAX_AGE_MS       3000UL  // Sample decisions need a reading this fresh
#define CHAMBER_RETRY_MS        6000UL  // Hold prior heat briefly, then stop if no valid sample
/* Recovery reset (8DI-8RO only; user, 2026-12-15). If the sensors stay lost this long in a running cycle (the in-place mux
   reset and bus clear did not bring them back), the controller saves its place, restarts and resumes: a 12-14 run lost
   the sensor bus for good and only a reset cleared it. Outputs go off for the restart (about 10 s, like an E-stop).
   At most SENSOR_RESET_MAX_PER_CYCLE per cycle; after that the normal stop applies. A saved place older than
   RESUME_MAX_AGE_S is not used, and only a planned reset resumes: a power loss, watchdog or crash still reports S18. */
#define SENSOR_RESET_AFTER_MS       15000UL
#define SENSOR_RESET_MAX_PER_CYCLE  2
#define RESUME_MAX_AGE_S            120
#define SENSOR_LOSS_GRACE_MS    30000UL // Sensors may be missing this long before a cycle stops (worst radio gap seen: 3.2 s)

/* --- Engine Heat (user, 2026-12-16): RO7 drives a dumb off-the-shelf heater, no feedback, 8DI-8RO only ---
   Two modes: hold (on for 1-24 h) and below-temperature (on below the set ambient F, off at set + hysteresis,
   for 1-10 days or until stopped). Independent of the cycle modes; blocks a Recharge while on (one 15 A circuit). */
#define ENGINE_HEAT_HOLD_HOURS_MIN   1
#define ENGINE_HEAT_HOLD_HOURS_MAX   24
#define ENGINE_HEAT_DAYS_MIN         1
#define ENGINE_HEAT_DAYS_MAX         10
#define ENGINE_HEAT_BELOW_F_MIN      32
#define ENGINE_HEAT_BELOW_F_MAX      55
#define ENGINE_HEAT_HYSTERESIS_F     2       // on below the set temperature, off at set + this
#define ENGINE_HEAT_SENSOR_RESET_MS  120000UL  // below-temperature mode: ambient lost this long: one board restart that resumes
#define ENGINE_HEAT_SENSOR_LOSS_MS   300000UL  // ...lost this long: Engine Heat stops (S26); the heater holds its last state until then
#define ENGINE_HEAT_SENSOR_OK_MS     600000UL  // ambient good this long re-arms the one restart
#define ENGINE_HEAT_RESUME_EPOCH_MIN 1700000000UL  // a clock below this is not set: no timed resume after a power loss

// Optional SIM7080 UART. All deadlines are elapsed millis, including across rollover.
#define SIM7080_REPLY_MS       3000UL
#define SIM7080_ACTIVATE_MS   30000UL
#define SIM7080_RETRY_MS      15000UL
#define SIM7080_HEALTH_MS     60000UL
#define SIM7080_BACKOFF_MS   300000UL

/* --- SD logger (8DI-8RO TF slot, src/sd_log.cpp; 2026-12-16) --- */
#define SD_LOG_SLOT_BYTES         320       // one queued line; longer lines are cut
#define SD_LOG_STREAM_SLOTS       128       // serial lines waiting for the writer task
#define SD_LOG_ROW_SLOTS          8
#define SD_LOG_EVENT_SLOTS        16
#define SD_LOG_REMOUNT_MS         30000UL   // no card: look again this often
#define SD_LOG_FLUSH_MS           5000UL    // data reaches the card at least this often (an E-stop may lose the last seconds)
#define SD_LOG_ROW_IDLE_MS        60000UL   // readings row, idle
#define SD_LOG_ROW_RUN_MS         10000UL   // readings row, a cycle running
#define SD_LOG_SPACE_CHECK_MS     600000UL
#define SD_LOG_MIN_FREE_BYTES     200000000ULL  // below this the oldest logs are deleted
#define SD_LOG_PRUNE_TARGET_BYTES 500000000ULL  // ...until this much is free

/* Manual dryer runs until the user stops it or To-Engine stays above
   SAT_LIMIT_RH for SAT_HOLD_MS. Purge does the same but ends at PURGE_MAX_MS (S25). */
#define PURGE_MAX_MS            3600000UL  // Purge: 1 h maximum (user, 2026-12-16)

#define AUTO_SAMPLE_INTERVAL_MS 3600000UL // Auto: 1 hour between samples
#define AUTO_SAMPLE_RUN_MS      30000UL   // Auto: pump runs this long to pull a full breath of engine air to the sensor before a sample (user, 2026-11-24; was 10 s)
#define AUTO_SAMPLE_SETTLE_MS   10000UL   // Auto: pause 10 s after the pump stops, then read. 30 s let the air mix with dry chamber air and read falsely low; the sensor is rated accurate at 6 s
#define AUTO_MAX_RUN_MS         600000UL  // Auto: max continuous pump run 10 min
#define AUTO_COOLDOWN_MS        600000UL  // Auto: cooldown between quick cycles 10 min
#define AUTO_MAX_QUICK_CYCLES   3         // Auto: max quick cycles before regular rotation

/* After the cool down safety check passes (2026-11-25): vent outside for this long to clear
   condensate left in the line between the chamber and the valve, then seal for drying. Run as
   long segments (steady air), each started against a fresh pump-off reference. While a segment
   runs the pressure must stay at least VENT_PRESSURE_MIN_STEP above that reference (a valve that
   moves stops the cycle within about 25 s) and below VENT_PRESSURE_BLOCKED_STEP. */
#define RECHARGE_PURGE_MS           900000UL   // 15 min
#define RECHARGE_PURGE_SEGMENT_MS   300000UL   // pump on this long per segment (3 segments)
#define RECHARGE_PURGE_FLOW_CHECK_AFTER_MS 15000UL // start watching the running pressure this long into a segment
#define RECHARGE_PURGE_LOW_MS       10000UL    // pressure below the minimum step this long: stop S09
/* Recharge max 16 hours (user, 2026-12-10; was 6 h: the 2026-12-03 runs were still drying after about 14 h hot),
   counted from the moment the chamber first reaches target. The -24h build env (checklist 8.6, test only)
   overrides it to 24 h from platformio.ini. */
#ifndef RECHARGE_MAX_MS
#define RECHARGE_MAX_MS         28800000UL  // 8 h for the long-pump-run trials (user, 2026-12-17; was 16 h)
#endif
#define RECHARGE_HEATUP_MAX_MS  3600000UL  // Backstop: chamber must reach target within 1 hour of start, or stop (S14)
/* Heater response check (user idea, 2026-11-24). While the heater is
   switched on, the chamber must rise HEATER_MIN_RISE_F (or reach target)
   within HEATER_RESPONSE_MS of heater-ON time, or the recharge stops with
   S19 through the failure cool down. Bench heat-ups rose 53 F in the first
   2 minutes from cold (82 F start) and 17 F in 2 minutes from 222 F; in the
   hold the heater takes the chamber back up across the RECHARGE_TEMP_HYSTERESIS_F band in about a minute. So a working
   heater never comes near this, and a dead one is caught in minutes in any
   phase, not after the 1 h backstop (heat-up) or the RECHARGE_MAX_MS limit (hold). */
#define HEATER_RESPONSE_MS      240000UL   // 4 min of heater-on time
#define HEATER_MIN_RISE_F       10.0f      // ...must raise the chamber this much
#define RECHARGE_TARGET_RH      15.0f      // To-Engine RH that counts as a good cycle (end rule without an ambient reading)
#define RECHARGE_GOOD_CYCLES    3          // Consecutive good samples required
/* Recharge end rule with the ambient sensor (user, 2026-12-10; the 8DI-8RO has one, the 4.3 does not). The water
   ratio is the vapour pressure at the hot exhaust (To-Engine, at each pulse end) over the ambient sensor's, the
   formula of tools/recharge_moisture.py. After RECHARGE_MIN_HOT_MS at temperature the hot phase ends when, for
   RECHARGE_GOOD_CYCLES pulses in a row, the ratio is RECHARGE_END_RATIO or less, or it fell less than
   RECHARGE_PLATEAU_FALL since RECHARGE_PLATEAU_MS ago (stopped falling). Without a fresh ambient reading the
   RECHARGE_TARGET_RH rule above decides. RECHARGE_MAX_MS stays the backstop. Starting points, to be tuned from
   the "Recharge ratio" lines of the first runs.
   Fixed time (user, 2026-12-13, "Idea 1"): every early end failed us, so the hot phase now always runs the full
   RECHARGE_MAX_MS (16 h), then cool down, line purge and the safety samples decide. The ratio and RH lines are
   still logged for analysis but end nothing while RECHARGE_EARLY_END is 0 (set 1 to bring the rules above back). */
#define RECHARGE_EARLY_END        0
#define RECHARGE_MIN_HOT_MS      7200000UL  // 2 h at temperature before the ratio can end the hot phase
#define RECHARGE_END_RATIO        1.25f      // exhaust water within 1.25x the ambient's
#define RECHARGE_PLATEAU_MS       3600000UL  // compare with the ratio from this long ago...
#define RECHARGE_PLATEAU_FALL     0.05f      // ...a fall smaller than this fraction counts as stopped falling
#define RECHARGE_RATIO_KEEP_MS    300000UL   // keep one ratio every 5 min for that comparison
#define RECHARGE_PULSE_ON_MS    10000UL    // Recharge pump on time, first hour
#define RECHARGE_FIRST_PULSE_MS 10000UL    // First pulse also flushes the soaked probes
#define RECHARGE_PULSE_WAIT_MS  60000UL    // Recharge pump off time between pulses, first stage (the staged table below overrides it later)
/* Heat soak and pump stages (user, 2026-12-15). When the chamber first reaches target: one 10 s vent-check pulse
   (RECHARGE_FIRST_PULSE_MS, judged like any pulse), then RECHARGE_SOAK_MS with the pump off so the bed heats through
   (silica conducts heat poorly), then pulses of RECHARGE_PULSE_ON_MS. The OFF time between pulses steps down each
   RECHARGE_STAGE_MS counted from the end of the soak; the last value holds for the rest of the run. Edit the list to
   retune: more air later in the run, when most of the water is gone. */
#define RECHARGE_SOAK_MS        900000UL   // 15 min heat soak at temperature, pump off
#define RECHARGE_STAGE_MS       3600000UL  // each stage lasts one hour
#define RECHARGE_STAGE_WAITS_MS {60000UL, 50000UL, 40000UL, 30000UL}  // OLD 10 s pulse table, no longer used (kept for the record)
/* Pump run / pause stages (user, 2026-12-17, long runs with the pre-heat wrap): after the soak the pump runs onMs, then
   pauses offMs (the pause gives the vent check its pump-off reference and the SHT40 its burn-off), counted from the end
   of the soak; durationMs is how long a stage lasts, the last stage holds. First 20 min 30 s on / 20 s off to prove the
   vent check and watch the exit air, then 60 s on / 20 s off. */
#define RECHARGE_STAGES {{30000UL, 20000UL, 1200000UL}, {60000UL, 20000UL, 0UL}}
#define RECHARGE_RUN_CHECK_MS          10000UL  // a run's vent check is judged this far in, then every this long
#define RECHARGE_RUN_CHECK_MIN_SAMPLES 8        // ...and only with at least this many pressure readings
/* Cold-front guard: a run ends early (pump pause, logged, not a stop) when the To-Engine exit air falls more than this
   below its value at the start of the run: the bed is being cooled faster than it is heated (2026-11: longer pulses
   dropped the exit air about 11 C; the old 10 s pulses warmed it 1-3 C). */
#define RECHARGE_COLD_FRONT_C          10.0f
#define RECHARGE_PLATEAU_WINDOW_MS     20000UL  // the steady exhaust reading is the median of the last 20 s of a run
#define RECHARGE_FLOW_LH               330.0f   // free flow of the pump (user: 300-360 L/h): only for the estimated grams per run
#define RECHARGE_LONG_PULSE_ON_MS    10000UL   // Pump on time after the first hour. Same as the first hour for now (10 s). Longer pulses dropped the To-Engine exit air from about 150F to 130F, which means the beads were running cooler. Raise this to try longer pulses again.
#define RECHARGE_LONG_PULSE_AFTER_MS 3600000UL // Long pulses start this long after the chamber first reaches target
#define RECHARGE_RAMP_ON_MS     30000UL    // Heat-up ramp: heater on 30 s
#define RECHARGE_RAMP_OFF_MS    15000UL    // Heat-up ramp: heater off 15 s, until target is first reached
#define RECHARGE_COOLDOWN_MS    10800000UL // Recharge cool down, up to 3 hours (user, 2026-12-15; was 2 h), valves open loop. Ends early at ambient + RECHARGE_COOLDOWN_ABOVE_AMBIENT_F, or at RECHARGE_FAILED_FAN_TEMP_F with no ambient reading and in every failure cool down
/* Cool down pulses (user, 2026-12-11; was 10 s every 10 min): the mat thermistor cools much faster than the beads,
   so the exit air is still wet at 120 F. Same rhythm as the Recharge pulses, 10 s ON, 60 s OFF, until the chamber
   reads RECHARGE_FAILED_FAN_TEMP_F. Kept separate from the RECHARGE_PULSE_* values on purpose: edit these two only.
   The interval is one whole period (ON + OFF). */
#define RECHARGE_COOLDOWN_PULSE_ON_MS  60000UL  // Cool down run: 60 s ON (2026-12-17; was 10 s: the wrap and more airflow)
#define RECHARGE_COOLDOWN_OFF_MS       20000UL  // Cool down pause: 20 s OFF (was 60 s)
#define RECHARGE_COOLDOWN_INTERVAL_MS  (RECHARGE_COOLDOWN_PULSE_ON_MS + RECHARGE_COOLDOWN_OFF_MS)
#define SAFETY_PULSE_MS         10000UL    // Safety check pump run 10 sec
#define SAFETY_SAMPLE_INTERVAL_MS 60000UL  // Safety check sample delay 1 min
#define SAFETY_SAMPLE_COUNT     2          // Safety check runs twice
/* Safety sample gate (user, 2026-12-15): 25% (was RECHARGE_TARGET_RH 15%). The dryer saturation stop is 40%, and a
   cold chamber reads under 10%, so 25% still means dry air for the engine. With SAFETY_RH_AT_AMBIENT 1 the sample is
   judged as the RH the same air has at the ambient temperature (what the engine sees once it cools), which reads higher
   than the probe's own RH when the probe is warmer. Both are logged. */
#define SAFETY_PASS_RH          25.0f
#define SAFETY_RH_AT_AMBIENT    1
/* Cool down end (user, 2026-12-15): the chamber at or below the ambient sensor + this many F (was a fixed 120 F, picked
   when there was no ambient sensor). Capped at RECHARGE_COOLDOWN_TARGET_MAX_F so a hot hangar cannot end it too warm. */
#define RECHARGE_COOLDOWN_ABOVE_AMBIENT_F  30.0f
#define RECHARGE_COOLDOWN_TARGET_MAX_F     140.0f
#define RECHARGE_FAILED_FAN_TEMP_F  120.0f     // Cool down (normal and failure) ends at or below this

/* Recharge temperature (2026-11-21; target 245F and soft trip 260F by the user, 2026-12-15). Heat-up ramps the heater
   30 s on / 15 s off until the chamber first reaches 245F. Then the normal hold: heater off at 245F, back on at 240F
   (5F hysteresis). The 12-13/14 runs at a 240F target peaked at 246.2F (about 6F over), so 245F should peak near
   251F: 9F under the soft trip, 15F under the fuse. The heating mat is rated to about 200C (user).
   Software thermal trip 260F (THERMAL_CHAMBER_F below uses this value).
   Mechanical thermal fuse 266F (hardware, not firmware; user: accurate to about 1F). */
#define RECHARGE_TARGET_TEMP_F      245
#define RECHARGE_TEMP_HYSTERESIS_F  5
#define RECHARGE_SOFT_OVERTEMP_F  260    // Software thermal trip, stops all outputs
#define RECHARGE_HARD_OVERTEMP_F  266    // Mechanical thermal fuse, hardware only (documentation)

/* Valve coil current sense. The sensor node reads a 1-ohm shunt in the valve
   12 V return on GPIO 3. The 4 W coil draws about 0.33 A, so the node reports
   about 330 mV while the valve is energized and near 0 mV when it is off.
   DISABLED for the first all-up bench test because the shunt is not wired
   yet. Set to 1 once the shunt and the common ground are in place. */
#define VALVE_CURRENT_CHECK_ENABLED 0
#define VALVE_CURRENT_MIN_MV       150    // Below this while commanded on = fault
#define VALVE_CURRENT_GRACE_MS     3000   // Ignore readings just after energizing
#define VALVE_CURRENT_CHECK_MS     1000   // Cadence of the current check
#define VALVE_CURRENT_FAULT_COUNT  3      // Consecutive low readings to alarm

/* Vent pressure check. The sensor node reads a one-port gauge pressure module
   on the dump line, upstream of the vent. When the pump runs with the dump
   valve open, the vent line must show a pressure step. No step means the
   valve did not open, so the regen exhaust is not leaving the system.
   The raw reading is logged every packet so the curve can be studied.

   Reference (2026-11-25): before each pulse the median of the pump-off readings
   from the last VENT_REF_WINDOW_MS is taken (freezeVentReference() in
   statemachine.cpp), so barometric drift cannot fake a good step. A pulse is
   "good" only if the median of its readings is >= that reference +
   VENT_PRESSURE_MIN_STEP (the peak until 2026-12-10).
   One pulse without the step stops the cycle (S09). Since 2026-11-24 the
   check fails closed: no recharge, and no pump pulse, without a fresh
   pressure reading (S08 if it goes missing). Cool down and safety pulses
   are judged too. */
#define VENT_PRESSURE_CHECK_ENABLED  1
#ifdef AEROSENTRY_BOARD_8DI8RO
/* SEN0343 in 0.1 Pa on the datasheet scale (about 3.1x low against the water column, 2026-12-09). User,
   2026-12-10: start the first AC test with these and confirm them from the live serial data ("P" lines and
   "Vent pressure raw" pulse lines). Basis: old normal pulses were about 35-115 real Pa, 11-37 on this scale. */
#define VENT_PRESSURE_MIN_STEP      50      // 5 Pa
#define VENT_PRESSURE_BLOCKED_STEP  4500    // 450 Pa, near the 500 Pa full scale
#define VENT_REF_MAX_SPREAD         30      // 3 Pa
#else
#define VENT_PRESSURE_MIN_STEP      20000   // Raw counts a pulse must rise above the pump-off reference just before it (user, 2026-12-09: 20000 is the HX711 gate; it was 10000 from 2026-11-25 over a suspected problem. A wrong valve gives ~2000)
#define VENT_PRESSURE_BLOCKED_STEP  500000  // A rise this big means the vent line is blocked (S20), not flowing
#define VENT_REF_MAX_SPREAD         8000    // HX711 counts the pump-off readings must agree within, or the pulse waits
#endif
/* Reference taken before every pump pulse (2026-11-25): the median of the pump-off readings from the last
   VENT_REF_WINDOW_MS. It replaces the running average, which drifted away from the real idle level as the
   chamber heated and made good pulses look short. */
#define VENT_REF_WINDOW_MS          6000UL  // Use pump-off readings this recent
#define VENT_REF_MIN_SAMPLES        3       // ...and need at least this many
// VENT_REF_MAX_SPREAD (per board, above): ...that agree within this much, or the pulse waits
#define VENT_REF_WAIT_MAX_MS        120000UL // Unsteady this long: fail closed (S21)
/* Pulses are judged on the median of their readings since 2026-12-10 (user: one bad reading must neither stop
   the cycle nor hide a fault). The purge's running check uses the median of the newest readings. */
#define VENT_LIVE_MEDIAN_SAMPLES    5       // Purge running check: median of this many newest readings (5 s at 1 Hz)
#define LOG_INTERVAL_MS         30000UL    // Log every sensor while a cycle runs
#define PURGE_RECENT_MS         3600000UL  // Dryer warns if no qualified purge in this window
#define PURGE_QUALIFY_MS        60000UL    // Pump must run this long before a purge counts

/* Hard thermal stops. Chamber is the heater control sensor.
   The SHT40s should stay well below chamber temperature. */
#define THERMAL_CHAMBER_F       RECHARGE_SOFT_OVERTEMP_F  // one number: 260F
#define THERMAL_SENSOR_F        250

/* ESP32-S3 die temperature, not case air. Starting guess so a hot
   controller can run the case fan even when the pump is off. */
#define CASE_FAN_CHIP_ON_C      65.0f
#define CASE_FAN_CHIP_OFF_C     55.0f
#define CHIP_TEMP_READ_MS       2000UL  // How often the chip temperature is read for the case fan

/* --- SHT40 probe heater policy (2026-11-24, see include/probe_care.h) ---
   The node's hard limits (under 60 C probe, 10% duty, 10 s between pulses)
   are in common/probe_heat.h. Each pulse is 200 mW for 1 s. */
#define SENSOR_NODE_MAC                 {0xF8, 0x5B, 0x1B, 0xBF, 0x3F, 0xEC}  // heat requests go here (unicast)
#define PROBE_DRY_PULSES                2          // a normal burn-off: 2 pulses, 10 s apart
#define PROBE_DRY_PULSES_LONG           3          // safety samples and the post-recharge series
#define PROBE_REQUEST_RETRY_MS          2000UL     // resend an unacknowledged heat request
#define PROBE_REQUEST_TRIES             4
#define RECHARGE_PROBE_DRY_AT_MS        15000UL    // R1: dry To-Engine this far into each pulse wait (earlier when the wait is short, see RECHARGE_PROBE_DRY_LEAD_MS)
#define RECHARGE_PROBE_DRY_LEAD_MS      25000UL    // R1: the burn-off (2 pulses and the recovery) needs this long before the next pump pulse
/* Probe water control in a Recharge (user, 2026-12-15): standing water on the probe was a real problem, so it is dried on a
   schedule on top of the rules above. Hot phase: every PROBE_RECHARGE_HOT_INTERVAL_MS, and before every sample while the air at the
   probe is within PROBE_RECHARGE_MARGIN_C of its dew point. Cool down, line purge and safety check: every
   PROBE_RECHARGE_COOL_INTERVAL_MS, so the probe is clean when the samples start. */
#define PROBE_RECHARGE_HOT_INTERVAL_MS  86400000UL // hot phase: the state machine burns off the probe in every pump pause now (2026-12-17); this schedule is effectively off
#define PROBE_RECHARGE_COOL_INTERVAL_MS 120000UL   // 2 min
#define PROBE_RECHARGE_MARGIN_C         15.0f
#define SAFETY_PREP_MAX_MS              240000UL   // R1: wait at most this long for the probe before a safety pulse
#define SAFETY_PREP_DRIED_MS            180000UL   // ...a burn-off this recent counts
#define AUTO_PROBE_WAIT_MAX_MS          60000UL    // R1: an auto dryer decision waits this long at most for the probe
#define SAT_CONFIRM_DRIED_MS            600000UL   // R1: a saturation stop needs a burn-off this recent...
#define SAT_CONFIRM_MAX_MS              120000UL   // ...or stops anyway after waiting this long for one
#define PROBE_CONDENSE_SPREAD_C         3.0f       // R2: within 3 C (5.4 F) of the dew point = condensation zone (about 85% RH)
#define PROBE_ZONE_INTERVAL_MS          600000UL   // R2: dry every 10 min in the zone
#define PROBE_WET_RH                    95.0f      // R3: a reading this high starts a wet history
#define PROBE_WET_HOLD_MS               129600000UL // R3: wet history lasts 36 h (bench: readings ran high 24-36 h after a recharge)
#define PROBE_WET_INTERVAL_MS           900000UL   // R3: dry every 15 min during a wet history
#define PROBE_POST_RECHARGE_MS          1800000UL  // R3: for 30 min after a recharge...
#define PROBE_POST_RECHARGE_INTERVAL_MS 180000UL   // ...dry every 3 min (3 pulses)
#define PROBE_DISPLAY_TAU_MS            20000UL    // R5: user screens smooth humidity over about 20 s

/* --- Relay test (Admin > Relay test), bench diagnostic for the K1 question --- */
#define RELAY_TEST_PULSE_MS     2000UL  // One pin is driven this long, then everything returns to normal

/* --- UI Colors (dark theme) --- */
#define UI_BG_COLOR         0x0A1628  // Deep navy background
#define UI_PANEL_COLOR      0x12304F  // Secondary buttons, panels
#define UI_INFO_COLOR       0x3399FF  // Auto Cycle button
#define UI_ACCENT_COLOR     0x00E5FF  // Cyan accent ("Jarvis" look)
#define UI_WARN_COLOR       0xFF4444  // Red for warnings/stop
#define UI_TEXT_COLOR       0xFFFFFF  // White text

/* --- Logging --- */
#define LOG_FILENAME        "/hangar.csv"

#endif // CONFIG_H
