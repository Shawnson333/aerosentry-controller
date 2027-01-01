/* Host simulation of the AeroSentry controller logic.

   Runs the real statemachine.cpp, sensors.cpp, relay.cpp, radio_link.cpp and
   logging.cpp against a simple plant model: a chamber that heats when the
   heater relay is on and cools toward ambient, a vent pressure sensor that
   rises only when the pump runs with the valves open, and a sensor node that
   broadcasts a SensorPacket about once a second. Time is simulated.

   Every step checks the safety invariants:
     I1 heater on  -> recharge, and a valid chamber packet within CHAMBER_RETRY_MS
     I2 pump on in recharge -> valves on, and a valid pressure packet within
        SAMPLE_MAX_AGE_MS (no pump pulse the vent check cannot judge)
     I3 valves on  -> recharge
     I4 idle       -> every relay off
     I5 K1, K7, K8 never driven
   Build and run: python tools/host_test.py */

#include <Arduino.h>
#include <Wire.h>
#include <esp_now.h>
#include <functional>
#include <vector>
#include <map>
#include <string>
#include "config.h"
#include "sensors.h"
#include "relay.h"
#include "statemachine.h"
#include "radio_link.h"
#include "link_packet.h"
#include "sensor_packet.h"
#include "probe_heat.h"
#include "probe_care.h"
#include "logging.h"
#include "system_clock.h"
#include "clock_anchor.h"
#include "sht_probe.h"
#include "panel_api.h"
#include "panel_link.h"
#include "panel_server.h"
#include "panel_client.h"

extern std::vector<ProbeHeatRequest> hostHeatRequests;
extern bool hostBeadsWet;
extern time_t hostSavedPurge;

static const uint8_t SENSOR_MAC[6] = {0xF8, 0x5B, 0x1B, 0xBF, 0x3F, 0xEC};
static const uint8_t BRIDGE_MAC[6] = {0x10, 0xBD, 0xA3, 0x5A, 0x7C, 0x94};
static const uint8_t STRANGER_MAC[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};

/* ---------- plant ---------- */
struct Plant {
    bool nodeOn = true;
    bool toValid = true, fromValid = true, chamberValid = true, pressureValid = true;
    float toRH = 30.0f, toC = 25.0f, fromRH = 30.0f, fromC = 25.0f;
    float chamberF = 70.0f;
    float ambientF = 70.0f;
    int32_t ambientRaw = 4700000;
    int32_t flowStep = 100000;
    int32_t switchOnSpike = 0;    // added to the first reading of every pump pulse (2026-12-03 run 2)
    bool lastFlowing = false;
    uint32_t strayAtMs = 0;       // one reading at or after this time gets strayRaw added (0 = none)
    int32_t strayRaw = 0;
    bool valveStuck = false;
    bool heaterBroken = false;
    float heaterRateFps = 0.25f;  // chamber rise per second with the heater on (bench: about 0.4 from cold)
    bool repeatPackets = false;  // send every packet twice, like the sensor node does
    uint32_t seq = 0;
    uint32_t nextPacketMs = 0;
    uint32_t packetPeriodMs = 1050;
    uint32_t lastChamberPacketMs = 0;
    uint32_t lastPressurePacketMs = 0;
    uint32_t hotSince = 0;        // when the chamber first reached about 240 F
    std::function<void(Plant&)> model;  // per-test humidity model, called every step
    // Sensor node heater, the same ProbeHeater code the node runs.
    ProbeHeater toHeater, fromHeater;
    uint8_t heatAck = 0;
    float toDieRiseC = 0.0f, fromDieRiseC = 0.0f;  // heater warming of the die, decays
    float heaterDieRiseC = 20.0f;                   // per pulse
    int toWater = 0, fromWater = 0;                 // drops on the chip: each pulse burns one off
    uint32_t toPulses = 0, fromPulses = 0;
};

static bool bit(uint8_t port, int b) { return (port >> b) & 1; }
static bool pumpRelay() { return bit(hostRelayPort0(), RELAY_BIT_PUMP); }
static bool heaterRelay() { return bit(hostRelayPort0(), RELAY_BIT_HEATER); }
static bool valvesRelay() {
    return bit(hostRelayPort0(), RELAY_BIT_VALVE_TO) && bit(hostRelayPort0(), RELAY_BIT_VALVE_FROM);
}

/* What the SHT40 reports: water on the chip reads at least 99%; a heated die
   reads warmer and drier than the air. */
static float reportedRH(float trueRH, int water, float dieRiseC) {
    if (water > 0) return fmaxf(trueRH, 99.0f);
    return trueRH * expf(-0.06f * dieRiseC);
}

static void sendPacket(Plant& p) {
    const uint32_t now = hostNowMs;
    // Node: take heat requests (each seq once), as nodes/heltec-sensor does.
    for (const ProbeHeatRequest& request : hostHeatRequests) {
        if (request.seq == p.heatAck) continue;
        p.heatAck = request.seq;
        (request.probe == HEAT_PROBE_FROM ? p.fromHeater : p.toHeater).request(request.pulses, now);
    }
    hostHeatRequests.clear();
    SensorPacket packet = {};
    packet.version = AEROSENTRY_PACKET_VERSION;
    packet.sequence = p.seq++;
    if (p.toValid) {
        packet.flags |= SENSOR_FLAG_TO_VALID;
        const float dieC = p.toC + p.toDieRiseC;
        packet.toEngineRhCenti = (int16_t)lroundf(reportedRH(p.toRH, p.toWater, p.toDieRiseC) * 100.0f);
        packet.toEngineTempCenti = (int16_t)lroundf(dieC * 100.0f);
        p.toHeater.observe(dieC, now);
    }
    if (p.fromValid) {
        packet.flags |= SENSOR_FLAG_FROM_VALID;
        const float dieC = p.fromC + p.fromDieRiseC;
        packet.fromEngineRhCenti = (int16_t)lroundf(reportedRH(p.fromRH, p.fromWater, p.fromDieRiseC) * 100.0f);
        packet.fromEngineTempCenti = (int16_t)lroundf(dieC * 100.0f);
        p.fromHeater.observe(dieC, now);
    }
    if (p.toValid && p.toHeater.pulseDue(now, false)) {
        p.toHeater.pulseDone(now);
        p.toDieRiseC += p.heaterDieRiseC;
        if (p.toWater > 0) p.toWater--;
        p.toPulses++;
    }
    if (p.fromValid && p.fromHeater.pulseDue(now, p.toHeater.pulsing())) {
        p.fromHeater.pulseDone(now);
        p.fromDieRiseC += p.heaterDieRiseC;
        if (p.fromWater > 0) p.fromWater--;
        p.fromPulses++;
    }
    packet.toStatus = p.toHeater.status();
    packet.fromStatus = p.fromHeater.status();
    packet.toDriedAgeS = p.toHeater.driedAgeS(now);
    packet.fromDriedAgeS = p.fromHeater.driedAgeS(now);
    packet.heatAck = p.heatAck;
    if (p.chamberValid) {
        packet.flags |= SENSOR_FLAG_CHAMBER_VALID;
        packet.chamberTempCenti = (int16_t)lroundf((p.chamberF - 32.0f) * 5.0f / 9.0f * 100.0f);
        p.lastChamberPacketMs = hostNowMs;
    }
    if (p.pressureValid) {
        packet.flags |= SENSOR_FLAG_PRESSURE_VALID;
        const bool flowing = pumpRelay() && valvesRelay() && !p.valveStuck;
        packet.ventPressureRaw = p.ambientRaw + (flowing ? p.flowStep : 0) + (int32_t)(p.seq % 7) * 90 - 270;
        if (pumpRelay() && !p.lastFlowing) packet.ventPressureRaw += p.switchOnSpike;
        p.lastFlowing = pumpRelay();
        if (p.strayAtMs != 0 && hostNowMs >= p.strayAtMs) {
            packet.ventPressureRaw += p.strayRaw;
            p.strayAtMs = 0;
        }
        p.lastPressurePacketMs = hostNowMs;
    }
    hostEspNowReceive(SENSOR_MAC, (const uint8_t*)&packet, sizeof(packet));
    if (p.repeatPackets) hostEspNowReceive(SENSOR_MAC, (const uint8_t*)&packet, sizeof(packet));
}

/* ---------- test bookkeeping ---------- */
static int failures = 0;
static int checks = 0;
static const char* currentTest = "";
static bool invariantReported = false;

#define EXPECT(cond, ...) do { if (skipping) break; checks++; if (!(cond)) { failures++; \
    printf("  FAIL [%s] line %d: ", currentTest, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void invariant(bool ok, const char* what) {
    if (ok || invariantReported) return;
    failures++;
    invariantReported = true;  // report the first violation per test only
    printf("  FAIL [%s] invariant at %lu ms: %s (mode %s, port0 0x%02X)\n", currentTest,
           (unsigned long)hostNowMs, what, systemModeName(stateMachine.mode()), hostRelayPort0());
}

static const char* onlyFilter = nullptr;  // run only scenarios whose title contains this
static bool skipping = false;
static bool hostPanelServerOn = false;  // only the panel link scenarios run the server
static bool hostPanelClientOn = false;  // ... and the panel client scenarios a PanelClient
static PanelClient hostClient;
static std::vector<uint8_t> hostToController;  // the RS485 pair, one buffer per direction
static bool hostCableCut = false;              // both directions lost
static bool hostRepliesCut = false;            // controller -> panel lost
extern int hostClockAdjustSum[5];
static void hostClientWrite(const uint8_t* data, size_t length) {
    if (!hostCableCut) hostToController.insert(hostToController.end(), data, data + length);
}
static std::vector<uint8_t> hostPanelWire;  // bytes the controller sent toward the panel
static void moveRs485() {
    if (!hostPanelClientOn) return;
    hostClient.update();
    std::vector<uint8_t> req;
    req.swap(hostToController);
    if (!req.empty()) panelServerFeed(req.data(), req.size());
    std::vector<uint8_t> rep;
    rep.swap(hostPanelWire);
    if (!rep.empty() && !hostCableCut && !hostRepliesCut) hostClient.feed(rep.data(), rep.size());
}

static void step(Plant& p, uint32_t dt) {
    if (skipping) {  // a filtered-out scenario: let time pass, do nothing else
        hostNowMs += dt;
        if (stateMachine.mode() != SystemMode::IDLE) stateMachine.command(Command::STOP);
        return;
    }
    // Physics.
    const float seconds = dt / 1000.0f;
    if (heaterRelay() && !p.heaterBroken) p.chamberF += p.heaterRateFps * seconds;
    const float k = pumpRelay() ? 6.0e-4f : 2.78e-4f;
    p.chamberF -= k * (p.chamberF - p.ambientF) * seconds;
    const float dieDecay = expf(-(float)dt / 3000.0f);  // SHT40 die cools with a few-second time constant
    p.toDieRiseC *= dieDecay;
    p.fromDieRiseC *= dieDecay;
    if (p.model) p.model(p);
    // Radio.
    if (p.nodeOn && (int32_t)(hostNowMs - p.nextPacketMs) >= 0) {
        sendPacket(p);
        p.nextPacketMs = hostNowMs + p.packetPeriodMs;
    }
    // One pass of loop().
    sensorsUpdate();
    probeCareUpdate(stateMachine.mode());  // same order as loop() in main.cpp
    relay.update();
    radioLinkUpdate();
    stateMachine.update();
    if (hostPanelServerOn) panelServerUpdate();
    moveRs485();
    // Invariants.
    const uint8_t port0 = hostRelayPort0();
    const SystemMode mode = stateMachine.mode();
    if (heaterRelay()) {
        invariant(mode == SystemMode::RECHARGE, "I1 heater on outside recharge");
        invariant(p.lastChamberPacketMs != 0 && hostNowMs - p.lastChamberPacketMs <= CHAMBER_RETRY_MS + 100,
                  "I1 heater on without a recent chamber reading");
    }
    if (pumpRelay() && mode == SystemMode::RECHARGE) {
        invariant(valvesRelay(), "I2 recharge pump on with valves closed");
        invariant(p.lastPressurePacketMs != 0 && hostNowMs - p.lastPressurePacketMs <= SAMPLE_MAX_AGE_MS + 100,
                  "I2 recharge pump on without a recent vent pressure reading");
    }
    if (valvesRelay()) invariant(mode == SystemMode::RECHARGE, "I3 valves energized outside recharge");
    if (!relay.testActive()) {  // an Admin relay test pulse drives one pin on purpose
        if (mode == SystemMode::IDLE) invariant(port0 == 0, "I4 relay on while idle");
        invariant((port0 & ((1 << RELAY_BIT_AUX_12V) | (1 << RELAY_BIT_AUX_AC1) | (1 << RELAY_BIT_AUX_AC2))) == 0,
                  "I5 aux relay driven");
    }
    hostNowMs += dt;
}

static void runFor(Plant& p, uint32_t ms, uint32_t dt = 25) {
    const uint32_t start = hostNowMs;  // elapsed-time loops survive the millis() wrap
    while (hostNowMs - start < ms) step(p, dt);
}

static bool runUntil(Plant& p, const std::function<bool()>& done, uint32_t maxMs, uint32_t dt = 25) {
    const uint32_t start = hostNowMs;
    while (hostNowMs - start < maxMs) {
        step(p, dt);
        if (done()) return true;
    }
    return false;
}

/* A scenario that polls logHas() every step over a 16 h simulated run would rescan tens of MB each time. Remember how far
   each needle was searched; reset() clears the memory when it clears the log. */
static std::map<std::string, size_t> logScanned;
static bool logHas(const char* text) {
    size_t& scanned = logScanned[text];
    if (scanned > Serial.log.size()) scanned = 0;
    const size_t back = strlen(text);
    if (Serial.log.find(text, scanned > back ? scanned - back : 0) != std::string::npos) return true;
    scanned = Serial.log.size();
    return false;
}
static size_t logCount(const char* text) {
    size_t n = 0, pos = 0;
    while ((pos = Serial.log.find(text, pos)) != std::string::npos) { n++; pos++; }
    return n;
}
static size_t logMark() { return Serial.log.size(); }
static bool logHasAfter(size_t mark, const char* text) {
    return Serial.log.find(text, mark) != std::string::npos;
}
static bool idle() { return stateMachine.mode() == SystemMode::IDLE; }

/* Print the last lines of the controller log, without the per-packet lines. */
static void dumpLogTail(size_t lines) {
    std::vector<std::string> kept;
    size_t start = 0;
    while (start < Serial.log.size()) {
        size_t end = Serial.log.find('\n', start);
        if (end == std::string::npos) end = Serial.log.size();
        std::string line = Serial.log.substr(start, end - start);
        if (line.find("ESP-NOW seq") == std::string::npos) kept.push_back(line);
        start = end + 1;
    }
    const size_t from = kept.size() > lines ? kept.size() - lines : 0;
    for (size_t i = from; i < kept.size(); ++i) printf("    | %s\n", kept[i].c_str());
}

static std::string takeMessage() {
    const char* m = stateMachine.takeStopMessage();
    return m ? std::string(m) : std::string();
}

static void reset(const char* name, uint32_t startMs = 1000) {
    currentTest = name;
    skipping = onlyFilter != nullptr && strstr(name, onlyFilter) == nullptr;
    invariantReported = false;
    hostNowMs = startMs;
    Serial.log.clear();
    logScanned.clear();
    stateMachine = StateMachine();
    hostHeatRequests.clear();
    hostBeadsWet = false;
    hostSavedPurge = 0;
    hostPanelServerOn = false;
    hostPanelClientOn = false;
    hostCableCut = false;
    hostRepliesCut = false;
    hostToController.clear();
    for (int& d : hostClockAdjustSum) d = 0;
    probeCareBegin();
    relay.begin();
    sensorsBegin();
    stateMachine.begin();
    if (!skipping) printf("%s\n", name);
}

/* Humidity model for a recharge that dries: To-Engine falls 1 point a minute
   after the chamber is hot, and reads dry once the chamber has cooled. */
static void dryingModel(Plant& p) {
    if (p.chamberF >= 240.0f && p.hotSince == 0) p.hotSince = hostNowMs;
    if (p.hotSince == 0) { p.toRH = 40.0f; return; }
    if (p.chamberF < 130.0f) { p.toRH = 10.0f; return; }
    const float minutes = (hostNowMs - p.hotSince) / 60000.0f;
    p.toRH = fmaxf(8.0f, 90.0f - minutes);
}

static bool startRecharge(Plant& p) {
    runFor(p, 40000);  // packets flowing, baseline candidates
    return stateMachine.command(Command::START_RECHARGE);
}

/* ---------- scenarios ---------- */

static void testNormalRecharge() {
    reset("Recharge completes and every pulse is vent-checked");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, 20UL * 3600000UL), "recharge did not finish in 6 h");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16 stop");
    EXPECT(!logHas("NO FLOW"), "a pulse failed the vent check");
    EXPECT(logHas("cool down pulse"), "no cool down pulse was judged");
    EXPECT(logHas("safety pulse"), "safety pulses were not judged");
    EXPECT(logHas("Cool down done after"), "cool down end not logged");
    EXPECT(logHas("Line purge before the safety samples"), "no line purge before the safety samples");
    EXPECT(logCount("purge pulse") >= 3, "only %u purge segments judged", (unsigned)logCount("purge pulse"));
    EXPECT(logHas("Vent purge done - safety samples"), "purge end not logged");
    EXPECT(logHas("Safety check passed - sealing"), "no seal after the safety check");
    EXPECT(!hostBeadsWet, "a passed recharge left the desiccant lock set");
    std::string m = takeMessage();
    EXPECT(m.find("Code S16") != std::string::npos, "message lacks Code S16: %s", m.c_str());
}

static void testNodeSilentMidPulse() {
    reset("Sensor node goes silent mid-pulse: pump stops, cool down advances, stops S04");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 1"); }, 3600000UL), "never reached PULSE_ON");
    runFor(p, 3000);
    p.nodeOn = false;
    const uint32_t silentAt = hostNowMs;
    runFor(p, SAMPLE_MAX_AGE_MS + 200);
    EXPECT(!pumpRelay(), "pump still on %lu ms after the node went silent",
           (unsigned long)(hostNowMs - silentAt));
    EXPECT(logHas("Recharge pulse cut short"), "cut pulse not reported");
    bool pumpRan = false;
    const bool stopped = runUntil(p, [&] { if (pumpRelay()) pumpRan = true; return idle(); },
                                  RECHARGE_COOLDOWN_MS + 600000UL);
    EXPECT(stopped, "failure cool down never finished");
    EXPECT(!pumpRan, "pump ran with no vent pressure");
    EXPECT(logCount("Recharge failure SENSOR_NODE_SILENT") == 1, "failure logged %u times",
           (unsigned)logCount("Recharge failure SENSOR_NODE_SILENT"));
    EXPECT(logHas("Stop: S04 SENSOR_NODE_SILENT"), "no S04 stop");
    const uint32_t took = hostNowMs - silentAt;
    EXPECT(took >= RECHARGE_COOLDOWN_MS && took <= RECHARGE_COOLDOWN_MS + SENSOR_LOSS_GRACE_MS + 10000UL,
           "stop came %lu s after silence", (unsigned long)(took / 1000));
    std::string m = takeMessage();
    EXPECT(m.find("cooled first") != std::string::npos, "message lacks the cool down line: %s", m.c_str());
}

static void testShortDropoutRecovers() {
    reset("10 s sensor dropout mid-pulse: pulse not judged, recharge continues and completes");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 1"); }, 3600000UL), "never reached PULSE_ON");
    runFor(p, 2000);
    p.nodeOn = false;
    runFor(p, 10000);
    p.nodeOn = true;
    p.nextPacketMs = hostNowMs;
    EXPECT(runUntil(p, idle, 20UL * 3600000UL), "recharge did not finish");
    EXPECT(!logHas("Recharge failure"), "a 10 s dropout caused a failure");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "did not complete");
    EXPECT(!logHas("NO FLOW"), "the cut pulse was judged as NO FLOW");
}

static void testNoPressureAtStart() {
    reset("No vent pressure: recharge refused at start");
    Plant p; p.pressureValid = false;
    runFor(p, 40000);
    const char* block = stateMachine.startBlockReason(Command::START_RECHARGE);
    EXPECT(block != nullptr && strstr(block, "vent pressure") != nullptr, "start not blocked: %s",
           block ? block : "(null)");
    EXPECT(!stateMachine.command(Command::START_RECHARGE), "command accepted");
    runFor(p, 1000);
    EXPECT(idle(), "a recharge started");
}

static void testPressureLostWhileHeating() {
    reset("Vent pressure lost while heating: fault cool down, no pump, stop S08");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    runFor(p, 120000);
    p.pressureValid = false;
    bool pumpRan = false;
    EXPECT(runUntil(p, [&] { if (pumpRelay()) pumpRan = true; return idle(); }, 3UL * 3600000UL),
           "never stopped");
    EXPECT(!pumpRan, "pump ran without vent pressure");
    EXPECT(logHas("Recharge failure VENT_SENSOR_LOST"), "no vent failure");
    EXPECT(logHas("Stop: S08 VENT_SENSOR_LOST"), "no S08 stop");
}

static void testValveStuck() {
    reset("Valve stuck from the start: first pulse fails, immediate stop S09");
    Plant p; p.model = dryingModel; p.valveStuck = true;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, 3600000UL), "never stopped");
    EXPECT(logHas("Stop: S09 VALVE_SUSPECT"), "no S09 stop");
    EXPECT(logCount("Vent pressure raw") == 1, "%u pulses judged, expected 1",
           (unsigned)logCount("Vent pressure raw"));
    EXPECT(hostRelayPort0() == 0, "outputs left on");
}

static void testValveSticksInCooldown() {
    reset("Valve sticks during cool down: the cool down pulse catches it, stop S09");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 3"); }, 20UL * 3600000UL), "never reached cool down");
    p.valveStuck = true;
    EXPECT(runUntil(p, idle, 3600000UL), "never stopped");
    EXPECT(logHas("Stop: S09 VALVE_SUSPECT"), "no S09 stop");
}

static void testValveSticksInPurge() {
    reset("Valve sticks in the middle of a purge segment: caught within seconds, stop S09");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Line purge before the safety samples"); }, 20UL * 3600000UL), "never reached the purge");
    runFor(p, 60000);  // well into the first 5 min segment
    const uint32_t stuckAt = hostNowMs;
    p.valveStuck = true;
    EXPECT(runUntil(p, idle, 3600000UL), "never stopped");
    EXPECT(hostNowMs - stuckAt < 60000UL, "a stuck valve took %lu s to catch (the segment is 300 s)",
           (unsigned long)((hostNowMs - stuckAt) / 1000UL));
    EXPECT(logHas("Stop: S09 VALVE_SUSPECT"), "no S09 stop");
    EXPECT(!logHas("Stop: S16"), "a failed purge was reported as complete");
}

static void testPurgeLineBlocked() {
    reset("Vent line gets blocked in the middle of a purge segment: stop S20 within seconds");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Line purge before the safety samples"); }, 20UL * 3600000UL), "never reached the purge");
    runFor(p, 60000);
    const uint32_t blockedAt = hostNowMs;
    p.flowStep = 800000;
    EXPECT(runUntil(p, idle, 3600000UL), "never stopped");
    EXPECT(hostNowMs - blockedAt < 60000UL, "a blocked line took %lu s to catch", (unsigned long)((hostNowMs - blockedAt) / 1000UL));
    EXPECT(logHas("Stop: S20 VENT_BLOCKED"), "no S20 stop");
}

static void testToEngineLostInCooldown() {
    reset("To-Engine lost in cool down: pressure still confirms pulses, stop S05 after cool down");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 3"); }, 20UL * 3600000UL), "never reached cool down");
    runFor(p, 60000);
    p.toValid = false;
    const size_t mark = logMark();
    EXPECT(runUntil(p, idle, 3UL * 3600000UL), "never stopped");
    EXPECT(logHas("Recharge failure TO_ENGINE_LOST"), "no To-Engine failure");
    EXPECT(logHasAfter(mark, "cool down pulse"), "cool down pulses stopped although pressure was fine");
    EXPECT(logHas("Stop: S05 TO_ENGINE_LOST"), "no S05 stop");
}

static void testHeaterDeadAtStart() {
    reset("Heater dead from the start: heater response check stops S19 within minutes");
    Plant p; p.model = dryingModel; p.heaterBroken = true;
    EXPECT(startRecharge(p), "recharge start refused");
    const uint32_t started = hostNowMs;
    EXPECT(runUntil(p, idle, RECHARGE_HEATUP_MAX_MS), "never stopped");
    EXPECT(logHas("Recharge failure HEATER_NO_RISE"), "no heater failure");
    EXPECT(logHas("Stop: S19 HEATER_NO_RISE"), "no S19 stop");
    EXPECT(hostNowMs - started < 12UL * 60000UL, "took %lu min", (unsigned long)((hostNowMs - started) / 60000UL));
    EXPECT(!logHas("Recharge phase 1"), "pulsed without reaching target");
}

static void testHeaterDiesWhileHolding() {
    reset("Heater dies after reaching target: S19 within minutes, not at the 6 h limit");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never pulsed");
    runFor(p, 20UL * 60000UL);
    EXPECT(!logHas("HEATER_NO_RISE"), "false heater fault while the heater worked");
    p.heaterBroken = true;
    const uint32_t died = hostNowMs;
    EXPECT(runUntil(p, [] { return logHas("Recharge failure HEATER_NO_RISE"); }, 30UL * 60000UL),
           "dead heater not caught within 30 min");
    EXPECT(hostNowMs - died < 15UL * 60000UL, "caught after %lu min", (unsigned long)((hostNowMs - died) / 60000UL));
    EXPECT(runUntil(p, idle, RECHARGE_COOLDOWN_MS + 600000UL), "failure cool down never ended");
    EXPECT(logHas("Stop: S19 HEATER_NO_RISE"), "no S19 stop");
}

static void testWeakHeater() {
    reset("Weak heater that cannot reach 240 F: stops S14 or S19, never runs on");
    Plant p; p.model = dryingModel; p.heaterRateFps = 0.05f;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, RECHARGE_HEATUP_MAX_MS + RECHARGE_COOLDOWN_MS + 600000UL), "never stopped");
    EXPECT(logHas("Stop: S14 HEATUP_TIMEOUT") || logHas("Stop: S19 HEATER_NO_RISE"), "no S14/S19 stop");
}

static void testThermalTrip() {
    reset("Chamber over 260 F: immediate stop S11, everything off");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    runFor(p, 60000);
    p.chamberF = 265.0f;
    p.model = nullptr;
    EXPECT(runUntil(p, idle, 5000), "no thermal stop");
    EXPECT(logHas("Stop: S11 THERMAL_CHAMBER"), "no S11 stop");
    EXPECT(hostRelayPort0() == 0, "outputs left on");
    std::string m = takeMessage();
    EXPECT(m.find("265 F") != std::string::npos, "message lacks the reading: %s", m.c_str());
}

static void testDryerDropoutGrace() {
    reset("Manual dryer: 10 s To-Engine dropout holds, 35 s dropout stops S05");
    Plant p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_DRYER_MANUAL), "manual start refused");
    runFor(p, 20000);
    p.toValid = false;
    runFor(p, 10000);
    p.toValid = true;
    runFor(p, 5000);
    EXPECT(!idle(), "10 s dropout stopped the dryer");
    p.toValid = false;
    EXPECT(runUntil(p, idle, 60000), "35 s dropout did not stop the dryer");
    EXPECT(logHas("Stop: S05 TO_ENGINE_LOST"), "no S05 stop");
}

static void testAutoDryerSamples() {
    reset("Auto dryer starts with a sample: pump 10 s, settle 10 s, then decide");
    Plant p; p.fromRH = 12.0f;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_DRYER_AUTO), "auto start refused");
    runFor(p, 1000);
    EXPECT(logHas("Auto phase 4") && pumpRelay(), "did not start in SAMPLE_RUN with the pump on");
    runFor(p, AUTO_SAMPLE_RUN_MS);
    EXPECT(logHas("Auto phase 5") && !pumpRelay(), "no settle with the pump off");
    runFor(p, AUTO_SAMPLE_SETTLE_MS + 1500);
    EXPECT(logHas("Auto phase 3"), "dry sample did not go to WAITING");
}

static void testAutoRechargeBlocked() {
    reset("Saturation with Auto Recharge on but no vent pressure: stop S03, no recharge");
    Plant p; p.pressureValid = false;
    stateMachine.config.allowAutoRecharge = true;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_DRYER_MANUAL), "manual start refused");
    runFor(p, 5000);
    p.toRH = 55.0f;
    EXPECT(runUntil(p, idle, 150000), "no saturation stop");
    EXPECT(logHas("Stop: S03 SATURATED"), "no S03 stop");
    EXPECT(!logHas("Mode -> Recharge"), "a recharge started without vent pressure");
    std::string m = takeMessage();
    EXPECT(m.find("Auto Recharge could not start") != std::string::npos, "message: %s", m.c_str());
}

static void testLegacyRadioStatus() {
    reset("Legacy radio status: 4.3 controller preserves 15-byte status without ambient");
    radioLinkNotePeer(BRIDGE_MAC);
    hostNowMs += REMOTE_STATUS_INTERVAL_MS;
    hostLastSendLen = 0;
    radioLinkUpdate();
    EXPECT(hostLastSendLen == 15 && hostLastSend[1] == LINK_KIND_STATUS, "legacy STATUS changed");
    EXPECT(!(hostLastSend[4] & (LINK_FLAG_AMBIENT >> 8)), "legacy controller claims ambient");
}

static void testRemoteStop() {
    reset("Remote STOP from the bridge: stop S02, back to Idle with no message");
    Plant p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge start refused");
    runFor(p, 5000);
    LinkCommand cmd = {};
    cmd.magic = AEROSENTRY_LINK_MAGIC;
    cmd.kind = LINK_KIND_COMMAND;
    cmd.command = REMOTE_STOP;
    cmd.sequence = 7;
    hostEspNowReceive(BRIDGE_MAC, (const uint8_t*)&cmd, sizeof(cmd));
    runFor(p, 200);
    EXPECT(idle(), "purge still running");
    EXPECT(logHas("Stop: S02 REMOTE_STOP"), "no S02 stop");
    std::string m = takeMessage();
    EXPECT(m.empty(), "a remote stop left a message: %s", m.c_str());
}

static void testPurgeOpensFromValveOnly() {
    reset("Purge: From-Engine valve open to atmosphere, To-Engine valve closed; both closed after Stop");
    Plant p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge start refused");
    runFor(p, 3000);
    EXPECT(pumpRelay(), "pump not on in Purge");
    EXPECT(bit(hostRelayPort0(), RELAY_BIT_VALVE_FROM), "From valve not energized in Purge");
    EXPECT(!bit(hostRelayPort0(), RELAY_BIT_VALVE_TO), "To valve energized in Purge");
    stateMachine.command(Command::STOP);
    runFor(p, 3000);
    EXPECT(!bit(hostRelayPort0(), RELAY_BIT_VALVE_FROM), "From valve still energized after Stop");
    EXPECT(!bit(hostRelayPort0(), RELAY_BIT_VALVE_TO), "To valve energized after Stop");
}

static void testBenchPurgeDeadline() {
    reset("Bench Purge stops at deadline even during sensor dropout");
    if (skipping) return;
    Plant p;
    runFor(p, 5000);
    EXPECT(!stateMachine.startBenchPurge(2), "bench start refused");
    runFor(p, 2000);
    EXPECT(pumpRelay(), "pump did not start");
    // Advance the clock without new readings so the normal mode update is held.
    hostNowMs += 7200000UL;
    stateMachine.update();
    EXPECT(idle() && !pumpRelay() && logHas("Stop: S25 PURGE_MAX_TIME"), "overran bench deadline");
    const char* msg = stateMachine.takeStopMessage();
    EXPECT(msg && strstr(msg, "2 h"), "S25 did not report the selected hours");
}

static void testPurgeMaxTime() {
    reset("Purge ends at its 1 h maximum: S25, outputs off, valves closed");
    Plant p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge start refused");
    runFor(p, PURGE_MAX_MS - 60000UL, 100);
    EXPECT(!idle(), "purge ended before its maximum");
    EXPECT(runUntil(p, idle, 120000, 100), "purge still running after its maximum");
    EXPECT(logHas("Stop: S25 PURGE_MAX_TIME"), "no S25 stop");
    EXPECT(!pumpRelay(), "pump still on after S25");
    EXPECT(!bit(hostRelayPort0(), RELAY_BIT_VALVE_FROM), "From valve still energized after S25");
}

static void testFailureDuringSafetyCheck() {
    reset("Node silent during the safety check: stops S04 at once (already cooled)");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 5"); }, 20UL * 3600000UL), "never reached SAFETY_WAIT");
    p.nodeOn = false;
    const uint32_t silentAt = hostNowMs;
    EXPECT(runUntil(p, idle, 120000), "did not stop");
    EXPECT(hostNowMs - silentAt <= SENSOR_LOSS_GRACE_MS + 6000UL, "took %lu s",
           (unsigned long)((hostNowMs - silentAt) / 1000));
    EXPECT(logHas("Stop: S04 SENSOR_NODE_SILENT"), "no S04 stop");
}

static void testMaxRunTime() {
    reset("Hot readings never reach the target: 8 h limit, cool down, safety check passes, ends S16");
    Plant p;
    p.model = [](Plant& q) { q.toRH = q.chamberF < 130.0f ? 10.0f : 50.0f; };
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, 20UL * 3600000UL, 50), "never stopped");
    char latch[48];
    snprintf(latch, sizeof(latch), "Recharge %luh max at temperature", (unsigned long)(RECHARGE_MAX_MS / 3600000UL));
    EXPECT(RECHARGE_MAX_MS == 8UL * 3600000UL, "RECHARGE_MAX_MS is not the user's 8 h");
    EXPECT(logHas(latch), "no max-time latch");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "a passed safety check after the time limit was not S16");
    EXPECT(!logHas("S17"), "S17 should no longer be produced");
    EXPECT(logHas("time limit, cool down safety check passed"), "time-limit note missing");
}

static void testFlakyPressure() {
    reset("Pressure drops every 5th packet for a whole recharge: no false stop");
    Plant p; p.model = [](Plant& q) {
        dryingModel(q);
        q.pressureValid = (q.seq % 5) != 0;
    };
    EXPECT(startRecharge(p), "recharge start refused");
    const bool finished = runUntil(p, idle, 20UL * 3600000UL);
    EXPECT(finished, "recharge did not finish");
    if (!finished) dumpLogTail(40);
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "did not complete");
    EXPECT(!logHas("NO FLOW"), "false NO FLOW");
    EXPECT(!logHas("Recharge failure"), "false failure");
}

static void testFlakyToEngine() {
    reset("To-Engine fails one read in five for a whole recharge: no false stop");
    Plant p; p.model = [](Plant& q) {
        dryingModel(q);
        q.toValid = (q.seq % 5) != 0;
    };
    EXPECT(startRecharge(p), "recharge start refused");
    const bool finished = runUntil(p, idle, 20UL * 3600000UL);
    EXPECT(finished, "recharge did not finish");
    if (!finished) dumpLogTail(30);
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "did not complete");
    EXPECT(!logHas("Recharge failure"), "false failure");
}

static void sendRemote(const uint8_t* mac, uint8_t code, uint8_t autoRecharge = 0) {
    if (skipping) return;  // with --only, a skipped scenario must not leave a command queued
    static uint16_t sequence = 100;
    LinkCommand cmd = {};
    cmd.magic = AEROSENTRY_LINK_MAGIC;
    cmd.kind = LINK_KIND_COMMAND;
    cmd.command = code;
    cmd.dryerOnMinutes = 3;
    cmd.dryerOffHours = 1;
    cmd.dryerTargetRH = 20;
    cmd.autoRecharge = autoRecharge;
    cmd.sequence = sequence++;
    hostEspNowReceive(mac, (const uint8_t*)&cmd, sizeof(cmd));
}

static void testRemoteRechargeRefused() {
    reset("Remote Recharge from the bridge is refused");
    Plant p;
    runFor(p, 40000);
    sendRemote(BRIDGE_MAC, REMOTE_RECHARGE);
    runFor(p, 500);
    EXPECT(idle(), "a remote recharge started");
    EXPECT(logHas("Recharge must be started at the unit"), "refusal text missing");
}

static void testStrangerStartIgnored() {
    reset("Start from a device that is not the bridge is ignored");
    Plant p;
    runFor(p, 5000);
    sendRemote(STRANGER_MAC, REMOTE_PURGE);
    runFor(p, 500);
    EXPECT(idle(), "a stranger started the pump");
    EXPECT(logHas("ignored (not the bridge)"), "ignored start not logged");
}

static void testStrangerStopAccepted() {
    reset("STOP from any device is accepted");
    Plant p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_PURGE), "purge start refused");
    runFor(p, 3000);
    sendRemote(STRANGER_MAC, REMOTE_STOP);
    runFor(p, 500);
    EXPECT(idle(), "stranger STOP ignored");
    EXPECT(logHas("Stop: S02 REMOTE_STOP"), "no S02 stop");
}

static void testRemoteDryerNeverArmsAutoRecharge() {
    reset("Remote dryer start with Auto Recharge on: saturation stops, no unattended recharge");
    Plant p;
    stateMachine.config.allowAutoRecharge = true;
    runFor(p, 5000);
    sendRemote(BRIDGE_MAC, REMOTE_DRYER_MANUAL, 1);
    runFor(p, 5000);
    EXPECT(stateMachine.mode() == SystemMode::DRYER_MANUAL, "remote manual dryer did not start");
    EXPECT(logHas("Auto Recharge stays off for remote starts"), "ack does not say Auto Recharge is off");
    EXPECT(!stateMachine.autoRechargeArmed(), "remote start armed Auto Recharge");
    p.toRH = 55.0f;
    EXPECT(runUntil(p, idle, 150000), "no saturation stop");
    EXPECT(logHas("Stop: S03 SATURATED"), "no S03 stop");
    EXPECT(!logHas("Mode -> Recharge"), "remote start led to a recharge");
}

static void testRemoteCannotChangeAutoRechargeSetting() {
    reset("Remote commands never change the Auto Recharge setting");
    Plant p;
    stateMachine.config.allowAutoRecharge = false;
    runFor(p, 5000);
    sendRemote(BRIDGE_MAC, REMOTE_STOP, 1);
    sendRemote(BRIDGE_MAC, REMOTE_RECHARGE, 1);
    runFor(p, 500);
    sendRemote(BRIDGE_MAC, REMOTE_DRYER_AUTO, 1);
    runFor(p, 500);
    EXPECT(!stateMachine.config.allowAutoRecharge, "remote turned Auto Recharge on");
}

static void testLocalDryerArmsAutoRecharge() {
    reset("Local dryer start with Auto Recharge on: saturation starts a recharge");
    Plant p;
    stateMachine.config.allowAutoRecharge = true;
    runFor(p, 40000);
    EXPECT(stateMachine.command(Command::START_DRYER_MANUAL), "manual start refused");
    runFor(p, 5000);
    EXPECT(stateMachine.autoRechargeArmed(), "local start did not arm Auto Recharge");
    p.toRH = 55.0f;
    EXPECT(runUntil(p, [] { return stateMachine.mode() == SystemMode::RECHARGE; }, 60000),
           "saturation did not start a recharge");
}

static void testStopDuringRechargeCoolsFirst() {
    reset("Stop while hot: cool down venting outside, line purge, safety samples, then S01 and the lock clears");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    EXPECT(hostBeadsWet, "desiccant lock not set at recharge start");
    stateMachine.command(Command::STOP);
    runFor(p, 1000);
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE, "Stop ended the recharge at once");
    EXPECT(!heaterRelay(), "heater on after Stop");
    EXPECT(valvesRelay(), "valves closed while the chamber is hot");
    EXPECT(strstr(stateMachine.statusText(), "Ending: cool down") != nullptr, "status: %s",
           stateMachine.statusText());
    std::string m = takeMessage();
    EXPECT(m.find("Ending the Recharge") != std::string::npos, "message: %s", m.c_str());
    stateMachine.command(Command::STOP);
    runFor(p, 1000);
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE, "a second Stop ended the cool down");
    m = takeMessage();
    EXPECT(m.find("unplug the unit") != std::string::npos, "message: %s", m.c_str());
    bool heated = false;
    EXPECT(runUntil(p, [&] { if (heaterRelay()) heated = true; return idle(); },
                    RECHARGE_COOLDOWN_MS + RECHARGE_PURGE_MS + 3600000UL),
           "cool down, purge and samples never ended");
    EXPECT(!heated, "heater came back on after Stop");
    EXPECT(logHas("chamber at or below 120 F"), "did not cool to 120 F");
    EXPECT(logHas("Line purge before the safety samples"), "no line purge before the samples");
    EXPECT(logHas("Safety sample 1/"), "no safety sample line");
    EXPECT(logHas("Recharge ended early, safety check passed"), "no early-end pass line");
    EXPECT(logCount("Stop: S01 USER_STOP") == 1, "S01 logged %u times", (unsigned)logCount("Stop: S01 USER_STOP"));
    EXPECT(!hostBeadsWet, "a passed early end left the desiccant lock set");
    m = takeMessage();
    EXPECT(m.find("Recharge ended early") != std::string::npos && m.find("Code S01") != std::string::npos,
           "the final message: %s", m.c_str());
}

static void wetAfterCoolModel(Plant& q) {
    dryingModel(q);
    if (q.hotSince != 0 && q.chamberF < 130.0f) q.toRH = 60.0f;  // still wet at the checks
}

/* First pulse, 15 min heat soak with the pump off, then pulses whose OFF time steps down each hour:
   10 s ON + 60/50/40/30 s OFF = a period of 70/60/50/40 s, and 40 s from hour 4 on. */
static void testSoakAndPumpStages() {
    reset("Recharge: first vent-check pulse, 15 min heat soak pump off, then 30 s on / 20 s off for 20 min and 60 s on / 20 s off");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    std::vector<uint32_t> edges;
    bool wasOn = false;
    const uint32_t begin = hostNowMs;
    runUntil(p, [&] {
        const bool on = pumpRelay();
        if (on && !wasOn) edges.push_back(hostNowMs - begin);
        wasOn = on;
        return hostNowMs - begin > 6UL * 3600000UL;
    }, 7UL * 3600000UL);
    EXPECT(edges.size() > 100, "only %u pump pulses in 6 h", (unsigned)edges.size());
    if (edges.size() < 100) return;
    EXPECT(logHas("Heat soak 15 min, pump off"), "the heat soak did not start");
    EXPECT(edges[1] - edges[0] >= RECHARGE_SOAK_MS, "the second pulse came %lu ms after the first, inside the soak",
           (unsigned long)(edges[1] - edges[0]));
    EXPECT(edges[1] - edges[0] < RECHARGE_SOAK_MS + 120000UL, "the soak ran long: %lu ms", (unsigned long)(edges[1] - edges[0]));
    // Median period of the pulses in one window after the soak ended.
    auto periodAt = [&](double hours) {
        const uint32_t from = edges[1] + (uint32_t)(hours * 3600000.0);
        std::vector<uint32_t> gaps;
        for (size_t i = 1; i < edges.size(); ++i) {
            if (edges[i - 1] >= from && edges[i] < from + 1200000UL) gaps.push_back(edges[i] - edges[i - 1]);
        }
        if (gaps.empty()) return (uint32_t)0;
        for (size_t a = 1; a < gaps.size(); ++a) {  // insertion sort
            const uint32_t v = gaps[a];
            size_t b = a;
            while (b > 0 && gaps[b - 1] > v) { gaps[b] = gaps[b - 1]; --b; }
            gaps[b] = v;
        }
        return gaps[gaps.size() / 2];
    };
    const uint32_t stage1 = periodAt(0.0), stage2 = periodAt(0.5), stage3 = periodAt(1.2), stage4 = periodAt(2.2), stage5 = periodAt(4.2);
    EXPECT(stage1 >= 49000 && stage1 <= 54000, "first 20 min period %lu ms (30 s on, 20 s off)", (unsigned long)stage1);
    EXPECT(stage2 >= 79000 && stage2 <= 84000, "30 min period %lu ms (60 s on, 20 s off)", (unsigned long)stage2);
    EXPECT(stage3 >= 79000 && stage3 <= 84000, "hour 1.2 period %lu ms", (unsigned long)stage3);
    EXPECT(stage4 >= 79000 && stage4 <= 84000, "hour 2.2 period %lu ms", (unsigned long)stage4);
    EXPECT(stage5 >= 79000 && stage5 <= 84000, "hour 4.2 period %lu ms (the last stage holds)", (unsigned long)stage5);
    EXPECT(logHas("Recharge cycle 1:") && logHas("kPa") , "no per-cycle record");
    EXPECT(logHas("dKpa peak") && logHas("From air"), "no differential or From air temperature in the record");
    EXPECT(!logHas("NO FLOW") && !logHas("BLOCKED"), "a pulse failed the vent check");
}

static void testStopThenWetSamplesLockStays() {
    reset("Stop while hot, exhaust still wet at the samples: S15, the lock stays set");
    Plant p; p.model = wetAfterCoolModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    stateMachine.command(Command::STOP);
    EXPECT(runUntil(p, idle, RECHARGE_COOLDOWN_MS + RECHARGE_PURGE_MS + 3600000UL), "never ended");
    EXPECT(logHas("Stop: S15 SAFETY_FAILED"), "no S15");
    EXPECT(hostBeadsWet, "a failed check cleared the desiccant lock");
}

static void testStopDuringPurgeEndsAtOnce() {
    reset("Stop during the line purge: ends at once (already cool), the lock stays set");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    stateMachine.command(Command::STOP);
    EXPECT(runUntil(p, [] { return logHas("Line purge before the safety samples"); },
                    RECHARGE_COOLDOWN_MS + 600000UL), "never reached the line purge");
    runFor(p, 20000);
    stateMachine.command(Command::STOP);
    runFor(p, 2000);
    EXPECT(idle(), "Stop in the purge did not end it");
    EXPECT(hostBeadsWet, "an aborted check cleared the lock");
}

static void testAdminForceCooldown() {
    reset("Admin force cool down while hot: cool down, line purge, samples, S16 and the lock clears");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    panelForceCooldown();
    runFor(p, 1000);
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE && !heaterRelay(), "force cool down did not start the cool down");
    EXPECT(logHas("Recharge end requested (Admin force)"), "not logged");
    EXPECT(runUntil(p, idle, RECHARGE_COOLDOWN_MS + RECHARGE_PURGE_MS + 3600000UL), "never ended");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16");
    EXPECT(!hostBeadsWet, "the lock stayed set after a passed forced end");
    panelForceCooldown();
    runFor(p, 1000);
    EXPECT(logHas("Force cool down refused"), "a force cool down with no Recharge was not refused");
}

static void testRemoteStopDuringRecharge() {
    reset("Remote STOP while hot: cool down venting outside, then S02");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    sendRemote(BRIDGE_MAC, REMOTE_STOP);
    runFor(p, 1000);
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE, "remote Stop ended the recharge at once");
    EXPECT(logHas("Recharge cools down first"), "ack does not say it cools down first");
    EXPECT(runUntil(p, idle, RECHARGE_COOLDOWN_MS + RECHARGE_PURGE_MS + 3600000UL), "cool down never ended");
    EXPECT(logHas("Stop: S02 REMOTE_STOP"), "no S02 stop");
}

static void testAdminEndCycle() {
    reset("Admin End cycle while hot: everything off at once, no cool down, S22, no message");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    stateMachine.command(Command::STOP_ADMIN);
    runFor(p, 200);
    EXPECT(idle(), "Admin End cycle did not end the recharge at once");
    EXPECT(hostRelayPort0() == 0, "relays still on: 0x%02X", hostRelayPort0());
    EXPECT(logHas("Stop: S22 ADMIN_STOP"), "no S22 stop");
    EXPECT(!logHas("Cool down done after"), "a cool down ran");
    std::string m = takeMessage();
    EXPECT(m.empty(), "Admin End cycle left a message: %s", m.c_str());
}

/* ---------- Panel API (include/panel_api.h): what the touch screen can see and do ---------- */

static bool panelResultSeen = false, panelResultAccepted = false;
static std::string panelResultReason;
static void panelResult(bool accepted, const char* reason) {
    panelResultSeen = true;
    panelResultAccepted = accepted;
    panelResultReason = reason != nullptr ? reason : "";
}
static void panelStartAndWait(Command cmd) {
    panelResultSeen = false;
    panelResultReason.clear();
    panelStart(cmd, panelResult);
}

static void testPanelStartStopAndRefusal() {
    reset("Panel API: start accepted, second start refused with its reason, STOP cools a recharge first");
    Plant p; p.model = dryingModel;
    runFor(p, 40000);
    panelUpdate();
    EXPECT(!panelStatus().running && panelStatus().mode == SystemMode::IDLE, "panel does not show idle");
    panelStartAndWait(Command::START_RECHARGE);
    EXPECT(panelResultSeen && panelResultAccepted, "recharge start not accepted through the panel");
    EXPECT(panelResultReason.empty(), "accepted start carried a reason: %s", panelResultReason.c_str());
    runFor(p, 500);
    panelUpdate();
    EXPECT(panelStatus().running && panelStatus().mode == SystemMode::RECHARGE, "panel does not show the recharge");
    panelStartAndWait(Command::START_PURGE);
    EXPECT(panelResultSeen && !panelResultAccepted, "a second start was accepted while running");
    EXPECT(!panelResultReason.empty(), "refused start had no reason for the screen");
    EXPECT(!panelClearLock(), "Clear lock accepted while a cycle runs");
    EXPECT(logHas("Admin: Clear lock refused, a cycle is running"), "Clear lock refusal not logged");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    panelStop();
    runFor(p, 1000);
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE, "panel STOP skipped the recharge cool down");
    const char* m = panelTakeStopMessage();
    EXPECT(m != nullptr && strstr(m, "Ending the Recharge") != nullptr, "no cool-down message for the screen");
    EXPECT(runUntil(p, idle, RECHARGE_COOLDOWN_MS + RECHARGE_PURGE_MS + 3600000UL), "cool down never ended after a panel STOP");
    EXPECT(logHas("Stop: S01 USER"), "panel STOP not logged as S01");
    static PanelDiag d;
    panelDiag(d);
    EXPECT(strstr(d.stops, "S01") != nullptr, "Admin last stops does not show S01: %s", d.stops);
    EXPECT(strcmp(d.firmware, FIRMWARE_VERSION) == 0, "Admin firmware text wrong: %s", d.firmware);
}

static void testPanelSettingsAndAdmin() {
    reset("Panel API: settings reach the controller and echo back; Clear lock and End cycle work");
    Plant p;
    runFor(p, 40000);
    panelUpdate();
    ModeConfig c = panelStatus().config;
    c.dryerOnMinutes = 4;
    c.dryerOffHours = 2;
    c.dryerTargetRH = 25;
    c.allowAutoRecharge = true;
    panelSetConfig(c);
    EXPECT(stateMachine.config.dryerOnMinutes == 4 && stateMachine.config.dryerOffHours == 2 &&
               stateMachine.config.dryerTargetRH == 25 && stateMachine.config.allowAutoRecharge,
           "settings did not reach the controller");
    panelUpdate();
    EXPECT(panelStatus().config.dryerTargetRH == 25, "settings echo wrong");
    hostBeadsWet = true;
    panelUpdate();
    EXPECT(panelStatus().beadsWet, "panel does not show the desiccant lock");
    EXPECT(panelClearLock(), "Clear lock refused while idle");
    EXPECT(!hostBeadsWet, "Clear lock did not clear the lock");
    panelStartAndWait(Command::START_PURGE);
    EXPECT(panelResultAccepted, "purge start refused: %s", panelResultReason.c_str());
    runFor(p, 500);
    panelEndCycle();
    runFor(p, 200);
    EXPECT(idle() && hostRelayPort0() == 0, "panel End cycle did not end the purge at once");
    EXPECT(logHas("Stop: S22 ADMIN_STOP"), "panel End cycle not logged as S22");
}

/* ---------- RS485 panel link (common/panel_link.h, src/panel_server.cpp) ---------- */

static void hostPanelWrite(const uint8_t* data, size_t length) {
    hostPanelWire.insert(hostPanelWire.end(), data, data + length);
}

static std::vector<uint8_t> wireFrame(uint8_t type, uint16_t seq, const void* payload, uint16_t length,
                                      uint8_t version = PANEL_LINK_VERSION) {
    uint8_t out[PANEL_LINK_MAX_WIRE];
    const size_t n = panelLinkEncode(version, type, seq, payload, length, out, sizeof(out));
    return std::vector<uint8_t>(out, out + n);
}

/* Decode every frame the controller sent since the last call. */
static std::vector<PanelFrame> takeReplies() {
    static PanelLinkReader r;
    std::vector<PanelFrame> frames;
    for (uint8_t b : hostPanelWire) if (r.feed(b)) frames.push_back(r.frame());
    hostPanelWire.clear();
    return frames;
}

static uint16_t hostPanelSeq = 0;
static std::vector<PanelFrame> request(uint8_t type, const void* payload, uint16_t length,
                                       uint8_t version = PANEL_LINK_VERSION) {
    const std::vector<uint8_t> w = wireFrame(type, ++hostPanelSeq, payload, length, version);
    panelServerFeed(w.data(), w.size());
    return takeReplies();
}

static std::vector<PanelFrame> poll(uint16_t lastEventSeen, bool wantDiag = false) {
    PanelPollMsg p = {};
    p.flags = wantDiag ? PANEL_POLL_WANT_DIAG : 0;
    p.lastEventSeen = lastEventSeen;
    return request(PANEL_POLL, &p, sizeof(p));
}

static bool statusOf(const std::vector<PanelFrame>& frames, PanelStatusMsg& out) {
    for (const PanelFrame& f : frames) {
        if (f.type == PANEL_STATUS && f.length == sizeof(out)) {
            memcpy(&out, f.payload, sizeof(out));
            return true;
        }
    }
    return false;
}

static const PanelFrame* frameOfType(const std::vector<PanelFrame>& frames, uint8_t type) {
    for (const PanelFrame& f : frames) if (f.type == type) return &f;
    return nullptr;
}

static void panelLinkReset(const char* name) {
    reset(name);
    hostPanelWire.clear();
    takeReplies();
    panelServerBegin(hostPanelWrite);
    hostPanelServerOn = true;
}

static int clientResults = 0, clientAccepted = 0;
static std::string clientReason;
static void clientResult(bool accepted, const char* reason) {
    clientResults++;
    if (accepted) clientAccepted++;
    clientReason = reason != nullptr ? reason : "";
}

static void panelClientReset(const char* name) {
    panelLinkReset(name);
    hostClient = PanelClient();
    hostClient.begin(hostClientWrite, 40000);
    hostPanelClientOn = true;
    clientResults = clientAccepted = 0;
    clientReason.clear();
}

static void testPanelClientCommands() {
    panelClientReset("Panel client: starts and STOP over the link, refusal reason, settings echo, admin diag");
    Plant p;
    runFor(p, 40000);
    EXPECT(hostClient.linkUp(), "panel client never heard the controller");
    EXPECT(!hostClient.status().rhAtAmbient && hostClient.status().toShownOk,
           "single-board readings must stay raw without an ambient probe");
    EXPECT(strcmp(hostClient.status().statusText, "No link to the controller") != 0, "status still says no link");
    hostClient.start(Command::START_PURGE, clientResult);
    runFor(p, 1000);
    EXPECT(clientResults == 1 && clientAccepted == 1, "purge start not confirmed (%d results)", clientResults);
    EXPECT(stateMachine.mode() == SystemMode::PURGE && hostClient.status().running, "purge not running / not shown");
    hostClient.start(Command::START_RECHARGE, clientResult);
    runFor(p, 1000);
    EXPECT(clientResults == 2 && clientAccepted == 1 && !clientReason.empty(),
           "a start while running was not refused with a reason");
    hostClient.stop();
    runFor(p, 1000);
    EXPECT(idle() && logHas("Stop: S01 USER"), "STOP over the link did not stop the purge");
    EXPECT(logCount("Panel: STOP") == 1, "STOP applied %u times", (unsigned)logCount("Panel: STOP"));

    ModeConfig c = hostClient.status().config;
    c.dryerTargetRH = 25;
    hostClient.setConfig(c);
    EXPECT(hostClient.status().config.dryerTargetRH == 25, "the screen does not show the new setting at once");
    runFor(p, 1000);
    EXPECT(stateMachine.config.dryerTargetRH == 25, "setting did not reach the controller");
    EXPECT(hostClient.status().config.dryerTargetRH == 25, "echo after the change is wrong");

    static PanelDiag d;
    hostClient.diag(d);
    runFor(p, 1500);
    hostClient.diag(d);
    EXPECT(strcmp(d.firmware, FIRMWARE_VERSION) == 0, "admin diag did not arrive: %s", d.firmware);

    for (int i = 0; i < 12; ++i) hostClient.clockAdjust(ClockField::MINUTE, +1);  // fast presses
    hostClient.clockAdjust(ClockField::HOUR, -1);
    hostClient.clockCommit();
    runFor(p, 3000);
    EXPECT(hostClockAdjustSum[(int)ClockField::MINUTE] == 12 && hostClockAdjustSum[(int)ClockField::HOUR] == -1,
           "clock presses lost on the way (minute %d, hour %d)", hostClockAdjustSum[(int)ClockField::MINUTE],
           hostClockAdjustSum[(int)ClockField::HOUR]);
}

static void testPanelClientLostReplyThenStop() {
    panelClientReset("Panel client: START whose reply is lost, then STOP: never restarted, STOP applied once");
    Plant p;
    runFor(p, 40000);
    hostRepliesCut = true;
    hostClient.start(Command::START_PURGE, clientResult);
    runFor(p, 300);  // the START reaches the controller; its reply does not come back
    EXPECT(stateMachine.mode() == SystemMode::PURGE, "START did not reach the controller");
    hostClient.stop();
    EXPECT(clientResults == 1 && clientAccepted == 0, "the waiting start was not cancelled by STOP");
    runFor(p, 1000);  // STOP resent several times, every reply lost
    hostRepliesCut = false;
    runFor(p, 5000);
    EXPECT(idle(), "the purge is running after STOP (mode %s)", systemModeName(stateMachine.mode()));
    EXPECT(logCount("Panel: start") == 1, "START applied %u times", (unsigned)logCount("Panel: start"));
    EXPECT(logCount("Panel: STOP") == 1, "STOP applied %u times", (unsigned)logCount("Panel: STOP"));

    // The same at the frame level, without the client's cancel: a resent START after a STOP.
    PanelStartMsg s = {20, PANEL_START_PURGE};
    request(PANEL_START, &s, sizeof(s));
    runFor(p, 300);
    PanelStopMsg st = {21};
    request(PANEL_STOP, &st, sizeof(st));
    runFor(p, 300);
    request(PANEL_START, &s, sizeof(s));
    runFor(p, 1000);
    EXPECT(idle(), "a START resent after a STOP restarted the cycle");
}

static void testPanelClientLinkLoss() {
    panelClientReset("Panel client: cable cut shows no link and refuses starts; STOP waits and goes through");
    Plant p; p.model = dryingModel;
    runFor(p, 40000);
    hostClient.start(Command::START_RECHARGE, clientResult);
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    hostCableCut = true;
    runFor(p, PANEL_LINK_LOST_MS + 500);
    EXPECT(!hostClient.linkUp(), "link still up with the cable cut");
    NetworkReport disconnected;
    EXPECT(!hostClient.networkReport(disconnected), "network controls still enabled after link loss");
    EXPECT(strcmp(hostClient.status().statusText, "No link to the controller") == 0, "status: %s",
           hostClient.status().statusText);
    EXPECT(!hostClient.status().toShownOk, "old humidity still shown as valid");
    EXPECT(hostClient.status().running, "running flag lost: the STOP button would disappear");
    const int before = clientResults;
    hostClient.start(Command::START_PURGE, clientResult);
    EXPECT(clientResults == before + 1 && clientReason == "No link to the controller.",
           "a start without a link was not refused at once: %s", clientReason.c_str());
    hostClient.stop();
    runFor(p, 3000);
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE && !logHas("Panel: STOP"), "STOP crossed a cut cable");
    hostCableCut = false;
    runFor(p, 1000);
    EXPECT(logCount("Panel: STOP") == 1, "STOP not delivered once after the cable came back");
    EXPECT(hostClient.linkUp(), "link did not come back");
    runFor(p, 2000);
    const char* m = hostClient.takeStopMessage();
    EXPECT(m != nullptr && strstr(m, "Ending the Recharge") != nullptr, "no cool-down message on the panel");
    runFor(p, 2000);
    EXPECT(hostClient.takeStopMessage() == nullptr, "the message was shown twice");
}

static void testPanelFrames() {
    reset("Panel link frames: round trip with zeros and long runs, bad CRC, split and joined, boot noise");
    if (skipping) return;
    uint8_t payload[600];
    for (size_t i = 0; i < sizeof(payload); ++i) payload[i] = (i % 97 == 0) ? 0 : (uint8_t)(i * 7 + 1);
    memset(payload + 100, 0xAB, 300);  // one run longer than 254 non-zero bytes
    const std::vector<uint8_t> w = wireFrame(PANEL_DIAG, 0x1234, payload, sizeof(payload));
    EXPECT(!w.empty() && w.front() == 0 && w.back() == 0, "frame not delimited by 0x00");
    size_t zeros = 0;
    for (size_t i = 1; i + 1 < w.size(); ++i) if (w[i] == 0) zeros++;
    EXPECT(zeros == 0, "a 0x00 inside the COBS body");

    PanelLinkReader r;
    int got = 0;
    for (uint8_t b : w) if (r.feed(b)) got++;  // also covers a frame split into single bytes
    EXPECT(got == 1, "round trip delivered %d frames", got);
    EXPECT(r.frame().type == PANEL_DIAG && r.frame().seq == 0x1234 && r.frame().length == sizeof(payload) &&
               memcmp(r.frame().payload, payload, sizeof(payload)) == 0,
           "round trip changed the frame");

    std::vector<uint8_t> bad = w;
    bad[bad.size() / 2] ^= 0x10;  // one flipped bit
    const uint32_t badBefore = r.badFrames();
    got = 0;
    for (uint8_t b : bad) if (r.feed(b)) got++;
    EXPECT(got == 0 && r.badFrames() == badBefore + 1, "a corrupted frame was delivered");

    // Boot text, then two frames back to back with no gap.
    const char* boot = "ESP-ROM:esp32s3-20210327\r\nrst:0x15 (USB_UART_CHIP_RESET)\r\n";
    std::vector<uint8_t> stream(boot, boot + strlen(boot));
    PanelStopMsg s = {7};
    std::vector<uint8_t> a = wireFrame(PANEL_STOP, 1, &s, sizeof(s));
    std::vector<uint8_t> b2 = wireFrame(PANEL_STOP, 2, &s, sizeof(s));
    stream.insert(stream.end(), a.begin(), a.end());
    stream.insert(stream.end(), b2.begin() + 1, b2.end());  // the shared 0x00 between them
    std::vector<uint16_t> seqs;
    for (uint8_t b : stream) if (r.feed(b)) seqs.push_back(r.frame().seq);
    EXPECT(seqs.size() == 2 && seqs[0] == 1 && seqs[1] == 2, "boot noise or joined frames lost a frame (%u)",
           (unsigned)seqs.size());

    // A run of garbage longer than the buffer, then a good frame: recovers.
    for (int i = 0; i < 3000; ++i) r.feed((uint8_t)(1 + i % 200));
    got = 0;
    for (uint8_t b : a) if (r.feed(b)) got++;
    EXPECT(got == 1, "reader did not recover after an overlong run");

    uint8_t big[PANEL_LINK_MAX_PAYLOAD + 1] = {};
    uint8_t out[PANEL_LINK_MAX_WIRE + 16];
    EXPECT(panelLinkEncode(1, PANEL_DIAG, 0, big, sizeof(big), out, sizeof(out)) == 0, "oversize payload encoded");
    EXPECT(sizeof(PanelDiagMsg) <= PANEL_LINK_MAX_PAYLOAD && sizeof(PanelEventMsg) <= PANEL_LINK_MAX_PAYLOAD,
           "a message does not fit a frame");
}

static void testPanelLinkCommands() {
    panelLinkReset("Panel link: status per request, start applied once, refusal reason, STOP across versions");
    Plant p; p.model = dryingModel;
    runFor(p, 40000);
    PanelStatusMsg st = {};
    std::vector<PanelFrame> rep = poll(0);
    EXPECT(rep.size() == 1 && statusOf(rep, st), "no single STATUS reply to a poll");
    EXPECT(rep.size() == 1 && rep[0].seq == hostPanelSeq, "reply seq does not match the request");
    EXPECT(st.mode == (uint8_t)SystemMode::IDLE && !(st.flags & PANEL_ST_RUNNING), "status not idle");

    PanelStartMsg start = {5, PANEL_START_PURGE};
    EXPECT(statusOf(request(PANEL_START, &start, sizeof(start)), st), "no status after START");
    EXPECT(st.lastCmdId == 5 && st.lastResult == PANEL_RESULT_ACCEPTED, "START not accepted (id %u result %u)",
           st.lastCmdId, st.lastResult);
    statusOf(request(PANEL_START, &start, sizeof(start)), st);  // the panel resends until it sees the result
    runFor(p, 500);
    EXPECT(stateMachine.mode() == SystemMode::PURGE, "purge did not start");
    EXPECT(logCount("Panel: start") == 1, "a resent START was applied %u times", (unsigned)logCount("Panel: start"));

    PanelStartMsg again = {6, PANEL_START_RECHARGE};
    statusOf(request(PANEL_START, &again, sizeof(again)), st);
    EXPECT(st.lastCmdId == 6 && st.lastResult == PANEL_RESULT_REFUSED && st.lastReason[0] != '\0',
           "a start while running was not refused with a reason");

    PanelStartMsg wrongVersion = {7, PANEL_START_RECHARGE};
    statusOf(request(PANEL_START, &wrongVersion, sizeof(wrongVersion), PANEL_LINK_VERSION + 1), st);
    EXPECT((st.flags & PANEL_ST_VERSION_BAD) && st.lastCmdId == 6, "a START with the wrong version was acted on");

    PanelStopMsg stop = {8};
    statusOf(request(PANEL_STOP, &stop, sizeof(stop), PANEL_LINK_VERSION + 1), st);
    runFor(p, 500);
    EXPECT(idle(), "a STOP with the wrong version was not acted on");
    EXPECT(logHas("Stop: S01 USER"), "panel STOP not logged as S01");
    EXPECT(st.lastCmdId == 8 && st.lastResult == PANEL_RESULT_ACCEPTED, "STOP result not reported");

    PanelSettingsMsg set = {9, 9, 0, 40, 1};  // out of range: clamped like the setup screens
    request(PANEL_SETTINGS, &set, sizeof(set));
    EXPECT(stateMachine.config.dryerOnMinutes == 5 && stateMachine.config.dryerOffHours == 1 &&
               stateMachine.config.dryerTargetRH == 30 && stateMachine.config.allowAutoRecharge,
           "settings not clamped (%u %u %u)", stateMachine.config.dryerOnMinutes,
           (unsigned)stateMachine.config.dryerOffHours, stateMachine.config.dryerTargetRH);

    std::vector<uint8_t> w = wireFrame(PANEL_START, ++hostPanelSeq, &start, sizeof(start));
    start.cmdId = 10;
    w = wireFrame(PANEL_START, hostPanelSeq, &start, sizeof(start));
    w[w.size() / 2] ^= 0x01;
    panelServerFeed(w.data(), w.size());
    EXPECT(takeReplies().empty(), "the controller answered a corrupted request");
    runFor(p, 500);
    EXPECT(idle(), "a corrupted START was acted on");
}

static void testPanelLinkEventsAndLoss() {
    panelLinkReset("Panel link: stop message resent until seen, diag on request, panel loss is E01 and not a stop");
    Plant p; p.model = dryingModel;
    runFor(p, 40000);
    PanelStartMsg start = {1, PANEL_START_RECHARGE};
    request(PANEL_START, &start, sizeof(start));
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    PanelStopMsg stop = {2};
    request(PANEL_STOP, &stop, sizeof(stop));
    runFor(p, 1000);
    std::vector<PanelFrame> rep = poll(0);
    const PanelFrame* ev = frameOfType(rep, PANEL_EVENT);
    PanelEventMsg e = {};
    if (ev != nullptr) memcpy(&e, ev->payload, sizeof(e));
    EXPECT(ev != nullptr && e.eventId != 0 && strstr(e.text, "Ending the Recharge") != nullptr,
           "no cool-down message sent to the panel");
    EXPECT(frameOfType(poll(0), PANEL_EVENT) != nullptr, "an unseen message was not sent again");
    EXPECT(frameOfType(poll(e.eventId), PANEL_EVENT) == nullptr, "a seen message was sent again");

    rep = poll(e.eventId, true);
    EXPECT(frameOfType(rep, PANEL_DIAG) != nullptr, "no DIAG when the panel asked");
    EXPECT(frameOfType(poll(e.eventId, true), PANEL_DIAG) == nullptr, "DIAG sent faster than its interval");
    runFor(p, PANEL_DIAG_INTERVAL_MS);
    EXPECT(frameOfType(poll(e.eventId, true), PANEL_DIAG) != nullptr, "no DIAG after its interval");

    // The panel goes quiet in the cool down: logged once, the cool down carries on.
    const size_t quietFrom = logMark();
    runFor(p, PANEL_LOSS_MS + 5000);
    const std::string quiet = Serial.log.substr(quietFrom);
    size_t lost = 0;
    for (size_t at = quiet.find("Event: E01 PANEL_LINK_LOST"); at != std::string::npos;
         at = quiet.find("Event: E01 PANEL_LINK_LOST", at + 1)) lost++;
    EXPECT(lost == 1, "E01 logged %u times for one loss", (unsigned)lost);
    EXPECT(!panelServerLinkUp(), "link still shown up");
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE, "panel loss ended the cool down");
    poll(e.eventId);
    EXPECT(panelServerLinkUp() && logHas("Panel link back"), "link did not come back on the next request");
}

static void testDesiccantLock() {
    reset("Desiccant lock: purge and remote dryer refused, local dryer runs a full recharge first");
    Plant p; p.model = dryingModel;
    hostBeadsWet = true;
    runFor(p, 40000);
    EXPECT(!stateMachine.command(Command::START_PURGE), "purge started with the lock set");
    EXPECT(logHas("Desiccant not regenerated.\nRun a full Recharge first."), "purge refusal text missing");
    sendRemote(BRIDGE_MAC, REMOTE_DRYER_MANUAL);
    runFor(p, 500);
    EXPECT(idle(), "a remote dryer started with the lock set");
    EXPECT(logHas("Run a full Recharge at the unit first."), "remote refusal text missing");
    EXPECT(strcmp(stateMachine.statusText(), "Sensors ready, Recharge needed") == 0, "status: %s",
           stateMachine.statusText());
    EXPECT(stateMachine.command(Command::START_DRYER_MANUAL), "local dryer start refused");
    runFor(p, 1000);
    EXPECT(stateMachine.mode() == SystemMode::RECHARGE, "the dryer started without a recharge");
    EXPECT(logHas("Desiccant lock: recharge first, then Dryer Manual"), "redirect not logged");
    EXPECT(runUntil(p, [] { return stateMachine.mode() == SystemMode::DRYER_MANUAL; }, 20UL * 3600000UL),
           "the dryer did not start after the recharge");
    EXPECT(logHas("Recharge complete - resuming previous cycle"), "resume not logged");
    EXPECT(!hostBeadsWet, "lock still set after a passed recharge");
}

static void testRelayTestPulse() {
    reset("Relay test drives exactly one pin for 2 s, blocks starts, then all off");
    Plant p;
    runFor(p, 5000);
    EXPECT(relay.testPulseStart(0, 0, RELAY_TEST_PULSE_MS), "P0.0 pulse refused");
    runFor(p, 100);
    EXPECT(hostXl9535[2] == 0x01 && hostXl9535[3] == 0x00, "outputs %02X %02X, expected 01 00",
           hostXl9535[2], hostXl9535[3]);
    EXPECT((hostXl9535[0] & 0x01) == 0x01, "input register does not show P0.0 high");
    const char* block = stateMachine.startBlockReason(Command::START_PURGE);
    EXPECT(block != nullptr && strstr(block, "relay test") != nullptr, "start not blocked during a pulse");
    EXPECT(!relay.testPulseStart(0, 1, RELAY_TEST_PULSE_MS), "second pulse accepted while one runs");
    runFor(p, RELAY_TEST_PULSE_MS + 100);
    EXPECT(hostXl9535[2] == 0x00 && hostXl9535[3] == 0x00, "outputs not cleared after the pulse");
    EXPECT(relay.testPulseStart(1, 0, RELAY_TEST_PULSE_MS), "P1.0 pulse refused");
    runFor(p, 100);
    EXPECT(hostXl9535[2] == 0x00 && hostXl9535[3] == 0x01, "P1.0 pulse wrote %02X %02X",
           hostXl9535[2], hostXl9535[3]);
    runFor(p, RELAY_TEST_PULSE_MS + 100);
    EXPECT(hostXl9535[3] == 0x00, "port 1 not cleared");
}

static void testDuplicatePacketsCountedOnce() {
    reset("Sensor node sends every packet twice: the controller keeps one copy");
    Plant p; p.repeatPackets = true;
    runFor(p, 20000);
    EXPECT(logCount("ESP-NOW seq 5 ") == 1, "sequence 5 logged %u times", (unsigned)logCount("ESP-NOW seq 5 "));
    EXPECT(logCount("ESP-NOW seq 12 ") == 1, "sequence 12 logged %u times", (unsigned)logCount("ESP-NOW seq 12 "));
    EXPECT(stateMachine.command(Command::START_DRYER_AUTO), "auto start refused with duplicated packets");
}

static void testRelayBusOverlap() {
    reset("CH422G answers at the relay address: read-back test flags it, outputs stay right");
    Plant p;
    runFor(p, 2000);
    char report[120];
    EXPECT(relay.readbackTest(report, sizeof(report)), "two-order read did not recover the writes: %s", report);
    uint8_t t0 = 0, t1 = 0;
    relay.testPulseStart(0, 0, RELAY_TEST_PULSE_MS);
    EXPECT(relay.readPairTrue(0x02, t0, t1) && t0 == 0x01 && t1 == 0x00, "true output read %02X %02X", t0, t1);
    EXPECT(relay.readPairTrue(0x00, t0, t1) && (t0 & 0x01), "true input does not show P0.0 high");
    relay.allOff();
    EXPECT(strstr(report, "wrote A5 5A read 24 58 recovered A5 5A") != nullptr, "report: %s", report);
    EXPECT(hostXl9535[4] == 0x00 && hostXl9535[5] == 0x00, "polarity not restored");
    // The driver never reads back, so K1 and the bits the CH422G clears stay as commanded.
    relay.setChannel(RELAY_BIT_AUX_12V, true);
    relay.fanOn();
    relay.pumpOn();
    EXPECT(hostXl9535[2] == ((1 << RELAY_BIT_AUX_12V) | (1 << RELAY_BIT_FAN) | (1 << RELAY_BIT_PUMP)),
           "outputs %02X after three writes", hostXl9535[2]);
    EXPECT(relay.commandedPort0() == hostXl9535[2], "commanded state differs from the outputs");
    relay.allOff();
    hostCh422Overlap = false;
    EXPECT(relay.readbackTest(report, sizeof(report)), "read-back test failed on a clean bus: %s", report);
    hostCh422Overlap = true;
}

static void testRestartReport() {
    reset("Restart during a cycle: S18 message names the cycle and the cause");
    stateMachine.reportRestart(SystemMode::RECHARGE, "The controller froze and the watchdog restarted it.");
    std::string m = takeMessage();
    EXPECT(m.find("Recharge ended. Code S18") != std::string::npos, "message: %s", m.c_str());
    EXPECT(m.find("watchdog") != std::string::npos, "cause missing: %s", m.c_str());
    stateMachine.reportRestart(SystemMode::IDLE, "The controller crashed and restarted.");
    m = takeMessage();
    EXPECT(m.find("Code S18") != std::string::npos && m.find("ended") == std::string::npos,
           "idle restart message: %s", m.c_str());
}

/* ---------- probe heater scenarios ---------- */

static void testSaturationConfirmedOnDriedProbe() {
    reset("Saturation: the probe is burned off first, then the stop is confirmed (S03)");
    Plant p;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_DRYER_MANUAL), "manual start refused");
    runFor(p, 5000);
    p.toRH = 55.0f;
    EXPECT(runUntil(p, idle, 150000), "no saturation stop");
    EXPECT(logHas("confirm saturation"), "no burn-off before the stop");
    EXPECT(p.toPulses >= 1, "the heater never pulsed (%lu)", (unsigned long)p.toPulses);
    EXPECT(logHas("Stop: S03 SATURATED"), "no S03 stop");
}

static void testWetProbeDoesNotFalseSaturate() {
    reset("Wet probe reads 99% in dry air: the burn-off clears it, no false S03");
    Plant p; p.toRH = 20.0f;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_DRYER_MANUAL), "manual start refused");
    runFor(p, 5000);
    p.toWater = 2;  // condensation one 2-pulse burn-off can clear
    runFor(p, 150000);
    EXPECT(!idle(), "a wet probe stopped the dryer");
    EXPECT(!logHas("Stop: S03"), "false saturation stop");
    EXPECT(p.toWater == 0, "chip still wet (%d)", p.toWater);
    EXPECT(logHas("confirm saturation"), "the wet reading was not checked with a burn-off");
}

static void testProbeTooHotSaturationStops() {
    reset("Probe too hot to heat: saturation stops on the reading, S03, after the wait");
    Plant p; p.toC = 62.0f;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_DRYER_MANUAL), "manual start refused");
    runFor(p, 5000);
    p.toRH = 55.0f;
    EXPECT(runUntil(p, idle, 150000), "no saturation stop");
    EXPECT(p.toPulses == 0, "heater pulsed a 62 C probe (%lu)", (unsigned long)p.toPulses);
    EXPECT(logHas("Stop: S03 SATURATED"), "no S03 stop");
}

static void testPostRechargeSeries() {
    reset("After a recharge both probes are dried every 3 minutes for 30 minutes");
    Plant p;
    runFor(p, 5000);
    probeCareRechargeEnded();
    runFor(p, PROBE_POST_RECHARGE_MS - 60000UL);
    const size_t during = logCount("post-recharge series");
    EXPECT(during >= 2 * 8, "only %u post-recharge burn-offs in 29 min", (unsigned)during);
    EXPECT(p.toPulses >= 8 * PROBE_DRY_PULSES_LONG - 3, "To heater pulsed %lu times", (unsigned long)p.toPulses);
    EXPECT(p.fromPulses >= 8 * PROBE_DRY_PULSES_LONG - 3, "From heater pulsed %lu times", (unsigned long)p.fromPulses);
    EXPECT(!logHas("refused"), "a burn-off was refused");
    runFor(p, 5UL * 60000UL);
    const size_t after = logCount("post-recharge series");
    runFor(p, 10UL * 60000UL);
    EXPECT(logCount("post-recharge series") == after, "series kept running after 30 min");
    EXPECT(logHas("wet history"), "no wet-history drying after the series");
}

static void testIdleCondensationZone() {
    reset("Idle: near the dew point a probe is dried every 10 min; in dry air never");
    Plant p; p.toRH = 90.0f; p.fromRH = 30.0f;  // 90% at 25 C is under 2 C from the dew point
    runFor(p, 35UL * 60000UL);
    EXPECT(logCount("condensation zone") >= 3, "only %u zone burn-offs in 35 min",
           (unsigned)logCount("condensation zone"));
    EXPECT(p.fromPulses == 0, "the dry probe was heated (%lu)", (unsigned long)p.fromPulses);
    EXPECT(idle(), "left idle");
}

static void testDisplayHoldsWhileHeating() {
    reset("Display value stays steady while a probe heats and recovers");
    Plant p; p.toRH = 30.0f;
    runFor(p, 60000);
    float before = 0;
    EXPECT(probeDisplayRH(Probe::TO_ENGINE, before), "no display value");
    float worst = 0;
    probeDry(Probe::TO_ENGINE, PROBE_DRY_PULSES, "test");
    bool sawBusy = false;
    for (int i = 0; i < 2400; ++i) {  // 60 s
        step(p, 25);
        if (probeBusy(Probe::TO_ENGINE)) sawBusy = true;
        float now = 0;
        if (probeDisplayRH(Probe::TO_ENGINE, now)) worst = fmaxf(worst, fabsf(now - before));
    }
    EXPECT(sawBusy, "the probe never went busy");
    EXPECT(worst < 1.5f, "display moved %.1f points during a burn-off", worst);
}

/* ---------- vent pressure reference scenarios (2026-11-25) ---------- */

static void testVentBlockedStopsS20() {
    reset("Blocked vent line (pulse rises far too much): immediate stop S20");
    Plant p; p.model = dryingModel;
    p.flowStep = 800000;  // a finger over the tube, a closed valve
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, 3UL * 3600000UL), "recharge did not stop");
    EXPECT(logHas("Stop: S20 VENT_BLOCKED"), "no S20 stop");
    EXPECT(logHas("BLOCKED"), "pulse not logged as BLOCKED");
    EXPECT(logCount("Vent pressure raw") == 1, "%u pulses judged, expected 1",
           (unsigned)logCount("Vent pressure raw"));
    std::string m = takeMessage();
    EXPECT(m.find("Code S20") != std::string::npos, "message lacks Code S20: %s", m.c_str());
}

static void testVentUnsteadyFailsClosed() {
    reset("Vent pressure jumps around: no pump pulse is ever run, fails closed with S21");
    Plant p; p.model = [](Plant& q) {
        dryingModel(q);
        q.ambientRaw = 4700000 + ((q.seq & 1) ? 30000 : 0);
    };
    EXPECT(startRecharge(p), "recharge start refused");
    bool pumpRan = false;
    const bool stopped = runUntil(p, [&] { if (pumpRelay()) pumpRan = true; return idle(); },
                                  4UL * 3600000UL);
    EXPECT(stopped, "never stopped");
    EXPECT(!pumpRan, "the pump ran with no steady vent reference");
    EXPECT(logHas("Recharge failure VENT_UNSTABLE"), "no vent failure");
    EXPECT(logHas("Stop: S21 VENT_UNSTABLE"), "no S21 stop");
}

static void testIdleDriftDoesNotFakeFailure() {
    reset("Idle vent pressure drifting up 24,000 a minute: weak but real pulses still pass");
    Plant p; p.model = dryingModel;
    p.flowStep = 30000;  // only 1.5x the limit, like the bench on 2026-11-25
    p.model = [](Plant& q) {
        dryingModel(q);
        q.ambientRaw = 4690000 + (int32_t)((hostNowMs - 1000UL) / 1000UL) * 400;
    };
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logCount("OK good") >= 8 || idle(); }, 2UL * 3600000UL),
           "fewer than 8 pulses in 2 h");
    EXPECT(!logHas("NO FLOW"), "drift caused a NO FLOW");
    EXPECT(!logHas("Stop: S09"), "drift stopped the recharge");
    EXPECT(logHas("Vent reference"), "no reference was logged");
}

/* ---------- median vent judging (2026-12-10) ---------- */

static void testSwitchOnSpikeNoS20() {
    reset("One spike at every pump switch-on (2026-12-03 run 2): judged on the median, recharge completes");
    Plant p; p.model = dryingModel;
    p.switchOnSpike = 800000;  // above VENT_PRESSURE_BLOCKED_STEP, one reading per pulse
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, 20UL * 3600000UL), "recharge did not finish in 6 h");
    EXPECT(!logHas("Stop: S20"), "one spike stopped the recharge with S20");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16 stop");
    EXPECT(logHas("(median of"), "the pulse line does not show the median count");
}

static void testStuckValveWithOneHighReading() {
    reset("Valve stuck, one high reading per pulse: the median still stops it S09 at the first pulse");
    Plant p; p.model = dryingModel;
    p.valveStuck = true;
    p.switchOnSpike = 50000;  // 2.5x VENT_PRESSURE_MIN_STEP; the old peak rule passed this pulse
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, 3UL * 3600000UL), "recharge did not stop");
    EXPECT(logHas("Stop: S09 VALVE_SUSPECT"), "no S09 stop");
    EXPECT(logCount("Vent pressure raw") == 1, "%u pulses judged, expected 1", (unsigned)logCount("Vent pressure raw"));
}

static void testPurgeStrayReadingNoStop() {
    reset("One stray high reading in the middle of a purge segment: no stop, the purge finishes");
    Plant p; p.model = dryingModel;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Line purge before the safety samples"); }, 20UL * 3600000UL), "never reached the purge");
    runFor(p, 60000);  // past RECHARGE_PURGE_FLOW_CHECK_AFTER_MS in the first segment
    p.strayAtMs = hostNowMs;
    p.strayRaw = 800000;
    EXPECT(runUntil(p, idle, 3600000UL), "never stopped");
    EXPECT(!logHas("Stop: S20"), "one stray reading stopped the purge with S20");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16 stop");
}

/* ---------- recharge end rule with the ambient sensor (2026-12-10) ---------- */

static const float AMB_RH = 50.0f, AMB_C = 20.0f;
static float satKpa(float c) { return 0.61094f * expf(17.625f * c / (c + 243.04f)); }

/* The 4.3's packet has no ambient field: the test writes the reading the 8DI-8RO would have. */
static void setAmbient(bool valid) {
    sensors.ambientValid = valid;
    if (!valid) return;
    sensors.ambientRH = AMB_RH;
    sensors.ambientTemp = AMB_C;
    sensors.ambientTimestamp = hostNowMs;
}

/* Exhaust at this water ratio against the ambient above while hot (probe at 40 C, so even a ratio
   of 4 is a real RH, 63%); dry and cool once the chamber has cooled. */
static void ratioModel(Plant& p, float ratio) {
    if (p.chamberF >= 240.0f && p.hotSince == 0) p.hotSince = hostNowMs;
    setAmbient(true);
    if (p.hotSince != 0 && p.chamberF < 130.0f) { p.toRH = 10.0f; p.toC = 25.0f; return; }
    p.toC = 40.0f;
    p.toRH = fminf(100.0f, ratio * AMB_RH * satKpa(AMB_C) / satKpa(p.toC));
}

static float hoursHot(const Plant& p) { return p.hotSince == 0 ? 0.0f : (hostNowMs - p.hotSince) / 3600000.0f; }

static void testRatioLoggedButDoesNotEndHotPhase() {
    reset("Water ratio 1.1 from 30 min on: logged, but the hot phase runs the full 8 h (RECHARGE_EARLY_END 0)");
    Plant p;
    p.model = [](Plant& q) { ratioModel(q, hoursHot(q) < 0.5f ? 3.0f : 1.1f); };
    EXPECT(startRecharge(p), "recharge start refused");
    runFor(p, 6UL * 3600000UL);
    EXPECT(hoursHot(p) > 5.0f && stateMachine.mode() == SystemMode::RECHARGE, "the recharge ended early");
    EXPECT(logHas("Recharge ratio 1.10"), "no ratio line");
    EXPECT(!logHas("Recharge end: water ratio"), "the ratio ended the hot phase");
    EXPECT(runUntil(p, idle, 20UL * 3600000UL), "never finished");
    const float hot = hoursHot(p);
    EXPECT(logHas("8h max at temperature"), "not ended by the 8 h max");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16 stop");
    (void)hot;
}

static void testAmbientLostUsesFifteenPercentRule() {
    reset("Ambient reading lost after 20 min hot: today's 15% rule ends the recharge, no ratio end");
    Plant p;
    p.model = [](Plant& q) {
        dryingModel(q);  // To-Engine falls 1 point a minute once hot: 15% after about 75 min
        setAmbient(hoursHot(q) < 0.34f);
    };
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, 20UL * 3600000UL), "never finished");
    EXPECT(logHas("Recharge ratio"), "the ratio was never computed while ambient was there");
    EXPECT(!logHas("Recharge end: water ratio"), "the ratio ended it without an ambient reading");
    EXPECT(logHas("good 3/3"), "the 15%% rule did not end it");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16 stop");
}

/* ---------- audit fixes 2026-12-09 ---------- */

static bool ventUnsteady = false;

static void testVentWaitRestartsAfterDropout() {
    reset("S21: a vent wait cut by a sensor dropout starts over, and a wait that never steadies still ends S21");
    ventUnsteady = false;
    Plant p; p.model = [](Plant& q) {
        dryingModel(q);
        q.ambientRaw = 4700000 + ((ventUnsteady && (q.seq & 1)) ? 30000 : 0);
    };
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 2"); }, 3600000UL), "never reached PULSE_WAIT");
    ventUnsteady = true;
    EXPECT(runUntil(p, [] { return logHas("pulse waits"); }, 120000UL), "the pulse never waited for a reference");
    runFor(p, 90000);  // 90 s of the 120 s wait
    EXPECT(!logHas("VENT_UNSTABLE"), "S21 before the wait ran out");
    const size_t cut = logMark();
    p.toValid = false;
    runFor(p, 5000);
    p.toValid = true;
    EXPECT(logHasAfter(cut, "Recharge pulse cut short"), "the dropout did not cut the waiting pulse");
    EXPECT(runUntil(p, [cut] { return logHasAfter(cut, "Recharge phase 1"); }, 120000UL), "the pulse never restarted");
    const size_t restart = logMark();
    runFor(p, VENT_REF_WAIT_MAX_MS - 20000UL);
    EXPECT(!logHasAfter(restart, "VENT_UNSTABLE"), "S21 fired from the old wait start, without a fresh wait");
    EXPECT(logHasAfter(restart, "pulse waits"), "the restarted pulse did not start a new wait");
    EXPECT(!pumpRelay(), "pump on with no steady reference");
    EXPECT(runUntil(p, idle, 4UL * 3600000UL), "never stopped");
    EXPECT(logHas("Stop: S21 VENT_UNSTABLE"), "a reference that never steadies did not end in S21");
}

static void startSaturatedDryer(Plant& p, Command start) {
    stateMachine.config.allowAutoRecharge = true;
    runFor(p, 40000);
    EXPECT(stateMachine.command(start), "dryer start refused");
    runFor(p, 5000);
    p.toRH = 55.0f;
    EXPECT(runUntil(p, [] { return stateMachine.mode() == SystemMode::RECHARGE; }, 20UL * 60000UL),
           "saturation did not start a recharge");
    p.model = dryingModel;
}

static void testResumeLogsS16() {
    reset("S16 that resumes the dryer: one Stop: line and a log entry, no screen message, dryer runs");
    Plant p;
    startSaturatedDryer(p, Command::START_DRYER_MANUAL);
    EXPECT(runUntil(p, [] { return stateMachine.mode() == SystemMode::DRYER_MANUAL; }, 20UL * 3600000UL),
           "the dryer did not resume");
    EXPECT(logCount("Stop: S16 RECHARGE_COMPLETE mode=Recharge") == 1, "%u S16 Stop: lines",
           (unsigned)logCount("Stop: S16 RECHARGE_COMPLETE mode=Recharge"));
    EXPECT(logHas("Resuming the Dryer Manual cycle"), "the Stop: line does not say the dryer resumed");
    StopEvent last[1];
    EXPECT(logger.recentStops(last, 1) == 1 && last[0].code == (uint8_t)StopReason::RECHARGE_COMPLETE,
           "the stop log does not have S16 as the newest entry");
    EXPECT(takeMessage().empty(), "a stop message popped up while the dryer resumed");
    runFor(p, 60000);
    EXPECT(stateMachine.mode() == SystemMode::DRYER_MANUAL, "the resumed dryer stopped");
}

static void testResumeNeedsItsSensors() {
    reset("Auto Recharge done with From-Engine missing: Auto dryer not resumed, S16 says why (no S06)");
    Plant p;
    startSaturatedDryer(p, Command::START_DRYER_AUTO);
    EXPECT(runUntil(p, [] { return logHas("Recharge phase 7"); }, 20UL * 3600000UL), "never reached the vent purge");
    p.fromValid = false;
    EXPECT(runUntil(p, idle, 3600000UL), "did not stop");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16");
    EXPECT(!logHas("Stop: S06"), "the Auto dryer resumed without From-Engine and stopped S06");
    std::string m = takeMessage();
    EXPECT(m.find("could not resume") != std::string::npos && m.find("Code S16") != std::string::npos,
           "message: %s", m.c_str());
}

static void testRechargeAcrossMillisRollover() {
    // millis() wraps 30 min after the start: in the pulses, with timers and vent waits running.
    reset("millis() rolls over mid-recharge: timers, the vent check and the cool down carry on, ends S16",
          0xFFFFFFFFUL - 30UL * 60000UL);
    Plant p; p.model = dryingModel; p.nextPacketMs = hostNowMs;
    const uint32_t startMs = hostNowMs;
    EXPECT(startRecharge(p), "recharge start refused");
    EXPECT(runUntil(p, idle, 20UL * 3600000UL), "recharge did not finish");
    EXPECT(hostNowMs < startMs, "the clock never wrapped");
    EXPECT(logHas("Stop: S16 RECHARGE_COMPLETE"), "no S16 after the wrap");
    EXPECT(!logHas("VENT_UNSTABLE") && !logHas("HEATUP_TIMEOUT") && !logHas("NO FLOW") && !logHas("HEATER_NO_RISE"),
           "the wrap caused a fault");
}

static void testDryerAcrossMillisRollover() {
    reset("millis() rolls over in a manual dryer: on and rest phases keep their times", 0xFFFFFFFFUL - 60000UL);
    Plant p; p.nextPacketMs = hostNowMs;
    runFor(p, 5000);
    EXPECT(stateMachine.command(Command::START_DRYER_MANUAL), "manual start refused");
    const uint32_t startMs = hostNowMs;
    EXPECT(runUntil(p, [] { return logHas("Manual: resting"); }, 10UL * 60000UL), "the pump phase never ended");
    const uint32_t onMs = hostNowMs - startMs;
    const uint32_t wantMs = (uint32_t)stateMachine.config.dryerOnMinutes * 60000UL;
    EXPECT(onMs + 1000UL >= wantMs && onMs <= wantMs + 1000UL, "pump phase %lu ms, want %lu",
           (unsigned long)onMs, (unsigned long)wantMs);
    EXPECT(hostNowMs < startMs, "the clock never wrapped");
    runFor(p, 100);  // the pump follows the phase on the next pass
    EXPECT(!pumpRelay(), "pump on while resting");
    EXPECT(stateMachine.mode() == SystemMode::DRYER_MANUAL, "the dryer stopped at the wrap");
}

static void testOldPurgeNotRecent() {
    reset("A purge 49.7 days old is not recent (32-bit milliseconds wrapped there)");
    hostSavedPurge = systemClockEpoch() - (time_t)4294968 - 600;  // wraps to about 10 min in 32-bit ms
    stateMachine.begin();
    EXPECT(stateMachine.hasPurgeRecord(), "saved purge not loaded");
    EXPECT(!stateMachine.purgeRecent(), "a 49.7-day-old purge counts as recent");
    EXPECT(stateMachine.purgeAgeMs() == UINT32_MAX, "purge age %lu ms", (unsigned long)stateMachine.purgeAgeMs());
    hostSavedPurge = systemClockEpoch() - 600;
    stateMachine.begin();
    EXPECT(stateMachine.purgeRecent(), "a 10 min old purge is not recent");
}

static void testRechargeTargetBand() {
    reset("Recharge target band 243 F off, 238 F on");
    if (skipping) return;
    Plant p;
    EXPECT(startRecharge(p), "recharge start refused");
    float sampleF = 242.9f;
    p.model = [&](Plant& q) { q.chamberF = sampleF; };
    auto check = [&](float f, bool expected) {
        sampleF = f;
        runFor(p, 1500);
        EXPECT(stateMachine.mode() == SystemMode::RECHARGE && heaterRelay() == expected,
               "unexpected heater state at %.1f F", f);
    };
    // Bracket each threshold to allow for centi-Celsius packet rounding.
    check(242.9f, true);
    check(243.1f, false);
    check(238.1f, false);
    check(237.9f, true);
    check(242.9f, true);
    check(243.1f, false);
}

static void testRechargeEntryWritesNoRelayDirectly() {
    reset("Recharge start: valves open through applyOutputs, heater only from regulateHeater");
    Plant p;
    EXPECT(startRecharge(p), "recharge start refused");
    const size_t mark = logMark();
    step(p, 25);  // the pass that takes the command
    EXPECT(valvesRelay(), "valves not open after the start pass");
    EXPECT(logHasAfter(mark, "Valves OPEN loop"), "the valves were not opened by applyOutputs");
    EXPECT(!heaterRelay(), "heater switched on in the start pass, before regulateHeater ran");
    runFor(p, 2000);
    EXPECT(heaterRelay(), "the heat-up ramp did not start");
}

/* ---------- batch 6 audit fixes 2026-12-09 ---------- */

static void testClockReanchorKeepsSeconds() {
    reset("Software clock: re-anchoring every 60.5 s keeps the sub-second part, also across the millis() wrap");
    for (uint32_t startMs : {1000UL, 0xFFFFFFFFUL - 600000UL}) {
        ClockAnchor anchor;
        const time_t epoch0 = 1795000000;
        anchor.set(epoch0, startMs);
        uint32_t ms = startMs;
        for (int i = 0; i < 240; ++i) {  // 4 hours of re-anchors, 60.5 s apart
            ms += 60500UL;
            anchor.reanchor(ms);
            const time_t want = epoch0 + (time_t)((uint64_t)(ms - startMs) / 1000ULL);
            EXPECT(anchor.now(ms) == want, "start %lu, re-anchor %d: clock %ld, want %ld", (unsigned long)startMs, i,
                   (long)anchor.now(ms), (long)want);
            if (anchor.now(ms) != want) break;
        }
        EXPECT(ms < startMs || startMs == 1000UL, "the wrap was not crossed");
    }
}

static void testRelayTestPulseNotOverwritten() {
    reset("Relay test pulse: the case fan switching on mid-pulse does not overwrite the pin under test");
    const uint8_t pin = 7;
    EXPECT(relay.testPulseStart(0, pin, RELAY_TEST_PULSE_MS), "test pulse refused");
    EXPECT(hostRelayPort0() == (1 << pin), "port 0x%02X at the start of the pulse", hostRelayPort0());
    relay.fanOn();  // what updateFan() does when the chip gets hot
    EXPECT(hostRelayPort0() == (1 << pin), "the fan write replaced the test pin: port 0x%02X", hostRelayPort0());
    hostNowMs += RELAY_TEST_PULSE_MS + 100;
    relay.update();
    EXPECT(hostRelayPort0() == (1 << RELAY_BIT_FAN), "after the pulse the cycle outputs did not return: 0x%02X",
           hostRelayPort0());
    relay.allOff();
    EXPECT(hostRelayPort0() == 0, "allOff left 0x%02X", hostRelayPort0());
}

static void testHeatRequestSkipsStaleAck() {
    reset("Probe dry request after a controller restart: a number equal to the node's old ack is skipped");
    Plant p;
    p.heatAck = 1;  // the sensor node still holds the last number a previous controller session used
    runFor(p, 3000);
    EXPECT(probeDry(Probe::TO_ENGINE, 2, "test"), "probeDry refused");
    runFor(p, 8000);
    EXPECT(p.toPulses >= 1, "the node ignored the request (%lu pulses): its number matched the old ack",
           (unsigned long)p.toPulses);
}

/* ---------- SHT40 probe access (common/sht_probe.h, 8DI-8RO) ---------- */

/* One fake SHT40 on a mux channel. Worst case for the heater: an SHT4x acts on the FIRST byte of
   any write, so a stray 0x24 0x00 (the old SHT3x fallback) fires its heater. */
struct FakeShtBus : public ShtBus {
    uint8_t chipAddress = 0x44;
    bool present = true;
    int corruptReads = 0;   // next N reads come back with a bad CRC
    int shortReads = 0;     // next N reads return too few bytes
    int nackCommands = 0;   // next N measurement commands are not acknowledged
    int heaterFired = 0;    // SHT4x heater commands acted on
    int sht3xToSht4x = 0;   // 0x24 0x00 (the SHT3x measurement) sent to the SHT40
    int commandWrites = 0;  // every write with data (pings do not count)
    uint16_t tWord = 26214, hWord = 24116;  // 25.0 C, 40.0% RH
    bool pending = false;
    uint16_t out0 = 0, out1 = 0;

    bool write(uint8_t address, const uint8_t* data, uint8_t length) override {
        if (!present || address != chipAddress) return false;
        if (length == 0) return true;  // ping
        commandWrites++;
        pending = false;
        const uint8_t c = data[0];
        if (c == 0x39 || c == 0x32 || c == 0x2F || c == 0x24 || c == 0x1E || c == 0x15) heaterFired++;
        if (c == 0x24 && length == 2) sht3xToSht4x++;
        if (c == 0xFD) {
            if (nackCommands > 0) { nackCommands--; return false; }
            pending = true; out0 = tWord; out1 = hWord;
        } else if (c == 0x89) {
            pending = true; out0 = 0x1234; out1 = 0x5678;
        }
        return true;
    }
    bool read(uint8_t address, uint8_t* data, uint8_t length) override {
        if (!present || address != chipAddress || !pending || length != 6) return false;
        pending = false;
        if (shortReads > 0) { shortReads--; return false; }
        data[0] = (uint8_t)(out0 >> 8); data[1] = (uint8_t)out0; data[2] = shtCrc8(data, 2);
        data[3] = (uint8_t)(out1 >> 8); data[4] = (uint8_t)out1; data[5] = shtCrc8(data + 3, 2);
        if (corruptReads > 0) { corruptReads--; data[5] ^= 0x5A; }
        return true;
    }
    void waitMs(uint32_t) override {}
};

static void testShtCrcMatchesSensirion() {
    reset("SHT probe: CRC-8 matches the Sensirion datasheet example (0xBEEF -> 0x92)");
    const uint8_t beef[2] = {0xBE, 0xEF};
    EXPECT(shtCrc8(beef, 2) == 0x92, "crc 0x%02X", shtCrc8(beef, 2));
}

static void testSht40BadFirstReadNoHeater() {
    reset("SHT40 with bad reads while it is being identified: no heater command, found on the next try");
    FakeShtBus bus; ShtProbe probe;
    bus.corruptReads = 2;  // both identification answers fail their CRC
    float rh = 0, t = 0;
    EXPECT(!probe.read(bus, rh, t), "a corrupt read was accepted");
    EXPECT(probe.kind() == ShtKind::NONE, "probe guessed from a failed read (%s)", probe.kindName());
    EXPECT(bus.heaterFired == 0, "heater fired %d times", bus.heaterFired);
    EXPECT(bus.sht3xToSht4x == 0, "0x24 0x00 sent to the SHT40");
    EXPECT(probe.read(bus, rh, t), "good read after the errors failed");
    EXPECT(probe.kind() == ShtKind::SHT4X, "kind %s", probe.kindName());
    EXPECT(fabsf(rh - 40.0f) < 0.1f && fabsf(t - 25.0f) < 0.1f, "read %.2f%% %.2f C", rh, t);
    EXPECT(bus.heaterFired == 0, "heater fired %d times", bus.heaterFired);
}

static void testSht40FailedReadsNeverHeat() {
    reset("SHT40 failed reads (CRC, short, NACK): probe kept, never 0x24 0x00, never the heater");
    FakeShtBus bus; ShtProbe probe;
    float rh = 0, t = 0;
    EXPECT(probe.read(bus, rh, t) && probe.kind() == ShtKind::SHT4X, "SHT40 not found");
    for (int i = 0; i < 20; ++i) {
        if (i % 3 == 0) bus.corruptReads = 1;
        else if (i % 3 == 1) bus.shortReads = 1;
        else bus.nackCommands = 1;
        EXPECT(!probe.read(bus, rh, t), "failed read %d was accepted", i);
        EXPECT(probe.kind() == ShtKind::SHT4X, "probe lost after failed read %d (%s)", i, probe.kindName());
    }
    EXPECT(bus.heaterFired == 0, "heater fired %d times", bus.heaterFired);
    EXPECT(bus.sht3xToSht4x == 0, "0x24 0x00 sent to the SHT40 %d times", bus.sht3xToSht4x);
    EXPECT(probe.read(bus, rh, t), "probe did not recover after the failures");
}

static void testShtHeaterCommandsRefused() {
    reset("SHT probe code refuses every SHT4x heater command, 0x24 0x00 included: nothing reaches the bus");
    FakeShtBus bus;
    uint16_t a = 0, b = 0;
    const uint8_t heater[6] = {0x39, 0x32, 0x2F, 0x24, 0x1E, 0x15};
    for (uint8_t command : heater) {
        const uint8_t one[1] = {command};
        EXPECT(!shtWords(bus, 0x44, one, 1, 10, a, b), "heater command 0x%02X was sent", command);
    }
    const uint8_t sht3xMeasure[2] = {0x24, 0x00};
    EXPECT(!shtWords(bus, 0x44, sht3xMeasure, 2, 16, a, b), "0x24 0x00 was sent");
    EXPECT(bus.commandWrites == 0 && bus.heaterFired == 0, "%d writes reached the bus, heater fired %d times",
           bus.commandWrites, bus.heaterFired);
    const uint8_t measure[1] = {0xFD};
    EXPECT(shtWords(bus, 0x44, measure, 1, 10, a, b) && bus.commandWrites == 1, "a measurement was refused");
}

static void testShtProbeReplugFoundAgain() {
    reset("SHT40 unplugged and plugged back in: forgotten, then found again without a heater command");
    FakeShtBus bus; ShtProbe probe;
    float rh = 0, t = 0;
    EXPECT(probe.read(bus, rh, t) && probe.kind() == ShtKind::SHT4X, "SHT40 not found");
    bus.present = false;
    EXPECT(!probe.read(bus, rh, t), "read from an unplugged probe");
    EXPECT(probe.kind() == ShtKind::NONE, "unplugged probe still %s", probe.kindName());
    bus.present = true;
    EXPECT(probe.read(bus, rh, t) && probe.kind() == ShtKind::SHT4X, "SHT40 not found after the replug");
    uint32_t serial = 0;
    EXPECT(probe.readSerial(bus, serial) && serial == 0x12345678UL, "serial 0x%08lX", (unsigned long)serial);
    EXPECT(bus.heaterFired == 0, "heater fired %d times", bus.heaterFired);
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);  // show progress even if a scenario hangs
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-v") == 0) Serial.echo = true;
        else if (strcmp(argv[i], "--only") == 0 && i + 1 < argc) onlyFilter = argv[++i];
    }
    testNormalRecharge();
    testNodeSilentMidPulse();
    testShortDropoutRecovers();
    testNoPressureAtStart();
    testPressureLostWhileHeating();
    testValveStuck();
    testValveSticksInCooldown();
    testValveSticksInPurge();
    testPurgeLineBlocked();
    testToEngineLostInCooldown();
    testHeaterDeadAtStart();
    testHeaterDiesWhileHolding();
    testWeakHeater();
    testThermalTrip();
    testDryerDropoutGrace();
    testAutoDryerSamples();
    testAutoRechargeBlocked();
    testLegacyRadioStatus();
    testRemoteStop();
    testPurgeOpensFromValveOnly();
    testBenchPurgeDeadline();
    testPurgeMaxTime();
    testFailureDuringSafetyCheck();
    testMaxRunTime();
    testFlakyPressure();
    testFlakyToEngine();
    testRemoteRechargeRefused();
    testStrangerStartIgnored();
    testStrangerStopAccepted();
    testRemoteDryerNeverArmsAutoRecharge();
    testRemoteCannotChangeAutoRechargeSetting();
    testLocalDryerArmsAutoRecharge();
    testStopDuringRechargeCoolsFirst();
    testRemoteStopDuringRecharge();
    testDesiccantLock();
    testSoakAndPumpStages();
    testStopThenWetSamplesLockStays();
    testStopDuringPurgeEndsAtOnce();
    testAdminForceCooldown();
    testAdminEndCycle();
    testRelayTestPulse();
    testDuplicatePacketsCountedOnce();
    testRelayBusOverlap();
    testRestartReport();
    testSaturationConfirmedOnDriedProbe();
    testWetProbeDoesNotFalseSaturate();
    testProbeTooHotSaturationStops();
    testPostRechargeSeries();
    testIdleCondensationZone();
    testDisplayHoldsWhileHeating();
    testVentBlockedStopsS20();
    testVentUnsteadyFailsClosed();
    testIdleDriftDoesNotFakeFailure();
    testSwitchOnSpikeNoS20();
    testStuckValveWithOneHighReading();
    testPurgeStrayReadingNoStop();
    testRatioLoggedButDoesNotEndHotPhase();
    testAmbientLostUsesFifteenPercentRule();
    testVentWaitRestartsAfterDropout();
    testResumeLogsS16();
    testResumeNeedsItsSensors();
    testRechargeAcrossMillisRollover();
    testDryerAcrossMillisRollover();
    testOldPurgeNotRecent();
    testRechargeTargetBand();
    testRechargeEntryWritesNoRelayDirectly();
    testClockReanchorKeepsSeconds();
    testRelayTestPulseNotOverwritten();
    testHeatRequestSkipsStaleAck();
    testShtCrcMatchesSensirion();
    testSht40BadFirstReadNoHeater();
    testSht40FailedReadsNeverHeat();
    testShtHeaterCommandsRefused();
    testShtProbeReplugFoundAgain();
    testPanelStartStopAndRefusal();
    testPanelSettingsAndAdmin();
    testPanelFrames();
    testPanelLinkCommands();
    testPanelLinkEventsAndLoss();
    testPanelClientCommands();
    testPanelClientLostReplyThenStop();
    testPanelClientLinkLoss();
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
