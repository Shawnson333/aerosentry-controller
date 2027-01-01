/* Host simulation of the 8DI-8RO controller build (AEROSENTRY_BOARD_8DI8RO, 2026-12-10).

   Runs the real statemachine.cpp, sensors_i2c.cpp, relay_tca9554.cpp, rtc_pcf85063.cpp,
   probe_care.cpp, panel_server.cpp and panel_power.cpp against register-level fakes of the
   board's chips (test/host/fakes_8di8ro.cpp) and a small plant: a chamber that heats with RO2
   and cools toward ambient, a vent line whose pressure rises only with the pump and both valves
   on, and probes whose readings the test sets. Time is simulated; one step is one loop() pass
   in the order of src/controller_main.cpp.

   Every step checks:
     J1 heater (RO2) on  -> recharge, and a chamber reading within CHAMBER_RETRY_MS
     J2 pump (RO1) on in recharge -> both valves on, and a pressure reading within SAMPLE_MAX_AGE_MS
     J3 valves on        -> recharge
     J4 idle             -> every relay off except RO6
     J5 RO7, RO8 never driven; RO6 only while the panel link is lost
     J6 no sensor read before its conversion time (the fakes count them)
   Build and run: python tools/host_test.py --board 8di8ro */

#include <Arduino.h>
#include <Wire.h>
#include <esp_now.h>
#include <functional>
#include <vector>
#include "config.h"
#include "sensors.h"
#include "relay.h"
#include "statemachine.h"
#include "engine_heat.h"
#include "sd_log.h"
#include "logging.h"
#include <map>
#include <string>
#include "radio_link.h"
#include "link_packet.h"
#include "../../nodes/heltec-radio/src/ambient_status.h"
#include "probe_heat.h"
#include "probe_care.h"
#include "rtc_chip.h"
#include "panel_link.h"
#include "panel_server.h"
#include "panel_power.h"
#include "panel_client.h"
#include "panel_api.h"
#include "host_8di8ro.h"

extern bool hostBeadsWet;

/* ---------- plant ---------- */
struct Plant8 {
    float chamberF = 70.0f;
    float ambientF = 70.0f;
    float heaterRateFps = 0.25f;
    float idlePa = 2.0f;           // pump-off vent pressure, Pa on the sensor's scale
    float flowPa = 30.0f;          // rise with the pump and both valves on (old pulses: 11-37 on this scale)
    bool valveStuck = false;
    bool panelOn = true;           // the panel polls every PANEL_POLL_MS
    bool useClient = false;        // the polls come from a real PanelClient that decodes the replies
    uint32_t nextPollMs = 0;
    uint32_t hotSince = 0;
    std::function<void(Plant8&)> model;  // per-test humidity model, called every step
};

static bool relayBit(int bit) { return (hostRelayOutputs() >> bit) & 1; }
static bool pumpRelay() { return relayBit(RELAY_BIT_PUMP); }
static bool heaterRelay() { return relayBit(RELAY_BIT_HEATER); }
static bool valvesRelay() { return relayBit(RELAY_BIT_VALVE_TO) && relayBit(RELAY_BIT_VALVE_FROM); }
static bool panelCutRelay() { return relayBit(RELAY_BIT_PANEL_POWER); }

/* ---------- bookkeeping ---------- */
static int failures = 0;
static int checks = 0;
static const char* currentTest = "";
static const char* onlyFilter = nullptr;
static bool skipping = false;
static bool invariantReported = false;
static uint32_t maxPassDelayMs = 0;    // the longest delay() inside one loop pass since the mark below
static uint32_t panelSeq = 0;

#define EXPECT(cond, ...) do { if (skipping) break; checks++; if (!(cond)) { failures++; \
    printf("  FAIL [%s] line %d: ", currentTest, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void invariant(bool ok, const char* what) {
    if (ok || invariantReported || skipping) return;
    invariantReported = true;
    failures++;
    printf("  FAIL [%s] invariant at %lu ms: %s\n", currentTest, (unsigned long)hostNowMs, what);
}

static PanelClient client;
static std::vector<uint8_t> toController, toPanel;  // the RS485 pair, one buffer per direction
static void clientWrite(const uint8_t* data, size_t length) { toController.insert(toController.end(), data, data + length); }
static void serverWrite(const uint8_t* data, size_t length) { toPanel.insert(toPanel.end(), data, data + length); }

static void sendPoll() {
    PanelPollMsg poll = {};
    uint8_t out[PANEL_LINK_MAX_WIRE];
    const size_t n = panelLinkEncode(PANEL_LINK_VERSION, PANEL_POLL, (uint16_t)++panelSeq, &poll, sizeof(poll), out,
                                     sizeof(out));
    panelServerFeed(out, n);
}

static void step(Plant8& p, uint32_t dt) {
    if (skipping) {
        hostNowMs += dt;
        if (stateMachine.mode() != SystemMode::IDLE) stateMachine.command(Command::STOP);
        return;
    }
    // Physics.
    const float seconds = dt / 1000.0f;
    if (heaterRelay()) p.chamberF += p.heaterRateFps * seconds;
    const float k = pumpRelay() ? 6.0e-4f : 2.78e-4f;
    p.chamberF -= k * (p.chamberF - p.ambientF) * seconds;
    if (p.chamberF >= 240.0f && p.hotSince == 0) p.hotSince = hostNowMs;
    if (p.model) p.model(p);
    hostBoard.chamberC = (p.chamberF - 32.0f) * 5.0f / 9.0f;
    const bool flowing = pumpRelay() && valvesRelay() && !p.valveStuck;
    hostBoard.pressurePa = p.idlePa + (flowing ? p.flowPa : 0.0f) + (float)((hostNowMs / 200) % 5) * 0.1f - 0.2f;
    if (p.useClient) {
        client.update();
        std::vector<uint8_t> req;
        req.swap(toController);
        if (!req.empty()) panelServerFeed(req.data(), req.size());
        if (!toPanel.empty()) client.feed(toPanel.data(), toPanel.size());
    } else if (p.panelOn && (int32_t)(hostNowMs - p.nextPollMs) >= 0) {
        sendPoll();
        p.nextPollMs = hostNowMs + PANEL_POLL_MS;
    }
    toPanel.clear();
    // One loop() pass, as in controller_main.cpp.
    const uint32_t delayBefore = hostDelayMs;
    sensorsUpdate();
    probeCareUpdate(stateMachine.mode());
    relay.update();
    radioLinkUpdate();
    stateMachine.update();
    engineHeatUpdate();
    sdLogUpdate();
    sdLogService();
    panelServerUpdate();
    panelPowerUpdate();
    const uint32_t waited = hostDelayMs - delayBefore;
    if (waited > maxPassDelayMs) maxPassDelayMs = waited;
    // Invariants.
    const SystemMode mode = stateMachine.mode();
    if (heaterRelay()) {
        invariant(mode == SystemMode::RECHARGE, "J1 heater on outside recharge");
        invariant(sensors.chamberTimestamp != 0 && hostNowMs - sensors.chamberTimestamp <= CHAMBER_RETRY_MS + 100,
                  "J1 heater on without a recent chamber reading");
    }
    if (pumpRelay() && mode == SystemMode::RECHARGE) {
        invariant(valvesRelay(), "J2 recharge pump on with valves closed");
        invariant(sensors.pressureTimestamp != 0 && hostNowMs - sensors.pressureTimestamp <= SAMPLE_MAX_AGE_MS + 100,
                  "J2 recharge pump on without a recent vent pressure reading");
    }
    if (relayBit(RELAY_BIT_VALVE_TO) || relayBit(RELAY_BIT_VALVE_FROM)) {
        // Purge energizes the From-Engine valve alone (user, 2026-12-11); the To-Engine valve only in recharge.
        invariant(mode == SystemMode::RECHARGE || (mode == SystemMode::PURGE && !relayBit(RELAY_BIT_VALVE_TO)),
                  "J3 valves energized outside recharge");
    }
    if (!relay.testActive()) {
        if (mode == SystemMode::IDLE) {
            invariant((hostRelayOutputs() & ~((1u << RELAY_BIT_PANEL_POWER) | (1u << RELAY_BIT_AUX_ENGINE))) == 0, "J4 relay on while idle");
        }
        invariant((hostRelayOutputs() & (1u << RELAY_BIT_AUX_ACCESSORY)) == 0, "J5 RO8 driven");
        invariant(relayBit(RELAY_BIT_AUX_ENGINE) == engineHeatOutputOn() || skipping, "J5 RO7 driven without Engine Heat");
    }
    if (panelCutRelay()) invariant(!panelServerLinkUp(), "J5 RO6 cut the panel while its link was up");
    invariant(hostBoard.earlyReads == 0, "J6 a sensor was read before its conversion time");
    hostNowMs += dt;
}

/* Elapsed-time loops (millis()-wrap-safe), stepping first like test_controller.cpp: a start is
   applied by the next update(), so checking before the first step would see the old mode. */
static void runFor(Plant8& p, uint32_t ms, uint32_t dt = 10) {
    const uint32_t start = hostNowMs;
    while (hostNowMs - start < ms) step(p, dt);
}

static bool runUntil(Plant8& p, const std::function<bool()>& done, uint32_t maxMs, uint32_t dt = 10) {
    const uint32_t start = hostNowMs;
    while (hostNowMs - start < maxMs) {
        step(p, dt);
        if (done()) return true;
    }
    return false;
}

static bool logHas(const char* text) { return Serial.log.find(text) != std::string::npos; }
static size_t logCount(const char* text) {
    size_t n = 0;
    for (size_t at = Serial.log.find(text); at != std::string::npos; at = Serial.log.find(text, at + 1)) n++;
    return n;
}
static bool idle() { return stateMachine.mode() == SystemMode::IDLE; }

extern bool hostRestartRequested;
extern bool hostResumeSaved;
extern std::vector<uint8_t> hostEngineHeatBlob;
extern std::map<std::string, std::string> hostSdFiles;
extern bool hostSdPresent, hostSdFailWrites;
extern int64_t hostSdFree;
void hostSdReset();

static void reset(const char* name) {
    currentTest = name;
    skipping = onlyFilter != nullptr && strstr(name, onlyFilter) == nullptr;
    invariantReported = false;
    hostNowMs = 1000;
    Serial.log.clear();
    hostBoardReset();
    stateMachine = StateMachine();
    hostBeadsWet = false;
    hostRestartRequested = false;
    hostResumeSaved = false;
    relay.begin();
    sensorsBegin();
    probeCareBegin();
    hostEngineHeatBlob.clear();
    hostSdReset();
    sdLogResetForTest();
    logger.begin();
    stateMachine.begin();
    engineHeatBegin();
    panelServerBegin(serverWrite);
    toController.clear();
    toPanel.clear();
    client = PanelClient();
    client.begin(clientWrite, 50000);
    panelPowerBegin();
    maxPassDelayMs = 0;
    if (!skipping) printf("%s\n", name);
}

/* ---------- scenarios ---------- */

static void testBootRelaysOffFirst() {
    reset("8DI-8RO boot: output 0x00 is written before any pin becomes an output; nothing is ever driven");
    hostBoardReset();  // power-up again: output 0xFF, every pin an input
    hostBoard.tca.drivenEver = 0;
    EXPECT(relay.begin(), "relay.begin() failed");
    EXPECT(hostBoard.tca.drivenEver == 0, "a relay was driven during begin (0x%02X)", hostBoard.tca.drivenEver);
    EXPECT(hostBoard.tca.reg[1] == 0x00 && hostBoard.tca.reg[3] == 0x00, "output 0x%02X config 0x%02X",
           hostBoard.tca.reg[1], hostBoard.tca.reg[3]);
    EXPECT(!relay.faulted(), "fault latched at a good boot");
}

static void testSensorsReadNoWait() {
    reset("8DI-8RO sensors: every reading arrives scaled, none is read too early, no loop pass waits");
    Plant8 p;
    hostBoard.sht[0].rh = 33.3f; hostBoard.sht[0].tempC = 31.0f;
    hostBoard.sht[1].rh = 44.4f; hostBoard.sht[1].tempC = 22.0f;
    hostBoard.sht[2].rh = 55.5f; hostBoard.sht[2].tempC = 18.0f;
    p.idlePa = 12.3f;
    runFor(p, 3000);   // the probes are found (detect() waits) in the first passes
    maxPassDelayMs = 0;
    runFor(p, 10000);
    EXPECT(fabsf(sensors.toEngineRH - 33.3f) < 0.1f && fabsf(sensors.toEngineTemp - 31.0f) < 0.1f, "To %.2f%% %.2fC",
           sensors.toEngineRH, sensors.toEngineTemp);
    EXPECT(fabsf(sensors.fromEngineRH - 44.4f) < 0.1f, "From %.2f%%", sensors.fromEngineRH);
    EXPECT(ambientReady() && fabsf(sensors.ambientRH - 55.5f) < 0.1f && fabsf(sensors.ambientTemp - 18.0f) < 0.1f,
           "ambient %.2f%% %.2fC ready %d", sensors.ambientRH, sensors.ambientTemp, (int)ambientReady());
    EXPECT(chamberReady() && fabsf(sensors.chamberTemp - (70.0f - 32.0f) * 5.0f / 9.0f) < 0.3f, "chamber %.2fC",
           sensors.chamberTemp);
    EXPECT(pressureReady() && labs((long)sensors.ventPressureRaw - 123L) <= 3, "pressure %ld (0.1 Pa), expected ~123",
           (long)sensors.ventPressureRaw);
    EXPECT(maxPassDelayMs == 0, "a loop pass waited %lu ms", (unsigned long)maxPassDelayMs);
    EXPECT(hostBoard.earlyReads == 0, "%lu early reads", (unsigned long)hostBoard.earlyReads);
    EXPECT(logCount("P ") >= 40, "only %u pressure lines in 10 s", (unsigned)logCount("P "));
}

static void testRelayQuietWindow() {
    reset("8DI-8RO sensors: relay quiet window defers fresh SHT only, never starves or blocks");
    if (skipping) return;
    Plant8 p;
    runFor(p, 3000);
    const uint32_t last = hostBoard.sht[1].commandMs;
    const uint32_t due = last + SENSOR_SLOW_MS;
    runFor(p, due - hostNowMs, 1);
    const uint32_t pressure = hostBoard.lwlpCommandMs;
    relay.testPulseStart(0, RELAY_BIT_FAN, 60);
    runFor(p, 95, 1);
    EXPECT(hostBoard.sht[1].commandMs == last, "From conversion started during quiet window");
    EXPECT(!relay.testActive(), "relay release was delayed");
    runFor(p, 35, 1);
    EXPECT(hostBoard.sht[1].commandMs >= due + 100 && hostBoard.sht[1].commandMs < due + 130,
           "a second transition starved a due sample");
    const uint32_t next = hostBoard.sht[1].commandMs + SENSOR_SLOW_MS;
    if (next <= hostNowMs) return;
    runFor(p, next - hostNowMs, 1);
    EXPECT(hostBoard.lwlpCommandMs > pressure && hostNowMs - hostBoard.lwlpCommandMs <= SENSOR_PRESSURE_MS + SHT_MEASURE_MS,
           "pressure scheduling interrupted");
    sensors.fromValid = false;
    relay.testPulseStart(0, RELAY_BIT_FAN, 200);
    runFor(p, 55, 1);
    EXPECT(hostBoard.sht[1].commandMs >= next, "failed probe recovery delayed");
}

static void testChamberDiagnostics() {
    reset("8DI-8RO sensors: paired NTC counts, voltages and timing, no stale temperature on failure");
    Plant8 p;
    hostBoard.railV = 3.25f;
    runFor(p, 3000);
    const size_t at = Serial.log.rfind("NTC ");
    unsigned long start, wait0, gap, wait1;
    int raw0, raw1, valid;
    float v0, v1, temp;
    const bool parsed = at != std::string::npos &&
        sscanf(Serial.log.c_str() + at, "NTC %lu A0=%d %fV wait0=%lu gap=%lu A1=%d %fV wait1=%lu chamberC=%f valid=%d",
               &start, &raw0, &v0, &wait0, &gap, &raw1, &v1, &wait1, &temp, &valid) == 10;
    EXPECT(parsed && valid && fabsf(temp - sensors.chamberTemp) < 0.01f, "missing or mismatched NTC sample");
    EXPECT(parsed && raw1 == 26000 && v1 == 3.25f && raw0 > 0 && raw0 < raw1 &&
           fabsf(raw0 * 0.000125f - v0) < 0.000001f, "wrong ADC pair or scale");
    EXPECT(parsed && wait0 >= ADS_CONVERT_MS && wait1 >= ADS_CONVERT_MS &&
           start + wait0 + gap + wait1 == sensors.chamberTimestamp, "wrong acquisition timing");
    Serial.log.clear();
    hostBoard.railV = 2.0f;
    runFor(p, 2000);
    EXPECT(!sensors.chamberValid && logHas("A1=16000 2.000000V") && logHas("chamberC=-- valid=0"),
           "invalid pair lost or stale chamber temperature reported");
}

static void testRelayLatchFaultS23() {
    reset("8DI-8RO relay chip drops its outputs and refuses writes mid-purge: S23 at once, starts refused until it confirms");
    Plant8 p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge start refused");
    runFor(p, 3000);
    EXPECT(pumpRelay(), "pump not on in the purge");
    hostBoard.tca.stuckOutput = 0x00;  // the latch drops: every relay silently off...
    hostBoard.tca.reg[1] = 0x00;
    hostBoard.tca.nackWrites = true;   // ...and writes are refused, so all off cannot be confirmed either
    const uint32_t at = hostNowMs;
    EXPECT(runUntil(p, idle, 5000), "no stop after the latch dropped");
    EXPECT(hostNowMs - at <= RELAY_VERIFY_MS + 200, "took %lu ms", (unsigned long)(hostNowMs - at));
    EXPECT(logHas("Stop: S23 RELAY_DRIVER_FAULT"), "no S23 stop");
    EXPECT(relay.faulted(), "fault not latched");
    EXPECT(!stateMachine.command(Command::START_PURGE), "a start was accepted with the relay fault");
    runFor(p, 2000);
    EXPECT(relay.faulted() && logCount("Relay driver fault: wrote") == 1, "fault not held, or logged more than once");
    hostBoard.tca.stuckOutput = -1;  // the chip takes writes again
    hostBoard.tca.nackWrites = false;
    runFor(p, 1000);
    EXPECT(!relay.faulted(), "fault did not clear once the chip confirmed");
    EXPECT(logHas("TCA9554 outputs confirmed"), "recovery not logged");
    EXPECT(stateMachine.command(Command::START_PURGE), "start refused after the fault cleared");
}

static void testRelayChipResetRestored() {
    reset("8DI-8RO relay chip resets on its own mid-purge: outputs restored within a second, no stop");
    Plant8 p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge start refused");
    runFor(p, 3000);
    hostBoard.tca.reg[1] = 0xFF;  // power-up registers again: output 0xFF, every pin an input
    hostBoard.tca.reg[3] = 0xFF;
    hostBoard.tca.drivenEver = 0;
    runFor(p, RELAY_VERIFY_MS + 200);
    EXPECT(pumpRelay(), "pump not restored");
    EXPECT((hostBoard.tca.drivenEver & ~((1u << RELAY_BIT_PUMP) | (1u << RELAY_BIT_FAN) | (1u << RELAY_BIT_VALVE_FROM))) == 0,
           "restoring drove 0x%02X (output must be written before config)", hostBoard.tca.drivenEver);
    EXPECT(!logHas("Stop: S23"), "a chip that answers again was stopped S23");
    EXPECT(stateMachine.mode() == SystemMode::PURGE, "purge did not carry on");
}

static void testMuxLostS24() {
    reset("8DI-8RO sensor mux stops answering mid-purge: stop S24 after the grace, readings back once it returns");
    Plant8 p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge start refused");
    runFor(p, 3000);
    hostBoard.muxPresent = false;
    const uint32_t at = hostNowMs;
    EXPECT(runUntil(p, idle, SENSOR_LOSS_GRACE_MS + 20000), "never stopped");
    EXPECT(logHas("Stop: S24 SENSOR_BUS_FAILED"), "no S24 stop");
    EXPECT(hostNowMs - at >= SENSOR_LOSS_GRACE_MS, "stopped after %lu ms, before the grace",
           (unsigned long)(hostNowMs - at));
    EXPECT(hostMuxResetPulses > 0, "the mux was never reset");
    EXPECT(logHas("Sensor bus: bus clear 1, SDA"), "the bus was never cleared while the mux was missing");
    hostBoard.muxPresent = true;
    runFor(p, SENSOR_BUS_RETRY_MS + 3000);
    EXPECT(toEngineReady() && pressureReady(), "readings did not come back with the mux");
    EXPECT(logHas("mux answering again after"), "the recovery was not logged");
    EXPECT(logHas("back by mux reset + bus clear"), "the recovery step was not logged");
}

static void ratioModel(Plant8& p, float ratio);

/* A "reboot" in the host build: a new state machine and sensor driver, the saved record read back like main() does. */
static bool hostReboot(Plant8& p) {
    (void)p;
    hostRestartRequested = false;
    stateMachine = StateMachine();
    relay.begin();
    sensorsBegin();
    probeCareBegin();
    stateMachine.begin();
    engineHeatBegin();
    ResumeRecord record = {};
    return runStateTakeResume(record) && stateMachine.resumeCycle(record);
}

static void testRecoveryResetResumesRecharge() {
    reset("8DI-8RO sensors lost 15 s in a hot Recharge: save, restart, resume; no heat until a vent-check pulse is OK");
    Plant8 p;
    p.model = [](Plant8& q) { ratioModel(q, 2.5f); };
    runFor(p, 10000);
    EXPECT(stateMachine.command(Command::START_RECHARGE), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Heat soak done - pump stages start"); }, 3UL * 3600000UL, 20), "never finished the soak");
    runFor(p, 20UL * 60000UL, 20);
    EXPECT(!idle(), "the recharge ended before the test");
    hostBoard.muxPresent = false;
    const uint32_t lostAt = hostNowMs;
    EXPECT(runUntil(p, [] { return hostRestartRequested; }, SENSOR_RESET_AFTER_MS + 10000UL, 20), "no recovery reset was requested");
    EXPECT(hostNowMs - lostAt >= SENSOR_RESET_AFTER_MS, "reset after %lu ms, before the %lu ms limit",
           (unsigned long)(hostNowMs - lostAt), (unsigned long)SENSOR_RESET_AFTER_MS);
    EXPECT(logHas("Event: E03 CONTROLLER_RESET - sensors lost"), "the save was not logged");
    EXPECT(!heaterRelay() && !pumpRelay(), "outputs not off for the restart");
    hostBoard.muxPresent = true;
    EXPECT(hostReboot(p), "nothing was resumed");
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE, "not back in the Recharge");
    EXPECT(logHas("Event: E03 CONTROLLER_RESET - resumed Recharge"), "the resume was not logged");
    bool heatedBeforeCheck = false;
    EXPECT(runUntil(p, [&] {
        if (heaterRelay() && !logHas("OK good")) heatedBeforeCheck = true;
        return logHas("OK good");
    }, 10UL * 60000UL, 20), "no vent-check pulse after the resume");
    EXPECT(!heatedBeforeCheck, "the heater came on before the vent check was judged OK");
    runFor(p, 20UL * 60000UL, 20);
    EXPECT(!idle() && !logHas("Stop: S"), "the cycle did not carry on after the resume");
    EXPECT(!logHas("Stop: S18"), "reported as an unexpected restart");
}

static void testRecoveryResetLimit() {
    reset("8DI-8RO sensors never come back: two recovery resets, then the normal stop S24");
    Plant8 p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge start refused");
    runFor(p, 3000);
    hostBoard.muxPresent = false;
    int resets = 0;
    for (int i = 0; i < 4 && !idle(); ++i) {
        const bool asked = runUntil(p, [] { return hostRestartRequested || idle(); }, SENSOR_LOSS_GRACE_MS + 20000UL, 20);
        if (idle() || !asked || !hostRestartRequested) break;
        resets++;
        EXPECT(hostReboot(p), "reset %d was not resumed", resets);
    }
    EXPECT(resets == SENSOR_RESET_MAX_PER_CYCLE, "%d recovery resets, expected %d", resets, SENSOR_RESET_MAX_PER_CYCLE);
    EXPECT(runUntil(p, idle, SENSOR_LOSS_GRACE_MS + 20000UL, 20), "never stopped");
    EXPECT(logHas("Stop: S24 SENSOR_BUS_FAILED"), "no S24 after the resets");
}

static void testProbeDryingLocal() {
    reset("8DI-8RO probe drying: a request heats only that probe, 10 s apart; a hot probe is refused");
    Plant8 p;
    runFor(p, 5000);
    EXPECT(probeDry(Probe::TO_ENGINE, 2, "test"), "dry request not sent");
    runFor(p, 30000);
    EXPECT(hostBoard.sht[0].heaterCommands == 2, "To-Engine got %lu heater commands",
           (unsigned long)hostBoard.sht[0].heaterCommands);
    EXPECT(hostBoard.sht[0].lastHeaterCommand == 0x39, "heater command 0x%02X", hostBoard.sht[0].lastHeaterCommand);
    EXPECT(hostBoard.sht[1].heaterCommands == 0 && hostBoard.sht[2].heaterCommands == 0, "another probe was heated");
    EXPECT(logCount("Heater pulse To-Engine: sent") == 2, "heater pulses not logged");
    EXPECT(sensors.toStatus & PROBE_STATUS_DRIED, "To-Engine not reported dried");
    runFor(p, 60000);
    hostBoard.sht[1].tempC = HEATER_MAX_PROBE_C + 1.0f;  // too hot for the heater (datasheet: below 65 C)
    runFor(p, 3000);
    EXPECT(probeDry(Probe::FROM_ENGINE, 1, "test"), "dry request not sent");
    runFor(p, HEATER_HOT_WAIT_MS + 10000);
    EXPECT(hostBoard.sht[1].heaterCommands == 0, "a probe at %.0f C was heated", HEATER_MAX_PROBE_C + 1.0f);
    EXPECT(hostBoard.earlyReads == 0, "%lu early reads", (unsigned long)hostBoard.earlyReads);
}

/* Exhaust at this water ratio against the ambient probe (20 C, 50%) while hot, probe at 40 C; dry once cooled. */
static float satKpa(float c) { return 0.61094f * expf(17.625f * c / (c + 243.04f)); }
static void ratioModel(Plant8& p, float ratio) {
    if (p.hotSince != 0 && p.chamberF < 130.0f) {
        hostBoard.sht[0].rh = 10.0f;
        hostBoard.sht[0].tempC = 25.0f;
        return;
    }
    hostBoard.sht[0].tempC = 40.0f;
    hostBoard.sht[0].rh = fminf(100.0f, ratio * 50.0f * satKpa(20.0f) / satKpa(40.0f));
}

static void testRechargeCompletes8() {
    reset("8DI-8RO recharge completes: vent checked in Pa on the median, 8 h hot phase, line purge, then the samples");
    Plant8 p;
    p.model = [](Plant8& q) {
        const float hours = q.hotSince == 0 ? 0.0f : (hostNowMs - q.hotSince) / 3600000.0f;
        ratioModel(q, hours < 1.0f ? 2.5f : 1.1f);
    };
    runFor(p, 10000);
    EXPECT(stateMachine.command(Command::START_RECHARGE), "recharge start refused");
    EXPECT(runUntil(p, idle, 20UL * 3600000UL, 20), "recharge did not finish in 20 h");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16 stop");
    EXPECT(!logHas("Recharge end: water ratio"), "the ratio ended the hot phase (RECHARGE_EARLY_END is 0)");
    EXPECT(logHas("8h max at temperature"), "the 8 h max did not end the hot phase");
    EXPECT(logHas("Line purge before the safety samples"), "no line purge before the samples");
    EXPECT(!logHas("NO FLOW") && !logHas("BLOCKED"), "a pulse failed the vent check");
    EXPECT(logCount("OK good") >= 20, "only %u good pulses", (unsigned)logCount("OK good"));
    EXPECT(hostBoard.sht[0].heaterCommands > 0, "the To-Engine probe was never dried (R1)");
    EXPECT(hostBoard.earlyReads == 0, "%lu early reads", (unsigned long)hostBoard.earlyReads);
}

static void testVentBlockedPa() {
    reset("8DI-8RO blocked vent (sensor at its 500 Pa full scale): stop S20 at the first pulse");
    Plant8 p;
    p.flowPa = 800.0f;
    p.model = [](Plant8& q) { ratioModel(q, 2.5f); };
    runFor(p, 10000);
    EXPECT(stateMachine.command(Command::START_RECHARGE), "recharge start refused");
    EXPECT(runUntil(p, idle, 2UL * 3600000UL, 20), "never stopped");
    EXPECT(logHas("Stop: S20 VENT_BLOCKED"), "no S20 stop");
    EXPECT(logCount("Vent pressure raw") == 1, "%u pulses judged", (unsigned)logCount("Vent pressure raw"));
}

static void testValveStuckPa() {
    reset("8DI-8RO valve stuck (no vent step in Pa): stop S09 at the first pulse");
    Plant8 p;
    p.valveStuck = true;
    p.model = [](Plant8& q) { ratioModel(q, 2.5f); };
    runFor(p, 10000);
    EXPECT(stateMachine.command(Command::START_RECHARGE), "recharge start refused");
    EXPECT(runUntil(p, idle, 2UL * 3600000UL, 20), "never stopped");
    EXPECT(logHas("Stop: S09 VALVE_SUSPECT"), "no S09 stop");
}

static void testPanelPowerReset() {
    reset("8DI-8RO panel stops polling: E01, RO6 cuts it for 3 s (E02), again after 2 min, never while it polls");
    Plant8 p;
    runFor(p, 60000);
    EXPECT(!logHas("E02"), "a polling panel was reset");
    p.panelOn = false;
    const uint32_t at = hostNowMs;
    EXPECT(runUntil(p, [] { return panelCutRelay(); }, PANEL_LOSS_MS + 5000), "RO6 never cut the panel");
    // The loss counts from the panel's last request, up to one poll before polling stopped.
    EXPECT(hostNowMs - at >= PANEL_LOSS_MS - PANEL_POLL_MS, "cut after %lu ms", (unsigned long)(hostNowMs - at));
    EXPECT(logHas("E01 PANEL_LINK_LOST") && logHas("E02 PANEL_POWER_RESET"), "E01/E02 not logged");
    const uint32_t cutAt = hostNowMs;
    EXPECT(runUntil(p, [] { return !panelCutRelay(); }, 10000), "RO6 stayed on");
    EXPECT(hostNowMs - cutAt >= PANEL_RESET_OFF_MS - 50 && hostNowMs - cutAt <= PANEL_RESET_OFF_MS + 100,
           "cut lasted %lu ms", (unsigned long)(hostNowMs - cutAt));
    EXPECT(runUntil(p, [] { return panelCutRelay(); }, PANEL_RESET_RETRY_MS + 5000), "no second try");
    EXPECT(hostNowMs - cutAt >= PANEL_RESET_RETRY_MS, "second try after %lu ms", (unsigned long)(hostNowMs - cutAt));
    runFor(p, PANEL_RESET_OFF_MS + 500);
    p.panelOn = true;
    const size_t resets = logCount("E02 PANEL_POWER_RESET");
    runFor(p, 5UL * 60000UL);
    EXPECT(logCount("E02 PANEL_POWER_RESET") == resets, "the panel was reset while polling");
    EXPECT(logHas("Panel link back"), "link back not logged");
}

static void testPcf85063() {
    reset("8DI-8RO PCF85063: a written time reads back; a stopped oscillator is not trusted");
    const time_t when = 1797000000;  // 2026-12-10
    EXPECT(rtcChipPresent(), "PCF85063 not found");
    EXPECT(rtcChipWrite(when), "write failed");
    time_t got = 0;
    bool running = false;
    EXPECT(rtcChipRead(got, running), "read failed");
    EXPECT(got == when && running, "read %ld running %d, wrote %ld", (long)got, (int)running, (long)when);
    hostBoard.pcf[0x04] |= 0x80;  // OS: the oscillator stopped (flat battery)
    EXPECT(rtcChipRead(got, running) && !running, "a stopped oscillator was trusted");
    EXPECT(rtcChipWrite(when) && rtcChipRead(got, running) && running, "a write did not clear OS");
    hostBoard.pcf[0x00] |= 0x20;  // STOP bit
    EXPECT(rtcChipRead(got, running) && !running, "a stopped clock was trusted");
    EXPECT(rtcChipWrite(when) && (hostBoard.pcf[0x00] & 0x30) == 0, "write left STOP or the reset bit set");
}

static void testPanelGetsNewFields() {
    reset("8DI-8RO panel shows ambient, chamber and vent Pa (link version 2); greyed when the readings go");
    Plant8 p;
    p.useClient = true;
    hostBoard.sht[0].tempC = 31.0f;
    hostBoard.sht[0].rh = 10.0f;
    hostBoard.sht[1].tempC = 40.0f;
    hostBoard.sht[1].rh = 50.0f;
    hostBoard.sht[2].rh = 55.5f;
    hostBoard.sht[2].tempC = 18.0f;
    p.idlePa = 12.3f;
    runFor(p, 5000);
    const PanelStatus& st = client.status();
    EXPECT(client.linkUp(), "client link not up");
    EXPECT(PANEL_LINK_VERSION == 3, "link version %d", PANEL_LINK_VERSION);
    EXPECT(st.rhAtAmbient && st.toShownOk && fabsf(st.toShownRH - 21.8f) < 0.2f,
           "expected corrected To, got %.2f", st.toShownRH);
    EXPECT(st.fromShownOk && st.fromShownRH > 100 && st.fromShownRH < 101,
           "missing supersaturation marker %.2f", st.fromShownRH);
    EXPECT(fabsf(sensors.toEngineRH - 10.0f) < 0.1f && logHas(" to=21.") && logHas(" toKpa=0.44"),
           "raw input or ambient log incorrect");
    EXPECT(st.ambientOk && fabsf(st.ambientRH - 55.5f) < 0.1f && fabsf(st.ambientC - 18.0f) < 0.11f,
           "ambient %d %.2f%% %.2fC", (int)st.ambientOk, st.ambientRH, st.ambientC);
    EXPECT(st.chamberOk && fabsf(st.chamberF - 70.0f) < 0.6f, "chamber %d %.1fF", (int)st.chamberOk, st.chamberF);
    EXPECT(st.ventOk && fabsf(st.ventPa - 12.3f) < 0.4f, "vent %d %.2f Pa", (int)st.ventOk, st.ventPa);
    hostBoard.muxPresent = false;
    runFor(p, 5000);
    EXPECT(!st.toShownOk && !st.fromShownOk, "stale ambient corrections still visible");
    EXPECT(!st.ambientOk && !st.chamberOk && !st.ventOk, "stale readings still shown as valid (%d %d %d)",
           (int)st.ambientOk, (int)st.chamberOk, (int)st.ventOk);
}

static EngineHeatSettings heatSettings(EngineHeatKind kind, uint8_t hours, uint8_t days, bool indefinite, uint8_t belowF) {
    EngineHeatSettings s = {(uint8_t)kind, hours, days, (uint8_t)indefinite, belowF};
    return s;
}
bool hostEhAnswered = false, hostEhAccepted = false;
static const uint8_t BRIDGE_MAC8[6] = {0x10, 0xBD, 0xA3, 0x5A, 0x7C, 0x94};
static const uint8_t STRANGER_MAC8[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
static void testAmbientRadio() {
    reset("Ambient radio: fresh readings, stale loss, recovery and legacy decoder");
    radioLinkNotePeer(BRIDGE_MAC8);
    hostNowMs += REMOTE_STATUS_INTERVAL_MS;
    LinkStatus base = {};
    char suffix[128] = {};
    auto check = [&](const char* expected) {
        hostLastSendLen = 0;
        radioLinkUpdate();
        EXPECT(hostLastSendLen == 23, "ambient status length %u", (unsigned)hostLastSendLen);
        EXPECT(decodeRadioStatus(hostLastSend, hostLastSendLen, base, suffix, sizeof(suffix)),
               "Heltec failed to decode controller status");
        EXPECT(suffix == std::string(expected) + " toAtAmbientCenti=-1 fromAtAmbientCenti=-1", "wrong ambient suffix: %s", suffix);
    };
    sensors.ambientValid = true;
    sensors.ambientRH = 35.0f;
    sensors.ambientTemp = 21.0f;
    sensors.ambientTimestamp = hostNowMs;
    check(" ambientValid=1 ambientC=21.0 ambientRh=35.00");
    EXPECT(decodeRadioStatus(hostLastSend, 19, base, suffix, sizeof(suffix)) &&
           !strcmp(suffix, " ambientValid=1 ambientC=21.0 ambientRh=35.00"), "legacy ambient status");
    EXPECT(decodeRadioStatus(hostLastSend, 15, base, suffix, sizeof(suffix)) && !suffix[0], "legacy status");
    EXPECT(!decodeRadioStatus(hostLastSend, 18, base, suffix, sizeof(suffix)), "short packet accepted");
    EXPECT(!decodeRadioStatus(hostLastSend, 20, base, suffix, sizeof(suffix)), "long packet accepted");
    hostNowMs += SAMPLE_MAX_AGE_MS + 1;
    check(" ambientValid=0 ambientC=- ambientRh=-");
    sensors.ambientTimestamp = hostNowMs;
    sensors.ambientTemp = -0.1f;
    sensors.ambientRH = 100.0f;
    check(" ambientValid=1 ambientC=-0.1 ambientRh=100.00");
    sensors.ambientValid = false;
    check(" ambientValid=0 ambientC=- ambientRh=-");
    sensors.ambientValid = true;
    sensors.ambientTemp = 0;
    sensors.ambientRH = 0;
    check(" ambientValid=1 ambientC=0.0 ambientRh=0.00");
    sensors.ambientRH = 101;
    check(" ambientValid=0 ambientC=- ambientRh=-");
    sensors.ambientRH = 41.25f;
    check(" ambientValid=1 ambientC=0.0 ambientRh=41.25");
    sensors.ambientTemp = NAN;
    check(" ambientValid=0 ambientC=- ambientRh=-");
    sensors.ambientTemp = 20.0f;
    sensors.toValid = sensors.fromValid = true;
    sensors.toTimestamp = sensors.fromTimestamp = hostNowMs;
    sensors.toEngineRH = sensors.fromEngineRH = 50;
    sensors.toEngineTemp = 40;
    sensors.fromEngineTemp = 20;
    probeCareUpdate(SystemMode::IDLE);
    radioLinkUpdate();
    EXPECT(decodeRadioStatus(hostLastSend, hostLastSendLen, base, suffix, sizeof(suffix)) &&
           strstr(suffix, " toAtAmbientCenti=10001 fromAtAmbientCenti=5000") &&
           base.toRhCenti == 5000, "corrected radio fields or raw data wrong: %s", suffix);
}

static void sendHeatRemote(const uint8_t* mac, uint8_t code) {
    if (skipping) return;
    static uint16_t sequence = 500;
    LinkCommand cmd = {};
    cmd.magic = AEROSENTRY_LINK_MAGIC;
    cmd.kind = LINK_KIND_COMMAND;
    cmd.command = code;
    cmd.dryerOnMinutes = 3;
    cmd.dryerOffHours = 1;
    cmd.dryerTargetRH = 20;
    cmd.sequence = sequence++;
    hostEspNowReceive(mac, (const uint8_t*)&cmd, sizeof(cmd));
}
static bool engineRelay() { return relayBit(RELAY_BIT_AUX_ENGINE); }
static void setAmbientF(float f) { hostBoard.sht[2].tempC = (f - 32.0f) * 5.0f / 9.0f; }

static void testEngineHeatHold() {
    reset("Engine Heat hold 2 h: RO7 on, survives a Purge stop, off after 2 h; Recharge refused meanwhile");
    Plant8 p;
    runFor(p, 5000);
    EXPECT(engineHeatStart(heatSettings(EngineHeatKind::HOLD, 2, 1, false, 40)) == nullptr, "start refused");
    runFor(p, 3000);
    EXPECT(engineRelay(), "RO7 not on");
    EXPECT(!stateMachine.command(Command::START_RECHARGE) || stateMachine.mode() != SystemMode::RECHARGE, "recharge ran with Engine Heat on");
    runFor(p, 500);
    EXPECT(stateMachine.mode() != SystemMode::RECHARGE, "recharge started with Engine Heat on");
    EXPECT(stateMachine.startBlockReason(Command::START_RECHARGE) != nullptr, "no block reason for a recharge");
    EXPECT(stateMachine.command(Command::START_PURGE), "purge refused");
    runFor(p, 20000);
    stateMachine.command(Command::STOP);
    runFor(p, 5000);
    EXPECT(idle() && engineRelay(), "Stop of the purge touched Engine Heat");
    runFor(p, 3600UL * 1000UL - 40000UL, 50);
    EXPECT(engineRelay() && engineHeatRemainingS() > 3000, "ended early (%lu s left)", (unsigned long)engineHeatRemainingS());
    EXPECT(runUntil(p, [] { return !engineRelay(); }, 3700UL * 1000UL, 50), "RO7 still on after 2 h");
    EXPECT(!engineHeatActive(), "still active");
    EXPECT(logHas("Engine Heat ended: its time was up"), "no end line");
    EXPECT(stateMachine.startBlockReason(Command::START_RECHARGE) == nullptr, "recharge still blocked");
}

static void testEngineHeatBelowTemp() {
    reset("Engine Heat below 45 F: on below, off at 47 F, stays between; remote stop");
    Plant8 p;
    setAmbientF(60.0f);
    runFor(p, 5000);
    EXPECT(engineHeatStart(heatSettings(EngineHeatKind::BELOW_TEMP, 4, 2, false, 45)) == nullptr, "start refused");
    runFor(p, 3000);
    EXPECT(!engineRelay(), "on at 60 F");
    setAmbientF(44.0f);
    runFor(p, 4000);
    EXPECT(engineRelay(), "not on at 44 F");
    setAmbientF(46.0f);
    runFor(p, 4000);
    EXPECT(engineRelay(), "off inside the hysteresis band (46 F)");
    setAmbientF(47.5f);
    runFor(p, 4000);
    EXPECT(!engineRelay(), "still on at 47.5 F");
    setAmbientF(46.0f);
    runFor(p, 4000);
    EXPECT(!engineRelay(), "came back on inside the band (46 F)");
    setAmbientF(40.0f);
    runFor(p, 4000);
    EXPECT(engineRelay(), "not on at 40 F");
    engineHeatStop(true);
    runFor(p, 2000);
    EXPECT(!engineRelay() && !engineHeatActive(), "remote stop did not end it");
}

static void testEngineHeatUnlimitedHold() {
    reset("Engine Heat unlimited hold: legacy checkbox stays timed, explicit hold lasts until Stop Heat");
    Plant8 p;
    p.useClient = true;
    runFor(p, 5000);
    auto s = heatSettings(EngineHeatKind::HOLD, 1, 1, true, 40);  // old hidden Below checkbox
    client.engineHeatStart(s, nullptr);
    runFor(p, 3000);
    EXPECT(engineRelay() && engineHeatRemainingS() > 3500 && !engineHeatIndefinite(), "legacy hold lost its timer");
    client.engineHeatStop();
    runFor(p, 3000);
    s.indefinite = ENGINE_HEAT_UNTIL_HOLD;
    client.engineHeatStart(s, nullptr);
    runFor(p, 3000);
    EXPECT(engineRelay() && engineHeatIndefinite(), "explicit indefinite hold refused");
    EXPECT(client.status().engineHeatIndefinite && client.status().engineHeatSettings.indefinite == ENGINE_HEAT_UNTIL_HOLD,
           "panel did not receive indefinite status and saved choice");
    EXPECT(strstr(client.status().engineHeatText, "until stopped") != nullptr, "panel missing unlimited status");
    hostNowMs += 25UL * 3600000UL;
    engineHeatUpdate();
    EXPECT(engineRelay() && engineHeatActive(), "hold expired at the timed limit");
    EXPECT(stateMachine.startBlockReason(Command::START_RECHARGE) != nullptr, "Recharge interlock lost");
    client.engineHeatStop();
    runFor(p, 5000);
    EXPECT(!engineRelay() && !engineHeatActive(), "panel Stop Heat failed");
    sendHeatRemote(BRIDGE_MAC8, REMOTE_ENGINE_HEAT_ON);
    runFor(p, 2000);
    EXPECT(!engineRelay() && !engineHeatActive(), "remote started unlimited hold");
    EXPECT(engineHeatStart(s) == nullptr, "second local start refused");
    runFor(p, 2000);
    EXPECT(engineRelay(), "second hold not on");
    hostReboot(p);
    runFor(p, 3000);
    EXPECT(!engineRelay() && !engineHeatActive(), "unlimited hold resumed on restart");
}

static void testEngineHeatResume() {
    reset("Engine Heat resumes after a restart inside its window and ends if the window passed while off");
    Plant8 p;
    runFor(p, 5000);
    EXPECT(engineHeatStart(heatSettings(EngineHeatKind::HOLD, 3, 1, false, 40)) == nullptr, "start refused");
    runFor(p, 3600UL * 1000UL, 50);
    hostReboot(p);
    runFor(p, 3000);
    EXPECT(engineHeatActive() && engineRelay(), "not resumed");
    EXPECT(engineHeatRemainingS() > 3600UL * 2 - 600 && engineHeatRemainingS() <= 3600UL * 2, "%lu s left", (unsigned long)engineHeatRemainingS());
    hostNowMs += 3UL * 3600UL * 1000UL;   // power off for 3 h
    hostReboot(p);
    runFor(p, 3000);
    EXPECT(!engineHeatActive() && !engineRelay(), "resumed after its window");
    EXPECT(logHas("window ended while the controller was off"), "no end line");
}

static void testEngineHeatAmbientLost() {
    reset("Engine Heat below-temperature, ambient lost: one restart at 2 min, S26 and off at 5 min");
    Plant8 p;
    setAmbientF(40.0f);
    runFor(p, 5000);
    EXPECT(engineHeatStart(heatSettings(EngineHeatKind::BELOW_TEMP, 4, 1, true, 45)) == nullptr, "start refused");
    runFor(p, 3000);
    EXPECT(engineRelay(), "not on at 40 F");
    hostBoard.muxPresent = false;
    const uint32_t lostAt = hostNowMs;
    EXPECT(runUntil(p, [] { return hostRestartRequested; }, ENGINE_HEAT_SENSOR_RESET_MS + 20000UL, 50), "no restart (ran %lu ms, ambientReady %d)", (unsigned long)(hostNowMs - lostAt), (int)ambientReady());
    EXPECT(hostNowMs - lostAt >= ENGINE_HEAT_SENSOR_RESET_MS - 5000UL, "restart after only %lu ms", (unsigned long)(hostNowMs - lostAt));
    hostReboot(p);
    EXPECT(engineHeatActive(), "not resumed after the restart");
    const uint32_t rebootAt = hostNowMs;
    EXPECT(runUntil(p, [] { return logHas("Stop: S26"); }, ENGINE_HEAT_SENSOR_LOSS_MS + 30000UL, 50), "no S26");
    EXPECT(hostNowMs - rebootAt >= ENGINE_HEAT_SENSOR_LOSS_MS - 5000UL, "S26 after only %lu ms", (unsigned long)(hostNowMs - rebootAt));
    EXPECT(!engineRelay() && !engineHeatActive(), "heater still on after S26");
    EXPECT(!hostRestartRequested, "a second restart was requested");
}

static void testEngineHeatBlockedInRecharge() {
    reset("Engine Heat refused while a Recharge runs");
    Plant8 p;
    p.model = [](Plant8& q) { ratioModel(q, 2.5f); };
    runFor(p, 10000);
    EXPECT(stateMachine.command(Command::START_RECHARGE), "recharge start refused");
    runFor(p, 5000);
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE, "not in a recharge");
    EXPECT(engineHeatStart(heatSettings(EngineHeatKind::HOLD, 2, 1, false, 40)) != nullptr, "Engine Heat started in a Recharge");
    EXPECT(!engineRelay(), "RO7 on");
}

static void testEngineHeatFromPanelAndRemote() {
    reset("Engine Heat over the panel link and the remote link: start, status, stop; remote on uses the saved settings");
    Plant8 p;
    p.useClient = true;
    runFor(p, 5000);
    bool accepted = false, answered = false;
    client.engineHeatStart(heatSettings(EngineHeatKind::HOLD, 5, 1, false, 40), [](bool ok, const char*) {
        // runs inside the client's update(): note the answer only
        extern bool hostEhAnswered, hostEhAccepted;
        hostEhAnswered = true;
        hostEhAccepted = ok;
    });
    EXPECT(runUntil(p, [] { return engineRelay(); }, 5000), "RO7 not on after the panel start");
    extern bool hostEhAnswered, hostEhAccepted;
    accepted = hostEhAccepted;
    answered = hostEhAnswered;
    EXPECT(answered && accepted, "no accepted answer (%d %d)", (int)answered, (int)accepted);
    runFor(p, 3000);
    EXPECT(client.status().engineHeat == EngineHeatKind::HOLD && client.status().engineHeatOutput, "panel status does not show it");
    EXPECT(client.status().engineHeatSettings.holdHours == 5, "settings not reported (%d h)", (int)client.status().engineHeatSettings.holdHours);
    client.engineHeatStop();
    EXPECT(runUntil(p, [] { return !engineRelay(); }, 5000), "RO7 still on after the panel stop");
    EXPECT(client.status().engineHeat == EngineHeatKind::OFF || runUntil(p, [] { return client.status().engineHeat == EngineHeatKind::OFF; }, 3000),
           "panel status still shows it");
    // Remote: on uses the saved settings (5 h hold), Stop leaves it alone, off ends it; a stranger cannot start it.
    sendHeatRemote(STRANGER_MAC8, REMOTE_ENGINE_HEAT_ON);
    runFor(p, 2000);
    EXPECT(!engineRelay(), "a stranger started Engine Heat");
    sendHeatRemote(BRIDGE_MAC8, REMOTE_ENGINE_HEAT_ON);
    runFor(p, 2000);
    EXPECT(engineRelay() && engineHeatSettings().holdHours == 5, "remote start did not use the saved settings");
    sendHeatRemote(BRIDGE_MAC8, REMOTE_STOP);
    runFor(p, 2000);
    EXPECT(engineRelay(), "the cycle Stop ended Engine Heat");
    sendHeatRemote(BRIDGE_MAC8, REMOTE_ENGINE_HEAT_OFF);
    runFor(p, 2000);
    EXPECT(!engineRelay() && !engineHeatActive(), "remote off did not end it");
}

static void testBenchPurge() {
    reset("Bench Purge panel, deadline and ordinary limits");
    if (skipping) return;
    Plant8 p;
    p.useClient = true;
    runFor(p, 5000);
    EXPECT(stateMachine.startBenchPurge(0) && stateMachine.startBenchPurge(13), "invalid duration allowed");
    hostBeadsWet = true;
    EXPECT(stateMachine.startBenchPurge(12), "wet bed allowed");
    hostBeadsWet = false;
    client.benchPurge(12, nullptr);
    client.stop();
    runFor(p, 1500);
    EXPECT(idle() && !pumpRelay(), "queued start survived stop");
    client.benchPurge(12, nullptr);
    runFor(p, 2500);
    EXPECT(pumpRelay() && !heaterRelay() && strstr(stateMachine.statusText(), "12 h"), "panel start failed");
    hostNowMs += PURGE_MAX_MS;
    runFor(p, 3000);
    EXPECT(pumpRelay() && !heaterRelay(), "stopped at normal limit");
    hostNowMs += 11UL * 3600000UL - 10000UL;
    runFor(p, 2000);
    EXPECT(pumpRelay(), "stopped before 12 h");
    runFor(p, 5000);
    EXPECT(idle() && !pumpRelay() && logHas("S25"), "missed 12 h deadline");
    for (auto source : {CommandSource::REMOTE, CommandSource::LOCAL}) {
        EXPECT(stateMachine.command(Command::START_PURGE, source), "ordinary start refused");
        runFor(p, 2000);
        EXPECT(pumpRelay(), "ordinary Purge did not start");
        hostNowMs += PURGE_MAX_MS;
        runFor(p, 3000);
        EXPECT(idle() && !pumpRelay(), "ordinary Purge inherited bench duration");
    }
    EXPECT(!stateMachine.startBenchPurge(3), "3 h start refused");
    runFor(p, 2000);
    EXPECT(pumpRelay(), "3 h run did not start");
    stateMachine.command(Command::STOP_REMOTE);
    EXPECT(stateMachine.startBenchPurge(2), "overrode STOP");
    runFor(p, 2000);
    EXPECT(idle() && !pumpRelay(), "remote STOP failed");
    EXPECT(!stateMachine.startBenchPurge(2), "2 h start refused");
    runFor(p, 2000);
    hostBoard.muxPresent = false;
    runFor(p, SENSOR_RESET_AFTER_MS + 10000UL);
    EXPECT(idle() && !pumpRelay() && !hostResumeSaved && !hostRestartRequested, "bench resumed or held on loss");
}

static void testConnectivity() {
    reset("Connectivity settings, fallback, radio and STOP");
    if (skipping) return;
    Plant8 p;
    p.useClient = true;
    NetworkReport report;
    EXPECT(!client.networkReport(report), "claimed a report before hearing from controller");
    runFor(p, 3000);
    EXPECT(client.networkReport(report) && report.settings.radio && !report.hasModem, "missing defaults");
    EXPECT(!validApn("a\rAT") && !validApn("a..b") && !validApn("") && !validApn("-sim")
        && validApn("iot-1.test") && !validPersonalKey("short") && validPersonalKey("abcde f!"), "validation");
    NetworkSettings changes;
    changes.radio = 0;
    changes.cell = CellPolicy::Backup;
    client.saveNetwork(changes, nullptr);
    runFor(p, 1500);
    EXPECT(controllerNetwork().settings.radio, "accepted cell without modem");
    controllerNetwork().hasModem = true;
    client.wifiConnected(true);
    client.saveNetwork(changes, nullptr);
    runFor(p, 2500);
    EXPECT(client.networkReport(report) && !report.settings.radio && report.hasModem &&
           report.settings.cell == CellPolicy::Backup && !panelCellWanted(), "settings round trip");
    client.wifiConnected(false);
    runFor(p, NETWORK_BACKUP_MS - 1000);
    EXPECT(!panelCellWanted(), "early fallback");
    runFor(p, 1500);
    EXPECT(panelCellWanted(), "missed fallback");
    client.wifiConnected(true);
    runFor(p, 500);
    EXPECT(!panelCellWanted(), "did not return to Wi-Fi");
    sendHeatRemote(BRIDGE_MAC8, REMOTE_ENGINE_HEAT_ON);
    runFor(p, 1000);
    EXPECT(!engineHeatActive(), "radio started heat while disabled");
    client.engineHeatStart(heatSettings(EngineHeatKind::HOLD, 5, 1, false, 40), nullptr);
    runFor(p, 1500);
    EXPECT(engineRelay(), "local engine heat blocked");
    sendHeatRemote(BRIDGE_MAC8, REMOTE_ENGINE_HEAT_OFF);
    runFor(p, 1000);
    EXPECT(!engineHeatActive(), "heater-off blocked");
    EXPECT(stateMachine.command(Command::START_PURGE), "local purge blocked");
    changes.radio = 1;
    client.saveNetwork(changes, nullptr);
    runFor(p, 1000);
    EXPECT(!controllerNetwork().settings.radio, "saved while running");
    sendHeatRemote(STRANGER_MAC8, REMOTE_STOP);
    runFor(p, 1500);
    EXPECT(stateMachine.mode() == SystemMode::IDLE, "STOP blocked");
    p.useClient = false;
    runFor(p, NETWORK_STALE_MS+1000);
    EXPECT(!client.networkReport(report), "stale report");
}

#include "test_sim7080.inc"
#include "test_sd.inc"
#include "test_runs.inc"

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-v") == 0) Serial.echo = true;
        else if (strcmp(argv[i], "--only") == 0 && i + 1 < argc) onlyFilter = argv[++i];
    }
    testBootRelaysOffFirst();
    testSensorsReadNoWait();
    testRelayQuietWindow();
    testChamberDiagnostics();
    testRelayLatchFaultS23();
    testRelayChipResetRestored();
    testMuxLostS24();
    testRecoveryResetResumesRecharge();
    testRecoveryResetLimit();
    testProbeDryingLocal();
    testPcf85063();
    testPanelPowerReset();
    testPanelGetsNewFields();
    testVentBlockedPa();
    testValveStuckPa();
    testRechargeCompletes8();
    testAmbientRadio();
    testEngineHeatHold();
    testEngineHeatUnlimitedHold();
    testEngineHeatBelowTemp();
    testEngineHeatResume();
    testEngineHeatAmbientLost();
    testEngineHeatBlockedInRecharge();
    testEngineHeatFromPanelAndRemote();
    testBenchPurge();
    testConnectivity();
    testSim7080();
    testSdReadback();
    testSdNoCardThenCard();
    testSdRunFileAndEvents();
    testSdReadingsRows();
    testSdCardFailsAndReturns();
    testSdFullPrunesThenBlocks();
    testLongRunVentLostMidRun();
    testLongRunBlockedMidRun();
    testLongRunColdFront();
    testLongRunBurnOffAndRecord();
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
