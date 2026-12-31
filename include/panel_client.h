#ifndef PANEL_CLIENT_H
#define PANEL_CLIENT_H

/* Panel side of the RS485 link (docs/RS485_PANEL_LINK.md): everything in
   include/panel_api.h, answered by the 8DI-8RO over the link instead of a state
   machine on this chip. src/panel_main.cpp (4.3 panel build) maps the panel API
   onto one PanelClient; the host sim drives a PanelClient against the real
   controller-side server.

   Requests: one every PANEL_POLL_MS. A STOP goes first and is resent until the
   controller confirms it; other commands queue behind it and each is resent
   until confirmed or PANEL_CMD_TIMEOUT_MS passes. */

#include "panel_api.h"
#include "panel_network.h"
#include "panel_link.h"

class PanelClient {
public:
    /* firstCmdId: a random start, so ids after a panel restart do not repeat
       ones the controller still remembers (PANEL_CMD_HISTORY). */
    void begin(PanelWriteFn write, uint16_t firstCmdId);
    void feed(const uint8_t* data, size_t length);
    void update();  // sends the next request when due; times out commands

    bool networkReport(NetworkReport& out) const;
    void saveNetwork(const NetworkSettings& settings, PanelResultFn result);
    void wifiConnected(bool yes) { _wifi = yes; }
    bool linkUp() const;
    bool versionBad() const { return _versionBad; }
    const PanelStatus& status() const { return _status; }
    void diag(PanelDiag& out);
    const char* takeStopMessage();

    void benchPurge(uint8_t hours, PanelResultFn onResult);
    void start(Command cmd, PanelResultFn onResult);
    void stop();
    void setConfig(const ModeConfig& config);
    void engineHeatStart(const EngineHeatSettings& settings, PanelResultFn onResult);
    void engineHeatStop();
    void endCycle();
    void forceCooldown();
    bool clearLock();
    void dryProbe(PanelProbe probe);
    int clockGet(ClockField field);
    void clockAdjust(ClockField field, int delta);
    void clockCommit();

    uint32_t goodFrames() const { return _reader.goodFrames(); }
    uint32_t badFrames() const { return _reader.badFrames(); }

private:
    struct Pending {
        uint16_t id;
        uint8_t type;
        uint8_t length;
        uint8_t payload[sizeof(PanelNetworkSetMsg)];
        PanelResultFn onResult;
        uint32_t firstSentMs;
        bool sent;
        bool isStart;
    };
    static const uint8_t QUEUE = 8;

    PanelWriteFn _write = nullptr;
    PanelLinkReader _reader;
    uint16_t _nextId = 1;
    uint16_t _seq = 0;
    uint32_t _lastPollMs = 0;
    uint32_t _lastStatusMs = 0;
    bool _everHeard = false;
    bool _versionBad = false;

    PanelStatus _status = {};
    PanelStatusMsg _last = {};
    PanelDiag _diag = {};
    bool _haveDiag = false;
    uint32_t _wantDiagUntilMs = 0;

    NetworkReport _network;
    bool _wifi = false, _haveNetwork = false;
    uint32_t _networkMs = 0, _requestMs = 0;
    bool _stopPending = false;
    uint16_t _stopId = 0;
    Pending _queue[QUEUE] = {};
    uint8_t _queued = 0;

    bool _configOverride = false;  // a settings change not yet confirmed: show it, not the echo
    ModeConfig _config = {};

    uint16_t _lastEventSeen = 0;
    uint16_t _messageId = 0;
    bool _messageWaiting = false;
    char _message[360] = "";

    bool _clockEditing = false;
    time_t _clockEdit = 0;

    uint16_t newId();
    void enqueue(uint8_t type, const void* payload, uint8_t length, PanelResultFn onResult, bool isStart);
    void popFront(bool accepted, const char* reason);
    void sendFrame(uint8_t type, const void* payload, uint16_t length);
    void handleFrame(const PanelFrame& f);
    void applyStatus(const PanelStatusMsg& m);
    void refreshStatus();
};

#endif  // PANEL_CLIENT_H
