/* ========================================================================
   ESP-NOW RECEIVER — shared by both boards (split out of sensors.cpp, 2026-12-10)
   Radio start on a fixed channel, the bridge's beacons (hear test) and link
   packets, and on the 4.3 the sensor node's SensorPacket. The callback runs
   in the Wi-Fi task: it only copies under sensorMux; the loop takes the copy.
   ======================================================================== */

#include "espnow_rx.h"
#include "config.h"
#include "link_beacon.h"
#include "link_packet.h"
#include "radio_link.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>

static portMUX_TYPE sensorMux = portMUX_INITIALIZER_UNLOCKED;
static SensorPacket latestPacket = {};
static volatile bool packetReady = false;
static LinkBeacon latestBeacon = {};
static uint8_t beaconMac[6] = {};
static volatile bool beaconReady = false;
static bool radioReady = false;
static bool takeSensors = false;

static void onEspNowReceive(const uint8_t *mac, const uint8_t *data, int len) {
    if (data == nullptr) return;

    /* Hear test only. A beacon must not update sensor state or start a cycle. */
    if (len == (int)sizeof(LinkBeacon)) {
        LinkBeacon incoming;
        memcpy(&incoming, data, sizeof(incoming));
        if (incoming.magic == AEROSENTRY_BEACON_MAGIC && incoming.kind == AEROSENTRY_BEACON_KIND) {
            portENTER_CRITICAL(&sensorMux);
            latestBeacon = incoming;
            if (mac != nullptr) memcpy(beaconMac, mac, sizeof(beaconMac));
            beaconReady = true;
            portEXIT_CRITICAL(&sensorMux);
            radioLinkNotePeer(mac);
            return;
        }
    }

    if (len >= 2 && data[0] == AEROSENTRY_LINK_MAGIC) {
        radioLinkAccept(mac, data, len);
        return;
    }

    if (!takeSensors || len != (int)sizeof(SensorPacket)) return;

    SensorPacket incoming;
    memcpy(&incoming, data, sizeof(incoming));
    if (incoming.version != AEROSENTRY_PACKET_VERSION) return;

    portENTER_CRITICAL(&sensorMux);
    latestPacket = incoming;
    packetReady = true;
    portEXIT_CRITICAL(&sensorMux);
}

bool espnowBegin(bool takeSensorPackets) {
    takeSensors = takeSensorPackets;
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE);
    if (esp_wifi_set_channel(AEROSENTRY_ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
        Serial.println(F("ESP-NOW channel set failed"));
        return false;
    }
    if (esp_now_init() != ESP_OK) {
        Serial.println(F("ESP-NOW init failed"));
        return false;
    }
    if (esp_now_register_recv_cb(onEspNowReceive) != ESP_OK) {
        Serial.println(F("ESP-NOW receive callback failed"));
        return false;
    }
    radioReady = true;
    Serial.printf("ESP-NOW listening on channel %d\n", AEROSENTRY_ESPNOW_CHANNEL);
    return true;
}

void espnowService() {
    if (!radioReady || !beaconReady) return;
    LinkBeacon beacon;
    uint8_t mac[6] = {};
    portENTER_CRITICAL(&sensorMux);
    beacon = latestBeacon;
    memcpy(mac, beaconMac, sizeof(mac));
    beaconReady = false;
    portEXIT_CRITICAL(&sensorMux);
    Serial.printf("Heltec beacon seq %lu from %02X:%02X:%02X:%02X:%02X:%02X\n",
                  (unsigned long)beacon.sequence,
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

bool espnowTakeSensorPacket(SensorPacket &out) {
    if (!radioReady || !packetReady) return false;
    portENTER_CRITICAL(&sensorMux);
    out = latestPacket;
    packetReady = false;
    portEXIT_CRITICAL(&sensorMux);
    return true;
}
