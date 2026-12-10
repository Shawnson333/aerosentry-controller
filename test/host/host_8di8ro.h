/* 8DI-8RO host fakes (test/host/fakes_8di8ro.cpp), shared with test/host/test_8di8ro.cpp.
   Register-level models of every chip the controller talks to on the 8DI-8RO:
     Wire  (onboard): TCA9554 relays at 0x20, PCF85063 RTC at 0x51
     Wire1 (sensors): TCA9548A mux at 0x70; ch0/1/2 SHT40 at 0x44, ch3 SEN0343 at 0x00, ch4 ADS1115 at 0x48
   A read before a conversion has had its time is refused like the real chip and counted in earlyReads,
   so the tests prove the non-blocking scheduler never reads too soon. */
#pragma once

#include <stdint.h>

struct HostTca9554 {
    uint8_t reg[4];        // 0 input, 1 output, 2 polarity, 3 config (1 = input)
    bool present;
    bool nackWrites;       // every write NACKs
    int stuckOutput;       // >= 0: the output register holds this whatever is written
    uint8_t drivenEver;    // every output pin that was ever driven high (output & ~config)
    uint32_t writes;
};

struct HostSht40 {
    bool present;
    float rh, tempC;
    bool pending;          // a measurement (or serial) is waiting to be read
    bool pendingSerial;
    uint32_t commandMs;
    uint32_t heaterCommands;   // every SHT4x heater command received (0x39 0x32 0x2F 0x24 0x1E 0x15)
    uint32_t heaterUntilMs;    // the chip is busy heating until then (NACKs everything)
    uint8_t lastHeaterCommand;
};

struct HostBoard8 {
    HostTca9554 tca;
    bool pcfPresent;
    uint8_t pcf[0x12];
    bool muxPresent;
    uint8_t muxMask;
    HostSht40 sht[3];          // To, From, ambient
    bool lwlpPresent;
    float pressurePa;
    bool lwlpPending;
    uint32_t lwlpCommandMs;
    bool adsPresent;
    float chamberC;
    float railV;
    int adsInput;
    uint32_t adsStartMs;
    uint32_t earlyReads;       // reads before the chip had its conversion time
    uint32_t sensorBusTransactions;
};

extern HostBoard8 hostBoard;
/* Power-up state: TCA9554 output 0xFF and every pin an input; all sensors present and readable. */
void hostBoardReset();
/* Relay pins driven high now (output & ~config): bit 0 = RO1. */
uint8_t hostRelayOutputs();
