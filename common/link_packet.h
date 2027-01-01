#pragma once

#include <stdint.h>

/* Commands and replies between the Heltec and the Waveshare.
   Not a sensor packet and not a beacon. A command is only a request. */

#define AEROSENTRY_LINK_MAGIC 0xA7

#define LINK_KIND_COMMAND 1
#define LINK_KIND_ACK     2
#define LINK_KIND_STATUS  3

#define REMOTE_PURGE        1
#define REMOTE_DRYER_MANUAL 2
#define REMOTE_DRYER_AUTO   3
#define REMOTE_RECHARGE     4
#define REMOTE_STOP         5
#define REMOTE_ENGINE_HEAT_ON  6   // 2026-12-16: starts Engine Heat with the settings saved at the unit
#define REMOTE_ENGINE_HEAT_OFF 7   // stops Engine Heat only; REMOTE_STOP stops the cycles only

#define LINK_FLAG_PUMP     0x01
#define LINK_FLAG_HEATER   0x02
#define LINK_FLAG_FAN      0x04
#define LINK_FLAG_TO       0x08
#define LINK_FLAG_FROM     0x10
#define LINK_FLAG_CHAMBER  0x20
#define LINK_FLAG_RUNNING  0x40
#define LINK_FLAG_RELAYS   0x80
#define LINK_FLAG_VALVE    0x100
#define LINK_FLAG_AUTO_RECHARGE 0x200
#define LINK_FLAG_ENGINE_HEAT   0x400  // Engine Heat is running (flags2 bit 2)
#define LINK_FLAG_AMBIENT        0x1000 // flags2 bit 4, both ambient fields valid on extended status
#define LINK_FLAG_ENGINE_HEAT_ON 0x800 // ...and RO7 is on (flags2 bit 3)

struct __attribute__((packed)) LinkCommand {
    uint8_t magic;
    uint8_t kind;
    uint8_t command;
    uint8_t dryerOnMinutes;
    uint8_t dryerOffHours;
    uint8_t dryerTargetRH;
    uint8_t autoRecharge;  // 1 = allow auto recharge
    uint8_t spare;
    uint16_t sequence;
};

struct __attribute__((packed)) LinkAck {
    uint8_t magic;
    uint8_t kind;
    uint8_t command;
    uint8_t accepted;
    uint16_t sequence;
    char text[80];
};

// MinGW host tests use Microsoft alignment unless packing is explicit.
#pragma pack(push, 1)
struct __attribute__((packed)) LinkStatus {
    uint8_t magic;
    uint8_t kind;
    uint8_t mode;
    uint8_t flags;
    uint8_t flags2;
    int16_t toRhCenti;
    int16_t fromRhCenti;
    int16_t chamberFTimes10;
    int16_t chipCTimes10;
    uint16_t sequence;
};

// The 8DI-8RO appends one atomic ambient sample. Size discriminates wire versions.
// The legacy single-board controller still sends LinkStatus.
struct __attribute__((packed)) LinkStatusAmbient {
    LinkStatus base;
    int16_t ambientCTimes10;
    uint16_t ambientRhCenti;
};

struct __attribute__((packed)) LinkStatusCorrected {
    LinkStatusAmbient ambient;
    int16_t toAtAmbientCenti;    // -1 unavailable, 10001 above saturation
    int16_t fromAtAmbientCenti;
};
#pragma pack(pop)
static_assert(sizeof(LinkStatus) == 15 && sizeof(LinkStatusAmbient) == 19 && sizeof(LinkStatusCorrected) == 23,
              "Unexpected radio status layout");
