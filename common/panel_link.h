#ifndef PANEL_LINK_H
#define PANEL_LINK_H

/* ========================================================================
   RS485 panel link frames (docs/RS485_PANEL_LINK.md). Shared by the 8DI-8RO
   controller, the 4.3 panel and the host sim. Pure C++, no Arduino calls.

   On the wire every frame is   0x00  COBS(body)  0x00
   body = version(1) type(1) seq(2) length(2) payload(length) crc(2)
   Little endian. CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over
   version..payload. The 0x00 bytes delimit frames: noise between frames (the
   4.3's boot text, a half frame after a reset) is thrown away at the next 0x00.

   The panel starts every exchange (one request per poll); the controller
   answers each request with a STATUS frame, followed by one EVENT, DIAG or NETWORK_STATUS frame
   when one is due. Never renumber a type, a command or an action: both boards
   must agree, and a STOP must still work between mismatched versions.
   ======================================================================== */

#include <stdint.h>
#include <stddef.h>

#define PANEL_LINK_VERSION      3   // 3 (2026-12-16): STATUS carries Engine Heat, PANEL_ENGINE_HEAT frame. 2 (2026-12-10): STATUS carries ambient, chamber and vent Pa
#define PANEL_LINK_MAX_PAYLOAD  768
#define PANEL_LINK_HEADER       6     // version, type, seq, length
#define PANEL_LINK_MAX_BODY     (PANEL_LINK_HEADER + PANEL_LINK_MAX_PAYLOAD + 2)
#define PANEL_LINK_MAX_WIRE     (PANEL_LINK_MAX_BODY + PANEL_LINK_MAX_BODY / 254 + 3)

enum PanelFrameType : uint8_t {
    // Panel -> controller
    PANEL_POLL     = 1,
    PANEL_STOP     = 2,   // payload layout fixed for every version
    PANEL_START    = 3,
    PANEL_SETTINGS = 4,
    PANEL_ADMIN    = 5,
    PANEL_ENGINE_HEAT = 6,  // version 3: start or stop Engine Heat
    // Controller -> panel
    PANEL_NETWORK_SET = 7, // optional v3 extension, only after NETWORK_STATUS
    PANEL_STATUS   = 20,
    PANEL_EVENT    = 21,
    PANEL_DIAG     = 22,
    PANEL_NETWORK_STATUS = 23,
};

enum PanelStartCode : uint8_t {
    PANEL_START_PURGE        = 1,
    PANEL_START_DRYER_MANUAL = 2,
    PANEL_START_DRYER_AUTO   = 3,
    PANEL_START_RECHARGE     = 4,
};

enum PanelAdminAction : uint8_t {
    PANEL_ADMIN_END_CYCLE    = 1,  // S22
    PANEL_ADMIN_CLEAR_LOCK   = 2,
    PANEL_ADMIN_DRY_PROBE    = 3,  // arg 0 To-Engine, 1 From-Engine
    PANEL_ADMIN_CLOCK_ADJUST = 4,  // arg: field in bits 0-7, signed delta in bits 8-15
    PANEL_ADMIN_CLOCK_COMMIT = 5,
    PANEL_ADMIN_BENCH_PURGE = 7,  // arg: whole hours, local Admin only
    PANEL_ADMIN_FORCE_COOLDOWN = 6,  // 2026-12-15: a Recharge goes to cool down, line purge and the safety samples (no version bump: an old controller ignores it)
};

enum PanelEngineHeatAction : uint8_t {
    PANEL_EH_START = 1,   // kind, hours, days, indefinite, belowF as in EngineHeatSettings
    PANEL_EH_STOP  = 2,
};

#define PANEL_POLL_WANT_NETWORK 0x02
#define PANEL_POLL_WIFI_CONNECTED 0x04
#define PANEL_POLL_WANT_DIAG    0x01

/* Result of the last command, carried in every STATUS. */
enum PanelResult : uint8_t {
    PANEL_RESULT_NONE     = 0,
    PANEL_RESULT_ACCEPTED = 1,
    PANEL_RESULT_REFUSED  = 2,
};

/* STATUS flags. */
#define PANEL_ST_RUNNING        0x0001
#define PANEL_ST_PUMP           0x0002
#define PANEL_ST_HEATER         0x0004
#define PANEL_ST_FAN            0x0008
#define PANEL_ST_VALVE          0x0010
#define PANEL_ST_BEADS_WET      0x0020
#define PANEL_ST_PURGE_RECENT   0x0040
#define PANEL_ST_TO_OK          0x0080
#define PANEL_ST_FROM_OK        0x0100
#define PANEL_ST_CHIP_OK        0x0200
#define PANEL_ST_AUTO_RECHARGE  0x0400  // the setting, not an armed cycle
#define PANEL_ST_VERSION_BAD    0x0800  // the request's version did not match: only STOP was acted on
#define PANEL_ST_AMBIENT_OK     0x1000  // version 2: ambientRhCenti / ambientCTimes10 valid (8DI-8RO)
#define PANEL_ST_CHAMBER_OK     0x2000  // version 2: chamberFTimes10 valid
#define PANEL_ST_VENT_OK        0x4000  // version 2: ventDeciPa valid (8DI-8RO, 0.1 Pa on the sensor's datasheet scale)
#define PANEL_ST_RH_AT_AMBIENT  0x8000  // line RH at ambient temperature; 10001 means >100%

#pragma pack(push, 1)
struct PanelPollMsg {
    uint8_t flags;            // PANEL_POLL_*
    uint16_t lastEventSeen;   // the panel has shown every event up to this id
};
struct PanelStopMsg {         // never change: a STOP must work across versions
    uint16_t cmdId;
};
struct PanelStartMsg {
    uint16_t cmdId;
    uint8_t start;            // PanelStartCode
};
struct PanelSettingsMsg {
    uint16_t cmdId;
    uint8_t onMinutes;
    uint8_t offHours;
    uint8_t targetRH;
    uint8_t autoRecharge;
};
struct PanelAdminMsg {
    uint16_t cmdId;
    uint8_t action;           // PanelAdminAction
    int32_t arg;
};
struct PanelEngineHeatMsg {
    uint16_t cmdId;
    uint8_t action;           // PanelEngineHeatAction
    uint8_t kind;             // EngineHeatKind (start)
    uint8_t holdHours;
    uint8_t days;
    uint8_t indefinite;
    uint8_t belowF;
};
struct PanelStatusMsg {
    uint16_t flags;           // PANEL_ST_*
    uint8_t mode;             // SystemMode
    uint8_t onMinutes, offHours, targetRH;
    int16_t toRhCenti, fromRhCenti;  // smoothed display values
    int16_t chipCTimes10;
    uint32_t epoch;
    uint16_t lastCmdId;
    uint8_t lastResult;       // PanelResult
    uint16_t eventId;         // newest stop message id, 0 = none yet
    int16_t ambientRhCenti;   // version 2, with PANEL_ST_AMBIENT_OK
    int16_t ambientCTimes10;
    int16_t chamberFTimes10;  // version 2, with PANEL_ST_CHAMBER_OK
    int32_t ventDeciPa;       // version 2, with PANEL_ST_VENT_OK
    char clockText[24];
    char statusText[80];
    char lastReason[80];      // refusal text for lastCmdId
    // version 3: Engine Heat
    uint8_t ehKind;           // running EngineHeatKind, 0 = off
    uint8_t ehOutput;         // RO7 on
    uint8_t ehSetKind, ehSetHours, ehSetDays, ehSetIndefinite, ehSetBelowF;  // the saved settings
    uint32_t ehRemainingS;    // 0 with ehIndefinite or off
    uint8_t ehIndefinite;
    char ehText[56];
};
struct PanelEventMsg {
    uint16_t eventId;
    char text[360];
};
struct PanelDiagMsg {
    char toProbe[96], fromProbe[96];
    char chamber[16];
    char chip[16];
    char relays[96];
    char pressure[48];
    char pressureRef[64];
    uint16_t goodPulses, badPulses;
    char purge[40];
    char stops[200];
    uint8_t beadsWet;
    char firmware[24];
    uint32_t loopMaxMs;
};
#pragma pack(pop)

/* Sends bytes on the RS485 UART (or into a test buffer). */
typedef void (*PanelWriteFn)(const uint8_t* data, size_t length);

inline uint16_t panelLinkCrc(const uint8_t* data, size_t length);

/* Build one wire frame into out (leading and trailing 0x00 included).
   Returns its length, or 0 if the payload is too long or out is too small. */
inline size_t panelLinkEncode(uint8_t version, uint8_t type, uint16_t seq, const void* payload, uint16_t length,
                       uint8_t* out, size_t outSize);

struct PanelFrame {
    uint8_t version;
    uint8_t type;
    uint16_t seq;
    uint16_t length;
    uint8_t payload[PANEL_LINK_MAX_PAYLOAD];
};

/* Byte-at-a-time receiver. feed() returns true when a whole, CRC-checked frame
   is in frame(); the frame stays valid until the next feed(). */
class PanelLinkReader {
public:
    bool feed(uint8_t byte);
    const PanelFrame& frame() const { return _frame; }
    uint32_t goodFrames() const { return _good; }
    uint32_t badFrames() const { return _bad; }  // bad COBS, length or CRC, or too long
    void reset();

private:
    uint8_t _buf[PANEL_LINK_MAX_WIRE];
    size_t _used = 0;
    bool _overflow = false;
    PanelFrame _frame = {};
    uint32_t _good = 0, _bad = 0;
    bool finish();
};

/* Copy a C string into a fixed field, always terminated. */
inline void panelLinkCopyText(char* dst, size_t size, const char* src);

/* ---------------- implementation (header-only, like sht_probe.h) ---------------- */

inline uint16_t panelLinkCrc(const uint8_t* data, size_t length) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; ++b) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

inline size_t panelLinkEncode(uint8_t version, uint8_t type, uint16_t seq, const void* payload, uint16_t length,
                              uint8_t* out, size_t outSize) {
    if (length > PANEL_LINK_MAX_PAYLOAD) return 0;
    uint8_t body[PANEL_LINK_MAX_BODY];
    body[0] = version;
    body[1] = type;
    body[2] = (uint8_t)seq;
    body[3] = (uint8_t)(seq >> 8);
    body[4] = (uint8_t)length;
    body[5] = (uint8_t)(length >> 8);
    for (uint16_t i = 0; i < length; ++i) body[PANEL_LINK_HEADER + i] = ((const uint8_t*)payload)[i];
    const size_t crcAt = PANEL_LINK_HEADER + length;
    const uint16_t crc = panelLinkCrc(body, crcAt);
    body[crcAt] = (uint8_t)crc;
    body[crcAt + 1] = (uint8_t)(crc >> 8);
    const size_t bodyLength = crcAt + 2;

    // 0x00, COBS(body), 0x00
    if (outSize < bodyLength + bodyLength / 254 + 3) return 0;
    size_t o = 0;
    out[o++] = 0x00;
    size_t codeAt = o++;
    uint8_t code = 1;
    for (size_t i = 0; i < bodyLength; ++i) {
        if (body[i] == 0x00) {
            out[codeAt] = code;
            codeAt = o++;
            code = 1;
        } else {
            out[o++] = body[i];
            if (++code == 0xFF) {
                out[codeAt] = code;
                codeAt = o++;
                code = 1;
            }
        }
    }
    out[codeAt] = code;
    out[o++] = 0x00;
    return o;
}

inline void PanelLinkReader::reset() {
    _used = 0;
    _overflow = false;
}

inline bool PanelLinkReader::feed(uint8_t byte) {
    if (byte != 0x00) {
        if (_used < sizeof(_buf)) _buf[_used++] = byte;
        else _overflow = true;
        return false;
    }
    if (_used == 0 && !_overflow) return false;  // the leading 0x00, or idle
    const bool ok = !_overflow && finish();
    if (ok) _good++;
    else _bad++;
    reset();
    return ok;
}

/* COBS-decode _buf and check the body. */
inline bool PanelLinkReader::finish() {
    uint8_t body[PANEL_LINK_MAX_BODY];
    size_t n = 0, i = 0;
    while (i < _used) {
        const uint8_t code = _buf[i++];
        if (code == 0) return false;
        for (uint8_t k = 1; k < code; ++k) {
            if (i >= _used || n >= sizeof(body)) return false;
            body[n++] = _buf[i++];
        }
        if (code != 0xFF && i < _used) {
            if (n >= sizeof(body)) return false;
            body[n++] = 0x00;
        }
    }
    if (n < PANEL_LINK_HEADER + 2) return false;
    const uint16_t length = (uint16_t)(body[4] | (body[5] << 8));
    if (length > PANEL_LINK_MAX_PAYLOAD || n != (size_t)PANEL_LINK_HEADER + length + 2) return false;
    const uint16_t crc = (uint16_t)(body[n - 2] | (body[n - 1] << 8));
    if (panelLinkCrc(body, n - 2) != crc) return false;
    _frame.version = body[0];
    _frame.type = body[1];
    _frame.seq = (uint16_t)(body[2] | (body[3] << 8));
    _frame.length = length;
    for (uint16_t k = 0; k < length; ++k) _frame.payload[k] = body[PANEL_LINK_HEADER + k];
    return true;
}

inline void panelLinkCopyText(char* dst, size_t size, const char* src) {
    if (size == 0) return;
    size_t i = 0;
    if (src != nullptr) {
        for (; i + 1 < size && src[i] != '\0'; ++i) dst[i] = src[i];
    }
    for (; i < size; ++i) dst[i] = '\0';  // zero the rest: no stale bytes on the wire
}

#endif  // PANEL_LINK_H
