/* Heltec command path. A radio command is only a request.
   Starts still go through StateMachine::command().

   Remote rules (user decision 2026-11-24):
   - Recharge cannot be started remotely. Nobody at a phone can see whether
     the unit is somewhere safe to get hot and expel water.
   - A remote dryer start never arms Auto Recharge, for the same reason. The
     Auto Recharge setting is changed only on the touch screen.
   - Starts are accepted only from the radio bridge (REMOTE_BRIDGE_MAC).
     ESP-NOW is unencrypted, so a MAC check stops accidents and stray
     devices, not a determined attacker.
   - STOP is accepted from any sender: stopping is always the safe direction. */

#include "radio_link.h"
#include "engine_heat.h"
#include "config.h"
#include "link_packet.h"
#include "relay.h"
#include "probe_care.h"
#include "humidity.h"
#include "sensors.h"
#include "statemachine.h"
#include <esp_now.h>
#include <math.h>
#include <string.h>

static portMUX_TYPE linkMux = portMUX_INITIALIZER_UNLOCKED;
static LinkCommand pendingCommand = {};
static volatile bool commandPending = false;
static bool pendingFromBridge = false;
static uint8_t pendingMac[6] = {};
static volatile uint32_t ignoredCommands = 0;  // starts from unknown senders
static uint32_t ignoredReported = 0;
static uint8_t ignoredMac[6] = {};
static uint8_t peerMac[6] = {};
static bool peerKnown = false;
static bool peerAdded = false;
static uint16_t statusSequence = 0;
static uint32_t lastStatusMs = 0;
static uint32_t lastStatusKey = 0xFFFFFFFFUL;  // statusKey() of the last status sent

static const uint8_t BRIDGE_MAC[6] = REMOTE_BRIDGE_MAC;

static bool isBridge(const uint8_t *mac) {
#if REMOTE_REQUIRE_BRIDGE_MAC
    return mac != nullptr && memcmp(mac, BRIDGE_MAC, 6) == 0;
#else
    return mac != nullptr;
#endif
}

static void copyText(char *dest, size_t size, const char *text) {
    size_t out = 0;
    if (text == nullptr) text = "";
    while (text[0] != '\0' && out + 1 < size) {
        char c = text[0];
        if (c == '\n' || c == '\r') c = ' ';
        dest[out++] = c;
        ++text;
    }
    dest[out] = '\0';
}

/* The peer is written from the ESP-NOW callback (radioLinkNotePeer) and used by the main
   loop, so every access goes through linkMux (2026-12-09). The main loop works on a copy. */
static bool peerSnapshot(uint8_t mac[6], bool &added) {
    portENTER_CRITICAL(&linkMux);
    const bool known = peerKnown;
    memcpy(mac, peerMac, 6);
    added = peerAdded;
    portEXIT_CRITICAL(&linkMux);
    return known;
}

static bool peerIsKnown() {
    uint8_t mac[6];
    bool added = false;
    return peerSnapshot(mac, added);
}

static bool ensurePeer(uint8_t mac[6]) {
    bool added = false;
    if (!peerSnapshot(mac, added)) return false;
    if (added) return true;
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, mac, 6);
    peer.channel = AEROSENTRY_ESPNOW_CHANNEL;
    peer.encrypt = false;
    const esp_err_t result = esp_now_add_peer(&peer);  // not inside the critical section
    const bool ok = result == ESP_OK || result == ESP_ERR_ESPNOW_EXIST;
    if (ok) {
        portENTER_CRITICAL(&linkMux);
        if (memcmp(peerMac, mac, 6) == 0) peerAdded = true;  // the peer may have changed meanwhile
        portEXIT_CRITICAL(&linkMux);
    }
    return ok;
}

static void sendPacket(const uint8_t *data, size_t length) {
    uint8_t mac[6];
    if (!ensurePeer(mac)) return;
    esp_now_send(mac, data, length);
}

static void buildStatus(LinkStatus &status) {
    status = {};
    status.magic = AEROSENTRY_LINK_MAGIC;
    status.kind = LINK_KIND_STATUS;
    status.mode = (uint8_t)stateMachine.mode();
    if (stateMachine.pumpOn()) status.flags |= LINK_FLAG_PUMP;
    if (stateMachine.heaterOn()) status.flags |= LINK_FLAG_HEATER;
    if (stateMachine.fanOn()) status.flags |= LINK_FLAG_FAN;
    if (toEngineReady()) status.flags |= LINK_FLAG_TO;
    if (fromEngineReady()) status.flags |= LINK_FLAG_FROM;
    if (chamberReady()) status.flags |= LINK_FLAG_CHAMBER;
    if (stateMachine.isRunning()) status.flags |= LINK_FLAG_RUNNING;
    if (relay.isReady()) status.flags |= LINK_FLAG_RELAYS;
    if (stateMachine.valveOpen()) status.flags2 |= LINK_FLAG_VALVE >> 8;
    // While a cycle runs this says whether THIS cycle may start a recharge.
    const bool autoRecharge = stateMachine.isRunning() ? stateMachine.autoRechargeArmed()
                                                       : stateMachine.config.allowAutoRecharge;
    if (autoRecharge) status.flags2 |= LINK_FLAG_AUTO_RECHARGE >> 8;
#ifdef AEROSENTRY_BOARD_8DI8RO
    // The validity transition is part of statusKey so loss and recovery are sent immediately.
    if (ambientReady() && isfinite(sensors.ambientTemp) && sensors.ambientTemp >= -3276.7f &&
        sensors.ambientTemp <= 3276.7f && sensors.ambientRH >= 0.0f && sensors.ambientRH <= 100.0f)
        status.flags2 |= LINK_FLAG_AMBIENT >> 8;
#endif
    if (engineHeatActive()) status.flags2 |= LINK_FLAG_ENGINE_HEAT >> 8;
    if (engineHeatOutputOn()) status.flags2 |= LINK_FLAG_ENGINE_HEAT_ON >> 8;
    status.toRhCenti = (status.flags & LINK_FLAG_TO) ? (int16_t)(sensors.toEngineRH * 100.0f) : -1;
    status.fromRhCenti = (status.flags & LINK_FLAG_FROM) ? (int16_t)(sensors.fromEngineRH * 100.0f) : -1;
    if (status.flags & LINK_FLAG_CHAMBER) {
        const float f = sensors.chamberTemp * 9.0f / 5.0f + 32.0f;
        status.chamberFTimes10 = (int16_t)(f * 10.0f);
    } else {
        status.chamberFTimes10 = -1;
    }
    const float chip = stateMachine.chipTempC();
    status.chipCTimes10 = (chip == chip) ? (int16_t)(chip * 10.0f) : -1;
}

// Numeric readings and legacy sensor validity use REMOTE_STATUS_INTERVAL_MS.
static uint32_t statusKey(const LinkStatus &status) {
    const uint8_t sensorFlags = LINK_FLAG_TO | LINK_FLAG_FROM | LINK_FLAG_CHAMBER;
    return ((uint32_t)status.mode << 16) | ((uint32_t)status.flags2 << 8) |
           (uint8_t)(status.flags & ~sensorFlags);
}

static bool radioEnabled = true;
static uint32_t lastBridgeMs;
void radioLinkEnable(bool enabled) {
    portENTER_CRITICAL(&linkMux);
    radioEnabled = enabled;
    portEXIT_CRITICAL(&linkMux);
}
bool radioLinkRecent() {
    portENTER_CRITICAL(&linkMux);
    bool recent = peerKnown && millis() - lastBridgeMs < NETWORK_PEER_MS;
    portEXIT_CRITICAL(&linkMux);
    return recent;
}

static void sendStatus() {
    if (!radioEnabled) return;
    LinkStatus status;
    buildStatus(status);
    status.sequence = statusSequence++;
#ifdef AEROSENTRY_BOARD_8DI8RO
    LinkStatusCorrected packet = {{status, INT16_MIN, UINT16_MAX}, -1, -1};
    if (status.flags2 & (LINK_FLAG_AMBIENT >> 8)) {
        packet.ambient.ambientCTimes10 = (int16_t)lroundf(sensors.ambientTemp * 10.0f);
        packet.ambient.ambientRhCenti = (uint16_t)lroundf(sensors.ambientRH * 100.0f);
        float rh;
        if (probeDisplayRH(Probe::TO_ENGINE, rh)) packet.toAtAmbientCenti = displayRhCenti(rh);
        if (probeDisplayRH(Probe::FROM_ENGINE, rh)) packet.fromAtAmbientCenti = displayRhCenti(rh);
    }
    sendPacket((const uint8_t *)&packet, sizeof(packet));
#else
    sendPacket((const uint8_t *)&status, sizeof(status));
#endif
    lastStatusMs = millis();
    lastStatusKey = statusKey(status);
}

static uint8_t clampByte(uint8_t value, uint8_t low, uint8_t high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static void applyCommand(const LinkCommand &command, bool fromBridge, const uint8_t *mac) {
    LinkAck ack = {};
    ack.magic = AEROSENTRY_LINK_MAGIC;
    ack.kind = LINK_KIND_ACK;
    ack.command = command.command;
    ack.sequence = command.sequence;
    ack.accepted = 0;

    Command mapped = Command::NONE;
    switch (command.command) {
        case REMOTE_PURGE: mapped = Command::START_PURGE; break;
        case REMOTE_DRYER_MANUAL: mapped = Command::START_DRYER_MANUAL; break;
        case REMOTE_DRYER_AUTO: mapped = Command::START_DRYER_AUTO; break;
        case REMOTE_RECHARGE: mapped = Command::START_RECHARGE; break;
        case REMOTE_STOP: mapped = Command::STOP_REMOTE; break;
        default: break;
    }

    if (command.command == REMOTE_ENGINE_HEAT_OFF) {
        const bool was = engineHeatActive();
        engineHeatStop(true);
        ack.accepted = 1;
        copyText(ack.text, sizeof(ack.text), was ? "Engine Heat stopped." : "Engine Heat was not running.");
        if (!fromBridge) return;  // no reply to an unknown sender
    } else if (command.command == REMOTE_ENGINE_HEAT_ON) {
        if (!relay.isReady()) {
            copyText(ack.text, sizeof(ack.text), "Relay board is not connected. Start refused.");
        } else {
            const char* block = engineHeatStartSaved();
            ack.accepted = block == nullptr ? 1 : 0;
            copyText(ack.text, sizeof(ack.text), block == nullptr ? "Engine Heat started with the saved settings." : block);
        }
    } else if (mapped == Command::STOP_REMOTE) {
        const bool wasRunning = stateMachine.isRunning();
        const bool recharge = stateMachine.mode() == SystemMode::RECHARGE;
        stateMachine.command(Command::STOP_REMOTE);
        ack.accepted = 1;
        // A recharge cools down with the valves venting before it goes Idle (user, 2026-12-02).
        copyText(ack.text, sizeof(ack.text),
                 recharge ? "Stop accepted. Recharge cools down first, venting outside."
                          : (wasRunning ? "Stop accepted." : "Already idle. Outputs off."));
        if (!fromBridge) {
            Serial.printf("Remote STOP from %02X:%02X:%02X:%02X:%02X:%02X (not the bridge) accepted\n",
                          mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            return;  // no reply to an unknown sender
        }
    } else if (mapped == Command::NONE) {
        copyText(ack.text, sizeof(ack.text), "Unknown command.");
    } else if (mapped == Command::START_RECHARGE && !REMOTE_RECHARGE_ALLOWED) {
        copyText(ack.text, sizeof(ack.text), "Recharge must be started at the unit, after its safety check.");
    } else if (!relay.isReady()) {
        copyText(ack.text, sizeof(ack.text), "Relay board is not connected. Start refused.");
    } else {
        const char *block = stateMachine.startBlockReason(mapped, CommandSource::REMOTE);
        if (block != nullptr) {
            copyText(ack.text, sizeof(ack.text), block);
        } else {
            // Settings change only for an accepted start. Auto Recharge is never
            // set from here; remote starts run with it off (CommandSource::REMOTE).
            stateMachine.config.dryerOnMinutes = clampByte(command.dryerOnMinutes, 1, 5);
            stateMachine.config.dryerOffHours = clampByte(command.dryerOffHours, 1, 3);
            stateMachine.config.dryerTargetRH = clampByte(command.dryerTargetRH, 15, 30);
            if (stateMachine.command(mapped, CommandSource::REMOTE)) {
                ack.accepted = 1;
                const bool dryer = mapped == Command::START_DRYER_MANUAL ||
                                   mapped == Command::START_DRYER_AUTO;
                copyText(ack.text, sizeof(ack.text),
                         dryer && stateMachine.config.allowAutoRecharge
                             ? "Start accepted. Auto Recharge stays off for remote starts."
                             : "Start accepted.");
            } else {
                copyText(ack.text, sizeof(ack.text), "Start refused.");
            }
        }
    }

    sendPacket((const uint8_t *)&ack, sizeof(ack));
    Serial.printf("Remote ack seq %u accepted %u: %s\n", ack.sequence, ack.accepted, ack.text);
    sendStatus();
}

void radioLinkNotePeer(const uint8_t *mac) {
    if (mac == nullptr || !isBridge(mac)) return;  // only the bridge gets status replies
    portENTER_CRITICAL(&linkMux);
    lastBridgeMs = millis();
    if (!(peerKnown && memcmp(peerMac, mac, 6) == 0)) {
        memcpy(peerMac, mac, 6);
        peerKnown = true;
        peerAdded = false;
    }
    portEXIT_CRITICAL(&linkMux);
}

void radioLinkAccept(const uint8_t *mac, const uint8_t *data, int len) {
    if (data == nullptr || mac == nullptr || len != (int)sizeof(LinkCommand)) return;
    LinkCommand incoming;
    memcpy(&incoming, data, sizeof(incoming));
    if (incoming.magic != AEROSENTRY_LINK_MAGIC || incoming.kind != LINK_KIND_COMMAND) return;
    const bool fromBridge = isBridge(mac);
    if (!fromBridge && incoming.command != REMOTE_STOP) {
        portENTER_CRITICAL(&linkMux);
        ignoredCommands++;
        memcpy(ignoredMac, mac, 6);
        portEXIT_CRITICAL(&linkMux);
        return;
    }
    radioLinkNotePeer(mac);
    portENTER_CRITICAL(&linkMux);
    // The preference cannot disable STOP or the paired heater-off path.
    if (!radioEnabled && incoming.command != REMOTE_STOP && incoming.command != REMOTE_ENGINE_HEAT_OFF) {
        portEXIT_CRITICAL(&linkMux);
        return;
    }
    pendingCommand = incoming;
    pendingFromBridge = fromBridge;
    memcpy(pendingMac, mac, 6);
    commandPending = true;
    portEXIT_CRITICAL(&linkMux);
}

void radioLinkUpdate() {
    LinkCommand command = {};
    bool haveCommand = false;
    bool fromBridge = false;
    uint8_t mac[6] = {};
    uint32_t ignored = 0;
    uint8_t strangerMac[6] = {};
    portENTER_CRITICAL(&linkMux);
    if (commandPending) {
        command = pendingCommand;
        fromBridge = pendingFromBridge;
        memcpy(mac, pendingMac, 6);
        commandPending = false;
        haveCommand = true;
    }
    ignored = ignoredCommands;
    memcpy(strangerMac, ignoredMac, 6);
    portEXIT_CRITICAL(&linkMux);

    if (ignored != ignoredReported) {
        ignoredReported = ignored;
        Serial.printf("Remote start from %02X:%02X:%02X:%02X:%02X:%02X ignored (not the bridge), %lu so far\n",
                      strangerMac[0], strangerMac[1], strangerMac[2], strangerMac[3], strangerMac[4],
                      strangerMac[5], (unsigned long)ignored);
    }
    if (haveCommand && (radioEnabled || command.command == REMOTE_STOP ||
                        command.command == REMOTE_ENGINE_HEAT_OFF)) {
        applyCommand(command, fromBridge, mac);
    } else if (radioEnabled && peerIsKnown()) {
        LinkStatus status;
        buildStatus(status);
        if (statusKey(status) != lastStatusKey || millis() - lastStatusMs >= REMOTE_STATUS_INTERVAL_MS) {
            sendStatus();
        }
    }
}
