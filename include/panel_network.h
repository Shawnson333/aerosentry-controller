#pragma once
#include "network_settings.h"

#pragma pack(push, 1)
struct PanelNetworkSetMsg {
    uint16_t cmdId;
    NetworkSettings settings;
};
struct NetworkReport {
    NetworkSettings settings;
    uint8_t hasModem = 0, simReady = 0, dataActive = 0, cellWanted = 0;
    int8_t signalDbm = 0;
    char carrier[24] = {};
    char modem[84] = {};
    uint8_t radioRecent = 0;
    uint8_t bridge[6] = {};
    uint8_t sdMounted = 0, sdBlocked = 0;
    uint32_t sdWritten = 0, sdDropped = 0;
    char firmware[32] = {};
};

#pragma pack(pop)
static_assert(sizeof(PanelNetworkSetMsg) == 69 && sizeof(NetworkReport) == 229, "RS485 network layout");
NetworkReport& controllerNetwork();
bool panelCellWanted();

#ifdef AEROSENTRY_PANEL
struct NearbyNetwork {
    char name[33];
    int rssi;
};

namespace PanelNetwork {
void begin();
void update();
void scan();
bool scanning();
unsigned count();
const NearbyNetwork& at(unsigned index);
bool enabled();
bool savedNetwork();
bool connected();
const char* name();
const char* message();
int signal();
void join(const char* ssid, const char* password);
void forget();
void enable(bool value);
void reconnect();
uint8_t idleMinutes();
bool setIdleMinutes(uint8_t value);
}

bool panelNetworkReport(NetworkReport& report);
void panelNetworkSave(const NetworkSettings& settings, void (*result)(bool,const char*));
#endif
